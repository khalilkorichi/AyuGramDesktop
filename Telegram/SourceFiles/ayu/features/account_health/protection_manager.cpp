// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/account_health/protection_manager.h"

#include "ayu/data/ayu_database.h"
#include "ayu/features/account_health/spambot_checker.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "window/window_session_controller.h"

#include "styles/style_layers.h"
#include "styles/style_settings.h"

namespace Ayu::AccountHealth {
namespace {

using Ayu::UnifiedI18n::Tr;

[[nodiscard]] QString FormatDurationShort(int64 sec) {
	if (sec <= 0) {
		return u"0s"_q;
	}
	const auto mins = sec / 60;
	const auto remSec = sec % 60;
	if (mins >= 60) {
		return u"%1h %2m"_q.arg(mins / 60).arg(mins % 60);
	}
	if (mins > 0) {
		return u"%1m %2s"_q.arg(mins).arg(remSec);
	}
	return u"%1s"_q.arg(remSec);
}

[[nodiscard]] bool HistoryHasIncomingMessage(not_null<History*> history) {
	if (history->unreadCount() > 0
		|| (history->inboxReadTillKnown() && history->inboxReadTillId() > 0)) {
		return true;
	}
	if (const auto last = history->lastMessage()) {
		if (!last->out() && last->isRegular()) {
			return true;
		}
	}
	auto inspected = 0;
	for (auto it = history->blocks.rbegin(); it != history->blocks.rend() && inspected < 40; ++it) {
		const auto &block = *it;
		for (auto mIt = block->messages.rbegin(); mIt != block->messages.rend() && inspected < 40; ++mIt) {
			const auto item = (*mIt)->data();
			++inspected;
			if (!item->out() && item->isRegular()) {
				return true;
			}
		}
	}
	return false;
}

} // namespace

ProtectionManager &ProtectionManager::Instance() {
	static ProtectionManager instance;
	return instance;
}

void ProtectionManager::initialize() {
	if (_initialized) {
		return;
	}
	_initialized = true;
	auto &store = UnifiedSettings::Store::Instance();
	store.initialize();

	if (Core::IsAppLaunched()) {
		for (const auto &[idx, account] : Core::App().domain().accounts()) {
			if (const auto s = account->maybeSession()) {
				syncConfigFromSettings(s->userId().bare);
			}
		}
	}

	store.changes(
	) | rpl::on_next([=] {
		if (Core::IsAppLaunched()) {
			for (const auto &[idx, account] : Core::App().domain().accounts()) {
				if (const auto s = account->maybeSession()) {
					syncConfigFromSettings(s->userId().bare);
				}
			}
		}
		_changes.fire({});
	}, _lifetime);
}

void ProtectionManager::syncConfigFromSettings(uint64 accountId) {
	if (!accountId) {
		return;
	}
	const auto s = UnifiedSettings::Store::Instance().protectionFor(accountId);
	ColdDmGuardConfig cfg;
	cfg.coldDmGuardEnabled = s.coldDmGuardEnabled;
	cfg.autoFreezeOnPeerFlood = s.autoFreezeOnPeerFlood;
	cfg.coldDmCooldownSec = s.coldDmCooldownSec;
	cfg.coldDmDailyWarnThreshold = s.coldDmDailyWarnThreshold;
	cfg.autoFreezeMinutes = s.autoFreezeMinutes;
	_core.setConfig(accountId, cfg);

	const auto nowSec = static_cast<int64_t>(base::unixtime::now());
	if (s.bypassUntilUnixSec < 0) {
		_core.setPermanentBypass(accountId, true);
	} else if (s.bypassUntilUnixSec > nowSec) {
		_core.setTimedBypass(accountId, nowSec, s.bypassUntilUnixSec - nowSec);
	} else {
		_core.clearBypass(accountId);
	}
	if (s.sessionBypass) {
		_core.setSessionBypass(accountId, true);
	}
}

void ProtectionManager::clearSession(uint64 accountId) {
	_core.clearAccount(accountId);
}

ColdDmTargetInfo ProtectionManager::inspectTarget(not_null<History*> history) const {
	const auto user = history->peer->asUser();
	if (!user) {
		return {};
	}
	return ColdDmTargetInfo{
		.isUser = true,
		.isSelf = user->isSelf(),
		.isBot = user->isBot(),
		.isServiceOrSupport = user->isServiceUser() || user->isSupport() || user->isRepliesChat(),
		.isSpamBot = (user->username().compare(u"SpamBot"_q, Qt::CaseInsensitive) == 0),
		.isContact = user->isContact(),
		.isMutualContact = (user->flags() & UserDataFlag::MutualContact) != 0,
		.hasIncomingMessage = HistoryHasIncomingMessage(history),
	};
}

GuardDecision ProtectionManager::evaluateForTarget(
		uint64 accountId,
		not_null<History*> history) const {
	const auto target = inspectTarget(history);
	if (!IsColdDmStranger(target)) {
		return GuardDecision{ GuardDecisionKind::Allow };
	}
	const auto nowSec = static_cast<int64_t>(base::unixtime::now());
	const auto targetUserId = peerToUser(history->peer->id).bare;
	const auto sent24h = coldDmsLast24h(accountId);
	return _core.evaluateSend(accountId, targetUserId, target, sent24h, nowSec);
}

bool ProtectionManager::checkAndConfirmSend(
		Window::SessionController *controller,
		not_null<History*> history,
		Fn<void()> proceedCallback) {
	const auto accountId = history->session().userId().bare;
	const auto nowSec = static_cast<int64_t>(base::unixtime::now());
	// Zero-overhead fast path BEFORE scanning history or querying DB!
	const auto currentMode = _core.modeFor(accountId, nowSec);
	if (currentMode == ProtectionMode::Disabled || currentMode == ProtectionMode::Bypassed) {
		return true;
	}
	const auto target = inspectTarget(history);
	if (!IsColdDmStranger(target)) {
		return true; // Fast path: contacts, groups, bots, existing chats, @SpamBot
	}

	const auto targetUserId = peerToUser(history->peer->id).bare;
	const auto sent24h = coldDmsLast24h(accountId);
	const auto decision = _core.evaluateSend(
		accountId,
		targetUserId,
		target,
		sent24h,
		nowSec);

	if (decision.kind == GuardDecisionKind::Allow) {
		_core.recordColdDmSent(accountId, targetUserId, nowSec);
		return true;
	}

	if (!controller) {
		return false;
	}

	const auto targetName = history->peer->name();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		QString title;
		QString body;
		if (decision.kind == GuardDecisionKind::BlockFrozen) {
			title = Tr(
				u"PEER_FLOOD Auto-Freeze Active"_q,
				u"وضع التجميد التلقائي (PEER_FLOOD) نشط"_q,
				u"Активна авто-заморозка PEER_FLOOD"_q);
			body = Tr(
				u"Cold DMs to non-contacts are temporarily frozen (%1 remaining) to protect your account after a PEER_FLOOD warning.\n\nTarget: %2 (not in contacts, no prior incoming messages)."_q,
				u"تم تجميد مراسلة الغرباء مؤقتاً (المتبقي %1) لحماية حسابك بعد رصد تحذير PEER_FLOOD.\n\nالمستلم: %2 (غير موجود في جهات الاتصال ولم يراسلك سابقاً)."_q)
				.arg(FormatDurationShort(decision.remainingSec), targetName);
		} else if (decision.kind == GuardDecisionKind::WarnCooldown) {
			title = Tr(
				u"Cold DM Cooldown Guard"_q,
				u"تنبيه الفاصل الزمني لمراسلة الغرباء"_q,
				u"Задержка перед новым чатом"_q);
			body = Tr(
				u"You recently messaged another non-contact. Waiting %1 before messaging %2 helps reduce Telegram PEER_FLOOD risk.\n\nCold/Bulk DMs (24h): %3 / %4"_q,
				u"لقد راسلت شخصاً غريباً قبل لحظات. الانتظار %1 قبل مراسلة %2 يقلّل خطر التقييد (PEER_FLOOD).\n\nرسائل الغرباء (24 ساعة): %3 / %4"_q)
				.arg(FormatDurationShort(decision.remainingSec), targetName)
				.arg(decision.sentLast24h)
				.arg(decision.dailyThreshold);
		} else {
			title = Tr(
				u"Daily Cold DM Threshold Reached"_q,
				u"تم بلوغ الحد اليومي لمراسلة الغرباء"_q,
				u"Достигнут дневной лимит новых чатов"_q);
			body = Tr(
				u"This account has sent %1 cold/bulk DMs in the last 24 hours (threshold: %2). Messaging %3 may trigger Telegram spam limits."_q,
				u"أرسل هذا الحساب %1 رسالة لغرباء خلال آخر 24 ساعة (الحد التحذيري: %2). الاستمرار بمراسلة %3 قد يعرّض الحساب لتقييد مؤقت."_q)
				.arg(decision.sentLast24h)
				.arg(decision.dailyThreshold)
				.arg(targetName);
		}

		box->setTitle(rpl::single(title));
		box->setWidth(st::boxWidth);
		box->verticalLayout()->add(
			object_ptr<Ui::FlatLabel>(box, body, st::boxLabel),
			QMargins(20, 10, 20, 12));

		const auto pauseBtn = box->verticalLayout()->add(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(Tr(
					u"Pause Protection for 1 Hour (Emergency Bypass)"_q,
					u"إيقاف الحماية مؤقتاً لمدة ساعة (تجاوز استثنائي)"_q)),
				st::settingsButtonNoIcon));
		pauseBtn->setClickedCallback([=] {
			setTimedBypass(accountId, 3600);
			box->closeBox();
			if (proceedCallback) {
				proceedCallback();
			}
		});

		box->addButton(
			rpl::single(Tr(
				u"Override Once & Send"_q,
				u"تجاوز لمرة واحدة وإرسال"_q)),
			[=] {
				_core.grantOneShotOverride(accountId, targetUserId);
				box->closeBox();
				if (proceedCallback) {
					proceedCallback();
				}
			});
		box->addButton(tr::lng_cancel(), [=] {
			box->closeBox();
		});
	}));

	return false;
}

void ProtectionManager::onPeerFloodDetected(
		uint64 accountId,
		Window::SessionController *controller) {
	if (!accountId) {
		return;
	}
	syncConfigFromSettings(accountId);
	const auto nowSec = static_cast<int64_t>(base::unixtime::now());
	const auto shouldCheckSpamBot = _core.onPeerFlood(accountId, nowSec);
	LOG(("AyuProtection: PEER_FLOOD recorded for account_hash=%1 freeze_rem=%2s auto_check=%3")
		.arg(accountId % 100000)
		.arg(_core.freezeRemainingSec(accountId, nowSec))
		.arg(shouldCheckSpamBot ? 1 : 0));

	if (shouldCheckSpamBot) {
		SpamBotChecker::Instance().checkAccount(accountId);
	}
	if (controller && _core.freezeRemainingSec(accountId, nowSec) > 0) {
		controller->showToast(Tr(
			u"PEER_FLOOD detected — Cold DMs auto-frozen (%1). Checking @SpamBot..."_q,
			u"تم رصد PEER_FLOOD — تم تجميد مراسلة الغرباء تلقائياً (%1) وجارٍ فحص @SpamBot..."_q)
			.arg(FormatDurationShort(_core.freezeRemainingSec(accountId, nowSec))));
	}
	_changes.fire({});
}

ProtectionMode ProtectionManager::modeFor(uint64 accountId) const {
	return _core.modeFor(accountId, static_cast<int64_t>(base::unixtime::now()));
}

QString ProtectionManager::modeBadgeText(uint64 accountId) const {
	const auto nowSec = static_cast<int64_t>(base::unixtime::now());
	switch (_core.modeFor(accountId, nowSec)) {
	case ProtectionMode::Frozen:
		return Tr(
			u"Mode: Frozen (%1)"_q,
			u"الوضع: مجمّد (%1)"_q)
			.arg(FormatDurationShort(_core.freezeRemainingSec(accountId, nowSec)));
	case ProtectionMode::Bypassed:
		return Tr(u"Mode: Bypassed"_q, u"الوضع: تجاوز يدوي"_q);
	case ProtectionMode::Disabled:
		return Tr(u"Mode: Disabled"_q, u"الوضع: معطّل"_q);
	case ProtectionMode::Protected:
	default:
		return Tr(u"Mode: Protected"_q, u"الوضع: محمي"_q);
	}
}

int64 ProtectionManager::freezeRemainingSec(uint64 accountId) const {
	return _core.freezeRemainingSec(accountId, static_cast<int64_t>(base::unixtime::now()));
}

bool ProtectionManager::hasPeerFloodFlag(uint64 accountId) const {
	return _core.hasPeerFloodFlag(accountId);
}

int64 ProtectionManager::peerFloodAtSec(uint64 accountId) const {
	return _core.peerFloodAtSec(accountId);
}

int ProtectionManager::coldDmsLast24h(uint64 accountId) const {
	const auto nowSec = static_cast<int64_t>(base::unixtime::now());
	const auto dbCount = AyuDatabase::countBulkSentSince(
		static_cast<ID>(accountId),
		static_cast<int>(nowSec - 86400));
	const auto memCount = _core.localColdDmsLast24h(accountId, nowSec);
	return std::max(dbCount, memCount);
}

void ProtectionManager::unfreeze(uint64 accountId) {
	_core.unfreeze(accountId);
	_changes.fire({});
}

void ProtectionManager::clearPeerFloodFlag(uint64 accountId) {
	_core.clearPeerFloodFlag(accountId);
	_changes.fire({});
}

void ProtectionManager::setTimedBypass(uint64 accountId, int64 durationSec) {
	const auto nowSec = static_cast<int64_t>(base::unixtime::now());
	_core.setTimedBypass(accountId, nowSec, durationSec);
	auto cfg = UnifiedSettings::Store::Instance().protectionFor(accountId);
	cfg.bypassUntilUnixSec = (durationSec > 0) ? (nowSec + durationSec) : 0;
	UnifiedSettings::Store::Instance().setProtectionFor(accountId, cfg);
	_changes.fire({});
}

void ProtectionManager::setSessionBypass(uint64 accountId, bool enabled) {
	_core.setSessionBypass(accountId, enabled);
	auto cfg = UnifiedSettings::Store::Instance().protectionFor(accountId);
	cfg.sessionBypass = enabled;
	UnifiedSettings::Store::Instance().setProtectionFor(accountId, cfg);
	_changes.fire({});
}

void ProtectionManager::setPermanentBypass(uint64 accountId, bool enabled) {
	_core.setPermanentBypass(accountId, enabled);
	auto cfg = UnifiedSettings::Store::Instance().protectionFor(accountId);
	cfg.bypassUntilUnixSec = enabled ? -1 : 0;
	UnifiedSettings::Store::Instance().setProtectionFor(accountId, cfg);
	_changes.fire({});
}

void ProtectionManager::clearBypass(uint64 accountId) {
	_core.clearBypass(accountId);
	auto cfg = UnifiedSettings::Store::Instance().protectionFor(accountId);
	cfg.bypassUntilUnixSec = 0;
	cfg.sessionBypass = false;
	UnifiedSettings::Store::Instance().setProtectionFor(accountId, cfg);
	_changes.fire({});
}

} // namespace Ayu::AccountHealth

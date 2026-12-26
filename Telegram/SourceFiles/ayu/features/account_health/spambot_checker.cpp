// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/account_health/spambot_checker.h"

#include "api/api_common.h"
#include "apiwrap.h"
#include "ayu/data/ayu_database.h"
#include "ayu/features/account_health/protection_manager.h"
#include "ayu/features/account_health/spambot_appeal_manager.h"
#include "ayu/features/bulk_send/bulk_send_manager.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "base/call_delayed.h"
#include "base/random.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include <QtCore/QRegularExpression>
#include <algorithm>

namespace Ayu::AccountHealth {
namespace {

constexpr auto kFirstPollDelayMs = crl::time(1800);
constexpr auto kRetryPollDelayMs = crl::time(2400);
constexpr auto kMaxPollAttempts = 4;

[[nodiscard]] Main::Session *FindSession(uint64 userId) {
	if (!userId || !Core::IsAppLaunched() || !Core::App().domain().started()) {
		return nullptr;
	}
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (const auto session = account->maybeSession()) {
			if (session->userId().bare == userId) {
				return session;
			}
		}
	}
	return nullptr;
}

[[nodiscard]] Main::Account *FindAccount(uint64 userId) {
	if (!userId || !Core::IsAppLaunched() || !Core::App().domain().started()) {
		return nullptr;
	}
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (const auto session = account->maybeSession()) {
			if (session->userId().bare == userId) {
				return account.get();
			}
		}
	}
	return nullptr;
}

struct ParsedReply {
	SpamStatus status = SpamStatus::Unknown;
	QString summary;
};

[[nodiscard]] ParsedReply ParseSpamBotReply(const QString &raw) {
	const auto cleaned = raw.trimmed();
	const auto lower = cleaned.toLower();

	// 1. Clean / Free (English, Arabic, Russian, French, Spanish, German, Turkish, Persian)
	static const QStringList kCleanMarkers = {
		u"no limits are currently applied"_q,
		u"free as a bird"_q,
		u"good news, no limits"_q,
		u"good news"_q,
		u"أخبار سارة"_q,
		u"لا توجد قيود"_q,
		u"لا توجد أي قيود"_q,
		u"خالي من القيود"_q,
		u"ваш аккаунт свободен"_q,
		u"ограничений нет"_q,
		u"aucune limite"_q,
		u"sin límites"_q,
		u"keine einschränkungen"_q,
		u"herhangi bir kısıtlama yok"_q,
		u"هیچ محدودیتی"_q,
	};
	for (const auto &marker : kCleanMarkers) {
		if (lower.contains(marker)) {
			return {
				.status = SpamStatus::Clean,
				.summary = u"Free — Can message non-contacts"_q,
			};
		}
	}

	// 2. Temporary restriction with expiry date
	static const QStringList kTempMarkers = {
		u"limited until"_q,
		u"automatically released on"_q,
		u"lifted automatically on"_q,
		u"مقيد حتى"_q,
		u"مقيّد حتى"_q,
		u"سيتم رفع"_q,
		u"حتى تاريخ"_q,
		u"ограничен до"_q,
		u"будут сняты"_q,
		u"limité jusqu"_q,
		u"limitada hasta"_q,
	};
	for (const auto &marker : kTempMarkers) {
		if (lower.contains(marker)) {
			static const auto dateRx = QRegularExpression(
				u"((?:until|on|حتى|до)\\s+[^.\\n]{4,40})"_q,
				QRegularExpression::CaseInsensitiveOption);
			const auto m = dateRx.match(cleaned);
			const auto detail = m.hasMatch()
				? m.captured(1).trimmed()
				: QString();
			return {
				.status = SpamStatus::LimitedTemp,
				.summary = detail.isEmpty()
					? u"Temporarily limited (non-contacts blocked)"_q
					: u"Limited %1"_q.arg(detail),
			};
		}
	}

	// 3. Permanent / strict restriction or frozen account
	static const QStringList kPermMarkers = {
		u"unfortunately"_q,
		u"cannot send messages to non-contacts"_q,
		u"can only send messages to mutual contacts"_q,
		u"only send messages to mutual"_q,
		u"account is limited"_q,
		u"account is frozen"_q,
		u"frozen"_q,
		u"blocked"_q,
		u"للأسف"_q,
		u"لا يمكنك إرسال"_q,
		u"جهات الاتصال المتبادلة"_q,
		u"محظور"_q,
		u"مجمّد"_q,
		u"مجمد"_q,
		u"к сожалению"_q,
		u"только взаимным"_q,
		u"заморожен"_q,
		u"заблокирован"_q,
	};
	for (const auto &marker : kPermMarkers) {
		if (lower.contains(marker)) {
			const auto isFrozen = lower.contains(u"frozen"_q)
				|| lower.contains(u"مجمّد"_q)
				|| lower.contains(u"مجمد"_q)
				|| lower.contains(u"заморожен"_q);
			return {
				.status = SpamStatus::LimitedPermanent,
				.summary = isFrozen
					? u"Account Frozen / Restricted"_q
					: u"Restricted — Cannot DM non-contacts"_q,
			};
		}
	}

	auto firstLine = cleaned.section('\n', 0, 0).trimmed();
	if (firstLine.size() > 72) {
		firstLine = firstLine.left(69) + u"..."_q;
	}
	return {
		.status = SpamStatus::Unknown,
		.summary = firstLine.isEmpty() ? u"Unrecognized @SpamBot response"_q : firstLine,
	};
}

} // namespace

SpamBotChecker::SpamBotChecker()
: _batchJitterTimer([=] {
	const auto nextId = _batchQueue.onJitterElapsed();
	if (nextId != 0) {
		_changes.fire({});
		checkAccount(nextId);
	}
}) {
}

SpamBotChecker &SpamBotChecker::Instance() {
	static SpamBotChecker instance;
	return instance;
}

void SpamBotChecker::initialize() {
	if (_initialized) {
		return;
	}
	_initialized = true;
	_shuttingDown = false;
	_cache.clear();
	for (const auto &row : AyuDatabase::getAllAccountHealth()) {
		HealthInfo info;
		info.userId = static_cast<uint64>(row.userId);
		const auto rawStatus = row.status;
		info.status = (rawStatus >= int(SpamStatus::Unknown)
			&& rawStatus <= int(SpamStatus::Error))
			? static_cast<SpamStatus>(rawStatus)
			: SpamStatus::Unknown;
		if (info.status == SpamStatus::Checking) {
			info.status = SpamStatus::Unknown;
		}
		info.summary = QString::fromStdString(row.summary);
		info.rawReply = QString::fromStdString(row.rawReply);
		info.checkedAt = row.checkedAt;
		_cache[info.userId] = std::move(info);
	}
}

HealthInfo SpamBotChecker::healthFor(uint64 userId) const {
	if (_checking.contains(userId)) {
		HealthInfo info;
		if (const auto it = _cache.find(userId); it != _cache.end()) {
			info = it->second;
		}
		info.userId = userId;
		info.status = SpamStatus::Checking;
		info.summary = u"Checking via @SpamBot..."_q;
		return info;
	}
	if (const auto it = _cache.find(userId); it != _cache.end()) {
		return it->second;
	}
	HealthInfo info;
	info.userId = userId;
	if (Ayu::BulkSend::Manager::Instance().hadPeerFlood(userId)) {
		info.status = SpamStatus::LimitedTemp;
		info.summary = u"PEER_FLOOD detected locally — verify via @SpamBot"_q;
	} else {
		info.status = SpamStatus::Unknown;
		info.summary = u"Not checked yet"_q;
	}
	return info;
}

bool SpamBotChecker::isChecking(uint64 userId) const {
	return _checking.contains(userId);
}

bool SpamBotChecker::isAnyChecking() const {
	return !_checking.empty();
}

void SpamBotChecker::shutdown() {
	_shuttingDown = true;
	_batchJitterTimer.cancel();
	_batchQueue.reset();
	for (auto &[uid, tok] : _checkTokens) {
		if (tok) *tok = false;
	}
	_checkTokens.clear();
	_checking.clear();
}

void SpamBotChecker::checkAccount(uint64 userId) {
	if (_shuttingDown || !userId || _checking.contains(userId)) {
		return;
	}
	const auto session = FindSession(userId);
	if (!session) {
		finishCheck(
			userId,
			SpamStatus::Error,
			u"Session not active — open account first"_q,
			QString(),
			false);
		return;
	}

	_checking.insert(userId);
	auto token = std::make_shared<bool>(true);
	_checkTokens[userId] = token;
	session->lifetime().add([this, userId, token] {
		if (!_shuttingDown && *token && _checking.contains(userId)) {
			finishCheck(userId, SpamStatus::Error, u"Session closed"_q, QString(), false);
		}
	});
	_changes.fire({});

	if (const auto cachedPeer = session->data().peerByUsername(u"SpamBot"_q)) {
		startWithPeer(userId, cachedPeer->id);
		return;
	}

	session->api().request(MTPcontacts_ResolveUsername(
		MTP_flags(0),
		MTP_string("SpamBot"),
		MTP_string()
	)).done([=](const MTPcontacts_ResolvedPeer &result) {
		const auto s = FindSession(userId);
		if (!s) {
			finishCheck(userId, SpamStatus::Error, u"Session closed"_q, QString(), false);
			return;
		}
		s->data().processUsers(result.data().vusers());
		s->data().processChats(result.data().vchats());
		const auto botPeer = s->data().peerLoaded(
			peerFromMTP(result.data().vpeer()));
		if (!botPeer) {
			finishCheck(
				userId,
				SpamStatus::Error,
				u"Could not resolve @SpamBot"_q,
				QString(),
				false);
			return;
		}
		startWithPeer(userId, botPeer->id);
	}).fail([=](const MTP::Error &error) {
		finishCheck(
			userId,
			SpamStatus::Error,
			u"Resolve failed: %1"_q.arg(error.type()),
			QString(),
			false);
	}).send();
}

void SpamBotChecker::checkAllAccounts() {
	startBatchAudit();
}

void SpamBotChecker::startBatchAudit() {
	if (!Core::IsAppLaunched() || !Core::App().domain().started()) {
		return;
	}
	if (_batchQueue.progress().isActive()) {
		return;
	}
	_batchJitterTimer.cancel();
	std::vector<uint64_t> ids;
	for (const auto &account : Core::App().domain().orderedAccounts()) {
		const auto session = account->maybeSession();
		if (!session) {
			continue;
		}
		const auto uid = static_cast<uint64_t>(session->userId().bare);
		if (uid > 0 && !_checking.contains(uid)) {
			ids.push_back(uid);
		}
	}
	if (!_batchQueue.start(ids)) {
		return;
	}
	const auto firstId = _batchQueue.progress().currentAccountId;
	_changes.fire({});
	if (firstId != 0) {
		checkAccount(firstId);
	}
}

void SpamBotChecker::cancelBatchAudit() {
	_batchJitterTimer.cancel();
	_batchQueue.cancel();
	_changes.fire({});
}

void SpamBotChecker::openSpamBotChat(
		not_null<Window::SessionController*> controller,
		uint64 userId) {
	const auto window = &controller->window();
	const auto account = FindAccount(userId);
	if (!account || !account->maybeSession()) {
		return;
	}
	window->setUnifiedHubMode(false);
	if (account != &controller->session().account()) {
		Core::App().domain().maybeActivate(account);
	}
	crl::on_main(window, [=] {
		const auto activeCtrl = window->sessionController();
		if (!activeCtrl) {
			return;
		}
		auto &session = activeCtrl->session();
		if (const auto cached = session.data().peerByUsername(u"SpamBot"_q)) {
			activeCtrl->showPeerHistory(cached);
			return;
		}
		session.api().request(MTPcontacts_ResolveUsername(
			MTP_flags(0),
			MTP_string("SpamBot"),
			MTP_string()
		)).done([=](const MTPcontacts_ResolvedPeer &result) {
			const auto ctrl = window->sessionController();
			if (!ctrl) {
				return;
			}
			ctrl->session().data().processUsers(result.data().vusers());
			ctrl->session().data().processChats(result.data().vchats());
			if (const auto bot = ctrl->session().data().peerLoaded(
					peerFromMTP(result.data().vpeer()))) {
				ctrl->showPeerHistory(bot);
			}
		}).send();
	});
}

void SpamBotChecker::startWithPeer(uint64 userId, PeerId botPeerId) {
	const auto session = FindSession(userId);
	const auto botPeer = session ? session->data().peerLoaded(botPeerId) : nullptr;
	if (!session || !botPeer) {
		finishCheck(userId, SpamStatus::Error, u"Session unavailable"_q, QString(), false);
		return;
	}

	// Capture latest existing message ID before sending /start so we only accept the fresh reply.
	session->api().request(MTPmessages_GetHistory(
		botPeer->input(),
		MTP_int(0),
		MTP_int(0),
		MTP_int(0),
		MTP_int(1),
		MTP_int(0),
		MTP_int(0),
		MTP_long(0)
	)).done([=](const MTPmessages_Messages &historyRes) {
		auto beforeMsgId = 0;
		const auto scanLatest = [&](const MTPVector<MTPMessage> &msgs) {
			for (const auto &msg : msgs.v) {
				msg.match([&](const MTPDmessage &d) {
					beforeMsgId = std::max(beforeMsgId, int(d.vid().v));
				}, [&](const MTPDmessageService &d) {
					beforeMsgId = std::max(beforeMsgId, int(d.vid().v));
				}, [](const auto &) {});
			}
		};
		historyRes.match([&](const MTPDmessages_messages &d) {
			scanLatest(d.vmessages());
		}, [&](const MTPDmessages_messagesSlice &d) {
			scanLatest(d.vmessages());
		}, [&](const MTPDmessages_channelMessages &d) {
			scanLatest(d.vmessages());
		}, [](const MTPDmessages_messagesNotModified &) {});

		const auto s = FindSession(userId);
		const auto p = s ? s->data().peerLoaded(botPeerId) : nullptr;
		if (!s || !p) {
			finishCheck(userId, SpamStatus::Error, u"Session closed"_q, QString(), false);
			return;
		}

		s->api().request(MTPmessages_SendMessage(
			MTP_flags(MTPmessages_SendMessage::Flags(0)),
			p->input(),
			MTPInputReplyTo(),
			MTP_string("/start"),
			MTP_long(base::RandomValue<uint64>()),
			MTPReplyMarkup(),
			MTPVector<MTPMessageEntity>(),
			MTP_int(0),
			MTP_int(0),
			MTP_inputPeerEmpty(),
			MTPInputQuickReplyShortcut(),
			MTP_long(0),
			MTP_long(0),
			Api::SuggestToMTP(SuggestOptions()),
			MTPInputRichMessage()
		)).done([=](const MTPUpdates &updates) {
			if (const auto s2 = FindSession(userId)) {
				s2->api().applyUpdates(updates);
			}
			base::call_delayed(kFirstPollDelayMs, &Core::App(), [=] {
				pollReply(userId, botPeerId, beforeMsgId, 1);
			});
		}).fail([=](const MTP::Error &error) {
			finishCheck(
				userId,
				SpamStatus::Error,
				u"Failed to contact @SpamBot (%1)"_q.arg(error.type()),
				QString(),
				false);
		}).handleFloodErrors().send();
	}).fail([=](const MTP::Error &error) {
		finishCheck(
			userId,
			SpamStatus::Error,
			u"History check failed (%1)"_q.arg(error.type()),
			QString(),
			false);
	}).send();
}

void SpamBotChecker::pollReply(
		uint64 userId,
		PeerId botPeerId,
		int beforeMsgId,
		int attempt) {
	const auto session = FindSession(userId);
	const auto botPeer = session ? session->data().peerLoaded(botPeerId) : nullptr;
	if (!session || !botPeer) {
		finishCheck(userId, SpamStatus::Error, u"Session closed"_q, QString(), false);
		return;
	}

	session->api().request(MTPmessages_GetHistory(
		botPeer->input(),
		MTP_int(0),
		MTP_int(0),
		MTP_int(0),
		MTP_int(6),
		MTP_int(0),
		MTP_int(0),
		MTP_long(0)
	)).done([=](const MTPmessages_Messages &result) {
		QString replyText;
		auto replyMsgId = 0;

		const auto extract = [&](const MTPVector<MTPMessage> &msgs) {
			for (const auto &msg : msgs.v) {
				msg.match([&](const MTPDmessage &d) {
					const auto id = int(d.vid().v);
					if (!d.is_out() && id > beforeMsgId && id > replyMsgId) {
						const auto text = qs(d.vmessage()).trimmed();
						if (!text.isEmpty()) {
							replyMsgId = id;
							replyText = text;
						}
					}
				}, [](const auto &) {});
			}
		};
		result.match([&](const MTPDmessages_messages &d) {
			extract(d.vmessages());
		}, [&](const MTPDmessages_messagesSlice &d) {
			extract(d.vmessages());
		}, [&](const MTPDmessages_channelMessages &d) {
			extract(d.vmessages());
		}, [](const MTPDmessages_messagesNotModified &) {});

		if (!replyText.isEmpty()) {
			// Mark @SpamBot chat read so checking doesn't leave an unread badge.
			if (const auto s2 = FindSession(userId)) {
				if (const auto p2 = s2->data().peerLoaded(botPeerId)) {
					s2->api().request(MTPmessages_ReadHistory(
						p2->input(),
						MTP_int(replyMsgId)
					)).done([=](const MTPmessages_AffectedMessages &affected) {
						if (const auto s3 = FindSession(userId)) {
							if (const auto p3 = s3->data().peerLoaded(botPeerId)) {
								s3->api().applyAffectedMessages(p3, affected);
							}
						}
					}).send();
				}
			}

			const auto parsed = ParseSpamBotReply(replyText);
			finishCheck(userId, parsed.status, parsed.summary, replyText, true);
			return;
		}

		if (attempt < kMaxPollAttempts) {
			base::call_delayed(kRetryPollDelayMs, &Core::App(), [=] {
				pollReply(userId, botPeerId, beforeMsgId, attempt + 1);
			});
		} else {
			finishCheck(
				userId,
				SpamStatus::Error,
				u"@SpamBot did not reply in time — try again"_q,
				QString(),
				false);
		}
	}).fail([=](const MTP::Error &error) {
		finishCheck(
			userId,
			SpamStatus::Error,
			u"Read reply failed (%1)"_q.arg(error.type()),
			QString(),
			false);
	}).send();
}

void SpamBotChecker::finishCheck(
		uint64 userId,
		SpamStatus status,
		const QString &summary,
		const QString &rawReply,
		bool persist) {
	if (_shuttingDown) {
		return;
	}
	if (const auto itTok = _checkTokens.find(userId); itTok != _checkTokens.end()) {
		if (itTok->second) *itTok->second = false;
		_checkTokens.erase(itTok);
	}
	_checking.erase(userId);

	HealthInfo info;
	info.userId = userId;
	info.status = status;
	info.summary = summary;
	info.rawReply = rawReply;
	info.checkedAt = base::unixtime::now();
	_cache[userId] = info;

	if (persist) {
		AccountHealthCache row;
		row.userId = static_cast<ID>(userId);
		row.status = static_cast<int>(status);
		row.summary = summary.toStdString();
		row.rawReply = rawReply.toStdString();
		row.checkedAt = info.checkedAt;
		AyuDatabase::upsertAccountHealth(row);

		// Auto-clear persisted "Under Review" when @SpamBot returns Clean or a fresh post-grace limit.
		auto prot = Ayu::UnifiedSettings::Store::Instance().protectionFor(userId);
		if (ShouldClearUnderReviewOnSpamCheck(
				prot.appealUnderReview,
				prot.appealSubmittedAtSec,
				static_cast<int>(status),
				static_cast<int64_t>(info.checkedAt))) {
			prot.appealUnderReview = false;
			Ayu::UnifiedSettings::Store::Instance().setProtectionFor(userId, prot);
		}
	}

	const auto step = _batchQueue.onAccountFinished(
		static_cast<uint64_t>(userId),
		base::RandomValue<uint32>());
	if (step.waitJitter) {
		_batchJitterTimer.callOnce(crl::time(step.jitterMs));
	}

	_changes.fire({});
}

SemanticBadgeResult SpamBotChecker::semanticBadgeFor(uint64 userId) const {
	const auto info = healthFor(userId);
	const auto appeal = SpamBotAppealManager::Instance().snapshotFor(userId);
	const auto &protMgr = ProtectionManager::Instance();
	const auto protCfg = Ayu::UnifiedSettings::Store::Instance().protectionFor(userId);
	const auto hadFlood = Ayu::BulkSend::Manager::Instance().hadPeerFlood(userId)
		|| protMgr.hasPeerFloodFlag(userId);
	const auto isFrozen = (protMgr.modeFor(userId) == ProtectionMode::Frozen);

	BadgeResolutionInput in;
	in.spamStatusRaw = static_cast<int>(info.status);
	in.checkedAtSec = static_cast<int64_t>(info.checkedAt);
	in.appealActive = appeal.active;
	in.underReviewPersisted = protCfg.appealUnderReview;
	in.appealSubmittedAtSec = protCfg.appealSubmittedAtSec;
	in.peerFloodFlag = hadFlood;
	in.isFrozen = isFrozen;
	in.nowSec = static_cast<int64_t>(base::unixtime::now());
	return ResolveSemanticBadge(in);
}

QString SpamBotChecker::FormatSemanticBadgeLabel(
		const SemanticBadgeResult &res,
		bool includeElapsed) {
	using Ayu::UnifiedI18n::Tr;
	switch (res.state) {
	case SemanticBadgeState::Clean:
		return Tr(u"Clean"_q, u"سليم"_q);
	case SemanticBadgeState::Checking:
		return Tr(u"Checking..."_q, u"جارٍ الفحص..."_q);
	case SemanticBadgeState::UnderReview:
		if (res.isActivelyAppealing) {
			return Tr(u"Appealing..."_q, u"جارٍ الطعن..."_q);
		}
		if (includeElapsed) {
			const auto enAgo = QString::fromStdString(FormatAppealElapsedEn(res.elapsedSinceAppealSec));
			const auto arAgo = QString::fromStdString(FormatAppealElapsedAr(res.elapsedSinceAppealSec));
			return Tr(
				u"Under Review · %1"_q,
				u"قيد المراجعة · %1"_q).arg(Tr(enAgo, arAgo));
		}
		return Tr(u"Under Review"_q, u"قيد المراجعة"_q);
	case SemanticBadgeState::TempLimited:
		return Tr(u"Temp Limited"_q, u"مقيّد مؤقتاً"_q);
	case SemanticBadgeState::Restricted:
		return Tr(u"Restricted"_q, u"محظور بشدة"_q);
	case SemanticBadgeState::Unknown:
	default:
		return res.isCheckError
			? Tr(u"Check Error"_q, u"خطأ بالفحص"_q)
			: Tr(u"Not Checked"_q, u"غير مفحوص"_q);
	}
}

} // namespace Ayu::AccountHealth

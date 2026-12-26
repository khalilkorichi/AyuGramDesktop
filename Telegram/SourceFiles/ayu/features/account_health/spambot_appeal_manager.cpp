// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/account_health/spambot_appeal_manager.h"

#include "api/api_text_entities.h"
#include "apiwrap.h"
#include "ayu/features/account_health/spambot_checker.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "base/random.h"
#include "core/application.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"

#include <QtCore/QDateTime>
#include <QtCore/QUrl>
#include <QtGui/QClipboard>
#include <QtGui/QDesktopServices>
#include <QtGui/QGuiApplication>
#include <random>

namespace Ayu::AccountHealth {
namespace {

using Ayu::UnifiedI18n::Tr;

[[nodiscard]] Main::Session *FindSession(uint64 accountId) {
	if (!accountId || !Core::IsAppLaunched()) {
		return nullptr;
	}
	for (const auto &[idx, account] : Core::App().domain().accounts()) {
		if (const auto s = account->maybeSession()) {
			if (s->userId().bare == accountId) {
				return s;
			}
		}
	}
	return nullptr;
}

[[nodiscard]] int64_t RandomJitterMs(int64_t minMs, int64_t maxMs) {
	thread_local std::mt19937_64 rng([] {
		std::random_device rd;
		return (uint64_t(rd()) << 32) ^ uint64_t(rd());
	}());
	if (maxMs <= minMs) {
		return minMs;
	}
	std::uniform_int_distribution<int64_t> dist(minMs, maxMs);
	return dist(rng);
}

[[nodiscard]] int ProgressForState(AppealState state) {
	switch (state) {
	case AppealState::Starting:
	case AppealState::WaitingReply: return 1;
	case AppealState::SelectingMistake: return 2;
	case AppealState::Confirming: return 3;
	case AppealState::Denying:
	case AppealState::AwaitingCaptchaUser: return 4;
	case AppealState::AwaitingAppealText:
	case AppealState::Submitted: return 5;
	default: return 0;
	}
}

[[nodiscard]] AppealBotMessage ExtractBotMessageFromItem(not_null<HistoryItem*> item) {
	AppealBotMessage out;
	const auto orig = item->originalText();
	out.text = orig.text.toStdString();
	for (const auto &ent : orig.entities) {
		if (ent.type() == EntityType::Url) {
			out.entityUrls.push_back(
				orig.text.mid(ent.offset(), ent.length()).toStdString());
		} else if (ent.type() == EntityType::CustomUrl && !ent.data().isEmpty()) {
			out.entityUrls.push_back(ent.data().toStdString());
		}
	}
	if (const auto markup = item->Get<HistoryMessageReplyMarkup>()) {
		for (const auto &row : markup->data.rows) {
			for (const auto &btn : row) {
				if (!btn.text.isEmpty()) {
					out.replyButtons.push_back(btn.text.toStdString());
				}
				using BType = HistoryMessageMarkupButton::Type;
				if ((btn.type == BType::Url
					|| btn.type == BType::Auth
					|| btn.type == BType::WebView
					|| btn.type == BType::SimpleWebView)
					&& !btn.data.isEmpty()) {
					out.inlineUrls.push_back(QString::fromUtf8(btn.data).toStdString());
				}
			}
		}
	}
	return out;
}

[[nodiscard]] AppealBotMessage ExtractBotMessageFromMtp(const MTPDmessage &d) {
	AppealBotMessage out;
	out.text = qs(d.vmessage()).toStdString();
	if (const auto entities = d.ventities()) {
		const auto fullText = qs(d.vmessage());
		for (const auto &ent : entities->v) {
			ent.match([&](const MTPDmessageEntityUrl &u) {
				out.entityUrls.push_back(
					fullText.mid(u.voffset().v, u.vlength().v).toStdString());
			}, [&](const MTPDmessageEntityTextUrl &u) {
				out.entityUrls.push_back(qs(u.vurl()).toStdString());
			}, [&](const auto &) {
			});
		}
	}
	if (const auto markup = d.vreply_markup()) {
		markup->match([&](const MTPDreplyKeyboardMarkup &kb) {
			for (const auto &row : kb.vrows().v) {
				for (const auto &btn : row.c_keyboardButtonRow().vbuttons().v) {
					btn.match([&](const MTPDkeyboardButton &b) {
						out.replyButtons.push_back(qs(b.vtext()).toStdString());
					}, [&](const auto &) {
					});
				}
			}
		}, [&](const MTPDreplyInlineMarkup &inl) {
			for (const auto &row : inl.vrows().v) {
				for (const auto &btn : row.c_keyboardInlineButtonRow().vbuttons().v) {
					btn.c_keyboardInlineButton().vtype().match([&](const MTPDinlineButtonTypeUrl &u) {
						out.inlineUrls.push_back(qs(u.vurl()).toStdString());
					}, [&](const MTPDinlineButtonTypeWebView &w) {
						out.inlineUrls.push_back(qs(w.vurl()).toStdString());
					}, [&](const MTPDinlineButtonTypeUrlAuth &a) {
						out.inlineUrls.push_back(qs(a.vurl()).toStdString());
					}, [&](const auto &) {
					});
				}
			}
		}, [&](const auto &) {
		});
	}
	return out;
}

[[nodiscard]] QString LocalizedStatusFor(AppealState state, const std::string &reason) {
	if (reason == "cooldown_active") {
		return Tr(
			u"Appeal cooldown active (1 appeal per 24h per account)."_q,
			u"قفل التكرار نشط (محاولة طعن واحدة كل 24 ساعة لكل حساب)."_q);
	}
	if (reason == "account_already_clean") {
		return Tr(
			u"@SpamBot reports this account has no restrictions."_q,
			u"أفاد @SpamBot أن هذا الحساب غير مقيّد حالياً."_q);
	}
	if (reason == "appeal_already_pending") {
		return Tr(
			u"An appeal is already pending review by Telegram."_q,
			u"يوجد طعن قيد المراجعة بالفعل لدى Telegram."_q);
	}
	if (reason == "temp_limit_not_appealable") {
		return Tr(
			u"Temporary limit does not offer an appeal option in @SpamBot."_q,
			u"التقييد المؤقت الحالي لا يتيح خيار طعن داخل @SpamBot."_q);
	}
	if (reason == "timeout") {
		return Tr(
			u"Timed out waiting for @SpamBot reply."_q,
			u"انتهت مهلة انتظار رد @SpamBot."_q);
	}
	if (reason == "captcha_not_confirmed_yet") {
		return Tr(
			u"Complete the Captcha in browser first — auto-resumes as soon as verified."_q,
			u"أكمل الكابتشا في المتصفح أولاً — سيستأنف تلقائياً فور التحقق."_q);
	}
	if (reason == "unexpected_bot_reply") {
		return Tr(
			u"@SpamBot sent an unexpected prompt — stopped safely. Check bot chat."_q,
			u"أرسل @SpamBot رسالة غير متوقعة — تم التوقف بأمان. راجع محادثة البوت."_q);
	}
	switch (state) {
	case AppealState::Starting:
		return Tr(u"Step 1/5 · Contacting @SpamBot..."_q, u"الخطوة 1/5 · جارٍ التواصل مع @SpamBot..."_q);
	case AppealState::WaitingReply:
		return Tr(u"Waiting for @SpamBot response..."_q, u"بانتظار رد @SpamBot..."_q);
	case AppealState::SelectingMistake:
		return Tr(u"Step 2/5 · Submitting complaint..."_q, u"الخطوة 2/5 · اختيار تقديم الشكوى..."_q);
	case AppealState::Confirming:
		return Tr(u"Step 3/5 · Confirming appeal..."_q, u"الخطوة 3/5 · تأكيد الطلب..."_q);
	case AppealState::Denying:
		return Tr(u"Step 4/5 · Answering verification..."_q, u"الخطوة 4/5 · الرد على التحقق..."_q);
	case AppealState::AwaitingCaptchaUser:
		return Tr(
			u"Step 4/5 · Complete Captcha in browser — auto-resumes on return!"_q,
			u"الخطوة 4/5 · أكمل الكابتشا بالمتصفح — سيتم الاستئناف تلقائياً عند العودة!"_q);
	case AppealState::AwaitingAppealText:
		return Tr(u"Step 5/5 · Sending unique appeal text..."_q, u"الخطوة 5/5 · إرسال نص الطعن..."_q);
	case AppealState::Submitted:
		return Tr(
			u"Appeal submitted! Final decision rests solely with Telegram reviewers."_q,
			u"تم إرسال الطعن! القرار النهائي يعود حصراً لمراجعي Telegram."_q);
	case AppealState::Cancelled:
		return Tr(u"Appeal cancelled."_q, u"تم إلغاء الطعن."_q);
	case AppealState::Failed:
		return Tr(u"Appeal stopped."_q, u"توقّف الطعن."_q);
	case AppealState::Idle:
	default:
		return QString();
	}
}

} // namespace

SpamBotAppealManager::SpamBotAppealManager()
: _core(SpamBotAppealCore::Config{}, &RandomJitterMs) {
}

SpamBotAppealManager &SpamBotAppealManager::Instance() {
	static SpamBotAppealManager instance;
	return instance;
}

void SpamBotAppealManager::initialize() {
	_initialized = true;
}

void SpamBotAppealManager::ensureCooldownRestored(uint64 accountId) {
	if (!accountId) return;
	const auto cfg = UnifiedSettings::Store::Instance().protectionFor(accountId);
	if (cfg.lastAppealSubmittedUnixMs > 0) {
		_core.setLastAppealTimestampForRestore(accountId, cfg.lastAppealSubmittedUnixMs);
	}
}

void SpamBotAppealManager::persistCooldownNow(uint64 accountId) {
	if (!accountId) return;
	auto cfg = UnifiedSettings::Store::Instance().protectionFor(accountId);
	const auto nowMs = QDateTime::currentMSecsSinceEpoch();
	cfg.lastAppealSubmittedUnixMs = nowMs;
	cfg.appealUnderReview = true;
	cfg.appealSubmittedAtSec = nowMs / 1000LL;
	UnifiedSettings::Store::Instance().setProtectionFor(accountId, cfg);
}

void SpamBotAppealManager::clearSession(uint64 accountId) {
	cleanupRuntime(accountId);
	_overrideError.erase(accountId);
	if (_core.isActive(accountId)) {
		(void)_core.cancelAppeal(accountId);
	}
	_changes.fire({});
}

QString SpamBotAppealManager::defaultDraftText() const {
	return QString::fromStdString(GenerateVariedAppealText(
		1,
		static_cast<uint64_t>(QDateTime::currentSecsSinceEpoch() / 60)));
}

QString SpamBotAppealManager::generateVariedDraftText(uint64 accountId) {
	const auto seed = static_cast<uint64_t>(QDateTime::currentMSecsSinceEpoch())
		^ (++_variationCounter * 0x9e3779b97f4a7c15ULL);
	return QString::fromStdString(GenerateVariedAppealText(accountId, seed));
}

void SpamBotAppealManager::startAppeal(uint64 accountId, const QString &appealText) {
	const auto session = FindSession(accountId);
	if (!session) {
		return;
	}
	ensureCooldownRestored(accountId);
	_overrideError.erase(accountId);
	if (const auto rtIt = _runtimes.find(accountId);
		rtIt != _runtimes.end() && rtIt->second && rtIt->second->resolving) {
		return;
	}
	if (SpamBotChecker::Instance().isChecking(accountId)) {
		_overrideError[accountId] = Tr(
			u"Wait for the active @SpamBot check to finish first."_q,
			u"انتظر اكتمال فحص @SpamBot الجاري أولاً."_q);
		_changes.fire({});
		return;
	}
	const auto gen = ++_nextGeneration;
	if (const auto existing = session->data().peerByUsername(u"SpamBot"_q)) {
		startWithPeer(accountId, existing->id, appealText, gen);
		return;
	}

	cleanupRuntime(accountId);
	auto rt = std::make_unique<SessionRuntime>();
	rt->generation = gen;
	rt->resolving = true;
	const auto reqId = session->api().request(MTPcontacts_ResolveUsername(
		MTP_flags(0),
		MTP_string("SpamBot"),
		MTPstring()
	)).done([=](const MTPcontacts_ResolvedPeer &result) {
		const auto it = _runtimes.find(accountId);
		if (it == _runtimes.end() || !it->second || it->second->generation != gen) {
			return;
		}
		it->second->pendingRequestId = 0;
		it->second->resolving = false;
		const auto s = FindSession(accountId);
		if (!s) {
			cleanupRuntime(accountId);
			return;
		}
		const auto &d = result.c_contacts_resolvedPeer();
		s->data().processUsers(d.vusers());
		s->data().processChats(d.vchats());
		const auto peerId = peerFromMTP(d.vpeer());
		if (peerId) {
			startWithPeer(accountId, peerId, appealText, gen);
		} else {
			cleanupRuntime(accountId);
			_overrideError[accountId] = Tr(u"Could not resolve @SpamBot."_q, u"تعذّر العثور على @SpamBot."_q);
			_changes.fire({});
		}
	}).fail([=](const MTP::Error &err) {
		const auto it = _runtimes.find(accountId);
		if (it != _runtimes.end() && it->second && it->second->generation == gen) {
			cleanupRuntime(accountId);
			_overrideError[accountId] = Tr(
				u"Failed to reach @SpamBot (%1)."_q,
				u"تعذّر الاتصال بـ @SpamBot (%1)."_q).arg(err.type());
			_changes.fire({});
		}
	}).send();
	rt->pendingRequestId = reqId;
	_runtimes[accountId] = std::move(rt);
	_changes.fire({});
}

void SpamBotAppealManager::startWithPeer(
		uint64 accountId,
		PeerId botPeerId,
		const QString &appealText,
		uint64 generation) {
	const auto session = FindSession(accountId);
	if (!session) {
		return;
	}
	cleanupRuntime(accountId);

	const auto nowMs = QDateTime::currentMSecsSinceEpoch();
	const auto act = _core.beginAppeal(
		accountId,
		appealText.toStdString(),
		nowMs);
	if (act.kind != AppealActionKind::SendText) {
		_changes.fire({});
		return;
	}

	auto rt = std::make_unique<SessionRuntime>();
	rt->botPeerId = botPeerId;
	rt->generation = generation;
	rt->sendTimer = std::make_unique<base::Timer>();
	rt->focusCheckTimer = std::make_unique<base::Timer>();
	rt->timeoutTimer = std::make_unique<base::Timer>([=] {
		const auto timeoutAct = _core.checkTimeout(accountId, QDateTime::currentMSecsSinceEpoch());
		if (timeoutAct.kind == AppealActionKind::Fail) {
			cleanupRuntime(accountId);
			_changes.fire({});
		}
	});

	// Event-driven observer for incoming @SpamBot messages (ZERO polling!)
	// Automatically detects post-captcha replies and completes the flow seamlessly.
	session->data().newItemAdded(
	) | rpl::on_next([=](not_null<HistoryItem*> item) {
		if (item->history()->peer->id != botPeerId || item->out()) {
			return;
		}
		const auto rtIt = _runtimes.find(accountId);
		if (rtIt == _runtimes.end() || !rtIt->second || rtIt->second->generation != generation) {
			return;
		}
		if (item->id <= rtIt->second->lastProcessedMsgId) {
			return;
		}
		rtIt->second->lastProcessedMsgId = item->id;
		const auto botMsg = ExtractBotMessageFromItem(item);
		const auto nextAct = _core.onBotMessage(
			accountId,
			botMsg,
			QDateTime::currentMSecsSinceEpoch());
		executeStepAction(accountId, nextAct);
	}, rt->lifetime);

	_runtimes[accountId] = std::move(rt);
	executeStepAction(accountId, act);
}

void SpamBotAppealManager::attachCaptchaFocusWatcher(uint64 accountId, SessionRuntime &rt) {
	if (rt.appFocusConn) {
		QObject::disconnect(rt.appFocusConn);
	}
	const auto gen = rt.generation;
	rt.appFocusConn = QObject::connect(
		qApp,
		&QGuiApplication::applicationStateChanged,
		[=](Qt::ApplicationState state) {
			if (state != Qt::ApplicationActive) {
				return;
			}
			const auto it = _runtimes.find(accountId);
			if (it == _runtimes.end()
				|| !it->second
				|| it->second->generation != gen
				|| !it->second->captchaLinkOpened) {
				return;
			}
			if (_core.stateFor(accountId) != AppealState::AwaitingCaptchaUser) {
				return;
			}
			// Give Telegram push updates 1.2s to arrive, then check latest @SpamBot message automatically.
			if (it->second->focusCheckTimer) {
				it->second->focusCheckTimer->setCallback([=] {
					const auto it2 = _runtimes.find(accountId);
					if (it2 == _runtimes.end() || !it2->second || it2->second->generation != gen) {
						return;
					}
					if (_core.stateFor(accountId) == AppealState::AwaitingCaptchaUser) {
						resumeAfterCaptcha(accountId, /*softAutoCheck=*/true);
					}
				});
				it->second->focusCheckTimer->callOnce(1200);
			}
		});
}

void SpamBotAppealManager::executeStepAction(
		uint64 accountId,
		const AppealStepAction &action) {
	const auto it = _runtimes.find(accountId);
	switch (action.kind) {
	case AppealActionKind::SendText: {
		if (it == _runtimes.end() || !it->second) {
			return;
		}
		auto &rt = *it->second;
		const auto gen = rt.generation;
		const auto text = QString::fromStdString(action.textToSend);
		rt.timeoutTimer->cancel();
		if (rt.focusCheckTimer) rt.focusCheckTimer->cancel();
		if (action.delayMs <= 0) {
			sendBotText(accountId, text, gen);
			rt.timeoutTimer->callOnce(_core.config().stepTimeoutMs);
		} else {
			rt.sendTimer->setCallback([=] {
				sendBotText(accountId, text, gen);
				if (const auto rtIt = _runtimes.find(accountId);
					rtIt != _runtimes.end() && rtIt->second && rtIt->second->generation == gen) {
					rtIt->second->timeoutTimer->callOnce(_core.config().stepTimeoutMs);
				}
			});
			rt.sendTimer->callOnce(action.delayMs);
		}
	} break;
	case AppealActionKind::WaitForCaptchaUser: {
		if (it != _runtimes.end() && it->second) {
			if (it->second->sendTimer) it->second->sendTimer->cancel();
			if (it->second->timeoutTimer) it->second->timeoutTimer->cancel();
			attachCaptchaFocusWatcher(accountId, *it->second);
		}
	} break;
	case AppealActionKind::CompleteSubmitted: {
		persistCooldownNow(accountId);
		cleanupRuntime(accountId);
	} break;
	case AppealActionKind::Fail: {
		if (action.statusReason == "appeal_already_pending") {
			persistCooldownNow(accountId);
		}
		cleanupRuntime(accountId);
	} break;
	case AppealActionKind::Cancel: {
		cleanupRuntime(accountId);
	} break;
	case AppealActionKind::None:
	default:
		break;
	}
	_changes.fire({});
}

void SpamBotAppealManager::sendBotText(uint64 accountId, const QString &text, uint64 generation) {
	const auto session = FindSession(accountId);
	const auto it = _runtimes.find(accountId);
	if (!session || it == _runtimes.end() || !it->second || it->second->generation != generation) {
		return;
	}
	const auto peer = session->data().peerLoaded(it->second->botPeerId);
	if (!peer) {
		return;
	}
	const auto reqId = session->api().request(MTPmessages_SendMessage(
		MTP_flags(MTPmessages_SendMessage::Flags(0)),
		peer->input(),
		MTPInputReplyTo(),
		MTP_string(text),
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
	)).done([=](const MTPUpdates &result) {
		if (const auto rtIt = _runtimes.find(accountId);
			rtIt != _runtimes.end() && rtIt->second && rtIt->second->generation == generation) {
			rtIt->second->pendingRequestId = 0;
		}
		if (const auto s = FindSession(accountId)) {
			s->api().applyUpdates(result);
		}
	}).fail([=](const MTP::Error &err) {
		if (const auto rtIt = _runtimes.find(accountId);
			rtIt != _runtimes.end() && rtIt->second && rtIt->second->generation == generation) {
			(void)_core.cancelAppeal(accountId);
			cleanupRuntime(accountId);
			_overrideError[accountId] = Tr(
				u"Failed sending reply to @SpamBot (%1)."_q,
				u"فشل إرسال الرد إلى @SpamBot (%1)."_q).arg(err.type());
			_changes.fire({});
		}
	}).send();
	it->second->pendingRequestId = reqId;
}

void SpamBotAppealManager::resumeAfterCaptcha(uint64 accountId, bool softAutoCheck) {
	if (_core.stateFor(accountId) != AppealState::AwaitingCaptchaUser) {
		return;
	}
	const auto session = FindSession(accountId);
	const auto it = _runtimes.find(accountId);
	if (!session || it == _runtimes.end() || !it->second) {
		return;
	}
	if (it->second->pendingRequestId) {
		return; // Avoid overlapping history checks
	}
	const auto gen = it->second->generation;
	const auto peer = session->data().peerLoaded(it->second->botPeerId);
	if (!peer) {
		return;
	}

	const auto reqId = session->api().request(MTPmessages_GetHistory(
		peer->input(),
		MTP_int(0),
		MTP_int(0),
		MTP_int(0),
		MTP_int(5),
		MTP_int(0),
		MTP_int(0),
		MTP_long(0)
	)).done([=](const MTPmessages_Messages &result) {
		const auto rtIt = _runtimes.find(accountId);
		if (rtIt == _runtimes.end() || !rtIt->second || rtIt->second->generation != gen) {
			return;
		}
		rtIt->second->pendingRequestId = 0;
		std::optional<AppealBotMessage> latest;
		MsgId latestId = 0;
		const auto inspect = [&](const QVector<MTPMessage> &msgs) {
			for (const auto &m : msgs) {
				if (m.type() == mtpc_message) {
					const auto &d = m.c_message();
					if (!d.is_out()) {
						latestId = MsgId(d.vid().v);
						latest = ExtractBotMessageFromMtp(d);
						break;
					}
				}
			}
		};
		result.match([&](const MTPDmessages_messages &d) {
			inspect(d.vmessages().v);
		}, [&](const MTPDmessages_messagesSlice &d) {
			inspect(d.vmessages().v);
		}, [&](const MTPDmessages_channelMessages &d) {
			inspect(d.vmessages().v);
		}, [&](const MTPDmessages_messagesNotModified &) {
		});
		if (latestId > rtIt->second->lastProcessedMsgId) {
			rtIt->second->lastProcessedMsgId = latestId;
		}

		const auto nextAct = _core.resumeAfterCaptcha(
			accountId,
			latest,
			QDateTime::currentMSecsSinceEpoch(),
			softAutoCheck);
		executeStepAction(accountId, nextAct);
	}).fail([=](const MTP::Error &) {
		const auto rtIt = _runtimes.find(accountId);
		if (rtIt == _runtimes.end() || !rtIt->second || rtIt->second->generation != gen) {
			return;
		}
		rtIt->second->pendingRequestId = 0;
		if (!softAutoCheck) {
			const auto nextAct = _core.resumeAfterCaptcha(
				accountId,
				std::nullopt,
				QDateTime::currentMSecsSinceEpoch(),
				false);
			executeStepAction(accountId, nextAct);
		}
	}).send();
	it->second->pendingRequestId = reqId;
}

void SpamBotAppealManager::cancelAppeal(uint64 accountId) {
	_overrideError.erase(accountId);
	const auto act = _core.cancelAppeal(accountId);
	executeStepAction(accountId, act);
}

void SpamBotAppealManager::openCaptchaUrl(uint64 accountId) {
	const auto url = QString::fromStdString(_core.captchaUrlFor(accountId));
	if (const auto it = _runtimes.find(accountId); it != _runtimes.end() && it->second) {
		it->second->captchaLinkOpened = true;
		attachCaptchaFocusWatcher(accountId, *it->second);
	}
	if (!url.isEmpty()) {
		QDesktopServices::openUrl(QUrl(url));
	}
	_changes.fire({});
}

void SpamBotAppealManager::copyCaptchaUrl(uint64 accountId) const {
	const auto url = QString::fromStdString(_core.captchaUrlFor(accountId));
	if (!url.isEmpty()) {
		if (const auto cb = QGuiApplication::clipboard()) {
			cb->setText(url);
		}
	}
}

AppealSnapshot SpamBotAppealManager::snapshotFor(uint64 accountId) const {
	const_cast<SpamBotAppealManager*>(this)->ensureCooldownRestored(accountId);
	const auto st = _core.stateFor(accountId);
	const auto reason = _core.lastReasonFor(accountId);
	const auto nowMs = QDateTime::currentMSecsSinceEpoch();
	const auto errIt = _overrideError.find(accountId);
	const auto msg = (errIt != _overrideError.end() && !errIt->second.isEmpty())
		? errIt->second
		: LocalizedStatusFor(st, reason);
	auto autoWatching = false;
	if (const auto it = _runtimes.find(accountId); it != _runtimes.end() && it->second) {
		autoWatching = (st == AppealState::AwaitingCaptchaUser) && it->second->captchaLinkOpened;
	}
	return AppealSnapshot{
		.state = st,
		.statusMessage = msg,
		.captchaUrl = QString::fromStdString(_core.captchaUrlFor(accountId)),
		.cooldownRemainingSec = _core.cooldownRemainingMs(accountId, nowMs) / 1000,
		.stepProgress = ProgressForState(st),
		.active = _core.isActive(accountId),
		.autoWatchingCaptcha = autoWatching,
	};
}

void SpamBotAppealManager::cleanupRuntime(uint64 accountId) {
	if (const auto it = _runtimes.find(accountId); it != _runtimes.end()) {
		if (it->second) {
			if (it->second->appFocusConn) {
				QObject::disconnect(it->second->appFocusConn);
			}
			if (it->second->pendingRequestId) {
				if (const auto s = FindSession(accountId)) {
					s->api().request(it->second->pendingRequestId).cancel();
				}
				it->second->pendingRequestId = 0;
			}
			if (it->second->sendTimer) it->second->sendTimer->cancel();
			if (it->second->timeoutTimer) it->second->timeoutTimer->cancel();
			if (it->second->focusCheckTimer) it->second->focusCheckTimer->cancel();
			it->second->lifetime.destroy();
		}
		_runtimes.erase(it);
	}
}

} // namespace Ayu::AccountHealth

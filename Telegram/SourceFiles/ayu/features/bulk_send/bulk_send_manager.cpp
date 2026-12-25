// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/bulk_send/bulk_send_manager.h"

#include "api/api_common.h"
#include "apiwrap.h"
#include "ayu/data/ayu_database.h"
#include "ayu/features/account_health/protection_manager.h"
#include "base/random.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_chat_filters.h"
#include "data/data_folder.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"

#include <QtCore/QRegularExpression>
#include <algorithm>
#include <unordered_set>

namespace Ayu::BulkSend {
namespace {

[[nodiscard]] Main::Session *FindSession(uint64 accountUserId) {
	if (!accountUserId || !Core::IsAppLaunched() || !Core::App().domain().started()) {
		return nullptr;
	}
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (const auto session = account->maybeSession()) {
			if (session->userId().bare == accountUserId) {
				return session;
			}
		}
	}
	return nullptr;
}

[[nodiscard]] QString ResolveSpintax(const QString &input) {
	static const auto rx = QRegularExpression(u"\\{([^{}|]+\\|[^{}]+)\\}"_q);
	auto text = input;
	for (auto iter = 0; iter < 16; ++iter) {
		auto match = rx.match(text);
		if (!match.hasMatch()) {
			break;
		}
		const auto options = match.captured(1).split('|');
		if (options.isEmpty()) {
			break;
		}
		const auto idx = static_cast<int>(
			base::RandomValue<uint32>() % static_cast<uint32>(options.size()));
		text.replace(
			match.capturedStart(0),
			match.capturedLength(0),
			options[idx]);
	}
	return text;
}

[[nodiscard]] bool IsPersonalFolderTitle(const QString &title) {
	const auto t = title.trimmed().toLower();
	return t == u"personal"_q
		|| t == u"private"_q
		|| t == u"dms"_q
		|| t == u"dm"_q
		|| t == u"شخصي"_q
		|| t == u"شخصية"_q
		|| t == u"خاص"_q
		|| t == u"الخاص"_q
		|| t.contains(u"personal"_q)
		|| t.contains(u"شخصي"_q);
}

void EnsureChatVisibleInAllAndPersonalFolders(
		not_null<Main::Session*> session,
		not_null<UserData*> user) {
	const auto history = session->data().history(user->id);

	// 1. Ensure the chat is NOT stuck in Archive (move to All Chats, folder 0).
	if (history->folder() != nullptr) {
		const auto accountId = session->userId().bare;
		session->api().request(MTPfolders_EditPeerFolders(
			MTP_vector<MTPInputFolderPeer>(
				1,
				MTP_inputFolderPeer(user->input(), MTP_int(0)))
		)).done([=](const MTPUpdates &updates) {
			if (const auto s = FindSession(accountId)) {
				s->api().applyUpdates(updates);
			}
		}).send();
	}

	// 2. Ensure the chat appears in any custom "Personal" / "شخصي" folder if present.
	auto &filters = session->data().chatsFilters();
	if (filters.loaded()) {
		const auto copyList = filters.list();
		for (const auto &filter : copyList) {
			if (!filter.id() || filter.chatlist()) {
				continue;
			}
			if (!IsPersonalFolderTitle(filter.titleText().text)) {
				continue;
			}
			if (filter.contains(history)) {
				continue;
			}
			auto always = filter.always();
			always.insert(history);
			auto never = filter.never();
			never.remove(history);

			auto updated = Data::ChatFilter(
				filter.id(),
				filter.title(),
				filter.iconEmoji(),
				filter.colorIndex(),
				filter.flags(),
				std::move(always),
				filter.pinned(),
				std::move(never));
			const auto tl = updated.tl();
			filters.set(std::move(updated));
			session->api().request(MTPmessages_UpdateDialogFilter(
				MTP_flags(MTPmessages_UpdateDialogFilter::Flag::f_filter),
				MTP_int(filter.id()),
				tl
			)).send();
		}
	}

	filters.refreshHistory(history);
}

} // namespace

QString RenderMessageTemplate(
		const QString &tmpl,
		const Recipient &recipient) {
	auto text = ResolveSpintax(tmpl);
	const auto first = !recipient.firstName.isEmpty()
		? recipient.firstName
		: recipient.displayName;
	const auto uname = !recipient.username.isEmpty()
		? (u"@"_q + recipient.username)
		: first;
	text.replace(u"{name}"_q, recipient.displayName, Qt::CaseInsensitive);
	text.replace(u"{first_name}"_q, first, Qt::CaseInsensitive);
	text.replace(u"{username}"_q, uname, Qt::CaseInsensitive);
	return text.trimmed();
}

Manager &Manager::Instance() {
	static Manager instance;
	return instance;
}

Manager::Manager()
: _timer([=] { processNext(); }) {
}

bool Manager::isActive() const {
	return _state == JobState::Running
		|| _state == JobState::Paused
		|| _state == JobState::FloodWait;
}

bool Manager::hadPeerFlood(uint64 accountUserId) const {
	return _peerFloodAccounts.contains(accountUserId);
}

void Manager::start(
		uint64 accountUserId,
		std::vector<Recipient> recipients,
		QString messageTemplate,
		int minDelaySec,
		int maxDelaySec,
		bool skipPreviouslyMessaged) {
	_timer.cancel();
	_accountUserId = accountUserId;
	_recipients = std::move(recipients);
	_messageTemplate = std::move(messageTemplate);
	_minDelaySec = std::clamp(minDelaySec, 3, 3600);
	_maxDelaySec = std::clamp(std::max(_minDelaySec, maxDelaySec), 3, 3600);
	_skipPreviouslyMessaged = skipPreviouslyMessaged;

	// Preload deduplication set once into memory for O(1) lookups during campaign.
	_dedupCache.clear();
	if (_skipPreviouslyMessaged) {
		for (const auto tid : AyuDatabase::getBulkSentTargets(
				static_cast<ID>(_accountUserId))) {
			_dedupCache.insert(static_cast<uint64>(tid));
		}
	}

	_campaignItems.clear();
	_campaignItems.reserve(_recipients.size());
	for (const auto &r : _recipients) {
		_campaignItems.push_back(TrackerItem{
			.accountUserId = _accountUserId,
			.targetUserId = r.userId,
			.name = r.displayName,
			.username = r.username,
			.status = u"queued"_q,
			.detail = QString(),
			.timestamp = 0,
		});
	}

	_index = 0;
	_sent = 0;
	_failed = 0;
	_skipped = 0;
	_nextDelaySec = 0;
	_inFlight = false;
	_peerFloodHit = false;
	_currentRecipient.clear();
	_lastStatus = u"Starting campaign..."_q;

	if (_recipients.empty() || _messageTemplate.trimmed().isEmpty()) {
		_state = JobState::Completed;
		_lastStatus = u"Nothing to send."_q;
		publishStatus();
		_historyChanged.fire({});
		return;
	}

	_state = JobState::Running;
	publishStatus();
	_historyChanged.fire({});
	processNext();
}

void Manager::pause() {
	if (_state == JobState::Running || _state == JobState::FloodWait) {
		_timer.cancel();
		_state = JobState::Paused;
		_lastStatus = u"Paused by user."_q;
		publishStatus();
	}
}

void Manager::resume() {
	if (_state == JobState::Paused) {
		_state = JobState::Running;
		_peerFloodHit = false;
		_lastStatus = u"Resuming..."_q;
		publishStatus();
		if (!_inFlight) {
			scheduleNext(1);
		}
	}
}

void Manager::cancel() {
	_timer.cancel();
	_inFlight = false;
	_state = JobState::Cancelled;
	_lastStatus = u"Cancelled by user."_q;
	publishStatus();
}

void Manager::clearAndReset(uint64 accountUserId) {
	if (accountUserId == _accountUserId || !isActive()) {
		_timer.cancel();
		_inFlight = false;
		_state = JobState::Idle;
		_recipients.clear();
		_campaignItems.clear();
		_dedupCache.clear();
		_index = 0;
		_sent = 0;
		_failed = 0;
		_skipped = 0;
		_nextDelaySec = 0;
		_peerFloodHit = false;
		_currentRecipient.clear();
		_lastStatus = u"Tracker & history cleared."_q;
	}
	if (accountUserId) {
		AyuDatabase::clearBulkSendLogs(static_cast<ID>(accountUserId));
		AyuDatabase::clearBulkSendRecords(static_cast<ID>(accountUserId));
		_peerFloodAccounts.erase(accountUserId);
	}
	publishStatus();
	_historyChanged.fire({});
}

void Manager::removeHistoryEntry(uint64 accountUserId, uint64 targetUserId) {
	if (!accountUserId || !targetUserId) {
		return;
	}
	AyuDatabase::removeBulkSendLog(
		static_cast<ID>(accountUserId),
		static_cast<ID>(targetUserId));
	AyuDatabase::removeBulkSendRecord(
		static_cast<ID>(accountUserId),
		static_cast<ID>(targetUserId));
	_dedupCache.erase(targetUserId);

	if (accountUserId == _accountUserId) {
		_campaignItems.erase(
			std::remove_if(_campaignItems.begin(), _campaignItems.end(), [&](
					const TrackerItem &item) {
				return item.targetUserId == targetUserId
					&& item.status != u"queued"_q
					&& item.status != u"sending"_q;
			}),
			_campaignItems.end());
	}
	_historyChanged.fire({});
}

std::vector<TrackerItem> Manager::trackerItemsFor(uint64 accountUserId) const {
	std::vector<TrackerItem> result;
	std::unordered_set<uint64> seen;

	if (_accountUserId == accountUserId && !_campaignItems.empty()) {
		for (const auto &item : _campaignItems) {
			result.push_back(item);
			seen.insert(item.targetUserId);
		}
	}

	if (accountUserId) {
		const auto dbRows = AyuDatabase::getBulkSendRecords(
			static_cast<ID>(accountUserId),
			250);
		for (const auto &row : dbRows) {
			const auto tid = static_cast<uint64>(row.targetUserId);
			if (seen.contains(tid)) {
				continue;
			}
			seen.insert(tid);
			result.push_back(TrackerItem{
				.accountUserId = accountUserId,
				.targetUserId = tid,
				.name = QString::fromStdString(row.targetName),
				.username = QString::fromStdString(row.targetUsername),
				.status = QString::fromStdString(row.status),
				.detail = QString::fromStdString(row.detail),
				.timestamp = row.sentDate,
			});
		}
	}
	return result;
}

int Manager::pickNextDelaySec() const {
	if (_maxDelaySec <= _minDelaySec) {
		return _minDelaySec;
	}
	const auto span = static_cast<uint32>(_maxDelaySec - _minDelaySec + 1);
	return _minDelaySec + static_cast<int>(base::RandomValue<uint32>() % span);
}

void Manager::scheduleNext(int delaySec) {
	if (_state != JobState::Running && _state != JobState::FloodWait) {
		return;
	}
	_nextDelaySec = std::max(1, delaySec);
	publishStatus();
	_timer.callOnce(crl::time(_nextDelaySec) * 1000);
}

void Manager::recordOutcome(
		uint64 accountId,
		const Recipient &rec,
		const QString &status,
		const QString &detail,
		bool persistToDb) {
	const auto now = base::unixtime::now();
	for (auto &item : _campaignItems) {
		if (item.targetUserId == rec.userId) {
			item.status = status;
			item.detail = detail;
			item.timestamp = now;
			break;
		}
	}
	if (persistToDb) {
		BulkSendRecord row;
		row.accountUserId = static_cast<ID>(accountId);
		row.targetUserId = static_cast<ID>(rec.userId);
		row.targetName = rec.displayName.toStdString();
		row.targetUsername = rec.username.toStdString();
		row.status = status.toStdString();
		row.detail = detail.toStdString();
		row.sentDate = now;
		AyuDatabase::addBulkSendRecord(row);
	}
	_historyChanged.fire({});
}

void Manager::processNext() {
	if (_inFlight || (_state != JobState::Running && _state != JobState::FloodWait)) {
		return;
	}
	if (_state == JobState::FloodWait) {
		_state = JobState::Running;
	}

	while (_index < int(_recipients.size())) {
		const auto &rec = _recipients[_index];
		if (_skipPreviouslyMessaged && _dedupCache.contains(rec.userId)) {
			recordOutcome(
				_accountUserId,
				rec,
				u"skipped"_q,
				u"Already messaged previously"_q,
				false);
			++_skipped;
			++_index;
			continue;
		}
		break;
	}

	if (_index >= int(_recipients.size())) {
		_state = JobState::Completed;
		_currentRecipient.clear();
		_nextDelaySec = 0;
		_lastStatus = u"Finished! Sent: %1, Skipped: %2, Failed: %3"_q
			.arg(_sent)
			.arg(_skipped)
			.arg(_failed);
		publishStatus();
		return;
	}

	const auto session = FindSession(_accountUserId);
	if (!session) {
		_state = JobState::Paused;
		_lastStatus = u"Account session unavailable. Paused."_q;
		publishStatus();
		return;
	}

	const auto rec = _recipients[_index];
	_currentRecipient = rec.displayName;
	const auto user = session->data().userLoaded(UserId(rec.userId));
	if (!user) {
		recordOutcome(
			_accountUserId,
			rec,
			u"failed"_q,
			u"User not loaded in session"_q,
			true);
		++_failed;
		++_index;
		_lastStatus = u"Skipped %1 (user not loaded in session)."_q.arg(rec.displayName);
		publishStatus();
		scheduleNext(1);
		return;
	}

	const auto text = RenderMessageTemplate(_messageTemplate, rec);
	if (text.isEmpty()) {
		recordOutcome(
			_accountUserId,
			rec,
			u"skipped"_q,
			u"Empty rendered message"_q,
			false);
		++_skipped;
		++_index;
		scheduleNext(1);
		return;
	}

	// Enforce active PEER_FLOOD Auto-Freeze on Bulk DM sends too!
	const auto freezeDecision = Ayu::AccountHealth::ProtectionManager::Instance()
		.evaluateForTarget(_accountUserId, session->data().history(user));
	if (freezeDecision.kind == Ayu::AccountHealth::GuardDecisionKind::BlockFrozen) {
		_state = JobState::Paused;
		_lastStatus = u"Paused: PEER_FLOOD Auto-Freeze active (%1s remaining)."_q
			.arg(freezeDecision.remainingSec);
		publishStatus();
		return;
	}

	_inFlight = true;
	_lastStatus = u"Sending to %1..."_q.arg(rec.displayName);
	for (auto &item : _campaignItems) {
		if (item.targetUserId == rec.userId) {
			item.status = u"sending"_q;
			break;
		}
	}
	publishStatus();
	_historyChanged.fire({});

	const auto accountId = _accountUserId;
	session->api().request(MTPmessages_SendMessage(
		MTP_flags(MTPmessages_SendMessage::Flags(0)),
		user->input(),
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
		if (const auto s = FindSession(accountId)) {
			s->api().applyUpdates(result);
			if (const auto u = s->data().userLoaded(UserId(rec.userId))) {
				EnsureChatVisibleInAllAndPersonalFolders(s, u);
			}
		}
		_inFlight = false;
		++_sent;
		++_index;
		_dedupCache.insert(rec.userId);

		BulkSendLog log;
		log.accountUserId = static_cast<ID>(accountId);
		log.targetUserId = static_cast<ID>(rec.userId);
		log.sentDate = base::unixtime::now();
		AyuDatabase::addBulkSendLog(log);

		recordOutcome(accountId, rec, u"sent"_q, u"Delivered"_q, true);

		_lastStatus = u"Sent to %1 (%2/%3)"_q
			.arg(rec.displayName)
			.arg(_sent)
			.arg(int(_recipients.size()));
		if (_state == JobState::Running) {
			if (_index >= int(_recipients.size())) {
				processNext();
			} else {
				scheduleNext(pickNextDelaySec());
			}
		} else {
			publishStatus();
		}
	}).fail([=](const MTP::Error &error) {
		_inFlight = false;
		const auto type = error.type();
		if (type.startsWith(u"FLOOD_WAIT_"_q)
			|| type.startsWith(u"FLOOD_PREMIUM_WAIT_"_q)) {
			const auto sep = type.lastIndexOf('_');
			const auto seconds = (sep >= 0) ? type.mid(sep + 1).toInt() : 30;
			const auto waitSec = std::max(seconds, 5) + 2;
			_state = JobState::FloodWait;
			_lastStatus = u"Telegram FLOOD_WAIT (%1s) — auto-resuming..."_q.arg(waitSec);
			scheduleNext(waitSec);
			return;
		}
		if (type == u"PEER_FLOOD"_q) {
			_peerFloodHit = true;
			_peerFloodAccounts.insert(accountId);
			const auto s = FindSession(accountId);
			Ayu::AccountHealth::ProtectionManager::Instance()
				.onPeerFloodDetected(accountId, s ? s->tryResolveWindow() : nullptr);
			_state = JobState::Paused;
			_lastStatus = u"PEER_FLOOD detected! Paused safely to protect your account."_q;
			recordOutcome(accountId, rec, u"failed"_q, u"PEER_FLOOD (Paused)"_q, true);
			publishStatus();
			return;
		}
		recordOutcome(accountId, rec, u"failed"_q, type, true);
		++_failed;
		++_index;
		_lastStatus = u"Failed for %1 (%2)"_q.arg(rec.displayName, type);
		if (_state == JobState::Running) {
			if (_index >= int(_recipients.size())) {
				processNext();
			} else {
				scheduleNext(pickNextDelaySec());
			}
		} else {
			publishStatus();
		}
	}).handleFloodErrors().send();
}

void Manager::publishStatus() {
	StatusSnapshot snap;
	snap.state = _state;
	snap.accountUserId = _accountUserId;
	snap.total = int(_recipients.size());
	snap.sent = _sent;
	snap.failed = _failed;
	snap.skipped = _skipped;
	snap.currentIndex = _index;
	snap.nextDelaySec = _nextDelaySec;
	snap.peerFloodHit = _peerFloodHit;
	snap.currentRecipient = _currentRecipient;
	snap.lastStatus = _lastStatus;
	_status = std::move(snap);
}

} // namespace Ayu::BulkSend

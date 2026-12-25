// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/activity_log/contacts_activity_tracker.h"

#include "ayu/features/activity_log/activity_log_store.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"

#include <QtCore/QDateTime>

namespace Ayu::ActivityLog {
namespace {

constexpr auto kFlushIntervalMs = crl::time(3000);
constexpr auto kFlushBatchSize = std::size_t(25);
constexpr auto kPruneIntervalMs = crl::time(30 * 60 * 1000);

[[nodiscard]] std::string ActionSubtypeName(const MTPSendMessageAction &action) {
	std::string out;
	action.match([&](const MTPDsendMessageTypingAction &) {
		out = "typing";
	}, [&](const MTPDsendMessageRecordAudioAction &) {
		out = "recording voice";
	}, [&](const MTPDsendMessageUploadAudioAction &) {
		out = "sending voice";
	}, [&](const MTPDsendMessageRecordVideoAction &) {
		out = "recording video";
	}, [&](const MTPDsendMessageUploadVideoAction &) {
		out = "sending video";
	}, [&](const MTPDsendMessageRecordRoundAction &) {
		out = "recording round video";
	}, [&](const MTPDsendMessageUploadRoundAction &) {
		out = "sending round video";
	}, [&](const MTPDsendMessageUploadPhotoAction &) {
		out = "sending photo";
	}, [&](const MTPDsendMessageUploadDocumentAction &) {
		out = "sending file";
	}, [&](const MTPDsendMessageChooseStickerAction &) {
		out = "choosing sticker";
	}, [&](const MTPDsendMessageGamePlayAction &) {
		out = "playing game";
	}, [&](const auto &) {
	});
	return out;
}

[[nodiscard]] bool LooksLikeJoinOrLeaveService(not_null<HistoryItem*> item) {
	const auto txt = item->notificationText().text.toLower();
	return txt.contains(u"joined"_q)
		|| txt.contains(u"left"_q)
		|| txt.contains(u"added"_q)
		|| txt.contains(u"removed"_q)
		|| txt.contains(u"انضم"_q)
		|| txt.contains(u"غادر"_q)
		|| txt.contains(u"أضاف"_q)
		|| txt.contains(u"أزال"_q)
		|| txt.contains(u"вступил"_q)
		|| txt.contains(u"покинул"_q)
		|| txt.contains(u"добавил"_q);
}

} // namespace

ContactsActivityTracker::ContactsActivityTracker()
: _flushTimer([=] { flushNow(); })
, _pruneTimer([=] {
	if (!UnifiedSettings::Store::Instance().isActivityLogEnabledFast()) {
		return;
	}
	const auto cfg = UnifiedSettings::Store::Instance().activityLog();
	ActivityLogStore::Instance().pruneRetention(cfg.retentionDays, cfg.maxRows);
}) {
}

ContactsActivityTracker &ContactsActivityTracker::Instance() {
	static ContactsActivityTracker instance;
	return instance;
}

void ContactsActivityTracker::initialize() {
	if (_initialized) {
		return;
	}
	_initialized = true;
	syncConfig();

	UnifiedSettings::Store::Instance().changes(
	) | rpl::on_next([=] {
		syncConfig();
	}, _lifetime);
}

void ContactsActivityTracker::syncConfig() {
	const auto s = UnifiedSettings::Store::Instance().activityLog();
	TrackerScopeConfig cfg;
	cfg.enabled = s.enabled;
	cfg.watchlistOnly = (s.scope == UnifiedSettings::ActivityScope::WatchlistOnly);
	cfg.trackOnlineOffline = s.trackOnlineOffline;
	cfg.trackTyping = s.trackTyping;
	cfg.trackProfileChanges = s.trackProfileChanges;
	cfg.trackGroupActivity = s.trackGroupActivity;
	cfg.watchlistUsers = s.watchlistUsers;
	cfg.excludedUsers = s.excludedUsers;
	cfg.excludedAccounts = s.excludedAccounts;
	_engine.setConfig(cfg);

	if (!cfg.enabled) {
		// Strict Zero Overhead when disabled: no timers, no pending writes, no DB init!
		_flushTimer.cancel();
		_pruneTimer.cancel();
		_pendingEvents.clear();
		_pendingSnapshots.clear();
		return;
	}

	// Lazily initialize SQLite snapshots only once feature is enabled.
	if (!_dbSeeded) {
		_dbSeeded = true;
		ActivityLogStore::Instance().initialize([=](std::vector<ContactSnapshot> snaps) {
			for (auto &snap : snaps) {
				_engine.seedSnapshot(std::move(snap), /*fromPersistentDb=*/true);
			}
			const auto cur = UnifiedSettings::Store::Instance().activityLog();
			if (cur.enabled) {
				ActivityLogStore::Instance().pruneRetention(cur.retentionDays, cur.maxRows);
			}
		});
	}
	if (!_pruneTimer.isActive()) {
		_pruneTimer.callEach(kPruneIntervalMs);
	}
}

void ContactsActivityTracker::attachSession(not_null<Main::Session*> session) {
	const auto accountId = session->userId().bare;
	if (!accountId) {
		return;
	}
	auto &life = _sessionLifetimes[accountId];
	life.destroy();

	using Flag = Data::PeerUpdate::Flag;
	session->changes().peerUpdates(
		Flag::OnlineStatus | Flag::Name | Flag::Username | Flag::Photo
	) | rpl::on_next([=](const Data::PeerUpdate &upd) {
		if (!UnifiedSettings::Store::Instance().isActivityLogEnabledFast()) {
			return;
		}
		const auto user = upd.peer->asUser();
		if (!user || user->isSelf() || user->isBot() || user->isServiceUser()) {
			return;
		}
		const auto targetId = peerToUser(user->id).bare;
		const auto isContact = user->isContact();
		const auto nowMs = QDateTime::currentMSecsSinceEpoch();

		if (upd.flags & Flag::OnlineStatus) {
			const auto ls = user->lastseen();
			// Strictly ignore hidden last-seen pseudo-online values (Rule 3: no fabricated online).
			if (!ls.isHidden()) {
				const auto nowOnline = ls.isOnline(base::unixtime::now());
				if (auto ev = _engine.processStatusUpdate(
						accountId,
						targetId,
						isContact,
						nowOnline,
						nowMs)) {
					queueEvent(std::move(*ev), _engine.snapshotFor(targetId));
				}
			}
		}

		if (upd.flags & (Flag::Name | Flag::Username | Flag::Photo)) {
			const auto diffs = _engine.processProfileUpdate(
				accountId,
				targetId,
				isContact,
				user->firstName.toStdString(),
				user->lastName.toStdString(),
				user->username().toStdString(),
				user->userpicPhotoId(),
				nowMs);
			if (!diffs.empty()) {
				const auto snap = _engine.snapshotFor(targetId);
				for (const auto &ev : diffs) {
					queueEvent(ev, snap);
				}
			}
		}
	}, life);

	session->data().newItemAdded(
	) | rpl::on_next([=](not_null<HistoryItem*> item) {
		if (!UnifiedSettings::Store::Instance().isActivityLogEnabledFast()) {
			return;
		}
		const auto chatPeer = item->history()->peer;
		if (!chatPeer->isChat() && !chatPeer->isMegagroup()) {
			return;
		}
		const auto from = item->from();
		const auto user = from ? from->asUser() : nullptr;
		if (!user || user->isSelf() || user->isBot() || user->isServiceUser()) {
			return;
		}
		const auto isService = item->isService();
		if (isService && !LooksLikeJoinOrLeaveService(item)) {
			return; // Skip unrelated service items (pins, title edits, calls, boosts)
		}
		const auto targetId = peerToUser(user->id).bare;
		const auto isContact = user->isContact();
		const auto nowMs = QDateTime::currentMSecsSinceEpoch();
		const auto itemMs = int64_t(item->date()) * 1000LL;
		// Preserve historical server timestamp when catching up via getDifference.
		const auto tsMs = (itemMs > 0 && std::abs(nowMs - itemMs) > 60000) ? itemMs : nowMs;

		const auto evType = isService ? EventType::GroupJoinLeave : EventType::GroupMessage;
		const auto detail = isService ? std::string("join_leave") : std::string("message");

		if (auto ev = _engine.processGroupActivity(
				accountId,
				targetId,
				isContact,
				evType,
				chatPeer->id.value,
				chatPeer->name().toStdString(),
				item->id.bare,
				item->topicRootId().bare,
				detail,
				tsMs)) {
			queueEvent(std::move(*ev), std::nullopt);
		}
	}, life);
}

void ContactsActivityTracker::detachSession(uint64 accountId) {
	flushNow();
	_sessionLifetimes.erase(accountId);
}

void ContactsActivityTracker::onRawSendAction(
		not_null<Main::Session*> session,
		PeerId peerId,
		PeerId fromId,
		const MTPSendMessageAction &action) {
	if (!UnifiedSettings::Store::Instance().isActivityLogEnabledFast()) {
		return;
	}
	if (!peerIsUser(fromId) || fromId == session->userPeerId()) {
		return;
	}
	const auto subtype = ActionSubtypeName(action);
	if (subtype.empty()) {
		return;
	}
	const auto accountId = session->userId().bare;
	const auto targetId = peerToUser(fromId).bare;
	const auto user = session->data().userLoaded(peerToUser(fromId));
	if (!user || user->isSelf() || user->isBot() || user->isServiceUser()) {
		return;
	}
	const auto isGroup = peerIsChat(peerId) || peerIsChannel(peerId);
	std::string chatTitle;
	if (isGroup) {
		if (const auto gp = session->data().peerLoaded(peerId)) {
			if (gp->isBroadcast()) {
				return;
			}
			chatTitle = gp->name().toStdString();
		}
	}
	const auto nowMs = QDateTime::currentMSecsSinceEpoch();
	if (auto ev = _engine.processTyping(
			accountId,
			targetId,
			user->isContact(),
			isGroup,
			isGroup ? peerId.value : 0,
			chatTitle,
			subtype,
			nowMs)) {
		queueEvent(std::move(*ev), std::nullopt);
	}
}

void ContactsActivityTracker::queueEvent(
		ContactActivityRecord rec,
		std::optional<ContactSnapshot> updatedSnap) {
	_pendingEvents.push_back(std::move(rec));
	if (updatedSnap.has_value()) {
		_pendingSnapshots[updatedSnap->userId] = std::move(*updatedSnap);
	}
	if (_pendingEvents.size() >= kFlushBatchSize) {
		flushNow();
	} else if (!_flushTimer.isActive()) {
		_flushTimer.callOnce(kFlushIntervalMs);
	}
}

void ContactsActivityTracker::flushNow() {
	_flushTimer.cancel();
	if (_pendingEvents.empty() && _pendingSnapshots.empty()) {
		return;
	}
	std::vector<ContactActivityRecord> evs;
	evs.swap(_pendingEvents);
	std::vector<ContactSnapshot> snaps;
	snaps.reserve(_pendingSnapshots.size());
	for (auto &[uid, s] : _pendingSnapshots) {
		snaps.push_back(std::move(s));
	}
	_pendingSnapshots.clear();

	ActivityLogStore::Instance().enqueueBatch(std::move(evs), std::move(snaps));
	_eventsAdded.fire({});
}

void ContactsActivityTracker::shutdown() {
	flushNow();
	_pruneTimer.cancel();
	_sessionLifetimes.clear();
	ActivityLogStore::Instance().shutdown();
}

} // namespace Ayu::ActivityLog

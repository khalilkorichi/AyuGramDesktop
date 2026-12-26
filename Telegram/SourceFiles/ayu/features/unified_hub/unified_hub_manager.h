// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/data/entities.h"
#include "base/timer.h"
#include "data/data_peer_id.h"

#include <QtGui/QColor>
#include <QtCore/QString>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

class History;
class HistoryItem;
class PeerData;

namespace Main {
class Account;
class Session;
} // namespace Main

namespace Ayu::UnifiedHub {

[[nodiscard]] inline ID RawFromPeerId(PeerId peerId) {
	return static_cast<ID>(peerId.value);
}

[[nodiscard]] inline PeerId PeerIdFromRaw(ID raw) {
	return PeerId(static_cast<uint64>(raw));
}

struct ChatMeta {
	QString category;
	QString crmTag;
	QString crmNote;
	int crmColor = -1;
	bool pinned = false;
};

struct UiState {
	int scrollTop = 0;
	ID filterUserId = 0;
	QString filterCategory;
	int filterScrollX = 0;
	QString searchQuery;
};

struct InstantPreview {
	QString text;
	TimeId date = 0;
	bool isOut = false;
	MsgId msgId = 0;
};

class Manager final {
public:
	static Manager &Instance();

	void initialize();
	void shutdown();

	[[nodiscard]] const std::vector<UnifiedChatEntry> &entries() const {
		return _entries;
	}

	[[nodiscard]] bool contains(ID userId, PeerId peerId) const;
	void addChat(ID userId, PeerId peerId, int customColor = -1);
	void removeChat(ID userId, PeerId peerId);
	void toggleChat(ID userId, PeerId peerId);
	void moveChat(ID userId, PeerId peerId, int delta);
	void setChatColor(ID userId, PeerId peerId, int customColor);

	[[nodiscard]] ChatMeta chatMeta(ID userId, PeerId peerId) const;
	void setChatMeta(ID userId, PeerId peerId, const ChatMeta &meta);
	void toggleChatPinned(ID userId, PeerId peerId);
	[[nodiscard]] std::vector<QString> allCategories() const;

	[[nodiscard]] Main::Account *resolveAccount(ID userId) const;
	[[nodiscard]] Main::Session *resolveSession(ID userId) const;
	[[nodiscard]] PeerData *resolvePeer(ID userId, PeerId peerId) const;
	[[nodiscard]] History *resolveHistory(ID userId, PeerId peerId) const;

	[[nodiscard]] QString accountDisplayName(ID userId) const;
	[[nodiscard]] QColor accountAccentColor(
		ID userId,
		int customColor = -1) const;

	[[nodiscard]] int totalUnreadCount() const;
	[[nodiscard]] int accountUnreadCount(ID userId) const;
	[[nodiscard]] bool isUserOnline(ID userId, PeerId peerId) const;
	[[nodiscard]] int onlineUsersCount() const;
	void refreshOnlineStatuses(bool force = false);

	[[nodiscard]] UiState &uiState() {
		return _uiState;
	}
	[[nodiscard]] const UiState &uiState() const {
		return _uiState;
	}

	[[nodiscard]] bool isPeerTracked(PeerId peerId) const noexcept {
		return peerId && _trackedPeerIds.find(peerId.value) != _trackedPeerIds.end();
	}
	[[nodiscard]] bool isAccountPeerTracked(ID accId, PeerId peerId) const noexcept {
		return accId && peerId
			&& _trackedAccountPeers.find({ accId, peerId.value }) != _trackedAccountPeers.end();
	}

	[[nodiscard]] std::optional<InstantPreview> instantPreviewFor(
		ID accId,
		PeerId peerId) const;
	[[nodiscard]] QString formatItemPreview(
		not_null<HistoryItem*> item) const;

	[[nodiscard]] rpl::producer<> changes() const {
		return _changes.events();
	}
	[[nodiscard]] rpl::producer<std::pair<ID, PeerId>> activityUpdates() const {
		return _activityUpdates.events();
	}
	[[nodiscard]] rpl::producer<std::pair<ID, PeerId>> peerVisualUpdates() const {
		return _peerVisualUpdates.events();
	}
	[[nodiscard]] rpl::producer<PeerId> onlineStatusUpdates() const {
		return _onlineStatusUpdates.events();
	}
	[[nodiscard]] rpl::producer<int> unreadCountValue() const {
		return _unreadCount.value();
	}
	[[nodiscard]] rpl::producer<> unreadBadgeUpdates() const {
		return _unreadBadgeUpdates.events();
	}

	void refreshUnreadCount();

private:
	Manager();
	void persistOrder();
	void rebuildTrackedPeerIndex();
	void attachSessions();
	void scheduleUnreadRefresh();

	struct AttachedSession {
		Main::Session *session = nullptr;
		rpl::lifetime lifetime;
	};

	bool _initialized = false;
	std::vector<UnifiedChatEntry> _entries;
	std::unordered_set<uint64> _trackedPeerIds;
	std::set<std::pair<ID, uint64>> _trackedAccountPeers;
	std::map<std::pair<ID, ID>, ChatMeta> _meta;
	std::map<std::pair<ID, uint64>, InstantPreview> _instantPreviews;
	rpl::event_stream<> _changes;
	rpl::event_stream<std::pair<ID, PeerId>> _activityUpdates;
	rpl::event_stream<std::pair<ID, PeerId>> _peerVisualUpdates;
	rpl::event_stream<PeerId> _onlineStatusUpdates;
	rpl::event_stream<> _unreadBadgeUpdates;
	rpl::variable<int> _unreadCount = 0;
	base::Timer _refreshTimer;
	base::Timer _unreadDebounceTimer;
	UiState _uiState;
	crl::time _lastOnlineRefreshMs = 0;
	crl::time _onlineFloodUntilMs = 0;
	std::unordered_map<ID, AttachedSession> _attachedSessions;
	std::unordered_map<Main::Account*, rpl::lifetime> _accountLifetimes;
	rpl::lifetime _lifetime;

};

} // namespace Ayu::UnifiedHub

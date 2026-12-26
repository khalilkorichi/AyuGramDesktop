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
#include <utility>
#include <vector>

class History;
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

class Manager final {
public:
	static Manager &Instance();

	void initialize();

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

	[[nodiscard]] rpl::producer<> changes() const {
		return _changes.events();
	}
	[[nodiscard]] rpl::producer<int> unreadCountValue() const {
		return _unreadCount.value();
	}

	void refreshUnreadCount();

private:
	Manager();
	void persistOrder();

	bool _initialized = false;
	std::vector<UnifiedChatEntry> _entries;
	std::map<std::pair<ID, ID>, ChatMeta> _meta;
	rpl::event_stream<> _changes;
	rpl::variable<int> _unreadCount = 0;
	base::Timer _refreshTimer;
	UiState _uiState;
	crl::time _lastOnlineRefreshMs = 0;
	crl::time _onlineFloodUntilMs = 0;

};

} // namespace Ayu::UnifiedHub

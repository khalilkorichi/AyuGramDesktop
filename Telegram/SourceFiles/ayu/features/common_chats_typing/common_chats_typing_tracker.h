// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "api/api_send_progress.h"
#include "ayu/features/common_chats_typing/common_chats_typing_core.h"

#include <QtCore/QString>
#include <map>
#include <optional>
#include <utility>

class History;
class UserData;

namespace Main {
class Session;
} // namespace Main

namespace Ayu::CommonChatsTyping {

struct ResolvedActivity {
	PeerId chatPeerId = 0;
	QString chatTitle;
	Api::SendProgressType progressType = Api::SendProgressType::Typing;
	QString formattedSubtitle;
	crl::time until = 0;
};

struct ActivityUpdate {
	uint64 accountUserId = 0;
	uint64 targetUserId = 0;
};

class CommonChatsTypingTracker final {
public:
	static CommonChatsTypingTracker &Instance();

	void initialize();

	void ensureCommonChatsLoaded(
		not_null<Main::Session*> session,
		not_null<UserData*> user);

	void onRawGroupSendAction(
		not_null<Main::Session*> session,
		PeerId groupPeerId,
		PeerId fromId,
		const MTPSendMessageAction &action);

	void onActionCleared(
		not_null<History*> history,
		not_null<UserData*> user);

	void clearSession(uint64 accountUserId);

	[[nodiscard]] std::optional<ResolvedActivity> activeActivity(
		not_null<Main::Session*> session,
		not_null<UserData*> user,
		bool hasDirectPrivateAction) const;

	[[nodiscard]] rpl::producer<ActivityUpdate> updates() const {
		return _updates.events();
	}

private:
	struct ActiveRequest {
		base::weak_ptr<Main::Session> session;
		mtpRequestId requestId = 0;
		uint64 generation = 0;
	};

	CommonChatsTypingTracker() = default;

	void cancelAllRequests();
	void cancelSessionRequests(uint64 accountUserId);

	void fetchPage(
		base::weak_ptr<Main::Session> weakSession,
		uint64 accountUserId,
		uint64 targetUserId,
		UserId userId,
		uint64 maxId,
		uint64 generation);

	bool _initialized = false;
	uint64 _nextGeneration = 0;
	std::map<std::pair<uint64, uint64>, ActiveRequest> _activeRequests;
	CommonChatsTypingCore _core;
	rpl::event_stream<ActivityUpdate> _updates;
	rpl::lifetime _lifetime;

};

} // namespace Ayu::CommonChatsTyping

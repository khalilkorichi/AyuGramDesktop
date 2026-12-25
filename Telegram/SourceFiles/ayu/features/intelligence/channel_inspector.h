// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/intelligence/channel_inspector_core.h"
#include "base/basic_types.h"

#include <QtCore/QString>
#include <vector>

class History;
class PeerData;
class PhotoData;
class UserData;

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::Intelligence {

struct InvitePreviewFacts {
	QString hash;
	QString title;
	QString about;
	int participantsCount = 0;
	int dcId = 0;
	uint64 photoId = 0;
	int photoDate = 0;
	bool isPublic = false;
	bool isChannel = false;
	bool isMegagroup = false;
	bool isBroadcast = false;
	bool isRequestNeeded = false;
	bool isVerified = false;
	bool isScam = false;
	bool isFake = false;
	int subscriptionStars = 0;
	int subscriptionPeriodDays = 0;
	std::vector<UserData*> visibleParticipants;
};

class ChannelInspector final {
public:
	static ChannelInspector &Instance();

	[[nodiscard]] QString buildInviteSummaryText(const InvitePreviewFacts &facts) const;

	void showFullInspectorBox(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer);

	void showInviteInspectorBox(
		not_null<Window::SessionController*> controller,
		const QString &inviteHash);

	// Intercepts .chinfo / .chstats / .avatars commands when Channel Inspector is enabled.
	// Returns true if command was handled (cancelling message send).
	[[nodiscard]] bool tryHandleChatCommand(
		not_null<Window::SessionController*> controller,
		not_null<History*> history,
		const QString &text);

	void clearSession(uint64 accountId);

private:
	ChannelInspector() = default;

	InspectorCacheCore _cache;
};

} // namespace Ayu::Intelligence

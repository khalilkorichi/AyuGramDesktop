// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/chat_preview_ghost/preview_ghost_voice_core.h"
#include "base/basic_types.h"
#include "data/data_msg_id.h"

#include <mutex>

namespace Ayu::ChatPreviewGhost {

// Thread-safe runtime singleton enforcing Scoped Ghost Mode during Chat Preview
// and preview-initiated voice / round-video playback without ever mutating the
// user's global AyuSettings Ghost Mode configuration.
class Guard final {
public:
	static Guard &Instance();

	void registerPreviewOpen(uint64_t accountId, PeerId peerId);
	void registerPreviewClose(uint64_t accountId, PeerId peerId);
	void registerPreviewVoicePlay(
		uint64_t accountId,
		PeerId peerId,
		MsgId msgId);
	void unregisterPreviewVoicePlay(
		uint64_t accountId,
		PeerId peerId,
		MsgId msgId);
	void onChatOpened(uint64_t accountId, PeerId peerId);
	void clearAccount(uint64_t accountId);
	void clearAll();

	[[nodiscard]] bool isPreviewOpen(
		uint64_t accountId,
		PeerId peerId) const;
	[[nodiscard]] bool shouldSuppressReadContents(
		uint64_t accountId,
		PeerId peerId,
		MsgId msgId) const;
	[[nodiscard]] bool shouldSuppressReadHistory(
		uint64_t accountId,
		PeerId peerId) const;
	[[nodiscard]] bool shouldSuppressSendAction(
		uint64_t accountId,
		PeerId peerId) const;

private:
	Guard() = default;

	mutable std::mutex _mutex;
	PreviewGhostVoiceCore _core;

};

} // namespace Ayu::ChatPreviewGhost

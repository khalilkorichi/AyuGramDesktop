// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/chat_preview_ghost/preview_ghost_voice_guard.h"

namespace Ayu::ChatPreviewGhost {

Guard &Guard::Instance() {
	static Guard instance;
	return instance;
}

void Guard::registerPreviewOpen(uint64_t accountId, PeerId peerId) {
	std::lock_guard<std::mutex> lock(_mutex);
	_core.registerPreviewOpen(accountId, peerId.value);
}

void Guard::registerPreviewClose(uint64_t accountId, PeerId peerId) {
	std::lock_guard<std::mutex> lock(_mutex);
	_core.registerPreviewClose(accountId, peerId.value);
}

void Guard::registerPreviewVoicePlay(
		uint64_t accountId,
		PeerId peerId,
		MsgId msgId) {
	std::lock_guard<std::mutex> lock(_mutex);
	_core.registerPreviewVoicePlay(
		accountId,
		peerId.value,
		static_cast<int64_t>(msgId.bare));
}

void Guard::unregisterPreviewVoicePlay(
		uint64_t accountId,
		PeerId peerId,
		MsgId msgId) {
	std::lock_guard<std::mutex> lock(_mutex);
	_core.unregisterPreviewVoicePlay(
		accountId,
		peerId.value,
		static_cast<int64_t>(msgId.bare));
}

void Guard::onChatOpened(uint64_t accountId, PeerId peerId) {
	std::lock_guard<std::mutex> lock(_mutex);
	_core.onChatOpened(accountId, peerId.value);
}

void Guard::clearAccount(uint64_t accountId) {
	std::lock_guard<std::mutex> lock(_mutex);
	_core.clearAccount(accountId);
}

void Guard::clearAll() {
	std::lock_guard<std::mutex> lock(_mutex);
	_core.clearAll();
}

bool Guard::isPreviewOpen(uint64_t accountId, PeerId peerId) const {
	std::lock_guard<std::mutex> lock(_mutex);
	return _core.isPreviewOpen(accountId, peerId.value);
}

bool Guard::shouldSuppressReadContents(
		uint64_t accountId,
		PeerId peerId,
		MsgId msgId) const {
	std::lock_guard<std::mutex> lock(_mutex);
	return _core.shouldSuppressReadContents(
		accountId,
		peerId.value,
		static_cast<int64_t>(msgId.bare));
}

bool Guard::shouldSuppressReadHistory(
		uint64_t accountId,
		PeerId peerId) const {
	std::lock_guard<std::mutex> lock(_mutex);
	return _core.shouldSuppressReadHistory(accountId, peerId.value);
}

bool Guard::shouldSuppressSendAction(
		uint64_t accountId,
		PeerId peerId) const {
	std::lock_guard<std::mutex> lock(_mutex);
	return _core.shouldSuppressSendAction(accountId, peerId.value);
}

} // namespace Ayu::ChatPreviewGhost

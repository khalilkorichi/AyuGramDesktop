// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <algorithm>
#include <cstdint>
#include <deque>
#include <unordered_map>
#include <unordered_set>

namespace Ayu::ChatPreviewGhost {

struct ScopedPeerKey {
	uint64_t accountId = 0;
	uint64_t peerId = 0;

	bool operator==(const ScopedPeerKey &other) const = default;
};

struct ScopedMessageKey {
	uint64_t accountId = 0;
	uint64_t peerId = 0;
	int64_t msgId = 0;

	bool operator==(const ScopedMessageKey &other) const = default;
};

struct ScopedPeerKeyHash {
	size_t operator()(const ScopedPeerKey &k) const noexcept {
		return std::hash<uint64_t>{}(k.accountId)
			^ (std::hash<uint64_t>{}(k.peerId) * 0x9E3779B97F4A7C15ULL);
	}
};

struct ScopedMessageKeyHash {
	size_t operator()(const ScopedMessageKey &k) const noexcept {
		auto h = std::hash<uint64_t>{}(k.accountId);
		h ^= std::hash<uint64_t>{}(k.peerId) + 0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2);
		h ^= std::hash<int64_t>{}(k.msgId) + 0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2);
		return h;
	}
};

// Pure Alt-click detector: rejects Ctrl+Alt (AltGr on Arabic/European Windows keyboards).
[[nodiscard]] inline bool IsChatPreviewAltClick(
		bool isLeftButton,
		bool altModifier,
		bool ctrlModifier,
		bool shiftModifier,
		bool metaModifier) {
	return isLeftButton && altModifier && !ctrlModifier && !shiftModifier && !metaModifier;
}

class PreviewGhostVoiceCore final {
public:
	static constexpr size_t kMaxTrackedMessages = 128;

	void registerPreviewOpen(uint64_t accountId, uint64_t peerId) {
		if (!accountId || !peerId) {
			return;
		}
		++_openPreviews[{ accountId, peerId }];
	}

	// Closing the preview decrements active preview refcount, while intentionally
	// preserving any in-flight preview voice suppression until playback ends or
	// the user explicitly opens that chat.
	void registerPreviewClose(uint64_t accountId, uint64_t peerId) {
		if (!accountId || !peerId) {
			return;
		}
		const auto it = _openPreviews.find({ accountId, peerId });
		if (it == _openPreviews.end()) {
			return;
		}
		if (it->second <= 1) {
			_openPreviews.erase(it);
		} else {
			--it->second;
		}
	}

	void registerPreviewVoicePlay(uint64_t accountId, uint64_t peerId, int64_t msgId) {
		if (!accountId || !peerId || msgId <= 0) {
			return;
		}
		const ScopedMessageKey key{ accountId, peerId, msgId };
		if (_suppressedVoices.insert(key).second) {
			_insertionOrder.push_back(key);
			while (_insertionOrder.size() > kMaxTrackedMessages) {
				const auto oldest = _insertionOrder.front();
				_insertionOrder.pop_front();
				_suppressedVoices.erase(oldest);
			}
		}
	}

	void unregisterPreviewVoicePlay(uint64_t accountId, uint64_t peerId, int64_t msgId) {
		if (!accountId || !peerId || msgId <= 0) {
			return;
		}
		const ScopedMessageKey key{ accountId, peerId, msgId };
		if (_suppressedVoices.erase(key) > 0) {
			std::erase(_insertionOrder, key);
		}
	}

	// When the user explicitly opens a chat (and is NOT currently previewing it),
	// release scoped preview voice suppressions for that (accountId, peerId) so
	// normal account-level Ghost Mode settings govern regular chat reading.
	void onChatOpened(uint64_t accountId, uint64_t peerId) {
		if (!accountId || !peerId) {
			return;
		}
		if (isPreviewOpen(accountId, peerId)) {
			return;
		}
		for (auto it = _suppressedVoices.begin(); it != _suppressedVoices.end();) {
			if (it->accountId == accountId && it->peerId == peerId) {
				it = _suppressedVoices.erase(it);
			} else {
				++it;
			}
		}
		std::erase_if(_insertionOrder, [=](const ScopedMessageKey &k) {
			return k.accountId == accountId && k.peerId == peerId;
		});
	}

	void clearAccount(uint64_t accountId) {
		if (!accountId) {
			return;
		}
		for (auto it = _openPreviews.begin(); it != _openPreviews.end();) {
			if (it->first.accountId == accountId) {
				it = _openPreviews.erase(it);
			} else {
				++it;
			}
		}
		for (auto it = _suppressedVoices.begin(); it != _suppressedVoices.end();) {
			if (it->accountId == accountId) {
				it = _suppressedVoices.erase(it);
			} else {
				++it;
			}
		}
		std::erase_if(_insertionOrder, [=](const ScopedMessageKey &k) {
			return k.accountId == accountId;
		});
	}

	void clearAll() {
		_openPreviews.clear();
		_suppressedVoices.clear();
		_insertionOrder.clear();
	}

	[[nodiscard]] bool isPreviewOpen(uint64_t accountId, uint64_t peerId) const {
		if (!accountId || !peerId) {
			return false;
		}
		const auto it = _openPreviews.find({ accountId, peerId });
		return (it != _openPreviews.end() && it->second > 0);
	}

	[[nodiscard]] bool isVoiceSuppressed(
			uint64_t accountId,
			uint64_t peerId,
			int64_t msgId) const {
		if (!accountId || !peerId || msgId <= 0) {
			return false;
		}
		return _suppressedVoices.contains(ScopedMessageKey{ accountId, peerId, msgId });
	}

	[[nodiscard]] bool hasSuppressedVoiceForPeer(
			uint64_t accountId,
			uint64_t peerId) const {
		if (!accountId || !peerId) {
			return false;
		}
		for (const auto &k : _suppressedVoices) {
			if (k.accountId == accountId && k.peerId == peerId) {
				return true;
			}
		}
		return false;
	}

	[[nodiscard]] bool shouldSuppressReadContents(
			uint64_t accountId,
			uint64_t peerId,
			int64_t msgId) const {
		return isPreviewOpen(accountId, peerId)
			|| isVoiceSuppressed(accountId, peerId, msgId);
	}

	[[nodiscard]] bool shouldSuppressReadHistory(
			uint64_t accountId,
			uint64_t peerId) const {
		return isPreviewOpen(accountId, peerId);
	}

	[[nodiscard]] bool shouldSuppressSendAction(
			uint64_t accountId,
			uint64_t peerId) const {
		return isPreviewOpen(accountId, peerId)
			|| hasSuppressedVoiceForPeer(accountId, peerId);
	}

	[[nodiscard]] size_t activePreviewCount() const {
		return _openPreviews.size();
	}

	[[nodiscard]] size_t suppressedVoiceCount() const {
		return _suppressedVoices.size();
	}

private:
	std::unordered_map<ScopedPeerKey, int, ScopedPeerKeyHash> _openPreviews;
	std::unordered_set<ScopedMessageKey, ScopedMessageKeyHash> _suppressedVoices;
	std::deque<ScopedMessageKey> _insertionOrder;

};

} // namespace Ayu::ChatPreviewGhost

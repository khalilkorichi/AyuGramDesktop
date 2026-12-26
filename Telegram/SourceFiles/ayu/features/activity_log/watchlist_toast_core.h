// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/activity_log/activity_log_core.h"

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>

namespace Ayu::ActivityLog {

// Pure debounced gate for Watchlist Live In-App Toasts.
// Zero spam: enforces per-(userId, eventType) cooldown + global burst throttle.
class WatchlistToastGate final {
public:
	static constexpr int64_t kDefaultPerUserCooldownMs = 45000;
	static constexpr int64_t kDefaultGlobalCooldownMs = 3000;

	[[nodiscard]] bool shouldEmit(
			bool activityLogEnabled,
			bool toastEnabled,
			uint64_t targetUserId,
			EventType type,
			const std::unordered_set<uint64_t> &watchlistUsers,
			const std::unordered_set<uint64_t> &excludedUsers,
			int64_t nowMs,
			int64_t perUserCooldownMs = kDefaultPerUserCooldownMs,
			int64_t globalCooldownMs = kDefaultGlobalCooldownMs) {
		if (!activityLogEnabled || !toastEnabled || targetUserId == 0) {
			return false;
		}
		if (type != EventType::Online && type != EventType::TypingGroup) {
			return false;
		}
		if (excludedUsers.find(targetUserId) != excludedUsers.end()) {
			return false;
		}
		if (watchlistUsers.find(targetUserId) == watchlistUsers.end()) {
			return false;
		}

		const auto safeGlobal = std::max<int64_t>(0, globalCooldownMs);
		if (_lastGlobalToastMs > 0
			&& nowMs >= _lastGlobalToastMs
			&& (nowMs - _lastGlobalToastMs) < safeGlobal) {
			return false;
		}

		const auto key = makeKey(targetUserId, type);
		const auto safePerUser = std::max<int64_t>(0, perUserCooldownMs);
		if (const auto it = _lastToastByKey.find(key); it != _lastToastByKey.end()) {
			if (nowMs >= it->second && (nowMs - it->second) < safePerUser) {
				return false;
			}
		}

		_lastToastByKey[key] = nowMs;
		_lastGlobalToastMs = nowMs;
		if (_lastToastByKey.size() > 512) {
			pruneStale(nowMs, std::max<int64_t>(safePerUser * 2, 60000));
		}
		return true;
	}

	void reset() {
		_lastToastByKey.clear();
		_lastGlobalToastMs = 0;
	}

private:
	[[nodiscard]] static uint64_t makeKey(uint64_t userId, EventType type) noexcept {
		return (userId << 4) | (static_cast<uint64_t>(type) & 0xFULL);
	}

	void pruneStale(int64_t nowMs, int64_t maxAgeMs) {
		for (auto it = _lastToastByKey.begin(); it != _lastToastByKey.end(); ) {
			if ((nowMs - it->second) > maxAgeMs) {
				it = _lastToastByKey.erase(it);
			} else {
				++it;
			}
		}
	}

	std::unordered_map<uint64_t, int64_t> _lastToastByKey;
	int64_t _lastGlobalToastMs = 0;
};

} // namespace Ayu::ActivityLog

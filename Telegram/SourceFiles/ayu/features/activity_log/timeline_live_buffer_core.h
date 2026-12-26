// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>

namespace Ayu::ActivityLog {

enum class LiveArrivalDecision : int {
	NoOp = 0,
	RefreshQuietlyAtTop = 1, // User is already near top (scrollTop <= 24)
	BufferAndShowPill = 2,   // User is scrolled down — DO NOT jump scroll, show "↑ N New Events"
};

// Pure state machine for the floating "↑ New Event(s)" pill in Contacts Activity Timeline.
class TimelineLiveBufferCore final {
public:
	static constexpr int kAtTopThresholdPx = 24;

	[[nodiscard]] static bool IsScrolledDown(int scrollTopPx) noexcept {
		return scrollTopPx > kAtTopThresholdPx;
	}

	[[nodiscard]] LiveArrivalDecision onNewEventsArrived(
			int scrollTopPx,
			int eventCount) noexcept {
		if (eventCount <= 0) {
			return LiveArrivalDecision::NoOp;
		}
		if (!IsScrolledDown(scrollTopPx)) {
			_pendingNewCount = 0;
			return LiveArrivalDecision::RefreshQuietlyAtTop;
		}
		_pendingNewCount = std::min(_pendingNewCount + eventCount, 9999);
		return LiveArrivalDecision::BufferAndShowPill;
	}

	[[nodiscard]] int consumePending() noexcept {
		const auto n = _pendingNewCount;
		_pendingNewCount = 0;
		return n;
	}

	void reset() noexcept {
		_pendingNewCount = 0;
	}

	[[nodiscard]] int pendingCount() const noexcept {
		return _pendingNewCount;
	}

	[[nodiscard]] bool shouldShowPill() const noexcept {
		return _pendingNewCount > 0;
	}

private:
	int _pendingNewCount = 0;
};

// Pure 4-second Undo state tracker for ignoring a contact in Activity Timeline.
class IgnoreUndoCore final {
public:
	static constexpr int64_t kUndoDurationMs = 4000;

	[[nodiscard]] uint64_t beginIgnore(
			uint64_t userId,
			std::string displayName,
			int64_t nowMs) {
		if (!userId) {
			return 0;
		}
		++_token;
		_userId = userId;
		_displayName = std::move(displayName);
		_startedAtMs = nowMs;
		_expiresAtMs = nowMs + kUndoDurationMs;
		_active = true;
		return _token;
	}

	[[nodiscard]] std::optional<uint64_t> tryUndo(
			uint64_t token,
			int64_t nowMs) noexcept {
		if (!_active || token == 0 || token != _token) {
			return std::nullopt;
		}
		// Guard against NTP backward clock jumps while still enforcing the 4s window.
		if (nowMs >= _startedAtMs && nowMs > _expiresAtMs) {
			clear();
			return std::nullopt;
		}
		const auto uid = _userId;
		clear();
		return uid;
	}

	[[nodiscard]] bool isActive(int64_t nowMs) const noexcept {
		if (!_active) {
			return false;
		}
		return !(nowMs >= _startedAtMs && nowMs > _expiresAtMs);
	}

	[[nodiscard]] uint64_t currentToken() const noexcept {
		return _active ? _token : 0;
	}

	[[nodiscard]] const std::string &displayName() const noexcept {
		return _displayName;
	}

	void clear() noexcept {
		_active = false;
		_userId = 0;
		_startedAtMs = 0;
		_expiresAtMs = 0;
		_displayName.clear();
	}

private:
	bool _active = false;
	uint64_t _token = 0;
	uint64_t _userId = 0;
	int64_t _startedAtMs = 0;
	int64_t _expiresAtMs = 0;
	std::string _displayName;
};

} // namespace Ayu::ActivityLog

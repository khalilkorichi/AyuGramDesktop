// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <algorithm>
#include <cstdint>

namespace Ayu::UnifiedSuiteBento {

inline constexpr int64_t kLongPressRingAppearMs = 200;
inline constexpr int64_t kLongPressTriggerMs = 2000;

enum class LongPressAction : uint8_t {
	None,
	OpenBento,
};

struct LongPressSnapshot {
	bool pressed = false;
	bool triggered = false;
	bool ringVisible = false;
	double progress = 0.0; // [0.0, 1.0] across [kLongPressRingAppearMs, kLongPressTriggerMs]
};

class HamburgerLongPressCore final {
public:
	void onPress(int64_t nowMs) {
		_pressed = true;
		_triggered = false;
		_suppressNextRelease = false;
		_pressStartMs = nowMs;
	}

	[[nodiscard]] LongPressAction onTick(int64_t nowMs) {
		if (!_pressed || _triggered) {
			return LongPressAction::None;
		}
		const auto elapsed = nowMs - _pressStartMs;
		if (elapsed >= kLongPressTriggerMs) {
			_triggered = true;
			_suppressNextRelease = true;
			return LongPressAction::OpenBento;
		}
		return LongPressAction::None;
	}

	// Returns true if the MouseRelease must be consumed (suppressing normal MainMenu click).
	[[nodiscard]] bool onRelease() {
		const auto suppress = _suppressNextRelease;
		_pressed = false;
		_triggered = false;
		_suppressNextRelease = false;
		return suppress;
	}

	void onCancel() {
		_pressed = false;
		_triggered = false;
		_suppressNextRelease = false;
	}

	[[nodiscard]] bool isPressed() const {
		return _pressed;
	}

	[[nodiscard]] bool isTriggered() const {
		return _triggered;
	}

	[[nodiscard]] bool shouldSuppressRelease() const {
		return _suppressNextRelease;
	}

	[[nodiscard]] LongPressSnapshot snapshot(int64_t nowMs) const {
		if (!_pressed || _triggered) {
			return LongPressSnapshot{
				.pressed = _pressed,
				.triggered = _triggered,
				.ringVisible = false,
				.progress = _triggered ? 1.0 : 0.0,
			};
		}
		const auto elapsed = std::max<int64_t>(0, nowMs - _pressStartMs);
		if (elapsed < kLongPressRingAppearMs) {
			return LongPressSnapshot{
				.pressed = true,
				.triggered = false,
				.ringVisible = false,
				.progress = 0.0,
			};
		}
		constexpr auto span = double(kLongPressTriggerMs - kLongPressRingAppearMs);
		const auto norm = std::clamp(
			double(elapsed - kLongPressRingAppearMs) / span,
			0.0,
			1.0);
		return LongPressSnapshot{
			.pressed = true,
			.triggered = false,
			.ringVisible = true,
			.progress = norm,
		};
	}

private:
	int64_t _pressStartMs = 0;
	bool _pressed = false;
	bool _triggered = false;
	bool _suppressNextRelease = false;

};

} // namespace Ayu::UnifiedSuiteBento

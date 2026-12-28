// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <string>
#include <utility>

namespace Ayu::PrivacyAutomation {

enum class BlurTriggerSource : int {
	None = 0,
	Manual = 1,
	ScreenShare = 2,
	Idle = 3,
	BossKey = 4,
	StreamerMode = 5,
};

struct PrivacyBlurSnapshot {
	bool manualBlur = false;
	bool autoBlurScreenShare = false;
	bool autoBlurIdle = false;
	bool bossKeyBlurLock = false;
	bool streamerModeBlur = false;
	bool effectiveBlur = false;
	BlurTriggerSource primarySource = BlurTriggerSource::None;
	std::string autoReasonLabel;
};

// Pure state machine separating manual Blur Notifications preference from transient
// automatic / Boss-Key / Streamer-Mode locks so ending Screen Share or Idle NEVER
// overwrites or clears the user's explicit manual preference.
class PrivacyBlurStateCore final {
public:
	[[nodiscard]] bool effectiveBlur() const noexcept {
		return _manualBlur
			|| _autoBlurScreenShare
			|| _autoBlurIdle
			|| _bossKeyBlurLock
			|| _streamerModeBlur;
	}

	[[nodiscard]] bool manualBlur() const noexcept {
		return _manualBlur;
	}

	[[nodiscard]] bool autoBlurActive() const noexcept {
		return _autoBlurScreenShare || _autoBlurIdle;
	}

	[[nodiscard]] bool bossKeyBlurLock() const noexcept {
		return _bossKeyBlurLock;
	}

	[[nodiscard]] PrivacyBlurSnapshot snapshot() const {
		PrivacyBlurSnapshot out;
		out.manualBlur = _manualBlur;
		out.autoBlurScreenShare = _autoBlurScreenShare;
		out.autoBlurIdle = _autoBlurIdle;
		out.bossKeyBlurLock = _bossKeyBlurLock;
		out.streamerModeBlur = _streamerModeBlur;
		out.effectiveBlur = effectiveBlur();
		if (_bossKeyBlurLock) {
			out.primarySource = BlurTriggerSource::BossKey;
			out.autoReasonLabel = "Boss Key";
		} else if (_autoBlurScreenShare) {
			out.primarySource = BlurTriggerSource::ScreenShare;
			out.autoReasonLabel = _screenShareReason.empty()
				? "Screen Share"
				: _screenShareReason;
		} else if (_autoBlurIdle) {
			out.primarySource = BlurTriggerSource::Idle;
			out.autoReasonLabel = _idleReason.empty()
				? "Idle"
				: _idleReason;
		} else if (_streamerModeBlur) {
			out.primarySource = BlurTriggerSource::StreamerMode;
			out.autoReasonLabel = "Streamer";
		} else if (_manualBlur) {
			out.primarySource = BlurTriggerSource::Manual;
		} else {
			out.primarySource = BlurTriggerSource::None;
		}
		return out;
	}

	// Updates user's manual blur preference. Turning it OFF also releases a Boss Key
	// blur lock so the user can always disarm panic blur via Tray or Main Menu.
	bool setManualBlur(bool enabled) {
		const auto prev = snapshot();
		_manualBlur = enabled;
		if (!enabled) {
			_bossKeyBlurLock = false;
		}
		return changed(prev, snapshot());
	}

	bool toggleManualBlur() {
		if (_manualBlur || _bossKeyBlurLock) {
			return setManualBlur(false);
		}
		return setManualBlur(true);
	}

	bool setAutoBlurScreenShare(bool active, std::string reason = {}) {
		const auto prev = snapshot();
		_autoBlurScreenShare = active;
		_screenShareReason = active ? std::move(reason) : std::string();
		return changed(prev, snapshot());
	}

	bool setAutoBlurIdle(bool active, std::string reason = {}) {
		const auto prev = snapshot();
		_autoBlurIdle = active;
		_idleReason = active ? std::move(reason) : std::string();
		return changed(prev, snapshot());
	}

	bool setBossKeyBlurLock(bool locked) {
		const auto prev = snapshot();
		_bossKeyBlurLock = locked;
		return changed(prev, snapshot());
	}

	bool setStreamerModeBlur(bool active) {
		const auto prev = snapshot();
		_streamerModeBlur = active;
		return changed(prev, snapshot());
	}

private:
	[[nodiscard]] static bool changed(
			const PrivacyBlurSnapshot &a,
			const PrivacyBlurSnapshot &b) noexcept {
		return a.manualBlur != b.manualBlur
			|| a.autoBlurScreenShare != b.autoBlurScreenShare
			|| a.autoBlurIdle != b.autoBlurIdle
			|| a.bossKeyBlurLock != b.bossKeyBlurLock
			|| a.streamerModeBlur != b.streamerModeBlur
			|| a.effectiveBlur != b.effectiveBlur
			|| a.primarySource != b.primarySource
			|| a.autoReasonLabel != b.autoReasonLabel;
	}

	bool _manualBlur = false;
	bool _autoBlurScreenShare = false;
	bool _autoBlurIdle = false;
	bool _bossKeyBlurLock = false;
	bool _streamerModeBlur = false;
	std::string _screenShareReason;
	std::string _idleReason;
};

} // namespace Ayu::PrivacyAutomation

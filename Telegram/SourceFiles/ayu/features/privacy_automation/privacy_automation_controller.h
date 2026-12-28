// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/privacy_automation/global_boss_key_core.h"
#include "ayu/features/privacy_automation/privacy_blur_state_core.h"
#include "ayu/features/privacy_automation/win_auto_blur_monitor.h"
#include "ayu/features/privacy_automation/win_global_hotkey.h"

#include <QtCore/QString>
#include <atomic>
#include <unordered_map>

namespace Ayu::PrivacyAutomation {

// Central coordinator for:
// 1. Unified Multi-Account Blur Notifications (separating manual vs Auto-Blur vs Boss Key).
// 2. Background Win32 Auto-Blur Monitor (Screen Share / Recording / Idle).
// 3. System-wide Global Boss Key (Ctrl+Shift+B) + Multi-Account Ghost Mode sync.
// 4. Event-Driven Dynamic System Tray Tooltip (<= 127 UTF-16 code units).
class Controller final {
public:
	static Controller &Instance();

	void initialize();
	void shutdown();

	// Fast lock-free hot-path flag checked during desktop notification rendering.
	[[nodiscard]] bool isEffectiveBlurFast() const noexcept {
		return _effectiveBlurFast.load(std::memory_order_relaxed);
	}

	[[nodiscard]] PrivacyBlurSnapshot blurSnapshot() const;
	[[nodiscard]] HotkeyRegistrationStatus hotkeyStatus() const {
		return _hotkeyManager.status();
	}
	[[nodiscard]] bool isBossKeyPanicActive() const noexcept {
		return _bossKeyState.isPanicActive();
	}
	[[nodiscard]] bool isAnyGhostModeActive() const;
	[[nodiscard]] QString formattedTrayTooltip() const;
	[[nodiscard]] QString liveAutoBlurStatusText() const;

	// Unified multi-account Blur Notifications control (updates Tray, MainMenu, Settings & Popups).
	void setManualBlur(bool enabled);
	void toggleManualBlur();

	// Global Boss Key trigger (invoked by Win32 WM_HOTKEY or manual test button).
	void triggerBossKey();

	[[nodiscard]] rpl::producer<> changes() const {
		return _changes.events();
	}
	[[nodiscard]] rpl::producer<bool> effectiveBlurValue() const {
		return _effectiveBlurVar.value();
	}

private:
	Controller() = default;

	void syncFromSettings();
	void syncEffectiveAndNotify(bool changed);
	void applyGhostModeAllAccounts(
		bool targetEnabled,
		bool snapshotPrePanic,
		bool restoreFromSnapshot);

	bool _initialized = false;
	bool _shutdown = false;
	bool _syncingSettings = false;

	PrivacyBlurStateCore _blurCore;
	BossKeyStateMachine _bossKeyState;
	WinAutoBlurMonitor _autoBlurMonitor;
	WinGlobalHotkeyManager _hotkeyManager;

	std::atomic<bool> _effectiveBlurFast{ false };
	rpl::variable<bool> _effectiveBlurVar = false;
	rpl::event_stream<> _changes;

	// Per-account pre-panic Ghost Mode & Stay Online snapshots for full restoration on disarm.
	bool _prePanicGlobalGhost = false;
	std::unordered_map<uint64_t, bool> _prePanicPerAccountGhost;
	std::unordered_map<uint64_t, bool> _prePanicStayOnline;

	rpl::lifetime _lifetime;
};

} // namespace Ayu::PrivacyAutomation

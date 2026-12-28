// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Ayu::PrivacyAutomation {

enum class BossKeyActionMode : int {
	PrivacyAndHideToTray = 0, // Default: Blur + Ghost Mode + Hide window to Tray
	PrivacyOnly = 1,          // Toggle Blur + Ghost Mode without hiding window
};

// Portable Win32 modifier bitmask values (match MOD_ALT / MOD_CONTROL / MOD_SHIFT / MOD_NOREPEAT).
inline constexpr uint32_t kHotkeyModAlt = 0x0001u;
inline constexpr uint32_t kHotkeyModControl = 0x0002u;
inline constexpr uint32_t kHotkeyModShift = 0x0004u;
inline constexpr uint32_t kHotkeyModNoRepeat = 0x4000u;

struct HotkeySpec {
	bool valid = false;
	bool ctrl = false;
	bool alt = false;
	bool shift = false;
	uint32_t winModifiers = 0;
	uint32_t virtualKey = 0;
	std::string canonicalName;
};

[[nodiscard]] inline std::vector<std::string> PresetBossKeyShortcuts() {
	return {
		"Ctrl+Shift+B",
		"Ctrl+Alt+B",
		"Ctrl+Shift+H",
		"Alt+Shift+P",
		"Ctrl+Alt+P",
		"Ctrl+Shift+X",
	};
}

[[nodiscard]] inline HotkeySpec ParseBossKeyShortcut(std::string_view raw) {
	HotkeySpec spec;
	std::vector<std::string> tokens;
	std::size_t pos = 0;
	while (pos <= raw.size()) {
		auto next = raw.find('+', pos);
		if (next == std::string_view::npos) {
			next = raw.size();
		}
		std::string tok;
		for (auto i = pos; i < next; ++i) {
			const auto ch = static_cast<unsigned char>(raw[i]);
			if (!std::isspace(ch)) {
				tok.push_back(static_cast<char>(std::toupper(ch)));
			}
		}
		if (!tok.empty()) {
			tokens.push_back(std::move(tok));
		}
		if (next == raw.size()) {
			break;
		}
		pos = next + 1;
	}

	std::string keyName;
	for (const auto &tok : tokens) {
		if (tok == "CTRL" || tok == "CONTROL") {
			spec.ctrl = true;
		} else if (tok == "ALT") {
			spec.alt = true;
		} else if (tok == "SHIFT") {
			spec.shift = true;
		} else {
			if (!keyName.empty()) {
				return {}; // Multiple primary keys not allowed
			}
			keyName = tok;
		}
	}

	// Must have at least one modifier + one valid key
	if ((!spec.ctrl && !spec.alt && !spec.shift) || keyName.empty()) {
		return {};
	}

	if (keyName.size() == 1) {
		const auto ch = static_cast<unsigned char>(keyName[0]);
		if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) {
			spec.virtualKey = static_cast<uint32_t>(ch);
		} else {
			return {};
		}
	} else if (keyName[0] == 'F' && keyName.size() >= 2 && keyName.size() <= 3) {
		auto num = 0;
		for (std::size_t i = 1; i < keyName.size(); ++i) {
			if (!std::isdigit(static_cast<unsigned char>(keyName[i]))) {
				return {};
			}
			num = num * 10 + (keyName[i] - '0');
		}
		if (num < 1 || num > 12) {
			return {};
		}
		spec.virtualKey = static_cast<uint32_t>(0x70 + (num - 1)); // VK_F1..VK_F12
	} else {
		return {};
	}

	spec.winModifiers = kHotkeyModNoRepeat;
	if (spec.ctrl) {
		spec.winModifiers |= kHotkeyModControl;
		spec.canonicalName += "Ctrl+";
	}
	if (spec.alt) {
		spec.winModifiers |= kHotkeyModAlt;
		spec.canonicalName += "Alt+";
	}
	if (spec.shift) {
		spec.winModifiers |= kHotkeyModShift;
		spec.canonicalName += "Shift+";
	}
	spec.canonicalName += keyName;
	spec.valid = true;
	return spec;
}

struct BossKeyTriggerDecision {
	bool enterPanic = false;
	bool targetBlurLock = false;
	bool restoreManualBlur = false;
	bool targetGhostMode = false;
	bool hideWindowToTray = false;
	bool restoreWindowFromTray = false;
};

class BossKeyStateMachine final {
public:
	[[nodiscard]] bool isPanicActive() const noexcept {
		return _panicActive;
	}

	[[nodiscard]] BossKeyTriggerDecision onTrigger(
			BossKeyActionMode mode,
			bool currentManualBlur,
			bool currentGhostMode,
			bool currentWindowVisible) noexcept {
		if (!_panicActive) {
			_panicActive = true;
			_prePanicManualBlur = currentManualBlur;
			_prePanicGhostMode = currentGhostMode;
			_wasWindowVisible = currentWindowVisible;
			return BossKeyTriggerDecision{
				.enterPanic = true,
				.targetBlurLock = true,
				.restoreManualBlur = currentManualBlur,
				.targetGhostMode = true,
				.hideWindowToTray = (mode == BossKeyActionMode::PrivacyAndHideToTray),
				.restoreWindowFromTray = false,
			};
		}

		// Second press disarms panic and safely restores pre-panic state.
		_panicActive = false;
		return BossKeyTriggerDecision{
			.enterPanic = false,
			.targetBlurLock = false,
			.restoreManualBlur = _prePanicManualBlur,
			.targetGhostMode = _prePanicGhostMode,
			.hideWindowToTray = false,
			.restoreWindowFromTray = (mode == BossKeyActionMode::PrivacyAndHideToTray)
				&& _wasWindowVisible,
		};
	}

	void clearPanicExternally() noexcept {
		_panicActive = false;
	}

private:
	bool _panicActive = false;
	bool _prePanicManualBlur = false;
	bool _prePanicGhostMode = false;
	bool _wasWindowVisible = true;
};

} // namespace Ayu::PrivacyAutomation

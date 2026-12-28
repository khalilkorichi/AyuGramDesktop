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

inline constexpr int64_t kDefaultDeactivateHysteresisMs = 4500;

[[nodiscard]] inline std::string ToLowerAscii(std::string_view input) {
	std::string out;
	out.reserve(input.size());
	for (const auto ch : input) {
		out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
	}
	return out;
}

[[nodiscard]] inline std::string TrimAscii(std::string_view input) {
	std::size_t start = 0;
	while (start < input.size() && std::isspace(static_cast<unsigned char>(input[start]))) {
		++start;
	}
	std::size_t end = input.size();
	while (end > start && std::isspace(static_cast<unsigned char>(input[end - 1]))) {
		--end;
	}
	return std::string(input.substr(start, end - start));
}

[[nodiscard]] inline std::vector<std::string> DefaultWatchedScreenShareProcesses() {
	return {
		"obs64.exe",
		"obs32.exe",
		"discord.exe",
		"discordptb.exe",
		"discordcanary.exe",
		"zoom.exe",
		"ms-teams.exe",
		"teams.exe",
		"sharex.exe",
		"bandicam.exe",
		"xsplit.core.exe",
		"streamlabs obs.exe",
	};
}

[[nodiscard]] inline std::vector<std::string> ParseCustomProcessList(std::string_view raw) {
	std::vector<std::string> out;
	std::size_t pos = 0;
	while (pos <= raw.size()) {
		auto next = raw.find_first_of(",;\n\r", pos);
		if (next == std::string_view::npos) {
			next = raw.size();
		}
		auto item = ToLowerAscii(TrimAscii(raw.substr(pos, next - pos)));
		if (!item.empty()
			&& std::find(out.begin(), out.end(), item) == out.end()) {
			out.push_back(std::move(item));
		}
		if (next == raw.size()) {
			break;
		}
		pos = next + 1;
	}
	return out;
}

[[nodiscard]] inline std::string FriendlyProcessLabel(std::string_view lowerExe) {
	if (lowerExe.find("obs") != std::string_view::npos) {
		return (lowerExe.find("streamlabs") != std::string_view::npos) ? "Streamlabs" : "OBS";
	}
	if (lowerExe.find("discord") != std::string_view::npos) {
		return "Discord";
	}
	if (lowerExe.find("zoom") != std::string_view::npos) {
		return "Zoom";
	}
	if (lowerExe.find("teams") != std::string_view::npos) {
		return "Teams";
	}
	if (lowerExe.find("sharex") != std::string_view::npos) {
		return "ShareX";
	}
	if (lowerExe.find("bandicam") != std::string_view::npos) {
		return "Bandicam";
	}
	if (lowerExe.find("xsplit") != std::string_view::npos) {
		return "XSplit";
	}
	std::string name(lowerExe);
	if (name.size() > 4 && name.substr(name.size() - 4) == ".exe") {
		name.resize(name.size() - 4);
	}
	if (!name.empty() && static_cast<unsigned char>(name[0]) < 0x80u) {
		name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
	}
	if (name.size() > 16) {
		name.resize(16);
		while (!name.empty()
			&& (static_cast<unsigned char>(name.back()) & 0xC0u) == 0x80u) {
			name.pop_back();
		}
		if (!name.empty()
			&& (static_cast<unsigned char>(name.back()) & 0xC0u) == 0xC0u) {
			name.pop_back();
		}
	}
	return name;
}

[[nodiscard]] inline bool IsSelfAyuProcessName(std::string_view exeName) {
	const auto lower = ToLowerAscii(exeName);
	return lower.find("ayugram") != std::string::npos
		|| lower == "telegram.exe";
}

[[nodiscard]] inline std::string MatchWatchedProcess(
		std::string_view exeName,
		const std::vector<std::string> &watchedList) {
	if (exeName.empty() || watchedList.empty()) {
		return {};
	}
	const auto lower = ToLowerAscii(TrimAscii(exeName));
	if (lower.empty() || IsSelfAyuProcessName(lower)) {
		return {};
	}
	for (const auto &entry : watchedList) {
		if (!entry.empty() && lower == entry) {
			return FriendlyProcessLabel(lower);
		}
	}
	return {};
}

// Matches visible browser / meeting window titles for active screen sharing or meetings,
// strictly rejecting AyuGramUnified's own windows to prevent false positives.
[[nodiscard]] inline std::string MatchScreenShareWindowTitle(
		std::string_view windowTitle,
		std::string_view processExeName,
		bool isSelfProcess) {
	if (isSelfProcess || windowTitle.empty() || IsSelfAyuProcessName(processExeName)) {
		return {};
	}
	const auto lower = ToLowerAscii(windowTitle);
	if (lower.find("is sharing your screen") != std::string::npos
		|| lower.find("you are presenting") != std::string::npos
		|| lower.find("sharing your screen") != std::string::npos
		|| lower.find("screen sharing") != std::string::npos) {
		return "Screen Share";
	}
	if (lower.find("google meet") != std::string::npos
		|| lower.rfind("meet - ", 0) == 0) {
		return "Google Meet";
	}
	if (lower.find("microsoft teams") != std::string::npos) {
		return "Teams";
	}
	if (lower.find("zoom meeting") != std::string::npos) {
		return "Zoom";
	}
	return {};
}

// Wrap-safe 32-bit tick difference for Win32 GetTickCount() - LASTINPUTINFO::dwTime.
// Handles 49.7-day uint32_t rollover AND guards against 1ms tick skew (RDP/clock jitter)
// where lastInputTickMs can momentarily read ahead of nowTickMs.
[[nodiscard]] inline uint32_t ComputeIdleMs32(
		uint32_t nowTickMs,
		uint32_t lastInputTickMs) noexcept {
	const auto diff = static_cast<int32_t>(nowTickMs - lastInputTickMs);
	return (diff <= 0) ? 0u : static_cast<uint32_t>(diff);
}

struct AutoBlurProbeInput {
	bool screenShareEnabled = false;
	bool idleEnabled = false;
	int idleThresholdMinutes = 5;
	bool screenShareDetectedNow = false;
	std::string screenShareSourceNow;
	uint32_t idleMsNow = 0;
	int64_t monotonicNowMs = 0;
	int64_t deactivateHysteresisMs = kDefaultDeactivateHysteresisMs;
};

struct AutoBlurGuardOutcome {
	bool screenShareActive = false;
	std::string screenShareReason;
	bool idleActive = false;
	std::string idleReason;
};

class AutoBlurGuardStateMachine final {
public:
	[[nodiscard]] AutoBlurGuardOutcome evaluate(const AutoBlurProbeInput &in) {
		// 1. Screen Share detection with deactivation hysteresis to prevent flicker.
		if (!in.screenShareEnabled) {
			_screenShareActive = false;
			_screenShareReason.clear();
			_screenShareMissingSinceMs = 0;
		} else if (in.screenShareDetectedNow) {
			_screenShareActive = true;
			_screenShareReason = in.screenShareSourceNow.empty()
				? "Screen Share"
				: in.screenShareSourceNow;
			_screenShareMissingSinceMs = 0;
		} else if (_screenShareActive) {
			if (_screenShareMissingSinceMs <= 0) {
				_screenShareMissingSinceMs = in.monotonicNowMs;
			}
			const auto elapsedMissing = (in.monotonicNowMs >= _screenShareMissingSinceMs)
				? (in.monotonicNowMs - _screenShareMissingSinceMs)
				: in.deactivateHysteresisMs;
			if (elapsedMissing >= std::max<int64_t>(0, in.deactivateHysteresisMs)) {
				_screenShareActive = false;
				_screenShareReason.clear();
				_screenShareMissingSinceMs = 0;
			}
		}

		// 2. Idle threshold evaluation (immediate clear upon user input).
		if (!in.idleEnabled) {
			_idleActive = false;
			_idleReason.clear();
		} else {
			const auto clampedMin = std::clamp(in.idleThresholdMinutes, 1, 240);
			const auto thresholdMs = static_cast<uint64_t>(clampedMin) * 60000ULL;
			if (static_cast<uint64_t>(in.idleMsNow) >= thresholdMs) {
				_idleActive = true;
				_idleReason = "Idle > " + std::to_string(clampedMin) + "m";
			} else {
				_idleActive = false;
				_idleReason.clear();
			}
		}

		return AutoBlurGuardOutcome{
			.screenShareActive = _screenShareActive,
			.screenShareReason = _screenShareReason,
			.idleActive = _idleActive,
			.idleReason = _idleReason,
		};
	}

	void reset() {
		_screenShareActive = false;
		_screenShareReason.clear();
		_screenShareMissingSinceMs = 0;
		_idleActive = false;
		_idleReason.clear();
	}

private:
	bool _screenShareActive = false;
	std::string _screenShareReason;
	int64_t _screenShareMissingSinceMs = 0;
	bool _idleActive = false;
	std::string _idleReason;
};

} // namespace Ayu::PrivacyAutomation

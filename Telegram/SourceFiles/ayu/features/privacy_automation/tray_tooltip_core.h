// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

namespace Ayu::PrivacyAutomation {

// Win32 NOTIFYICONDATAW::szTip has a fixed buffer of 128 WCHARs (max 127 UTF-16 code units + NUL).
inline constexpr std::size_t kWin32MaxTrayTooltipUtf16 = 127;

struct TrayTooltipInput {
	int unreadCount = 0;
	bool ghostActive = false;
	bool effectiveBlur = false;
	bool manualBlur = false;
	bool autoBlurActive = false;
	bool bossKeyActive = false;
	std::string autoReason;
	bool arabicUi = false;
};

// Counts UTF-16 code units needed to represent a valid UTF-8 string.
[[nodiscard]] inline std::size_t CountUtf16CodeUnits(std::string_view utf8) noexcept {
	std::size_t units = 0;
	std::size_t i = 0;
	while (i < utf8.size()) {
		const auto b = static_cast<unsigned char>(utf8[i]);
		if (b < 0x80u) {
			units += 1;
			i += 1;
		} else if ((b & 0xE0u) == 0xC0u) {
			units += 1;
			i += 2;
		} else if ((b & 0xF0u) == 0xE0u) {
			units += 1;
			i += 3;
		} else if ((b & 0xF8u) == 0xF0u) {
			units += 2; // Surrogate pair in UTF-16
			i += 4;
		} else {
			units += 1;
			i += 1;
		}
	}
	return units;
}

// Truncates a UTF-8 string so its UTF-16 representation never exceeds maxUtf16 code units
// and never splits a multi-byte UTF-8 sequence.
[[nodiscard]] inline std::string TruncateUtf8ByUtf16Limit(
		std::string_view utf8,
		std::size_t maxUtf16) {
	if (CountUtf16CodeUnits(utf8) <= maxUtf16) {
		return std::string(utf8);
	}
	if (maxUtf16 == 0) {
		return {};
	}
	const auto budget = (maxUtf16 >= 2) ? (maxUtf16 - 1) : maxUtf16;
	std::size_t units = 0;
	std::size_t i = 0;
	std::size_t safeEnd = 0;
	while (i < utf8.size()) {
		const auto b = static_cast<unsigned char>(utf8[i]);
		std::size_t bytes = 1;
		std::size_t u16 = 1;
		if (b < 0x80u) {
			bytes = 1;
			u16 = 1;
		} else if ((b & 0xE0u) == 0xC0u) {
			bytes = 2;
			u16 = 1;
		} else if ((b & 0xF0u) == 0xE0u) {
			bytes = 3;
			u16 = 1;
		} else if ((b & 0xF8u) == 0xF0u) {
			bytes = 4;
			u16 = 2;
		}
		if (i + bytes > utf8.size()) {
			break;
		}
		if (units + u16 > budget) {
			break;
		}
		units += u16;
		i += bytes;
		safeEnd = i;
	}
	std::string out(utf8.substr(0, safeEnd));
	if (maxUtf16 >= 2) {
		out += "\xE2\x80\xA6"; // U+2026 '…' (1 UTF-16 unit)
	}
	return out;
}

[[nodiscard]] inline std::string FormatTrayTooltipUtf8(const TrayTooltipInput &in) {
	const auto unread = std::max(0, in.unreadCount);
	const auto reason = TruncateUtf8ByUtf16Limit(in.autoReason, 18);

	std::string out;
	if (in.arabicUi) {
		// Arabic compact tooltip (strictly <= 127 UTF-16 units)
		out = "AyuGramUnified\n";
		out += "\xD8\xBA\xD9\x8A\xD8\xB1 \xD9\x85\xD9\x82\xD8\xB1\xD9\x88\xD8\xA1: "; // غير مقروء: 
		out += std::to_string(unread);
		out += " | \xD8\xB4\xD8\xA8\xD8\xAD: "; // | شبح: 
		out += in.ghostActive
			? "\xD8\xAA\xD8\xB4\xD8\xBA\xD9\x8A\xD9\x84" // تشغيل
			: "\xD8\xA5\xD9\x8A\xD9\x82\xD8\xA7\xD9\x81"; // إيقاف
		out += "\n\xD8\xAA\xD8\xB6\xD8\xA8\xD9\x8A\xD8\xA8: "; // \nتضبيب: 
		if (!in.effectiveBlur) {
			out += "\xD8\xA5\xD9\x8A\xD9\x82\xD8\xA7\xD9\x81"; // إيقاف
		} else if (in.bossKeyActive) {
			out += "\xD8\xAA\xD8\xB4\xD8\xBA\xD9\x8A\xD9\x84 (\xD8\xB7\xD9\x88\xD8\xA7\xD8\xB1\xD8\xA6)"; // تشغيل (طوارئ)
		} else if (in.autoBlurActive) {
			out += "\xD8\xAA\xD8\xB4\xD8\xBA\xD9\x8A\xD9\x84 (\xD8\xAA\xD9\x84\xD9\x82\xD8\xA7\xD8\xA6\xD9\x8A"; // تشغيل (تلقائي
			if (!reason.empty()) {
				out += ": " + reason;
			}
			out += ")";
		} else {
			out += "\xD8\xAA\xD8\xB4\xD8\xBA\xD9\x8A\xD9\x84 (\xD9\x8A\xD8\xAF\xD9\x88\xD9\x8A)"; // تشغيل (يدوي)
		}
	} else {
		out = "AyuGramUnified\n";
		out += "Unread: " + std::to_string(unread);
		out += " | Ghost: ";
		out += in.ghostActive ? "ON" : "OFF";
		out += "\nBlur: ";
		if (!in.effectiveBlur) {
			out += "OFF";
		} else if (in.bossKeyActive) {
			out += "ON (Boss Key)";
		} else if (in.autoBlurActive) {
			out += "ON (Auto";
			if (!reason.empty()) {
				out += ": " + reason;
			}
			out += ")";
		} else {
			out += "ON (Manual)";
		}
	}

	return TruncateUtf8ByUtf16Limit(out, kWin32MaxTrayTooltipUtf16);
}

} // namespace Ayu::PrivacyAutomation

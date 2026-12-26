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

namespace Ayu::UnifiedHub {

enum class MediaPreviewKind : int {
	None = 0,
	Photo = 1,
	Video = 2,
	RoundVideo = 3,
	Voice = 4,
	Audio = 5,
	Document = 6,
	Sticker = 7,
	Gif = 8,
	Contact = 9,
	Location = 10,
	Poll = 11,
	Call = 12,
	Other = 13,
};

struct HubRowSortKey {
	bool pinned = false;
	int64_t lastDate = 0;
	int pinnedOrder = 0;
};

[[nodiscard]] inline std::string SanitizeSingleLineUtf8(
		std::string_view raw,
		std::size_t maxBytes = 160) {
	std::string out;
	out.reserve(std::min(raw.size(), maxBytes));
	auto prevSpace = true;
	for (const auto ch : raw) {
		const auto isWs = (ch == '\n' || ch == '\r' || ch == '\t' || ch == ' ');
		if (isWs) {
			if (!prevSpace) {
				out.push_back(' ');
				prevSpace = true;
			}
		} else {
			out.push_back(ch);
			prevSpace = false;
		}
		if (out.size() >= maxBytes) {
			break;
		}
	}
	while (!out.empty() && out.back() == ' ') {
		out.pop_back();
	}
	// UTF-8 safe boundary trim: walk back at most 3 continuation bytes to the lead byte,
	// and strip the trailing sequence ONLY if it is incomplete or invalid (never corrupts
	// exact-length multi-byte Arabic/Emoji strings or leaves orphaned lead bytes).
	if (!out.empty()) {
		auto i = out.size();
		auto contCount = std::size_t(0);
		while (i > 0
			&& contCount < 3
			&& (static_cast<unsigned char>(out[i - 1]) & 0xC0u) == 0x80u) {
			--i;
			++contCount;
		}
		if (i == 0) {
			out.clear();
		} else {
			const auto leadIdx = i - 1;
			const auto lead = static_cast<unsigned char>(out[leadIdx]);
			std::size_t expectedLen = 0;
			if (lead < 0x80u) {
				expectedLen = 1;
			} else if ((lead & 0xE0u) == 0xC0u) {
				expectedLen = 2;
			} else if ((lead & 0xF0u) == 0xE0u) {
				expectedLen = 3;
			} else if ((lead & 0xF8u) == 0xF0u) {
				expectedLen = 4;
			}
			const auto actualLen = out.size() - leadIdx;
			if (expectedLen == 0 || actualLen < expectedLen) {
				out.resize(leadIdx);
				while (!out.empty() && out.back() == ' ') {
					out.pop_back();
				}
			}
		}
	}
	return out;
}

[[nodiscard]] inline std::string MediaKindLabel(
		MediaPreviewKind kind,
		bool arabicUi) {
	switch (kind) {
	case MediaPreviewKind::Photo:
		return arabicUi ? "\xF0\x9F\x93\xB7 \xD8\xB5\xD9\x88\xD8\xB1\xD8\xA9" : "\xF0\x9F\x93\xB7 Photo";
	case MediaPreviewKind::Video:
		return arabicUi ? "\xF0\x9F\x8E\xAC \xD9\x81\xD9\x8A\xD8\xAF\xD9\x8A\xD9\x88" : "\xF0\x9F\x8E\xAC Video";
	case MediaPreviewKind::RoundVideo:
		return arabicUi ? "\xF0\x9F\x8E\xA5 \xD8\xB1\xD8\xB3\xD8\xA7\xD9\x84\xD8\xA9 \xD9\x81\xD9\x8A\xD8\xAF\xD9\x8A\xD9\x88" : "\xF0\x9F\x8E\xA5 Video message";
	case MediaPreviewKind::Voice:
		return arabicUi ? "\xF0\x9F\x8E\xA4 \xD8\xB1\xD8\xB3\xD8\xA7\xD9\x84\xD8\xA9 \xD8\xB5\xD9\x88\xD8\xAA\xD9\x8A\xD8\xA9" : "\xF0\x9F\x8E\xA4 Voice message";
	case MediaPreviewKind::Audio:
		return arabicUi ? "\xF0\x9F\x8E\xB5 \xD9\x85\xD9\x84\xD9\x81 \xD8\xB5\xD9\x88\xD8\xAA\xD9\x8A" : "\xF0\x9F\x8E\xB5 Audio";
	case MediaPreviewKind::Document:
		return arabicUi ? "\xF0\x9F\x93\x84 \xD9\x85\xD9\x84\xD9\x81" : "\xF0\x9F\x93\x84 File";
	case MediaPreviewKind::Sticker:
		return arabicUi ? "\xF0\x9F\x8E\xAD \xD9\x85\xD9\x84\xD8\xB5\xD9\x82" : "\xF0\x9F\x8E\xAD Sticker";
	case MediaPreviewKind::Gif:
		return "GIF";
	case MediaPreviewKind::Contact:
		return arabicUi ? "\xF0\x9F\x91\xA4 \xD8\xAC\xD9\x87\xD8\xA9 \xD8\xA7\xD8\xAA\xD8\xB5\xD8\xA7\xD9\x84" : "\xF0\x9F\x91\xA4 Contact";
	case MediaPreviewKind::Location:
		return arabicUi ? "\xF0\x9F\x93\x8D \xD9\x85\xD9\x88\xD9\x82\xD8\xB9" : "\xF0\x9F\x93\x8D Location";
	case MediaPreviewKind::Poll:
		return arabicUi ? "\xF0\x9F\x93\x8A \xD8\xA7\xD8\xB3\xD8\xAA\xD8\xB7\xD9\x84\xD8\xA7\xD8\xB9" : "\xF0\x9F\x93\x8A Poll";
	case MediaPreviewKind::Call:
		return arabicUi ? "\xF0\x9F\x93\x9E \xD9\x85\xD9\x83\xD8\xA7\xD9\x84\xD9\x85\xD8\xA9" : "\xF0\x9F\x93\x9E Call";
	case MediaPreviewKind::Other:
		return arabicUi ? "\xF0\x9F\x93\x8E \xD9\x88\xD8\xB3\xD8\xA7\xD8\xA6\xD8\xB7" : "\xF0\x9F\x93\x8E Media";
	case MediaPreviewKind::None:
	default:
		return {};
	}
}

// Formats a crisp single-line preview for Unified Hub rows (with "You: " / "أنت: " for outgoing
// and clear media fallback labels when caption/text is empty).
[[nodiscard]] inline std::string FormatHubMessagePreview(
		bool isOutgoing,
		std::string_view rawText,
		MediaPreviewKind media,
		bool arabicUi) {
	const auto cleanText = SanitizeSingleLineUtf8(rawText, 140);
	const auto isolatedText = cleanText.empty()
		? std::string()
		: (std::string("\xE2\x81\xA8") + cleanText + "\xE2\x81\xA9"); // U+2068..U+2069 BiDi FSI
	const auto mediaLbl = MediaKindLabel(media, arabicUi);

	std::string body;
	if (!mediaLbl.empty() && !isolatedText.empty()) {
		body = mediaLbl + " · " + isolatedText;
	} else if (!isolatedText.empty()) {
		body = isolatedText;
	} else {
		body = mediaLbl;
	}
	if (body.empty()) {
		return {};
	}
	if (isOutgoing) {
		const std::string prefix = arabicUi
			? "\xD8\xA3\xD9\x86\xD8\xAA: " // أنت: 
			: "You: ";
		return prefix + body;
	}
	return body;
}

[[nodiscard]] inline bool CompareHubRows(
		const HubRowSortKey &a,
		const HubRowSortKey &b,
		bool sortNewestFirst) noexcept {
	if (a.pinned != b.pinned) {
		return a.pinned > b.pinned;
	}
	if (sortNewestFirst && a.lastDate != b.lastDate) {
		return a.lastDate > b.lastDate;
	}
	return a.pinnedOrder < b.pinnedOrder;
}

// Returns true when an instant in-memory preview snapshot from newItemAdded is fresher than
// (or matches when History has no chatListMessage yet) History's lastDate.
// In the same Unix second, if both carry server MsgIds, strictly prefers the higher server MsgId.
[[nodiscard]] inline bool ShouldPreferInstantPreview(
		int64_t cachedDate,
		int64_t historyDate,
		bool hasHistoryPreview,
		int64_t cachedMsgId = 0,
		bool cachedIsServerMsgId = false,
		int64_t historyMsgId = 0,
		bool historyIsServerMsgId = false) noexcept {
	if (cachedDate <= 0) {
		return false;
	}
	if (!hasHistoryPreview) {
		return true;
	}
	if (cachedDate > historyDate) {
		return true;
	}
	if (cachedDate < historyDate) {
		return false;
	}
	if (cachedIsServerMsgId && historyIsServerMsgId && historyMsgId > cachedMsgId) {
		return false;
	}
	return true;
}

} // namespace Ayu::UnifiedHub

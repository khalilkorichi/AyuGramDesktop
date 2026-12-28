// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

namespace Ayu::UnifiedSuiteBento {

enum class BentoTileId : uint8_t {
	AccountHealth = 0,
	ActivityLog = 1,
	BulkDm = 2,
	SearchPlus = 3,
	QuickReplies = 4,
	StayOnline = 5,
	BlurNotifications = 6,
	Settings = 7,
};

enum class BentoAccent : uint8_t {
	Neutral,
	Green,
	Amber,
	Red,
	Blue,
	Purple,
};

struct BentoHealthSummary {
	int totalAccounts = 0;
	int clean = 0;
	int underReview = 0;
	int tempLimited = 0;
	int restricted = 0;
};

struct BentoHealthDisplay {
	std::string badge;
	std::string subtitleEn;
	std::string subtitleAr;
	BentoAccent accent = BentoAccent::Neutral;
};

[[nodiscard]] inline BentoHealthDisplay FormatBentoHealthDisplay(
		const BentoHealthSummary &s) {
	BentoHealthDisplay out;
	if (s.totalAccounts <= 0) {
		out.badge = "0";
		out.subtitleEn = "No accounts connected";
		out.subtitleAr = "\xD9\x84\xD8\xA7 \xD8\xAA\xD9\x88\xD8\xAC\xD8\xAF \xD8\xAD\xD8\xB3\xD8\xA7\xD8\xA8\xD8\xA7\xD8\xAA";
		out.accent = BentoAccent::Neutral;
		return out;
	}
	const auto limitedTotal = s.tempLimited + s.restricted;
	if (limitedTotal > 0) {
		out.badge = std::to_string(limitedTotal) + " !";
		out.accent = (s.restricted > 0) ? BentoAccent::Red : BentoAccent::Amber;
		out.subtitleEn = std::to_string(limitedTotal) + " limited · "
			+ std::to_string(s.clean) + " clean";
		out.subtitleAr = std::to_string(limitedTotal)
			+ " \xD9\x85\xD9\x82\xD9\x8A\xD9\x91\xD8\xAF \xC2\xB7 "
			+ std::to_string(s.clean)
			+ " \xD8\xB3\xD9\x84\xD9\x8A\xD9\x85";
		return out;
	}
	if (s.underReview > 0) {
		out.badge = std::to_string(s.underReview) + " \xE2\x8F\xB3";
		out.accent = BentoAccent::Blue;
		out.subtitleEn = std::to_string(s.underReview) + " under review";
		out.subtitleAr = std::to_string(s.underReview)
			+ " \xD9\x82\xD9\x8A\xD8\xAF \xD8\xA7\xD9\x84\xD9\x85\xD8\xB1\xD8\xA7\xD8\xAC\xD8\xB9\xD8\xA9";
		return out;
	}
	if (s.clean > 0) {
		out.badge = std::to_string(s.clean) + "/" + std::to_string(s.totalAccounts) + " \xE2\x9C\x93";
		out.accent = BentoAccent::Green;
		out.subtitleEn = "All checked accounts clean";
		out.subtitleAr = "\xD8\xAC\xD9\x85\xD9\x8A\xD8\xB9 \xD8\xA7\xD9\x84\xD8\xAD\xD8\xB3\xD8\xA7\xD8\xA8\xD8\xA7\xD8\xAA \xD8\xB3\xD9\x84\xD9\x8A\xD9\x85\xD8\xA9";
		return out;
	}
	out.badge = std::to_string(s.totalAccounts);
	out.accent = BentoAccent::Neutral;
	out.subtitleEn = "Tap to inspect @SpamBot status";
	out.subtitleAr = "\xD8\xA7\xD9\x86\xD9\x82\xD8\xB1 \xD9\x84\xD9\x81\xD8\xAD\xD8\xB5 \xD8\xAD\xD8\xA7\xD9\x84\xD8\xA9 @SpamBot";
	return out;
}

[[nodiscard]] inline std::string FormatBentoBulkBadge(
		int sent,
		int total,
		bool running,
		bool paused,
		bool floodWait,
		int sentToday) {
	if (total > 0 && (running || floodWait)) {
		return (floodWait ? std::string("\xE2\x8F\xB3 ") : std::string())
			+ std::to_string(sent) + "/" + std::to_string(total);
	}
	if (total > 0 && paused) {
		return "\xE2\x8F\xB8 " + std::to_string(sent) + "/" + std::to_string(total);
	}
	if (sentToday > 0) {
		return std::to_string(sentToday) + " / 24h";
	}
	return "Ready";
}

struct BentoRect {
	int x = 0;
	int y = 0;
	int w = 0;
	int h = 0;
};

struct BentoGridLayout {
	std::array<BentoRect, 8> tiles{};
	int totalHeight = 0;
};

[[nodiscard]] inline BentoGridLayout ComputeBentoGridLayout(
		int contentWidth,
		int padX = 16,
		int padTop = 12,
		int padBottom = 16,
		int gap = 10) {
	BentoGridLayout out;
	const auto usableW = std::max(240, contentWidth - padX * 2);
	auto y = padTop;

	// Row 1: 2 Hero KPI tiles (h = 96)
	constexpr auto kRow1H = 96;
	const auto halfLeftW = (usableW - gap) / 2;
	const auto halfRightW = usableW - gap - halfLeftW;
	out.tiles[size_t(BentoTileId::AccountHealth)] = { padX, y, halfLeftW, kRow1H };
	out.tiles[size_t(BentoTileId::ActivityLog)] = { padX + halfLeftW + gap, y, halfRightW, kRow1H };
	y += kRow1H + gap;

	// Row 2: 3 Action tiles (h = 86)
	constexpr auto kRow2H = 86;
	const auto thirdW = (usableW - gap * 2) / 3;
	const auto thirdLastW = usableW - gap * 2 - thirdW * 2;
	out.tiles[size_t(BentoTileId::BulkDm)] = { padX, y, thirdW, kRow2H };
	out.tiles[size_t(BentoTileId::SearchPlus)] = { padX + thirdW + gap, y, thirdW, kRow2H };
	out.tiles[size_t(BentoTileId::QuickReplies)] = { padX + (thirdW + gap) * 2, y, thirdLastW, kRow2H };
	y += kRow2H + gap;

	// Row 3: 2 Interactive Toggle tiles (h = 64)
	constexpr auto kRow3H = 64;
	out.tiles[size_t(BentoTileId::StayOnline)] = { padX, y, halfLeftW, kRow3H };
	out.tiles[size_t(BentoTileId::BlurNotifications)] = { padX + halfLeftW + gap, y, halfRightW, kRow3H };
	y += kRow3H + gap;

	// Row 4: Full-width Utility bar (h = 54)
	constexpr auto kRow4H = 54;
	out.tiles[size_t(BentoTileId::Settings)] = { padX, y, usableW, kRow4H };
	y += kRow4H + padBottom;

	out.totalHeight = y;
	return out;
}

} // namespace Ayu::UnifiedSuiteBento

// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Ayu::AvatarRecencyRing {

enum class RingBucket : int {
	None = 0,
	OnlineNow = 1,
	VeryRecent = 2,      // < 15 minutes
	ShortOffline = 3,    // 15 minutes – 2 hours
	MediumOffline = 4,   // 2 hours – 24 hours
	LongOffline = 5,     // 24 hours – 7 days
	VeryLongOffline = 6, // > 7 days
	HiddenStatus = 7,    // Last seen hidden / unknown (optional muted gray)
};

struct RingConfig {
	bool enabled = true;
	bool showForHiddenStatus = false;
	bool smoothGradient = true;
	int64_t veryRecentMaxSec = 15 * 60;          // 15 minutes
	int64_t shortOfflineMaxSec = 2 * 3600;       // 2 hours
	int64_t mediumOfflineMaxSec = 24 * 3600;     // 24 hours
	int64_t veryLongOfflineSec = 7 * 86400;      // 7 days
	float strokeWidth = 2.0f;
};

struct RingInput {
	bool isUser = false;
	bool isBot = false;
	bool isSelf = false;
	bool isDeleted = false;
	bool isSupport = false;
	bool isHidden = false;
	bool isOnline = false;
	int64_t wasOnlineSec = 0;
	int64_t nowSec = 0;
};

struct RingVisualState {
	bool visible = false;
	uint32_t argbColor = 0;
	float strokeWidth = 0.0f;
	RingBucket bucket = RingBucket::None;
};

namespace Detail {

inline constexpr uint32_t kColorOnline          = 0xFF22C55E; // Vivid Green
inline constexpr uint32_t kColorVeryRecent      = 0xFF84CC16; // Lime / Yellow-Green
inline constexpr uint32_t kColorShortOffline    = 0xFFF59E0B; // Amber / Yellow
inline constexpr uint32_t kColorMediumOffline   = 0xFFF97316; // Orange
inline constexpr uint32_t kColorLongOffline     = 0xFFEF4444; // Red
inline constexpr uint32_t kColorVeryLongOffline = 0xFFDC2626; // Deep Red
inline constexpr uint32_t kColorHiddenMuted     = 0x8C94A3B8; // Muted Slate (55% alpha)

[[nodiscard]] inline uint32_t LerpArgb(uint32_t a, uint32_t b, double t) noexcept {
	const auto clamped = std::clamp(t, 0.0, 1.0);
	const auto lerpCh = [clamped](uint32_t c1, uint32_t c2) noexcept -> uint32_t {
		const auto v = static_cast<double>(c1)
			+ (static_cast<double>(c2) - static_cast<double>(c1)) * clamped;
		return static_cast<uint32_t>(std::clamp(static_cast<int>(std::lround(v)), 0, 255));
	};
	const auto aa = lerpCh((a >> 24) & 0xFFu, (b >> 24) & 0xFFu);
	const auto rr = lerpCh((a >> 16) & 0xFFu, (b >> 16) & 0xFFu);
	const auto gg = lerpCh((a >> 8) & 0xFFu, (b >> 8) & 0xFFu);
	const auto bb = lerpCh(a & 0xFFu, b & 0xFFu);
	return (aa << 24) | (rr << 16) | (gg << 8) | bb;
}

} // namespace Detail

// Strictly O(1), zero-allocation pure computation of avatar recency ring color & visibility.
// Never classifies hidden-status users as online or offline; never draws on bots/self/deleted/support/groups.
[[nodiscard]] inline RingVisualState ComputeRingState(
		const RingInput &in,
		const RingConfig &cfg = RingConfig{}) noexcept {
	if (!cfg.enabled) {
		return {};
	}
	if (!in.isUser || in.isBot || in.isSelf || in.isDeleted || in.isSupport) {
		return {};
	}

	const auto width = std::clamp(cfg.strokeWidth, 1.0f, 3.5f);

	// Hidden status strictly protected: never fabricate online or offline recency.
	if (in.isHidden) {
		if (!cfg.showForHiddenStatus) {
			return {};
		}
		return RingVisualState{
			.visible = true,
			.argbColor = Detail::kColorHiddenMuted,
			.strokeWidth = width,
			.bucket = RingBucket::HiddenStatus,
		};
	}

	// Strictly verified server online status (!isHidden && isOnline)
	if (in.isOnline) {
		return RingVisualState{
			.visible = true,
			.argbColor = Detail::kColorOnline,
			.strokeWidth = width,
			.bucket = RingBucket::OnlineNow,
		};
	}

	// Missing or invalid last-seen timestamp -> treat conservatively like hidden
	if (in.wasOnlineSec <= 0 || in.nowSec <= 0) {
		if (!cfg.showForHiddenStatus) {
			return {};
		}
		return RingVisualState{
			.visible = true,
			.argbColor = Detail::kColorHiddenMuted,
			.strokeWidth = width,
			.bucket = RingBucket::HiddenStatus,
		};
	}

	const auto elapsed = std::max<int64_t>(0, in.nowSec - in.wasOnlineSec);
	const auto t1 = std::max<int64_t>(60, cfg.veryRecentMaxSec);
	const auto t2 = std::max<int64_t>(t1 + 60, cfg.shortOfflineMaxSec);
	const auto t3 = std::max<int64_t>(t2 + 60, cfg.mediumOfflineMaxSec);
	const auto t4 = std::max<int64_t>(t3 + 60, cfg.veryLongOfflineSec);

	if (elapsed < t1) {
		const auto color = cfg.smoothGradient
			? Detail::LerpArgb(
				Detail::kColorVeryRecent,
				Detail::kColorShortOffline,
				static_cast<double>(elapsed) / static_cast<double>(t1))
			: Detail::kColorVeryRecent;
		return RingVisualState{
			.visible = true,
			.argbColor = color,
			.strokeWidth = width,
			.bucket = RingBucket::VeryRecent,
		};
	}

	if (elapsed < t2) {
		const auto color = cfg.smoothGradient
			? Detail::LerpArgb(
				Detail::kColorShortOffline,
				Detail::kColorMediumOffline,
				static_cast<double>(elapsed - t1) / static_cast<double>(t2 - t1))
			: Detail::kColorShortOffline;
		return RingVisualState{
			.visible = true,
			.argbColor = color,
			.strokeWidth = width,
			.bucket = RingBucket::ShortOffline,
		};
	}

	if (elapsed < t3) {
		const auto color = cfg.smoothGradient
			? Detail::LerpArgb(
				Detail::kColorMediumOffline,
				Detail::kColorLongOffline,
				static_cast<double>(elapsed - t2) / static_cast<double>(t3 - t2))
			: Detail::kColorMediumOffline;
		return RingVisualState{
			.visible = true,
			.argbColor = color,
			.strokeWidth = width,
			.bucket = RingBucket::MediumOffline,
		};
	}

	if (elapsed < t4) {
		const auto color = cfg.smoothGradient
			? Detail::LerpArgb(
				Detail::kColorLongOffline,
				Detail::kColorVeryLongOffline,
				static_cast<double>(elapsed - t3) / static_cast<double>(t4 - t3))
			: Detail::kColorLongOffline;
		return RingVisualState{
			.visible = true,
			.argbColor = color,
			.strokeWidth = width,
			.bucket = RingBucket::LongOffline,
		};
	}

	return RingVisualState{
		.visible = true,
		.argbColor = Detail::kColorVeryLongOffline,
		.strokeWidth = width,
		.bucket = RingBucket::VeryLongOffline,
	};
}

} // namespace Ayu::AvatarRecencyRing

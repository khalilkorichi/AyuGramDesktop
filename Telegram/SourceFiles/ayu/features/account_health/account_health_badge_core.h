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

namespace Ayu::AccountHealth {

// 4-State Semantic Account Health Badge System (+ Checking / Unknown fallbacks).
enum class SemanticBadgeState : int {
	Unknown = 0,
	Clean = 1,       // #22C55E (Green)
	UnderReview = 2, // #3B82F6 (Blue) — active appeal or submitted & awaiting Telegram review
	TempLimited = 3, // #F59E0B (Amber)
	Restricted = 4,  // #EF4444 (Red) — permanent limit or PEER_FLOOD Auto-Freeze
	Checking = 5,    // #3B82F6 (Blue) — live @SpamBot check in progress
};

inline constexpr uint32_t kBadgeColorClean       = 0xFF22C55Eu;
inline constexpr uint32_t kBadgeColorUnderReview = 0xFF3B82F6u;
inline constexpr uint32_t kBadgeColorTempLimited = 0xFFF59E0Bu;
inline constexpr uint32_t kBadgeColorRestricted  = 0xFFEF4444u;
inline constexpr uint32_t kBadgeColorUnknown     = 0xFF64748Bu;

// Raw SpamStatus values mirror spambot_checker.h:
// 0=Unknown, 1=Checking, 2=Clean, 3=LimitedTemp, 4=LimitedPermanent, 5=Error
struct BadgeResolutionInput {
	int spamStatusRaw = 0;
	int64_t checkedAtSec = 0;
	bool appealActive = false;
	bool underReviewPersisted = false;
	int64_t appealSubmittedAtSec = 0;
	bool peerFloodFlag = false;
	bool isFrozen = false;
	int64_t nowSec = 0;
};

struct SemanticBadgeResult {
	SemanticBadgeState state = SemanticBadgeState::Unknown;
	uint32_t argbColor = kBadgeColorUnknown;
	bool isActivelyAppealing = false;
	bool isCheckError = false;
	int64_t elapsedSinceAppealSec = 0;
};

// Grace window after appeal submission before a subsequent limited @SpamBot check
// automatically clears the persisted "Under Review" flag.
inline constexpr int64_t kUnderReviewClearGraceSec = 60;

// Determines whether a persisted Under Review flag should be automatically cleared
// when a fresh @SpamBot check result arrives.
[[nodiscard]] inline bool ShouldClearUnderReviewOnSpamCheck(
		bool underReviewPersisted,
		int64_t appealSubmittedAtSec,
		int newSpamStatusRaw,
		int64_t checkCompletedAtSec) noexcept {
	if (!underReviewPersisted) {
		return false;
	}
	// Fresh Clean response (completed at/after appeal submission) clears Under Review immediately.
	// Pre-appeal stale Clean DB caches must NEVER mask a newly submitted appeal.
	if (newSpamStatusRaw == 2) {
		return (appealSubmittedAtSec <= 0)
			|| (checkCompletedAtSec >= appealSubmittedAtSec);
	}
	// A fresh restriction response well after submission clears Under Review so user sees real limit.
	if (newSpamStatusRaw == 3 || newSpamStatusRaw == 4) {
		return (appealSubmittedAtSec <= 0)
			|| (checkCompletedAtSec > (appealSubmittedAtSec + kUnderReviewClearGraceSec));
	}
	return false;
}

[[nodiscard]] inline SemanticBadgeResult ResolveSemanticBadge(
		const BadgeResolutionInput &in) noexcept {
	SemanticBadgeResult out;

	// 1. Live @SpamBot check currently running
	if (in.spamStatusRaw == 1) {
		out.state = SemanticBadgeState::Checking;
		out.argbColor = kBadgeColorUnderReview;
		return out;
	}

	// 2. Active Guided Appeal currently running in state machine
	if (in.appealActive) {
		out.state = SemanticBadgeState::UnderReview;
		out.argbColor = kBadgeColorUnderReview;
		out.isActivelyAppealing = true;
		out.elapsedSinceAppealSec = (in.appealSubmittedAtSec > 0 && in.nowSec > in.appealSubmittedAtSec)
			? (in.nowSec - in.appealSubmittedAtSec)
			: 0;
		return out;
	}

	// 3. Persisted Under Review (appeal submitted, waiting for Telegram reviewer decision)
	const auto stillUnderReview = in.underReviewPersisted
		&& !ShouldClearUnderReviewOnSpamCheck(
			in.underReviewPersisted,
			in.appealSubmittedAtSec,
			in.spamStatusRaw,
			in.checkedAtSec);
	if (stillUnderReview) {
		out.state = SemanticBadgeState::UnderReview;
		out.argbColor = kBadgeColorUnderReview;
		out.isActivelyAppealing = false;
		out.elapsedSinceAppealSec = (in.appealSubmittedAtSec > 0 && in.nowSec > in.appealSubmittedAtSec)
			? (in.nowSec - in.appealSubmittedAtSec)
			: 0;
		return out;
	}

	// 4. Severe restriction / permanent limit / PEER_FLOOD Auto-Freeze
	if (in.isFrozen || in.spamStatusRaw == 4) {
		out.state = SemanticBadgeState::Restricted;
		out.argbColor = kBadgeColorRestricted;
		return out;
	}

	// 5. Temporary limitation or local PEER_FLOOD flag
	if (in.spamStatusRaw == 3 || in.peerFloodFlag) {
		out.state = SemanticBadgeState::TempLimited;
		out.argbColor = kBadgeColorTempLimited;
		return out;
	}

	// 6. Clean / Free
	if (in.spamStatusRaw == 2) {
		out.state = SemanticBadgeState::Clean;
		out.argbColor = kBadgeColorClean;
		return out;
	}

	// 7. Unknown / Error
	out.state = SemanticBadgeState::Unknown;
	out.isCheckError = (in.spamStatusRaw == 5);
	out.argbColor = out.isCheckError ? kBadgeColorRestricted : kBadgeColorUnknown;
	return out;
}

[[nodiscard]] inline std::string FormatAppealElapsedEn(int64_t elapsedSec) {
	if (elapsedSec < 60) {
		return "just now";
	}
	if (elapsedSec < 3600) {
		return std::to_string(elapsedSec / 60) + "m ago";
	}
	if (elapsedSec < 86400) {
		return std::to_string(elapsedSec / 3600) + "h ago";
	}
	return std::to_string(elapsedSec / 86400) + "d ago";
}

[[nodiscard]] inline std::string FormatAppealElapsedAr(int64_t elapsedSec) {
	if (elapsedSec < 60) {
		return "\xD8\xA7\xD9\x84\xD8\xA2\xD9\x86"; // الآن
	}
	if (elapsedSec < 3600) {
		return "\xD9\x85\xD9\x86\xD8\xB0 " + std::to_string(elapsedSec / 60) + "\xD8\xAF"; // منذ Xد
	}
	if (elapsedSec < 86400) {
		return "\xD9\x85\xD9\x86\xD8\xB0 " + std::to_string(elapsedSec / 3600) + "\xD8\xB3"; // منذ Xس
	}
	return "\xD9\x85\xD9\x86\xD8\xB0 " + std::to_string(elapsedSec / 86400) + "\xD9\x8A"; // منذ Xي
}

} // namespace Ayu::AccountHealth

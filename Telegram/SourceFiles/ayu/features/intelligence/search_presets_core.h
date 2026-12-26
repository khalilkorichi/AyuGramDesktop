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
#include <unordered_set>
#include <vector>

namespace Ayu::Intelligence {

inline constexpr std::size_t kMaxSavedSearchPresets = 30;
inline constexpr std::size_t kMaxPresetLabelLen = 40;
inline constexpr std::size_t kMaxPresetQueryLen = 256;

struct SearchPresetCore {
	std::string id;
	std::string label;
	std::string query;
};

struct OnlineBulkCandidateCore {
	uint64_t userId = 0;
	std::string displayName;
	std::string firstName;
	std::string username;
	bool isBot = false;
	bool isSelf = false;
	bool isDeleted = false;
	bool isHidden = false;
	bool isOnline = false;
};

[[nodiscard]] inline std::string TrimPresetText(std::string_view sv) {
	std::size_t start = 0;
	while (start < sv.size()
		&& (sv[start] == ' ' || sv[start] == '\t' || sv[start] == '\r' || sv[start] == '\n')) {
		++start;
	}
	std::size_t end = sv.size();
	while (end > start
		&& (sv[end - 1] == ' ' || sv[end - 1] == '\t' || sv[end - 1] == '\r' || sv[end - 1] == '\n')) {
		--end;
	}
	return std::string(sv.substr(start, end - start));
}

[[nodiscard]] inline std::string LowerAsciiCopy(std::string_view sv) {
	std::string out(sv);
	for (auto &ch : out) {
		const auto u = static_cast<unsigned char>(ch);
		if (u >= 'A' && u <= 'Z') {
			ch = static_cast<char>(u - 'A' + 'a');
		}
	}
	return out;
}

[[nodiscard]] inline std::string MakePresetId(std::string_view query, uint64_t salt = 0) {
	// FNV-1a 64-bit hash for deterministic collision-resistant preset IDs
	uint64_t hash = 14695981039346656037ULL ^ salt;
	for (const auto ch : query) {
		hash ^= static_cast<uint64_t>(static_cast<unsigned char>(ch));
		hash *= 1099511628211ULL;
	}
	static constexpr char kHex[] = "0123456789abcdef";
	std::string out = "p_";
	out.reserve(18);
	for (int shift = 60; shift >= 0; shift -= 4) {
		out.push_back(kHex[(hash >> shift) & 0xFULL]);
	}
	return out;
}

// Truncates UTF-8 string cleanly at codepoint boundaries (never splits Arabic/Emoji bytes).
[[nodiscard]] inline std::string TruncateUtf8Safe(std::string_view sv, std::size_t maxBytes) {
	if (sv.size() <= maxBytes) {
		return std::string(sv);
	}
	std::size_t n = maxBytes;
	while (n > 0 && (static_cast<unsigned char>(sv[n]) & 0xC0u) == 0x80u) {
		--n;
	}
	return std::string(sv.substr(0, n));
}

// Adds or updates a preset (deduplicates by case-insensitive query).
// Returns false if query is empty or preset cap is reached on a new insertion.
[[nodiscard]] inline bool AddOrUpdateSearchPreset(
		std::vector<SearchPresetCore> &presets,
		std::string_view rawLabel,
		std::string_view rawQuery) {
	auto query = TrimPresetText(rawQuery);
	if (query.empty()) {
		return false;
	}
	if (query.size() > kMaxPresetQueryLen) {
		query = TruncateUtf8Safe(query, kMaxPresetQueryLen);
	}
	auto label = TrimPresetText(rawLabel);
	if (label.empty()) {
		label = (query.size() <= 24) ? query : (TruncateUtf8Safe(query, 21) + "...");
	} else if (label.size() > kMaxPresetLabelLen) {
		label = TruncateUtf8Safe(label, kMaxPresetLabelLen);
	}

	const auto normQuery = LowerAsciiCopy(query);
	for (auto &existing : presets) {
		if (LowerAsciiCopy(existing.query) == normQuery) {
			existing.label = label;
			existing.query = query;
			if (existing.id.empty()) {
				existing.id = MakePresetId(normQuery);
			}
			return true;
		}
	}

	if (presets.size() >= kMaxSavedSearchPresets) {
		return false;
	}
	SearchPresetCore item;
	item.id = MakePresetId(normQuery);
	item.label = std::move(label);
	item.query = std::move(query);
	presets.push_back(std::move(item));
	return true;
}

[[nodiscard]] inline bool RemoveSearchPresetById(
		std::vector<SearchPresetCore> &presets,
		std::string_view id) {
	const auto before = presets.size();
	presets.erase(
		std::remove_if(presets.begin(), presets.end(), [id](const SearchPresetCore &p) {
			return p.id == id;
		}),
		presets.end());
	return presets.size() != before;
}

// Filters and deduplicates Online Now candidates for Bulk DM handoff.
// Strictly enforces !isHidden && isOnline and excludes bots, self, and deleted users.
[[nodiscard]] inline std::vector<OnlineBulkCandidateCore> FilterOnlineBulkCandidates(
		const std::vector<OnlineBulkCandidateCore> &input,
		std::size_t maxCap = 200) {
	std::vector<OnlineBulkCandidateCore> out;
	std::unordered_set<uint64_t> seen;
	const auto cap = std::max<std::size_t>(1, maxCap);
	out.reserve(std::min(input.size(), cap));

	for (const auto &cand : input) {
		if (out.size() >= cap) {
			break;
		}
		if (cand.userId == 0
			|| cand.isBot
			|| cand.isSelf
			|| cand.isDeleted
			|| cand.isHidden
			|| !cand.isOnline) {
			continue;
		}
		if (!seen.insert(cand.userId).second) {
			continue;
		}
		out.push_back(cand);
	}
	return out;
}

} // namespace Ayu::Intelligence

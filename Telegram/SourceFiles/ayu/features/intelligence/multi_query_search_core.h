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
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Ayu::Intelligence {

struct HighlightSpan {
	std::size_t start = 0;
	std::size_t length = 0;

	bool operator==(const HighlightSpan &o) const {
		return start == o.start && length == o.length;
	}
};

enum class DirectLookupKind {
	None,
	NumericId,
	PhoneNumber,
	Username,
	InviteHash,
};

struct DirectLookupTarget {
	DirectLookupKind kind = DirectLookupKind::None;
	std::string value;
	uint64_t numericId = 0;
};

namespace detail {

[[nodiscard]] inline std::string TrimCopy(std::string s) {
	while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
		s.erase(s.begin());
	}
	while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
		s.pop_back();
	}
	return s;
}

[[nodiscard]] inline std::string LowerAsciiCopy(std::string s) {
	for (auto &c : s) {
		if (c >= 'A' && c <= 'Z') {
			c = static_cast<char>(c - 'A' + 'a');
		}
	}
	return s;
}

[[nodiscard]] inline bool IsAllDigits(const std::string &s) {
	if (s.empty()) {
		return false;
	}
	for (const auto c : s) {
		if (c < '0' || c > '9') {
			return false;
		}
	}
	return true;
}

} // namespace detail

class MultiQueryParser final {
public:
	static constexpr std::size_t kMaxTerms = 12;

	// Splits query by delimiter (default "|"), trims whitespace, and deduplicates
	// case-insensitively. Caps terms at kMaxTerms to prevent FloodWait bursts.
	[[nodiscard]] static std::vector<std::string> ParseTerms(
			const std::string &query,
			const std::string &delimiter = "|") {
		std::vector<std::string> result;
		const auto trimmed = detail::TrimCopy(query);
		if (trimmed.empty()) {
			return result;
		}
		if (delimiter.empty()) {
			result.push_back(trimmed);
			return result;
		}
		std::unordered_set<std::string> seen;
		std::size_t pos = 0;
		while (pos <= trimmed.size() && result.size() < kMaxTerms) {
			const auto sep = trimmed.find(delimiter, pos);
			const auto raw = (sep == std::string::npos)
				? trimmed.substr(pos)
				: trimmed.substr(pos, sep - pos);
			const auto term = detail::TrimCopy(raw);
			if (!term.empty()) {
				const auto key = detail::LowerAsciiCopy(term);
				if (seen.insert(key).second) {
					result.push_back(term);
				}
			}
			if (sep == std::string::npos) {
				break;
			}
			pos = sep + delimiter.size();
		}
		return result;
	}

	// Returns sorted, merged non-overlapping highlight spans matching ALL terms.
	[[nodiscard]] static std::vector<HighlightSpan> FindHighlightSpans(
			const std::string &text,
			const std::vector<std::string> &terms) {
		std::vector<HighlightSpan> raw;
		if (text.empty() || terms.empty()) {
			return raw;
		}
		const auto lowerText = detail::LowerAsciiCopy(text);
		for (const auto &term : terms) {
			if (term.empty()) {
				continue;
			}
			const auto lowerTerm = detail::LowerAsciiCopy(term);
			std::size_t pos = 0;
			while ((pos = lowerText.find(lowerTerm, pos)) != std::string::npos) {
				raw.push_back(HighlightSpan{ pos, lowerTerm.size() });
				pos += lowerTerm.size();
			}
		}
		if (raw.empty()) {
			return raw;
		}
		std::sort(raw.begin(), raw.end(), [](const HighlightSpan &a, const HighlightSpan &b) {
			return (a.start != b.start) ? (a.start < b.start) : (a.length > b.length);
		});
		std::vector<HighlightSpan> merged;
		merged.reserve(raw.size());
		for (const auto &sp : raw) {
			if (merged.empty()) {
				merged.push_back(sp);
			} else {
				auto &back = merged.back();
				const auto backEnd = back.start + back.length;
				const auto spEnd = sp.start + sp.length;
				if (sp.start <= backEnd) {
					if (spEnd > backEnd) {
						back.length = spEnd - back.start;
					}
				} else {
					merged.push_back(sp);
				}
			}
		}
		return merged;
	}

	// Merges per-term message ID lists in descending chronological order (newest first)
	// with zero duplicates.
	[[nodiscard]] static std::vector<int64_t> MergeChronologicalDedup(
			const std::vector<std::vector<int64_t>> &perTermLists) {
		std::unordered_set<int64_t> seen;
		std::vector<int64_t> merged;
		for (const auto &list : perTermLists) {
			for (const auto id : list) {
				if (id > 0 && seen.insert(id).second) {
					merged.push_back(id);
				}
			}
		}
		std::sort(merged.begin(), merged.end(), std::greater<int64_t>());
		return merged;
	}

	// Parses direct user/chat lookup tokens: numeric ID, +phone, @username, t.me/...
	[[nodiscard]] static DirectLookupTarget ParseDirectLookup(const std::string &input) {
		auto s = detail::TrimCopy(input);
		if (s.empty()) {
			return {};
		}
		const auto lower = detail::LowerAsciiCopy(s);

		// tg://user?id=123456
		if (const auto pos = lower.find("tg://user?id="); pos != std::string::npos) {
			auto tail = s.substr(pos + 13);
			const auto amp = tail.find('&');
			if (amp != std::string::npos) {
				tail.resize(amp);
			}
			if (detail::IsAllDigits(tail) && tail.size() >= 5 && tail.size() <= 16) {
				return DirectLookupTarget{
					DirectLookupKind::NumericId,
					tail,
					std::stoull(tail),
				};
			}
		}

		// Invite links: t.me/+hash, t.me/joinchat/hash, tg://join?invite=hash
		for (const std::string prefix : {
				"https://t.me/+", "http://t.me/+", "t.me/+",
				"https://t.me/joinchat/", "http://t.me/joinchat/", "t.me/joinchat/",
				"tg://join?invite=" }) {
			if (lower.rfind(prefix, 0) == 0) {
				auto hash = s.substr(prefix.size());
				const auto q = hash.find_first_of("?/#& ");
				if (q != std::string::npos) {
					hash.resize(q);
				}
				if (!hash.empty()) {
					return DirectLookupTarget{ DirectLookupKind::InviteHash, hash, 0 };
				}
			}
		}

		// t.me/username
		for (const std::string prefix : { "https://t.me/", "http://t.me/", "t.me/" }) {
			if (lower.rfind(prefix, 0) == 0) {
				auto user = s.substr(prefix.size());
				const auto slash = user.find_first_of("/?# ");
				if (slash != std::string::npos) {
					user.resize(slash);
				}
				if (user.size() >= 3 && user.size() <= 64) {
					return DirectLookupTarget{ DirectLookupKind::Username, user, 0 };
				}
			}
		}

		// @123456789 or @+213... or @username
		auto bare = s;
		const auto hadAt = (!bare.empty() && bare.front() == '@');
		if (hadAt) {
			bare.erase(bare.begin());
		}

		// Phone number: starts with '+' followed by digits/spaces/dashes (7..15 digits)
		if (!bare.empty() && bare.front() == '+') {
			std::string digits;
			for (std::size_t i = 1; i < bare.size(); ++i) {
				const auto c = bare[i];
				if (c >= '0' && c <= '9') {
					digits.push_back(c);
				} else if (c != ' ' && c != '-' && c != '(' && c != ')') {
					digits.clear();
					break;
				}
			}
			if (digits.size() >= 7 && digits.size() <= 15) {
				return DirectLookupTarget{ DirectLookupKind::PhoneNumber, "+" + digits, 0 };
			}
		}

		// Pure numeric ID (5..16 digits)
		if (detail::IsAllDigits(bare) && bare.size() >= 5 && bare.size() <= 16) {
			return DirectLookupTarget{
				DirectLookupKind::NumericId,
				bare,
				std::stoull(bare),
			};
		}

		// @username (3..64 alnum/underscore)
		if (hadAt && bare.size() >= 3 && bare.size() <= 64) {
			auto valid = true;
			for (const auto c : bare) {
				if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') {
					valid = false;
					break;
				}
			}
			if (valid) {
				return DirectLookupTarget{ DirectLookupKind::Username, bare, 0 };
			}
		}

		return {};
	}
};

} // namespace Ayu::Intelligence

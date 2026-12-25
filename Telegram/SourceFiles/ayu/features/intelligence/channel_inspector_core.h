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
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Ayu::Intelligence {

struct AboutReferences {
	std::vector<std::string> inviteHashes;
	std::vector<std::string> usernames;
	std::vector<std::string> domains;
	std::vector<std::string> emails;
	int hashtagCount = 0;
};

[[nodiscard]] inline std::string DatacenterLabel(int dcId) {
	switch (dcId) {
	case 1: return "DC1 (Miami, US)";
	case 2: return "DC2 (Amsterdam, NL)";
	case 3: return "DC3 (Miami, US)";
	case 4: return "DC4 (Amsterdam, NL)";
	case 5: return "DC5 (Singapore, SG)";
	default:
		return (dcId > 0) ? ("DC" + std::to_string(dcId)) : "Unknown";
	}
}

// Scores candidate chat match against a private/public invite preview.
// Matches channel_inspector.plugin heuristic: photo (+3), exact title (+2),
// participant count (+1); threshold >= 3.
[[nodiscard]] inline int ScoreChatMatch(
		uint64_t invitePhotoId,
		const std::string &inviteTitle,
		int inviteParticipants,
		uint64_t candPhotoId,
		const std::string &candTitle,
		int candParticipants) {
	auto score = 0;
	if (invitePhotoId != 0 && invitePhotoId == candPhotoId) {
		score += 3;
	}
	if (!inviteTitle.empty() && inviteTitle == candTitle) {
		score += 2;
	}
	if (inviteParticipants > 0 && inviteParticipants == candParticipants) {
		score += 1;
	}
	return score;
}

[[nodiscard]] inline AboutReferences ExtractAboutReferences(const std::string &about) {
	static const std::unordered_set<std::string> kReservedPaths = {
		"joinchat", "addstickers", "addemoji", "addlist", "addtheme",
		"boost", "c", "iv", "login", "m", "nft", "proxy", "s",
		"setlanguage", "share", "socks", "bg", "confirmphone", "invoice",
	};

	AboutReferences refs;
	std::unordered_set<std::string> seenInvites, seenUsers, seenDomains, seenEmails;

	auto lowerStr = [](std::string s) {
		for (auto &c : s) {
			if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
		}
		return s;
	};

	// Tokenize by whitespace/newlines
	std::size_t i = 0;
	while (i < about.size()) {
		while (i < about.size() && std::isspace(static_cast<unsigned char>(about[i]))) {
			++i;
		}
		if (i >= about.size()) break;
		auto j = i;
		while (j < about.size() && !std::isspace(static_cast<unsigned char>(about[j]))) {
			++j;
		}
		auto tok = about.substr(i, j - i);
		i = j;

		while (!tok.empty() && (tok.back() == '.' || tok.back() == ',' || tok.back() == ')' || tok.back() == ';')) {
			tok.pop_back();
		}
		while (!tok.empty() && (tok.front() == '(' || tok.front() == '[')) {
			tok.erase(tok.begin());
		}
		if (tok.empty()) continue;

		if (tok.front() == '#' && tok.size() > 1) {
			++refs.hashtagCount;
			continue;
		}

		// Email check
		if (const auto at = tok.find('@'); at != std::string::npos && at > 0) {
			const auto dot = tok.find('.', at + 1);
			if (dot != std::string::npos && dot + 1 < tok.size() && refs.emails.size() < 4) {
				const auto low = lowerStr(tok);
				if (seenEmails.insert(low).second) {
					refs.emails.push_back(tok);
				}
				continue;
			}
		}

		// @username
		if (tok.front() == '@' && tok.size() >= 4 && tok.size() <= 65 && refs.usernames.size() < 5) {
			const auto uname = tok.substr(1);
			auto valid = true;
			for (const auto c : uname) {
				if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') {
					valid = false;
					break;
				}
			}
			const auto low = lowerStr(uname);
			if (valid && kReservedPaths.find(low) == kReservedPaths.end() && seenUsers.insert(low).second) {
				refs.usernames.push_back(uname);
			}
			continue;
		}

		const auto low = lowerStr(tok);
		// t.me invite or username
		auto matchedTme = false;
		for (const std::string p : { "https://t.me/", "http://t.me/", "t.me/" }) {
			if (low.rfind(p, 0) == 0) {
				matchedTme = true;
				auto rest = tok.substr(p.size());
				if (rest.rfind("+", 0) == 0 && refs.inviteHashes.size() < 3) {
					auto h = rest.substr(1);
					const auto cut = h.find_first_of("/?#");
					if (cut != std::string::npos) h.resize(cut);
					if (!h.empty() && seenInvites.insert(h).second) {
						refs.inviteHashes.push_back(h);
					}
				} else if (lowerStr(rest).rfind("joinchat/", 0) == 0 && refs.inviteHashes.size() < 3) {
					auto h = rest.substr(9);
					const auto cut = h.find_first_of("/?#");
					if (cut != std::string::npos) h.resize(cut);
					if (!h.empty() && seenInvites.insert(h).second) {
						refs.inviteHashes.push_back(h);
					}
				} else if (refs.usernames.size() < 5) {
					auto u = rest;
					const auto cut = u.find_first_of("/?#");
					if (cut != std::string::npos) u.resize(cut);
					const auto lu = lowerStr(u);
					if (u.size() >= 3 && kReservedPaths.find(lu) == kReservedPaths.end() && seenUsers.insert(lu).second) {
						refs.usernames.push_back(u);
					}
				}
				break;
			}
		}
		if (matchedTme) continue;

		// External domains
		for (const std::string p : { "https://", "http://" }) {
			if (low.rfind(p, 0) == 0 && refs.domains.size() < 6) {
				auto host = low.substr(p.size());
				const auto cut = host.find_first_of("/?#:");
				if (cut != std::string::npos) host.resize(cut);
				if (host.find('.') != std::string::npos && host != "t.me" && seenDomains.insert(host).second) {
					refs.domains.push_back(host);
				}
				break;
			}
		}
	}
	return refs;
}

// Per-account TTL + In-Flight Deduplication + FloodWait protection for Channel Inspector.
class InspectorCacheCore final {
public:
	struct Config {
		int64_t ttlMs = 600 * 1000; // 10 min
		int64_t minFloodCooldownMs = 30 * 1000;
		std::size_t maxEntriesPerAccount = 128;
	};

	explicit InspectorCacheCore(Config cfg = {})
	: _cfg(cfg) {
	}

	[[nodiscard]] bool canStartRequest(
			uint64_t accountId,
			const std::string &key,
			int64_t nowMs) const {
		const auto accIt = _accounts.find(accountId);
		if (accIt == _accounts.end()) return true;
		const auto &acc = accIt->second;
		if (nowMs < acc.floodUntilMs) return false;
		if (acc.inFlight.find(key) != acc.inFlight.end()) return false;
		const auto cIt = acc.cache.find(key);
		if (cIt != acc.cache.end() && nowMs < cIt->second.expiresAtMs) return false;
		return true;
	}

	[[nodiscard]] bool beginRequest(uint64_t accountId, const std::string &key) {
		auto &acc = _accounts[accountId];
		return acc.inFlight.insert(key).second;
	}

	void finishRequest(
			uint64_t accountId,
			const std::string &key,
			std::string payload,
			int64_t nowMs) {
		auto &acc = _accounts[accountId];
		acc.inFlight.erase(key);
		acc.cache[key] = Entry{ std::move(payload), nowMs + _cfg.ttlMs };
		if (acc.cache.size() > _cfg.maxEntriesPerAccount) {
			auto victim = acc.cache.end();
			for (auto it = acc.cache.begin(); it != acc.cache.end(); ++it) {
				if (it->first != key && (victim == acc.cache.end() || it->second.expiresAtMs < victim->second.expiresAtMs)) {
					victim = it;
				}
			}
			if (victim != acc.cache.end()) {
				acc.cache.erase(victim);
			}
		}
	}

	void failRequest(uint64_t accountId, const std::string &key, int64_t nowMs, int floodWaitSec = 0) {
		auto accIt = _accounts.find(accountId);
		if (accIt == _accounts.end()) return;
		accIt->second.inFlight.erase(key);
		if (floodWaitSec > 0) {
			const auto cd = std::max<int64_t>(int64_t(floodWaitSec) * 1000, _cfg.minFloodCooldownMs);
			accIt->second.floodUntilMs = std::max(accIt->second.floodUntilMs, nowMs + cd);
		}
	}

	[[nodiscard]] std::optional<std::string> getCached(
			uint64_t accountId,
			const std::string &key,
			int64_t nowMs) const {
		const auto accIt = _accounts.find(accountId);
		if (accIt == _accounts.end()) return std::nullopt;
		const auto it = accIt->second.cache.find(key);
		if (it == accIt->second.cache.end() || nowMs >= it->second.expiresAtMs) {
			return std::nullopt;
		}
		return it->second.payload;
	}

	void clearAccount(uint64_t accountId) {
		_accounts.erase(accountId);
	}

private:
	struct Entry {
		std::string payload;
		int64_t expiresAtMs = 0;
	};
	struct Account {
		std::unordered_map<std::string, Entry> cache;
		std::unordered_set<std::string> inFlight;
		int64_t floodUntilMs = 0;
	};
	Config _cfg;
	std::unordered_map<uint64_t, Account> _accounts;
};

} // namespace Ayu::Intelligence

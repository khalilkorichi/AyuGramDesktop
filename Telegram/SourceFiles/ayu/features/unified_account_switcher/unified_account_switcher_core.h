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
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Ayu::UnifiedAccountSwitcher {

enum class SwitchBadgeKind : int {
	Original = 0,
	Switched = 1,
};

enum class SwitchPlanKind : int {
	AlreadyActive = 0,
	InstantLocal = 1,
	NeedsUsernameResolve = 2,
	UnreachableNoUsername = 3,
	TargetAccountUnavailable = 4,
};

struct HubAccountBinding {
	uint64_t originAccountId = 0; // Permanent account that originally added the chat
	uint64_t activeAccountId = 0; // Account currently selected to message the peer
	uint64_t peerIdRaw = 0;
};

struct AccountOptionSummary {
	uint64_t accountId = 0;
	bool isOriginal = false;
	bool isActive = false;
	bool locallyKnown = false;
	bool canResolveByUsername = false;
};

[[nodiscard]] inline HubAccountBinding MigrateBinding(
		uint64_t originAccountId,
		uint64_t peerIdRaw,
		uint64_t storedActiveAccountId = 0) noexcept {
	HubAccountBinding b;
	b.originAccountId = originAccountId;
	b.peerIdRaw = peerIdRaw;
	b.activeAccountId = (storedActiveAccountId != 0)
		? storedActiveAccountId
		: originAccountId;
	return b;
}

[[nodiscard]] inline SwitchBadgeKind ComputeBadgeKind(
		uint64_t originAccountId,
		uint64_t activeAccountId) noexcept {
	if (!originAccountId || !activeAccountId || originAccountId == activeAccountId) {
		return SwitchBadgeKind::Original;
	}
	return SwitchBadgeKind::Switched;
}

[[nodiscard]] inline SwitchPlanKind PlanAccountSwitch(
		uint64_t currentAccountId,
		uint64_t targetAccountId,
		bool targetAccountLoggedIn,
		bool peerLocallyKnownInTarget,
		bool peerHasUsername) noexcept {
	if (!targetAccountId || !targetAccountLoggedIn) {
		return SwitchPlanKind::TargetAccountUnavailable;
	}
	if (currentAccountId == targetAccountId) {
		return SwitchPlanKind::AlreadyActive;
	}
	if (peerLocallyKnownInTarget) {
		return SwitchPlanKind::InstantLocal;
	}
	if (peerHasUsername) {
		return SwitchPlanKind::NeedsUsernameResolve;
	}
	return SwitchPlanKind::UnreachableNoUsername;
}

// Pure state table mapping permanent Hub entries (originAccountId, peerIdRaw) -> activeAccountId.
// Guarantees originAccountId is NEVER mutated when switching accounts, and allows reverse lookup
// when a chat is open under a switched account so the Original badge always identifies originAccountId.
class SwitchBindingTable final {
public:
	using EntryKey = std::pair<uint64_t, uint64_t>; // (originAccountId, peerIdRaw)

	void setActiveAccount(
			uint64_t originAccountId,
			uint64_t peerIdRaw,
			uint64_t targetAccountId) {
		if (!originAccountId || !peerIdRaw) {
			return;
		}
		if (!targetAccountId || targetAccountId == originAccountId) {
			_activeOverride.erase({ originAccountId, peerIdRaw });
			return;
		}
		_activeOverride[{ originAccountId, peerIdRaw }] = targetAccountId;
	}

	[[nodiscard]] uint64_t activeAccountFor(
			uint64_t originAccountId,
			uint64_t peerIdRaw) const {
		if (!originAccountId || !peerIdRaw) {
			return originAccountId;
		}
		const auto it = _activeOverride.find({ originAccountId, peerIdRaw });
		return (it != _activeOverride.end() && it->second != 0)
			? it->second
			: originAccountId;
	}

	// Returns active account if logged in, otherwise safely falls back to originAccountId.
	[[nodiscard]] uint64_t effectiveAccountFor(
			uint64_t originAccountId,
			uint64_t peerIdRaw,
			const std::unordered_set<uint64_t> &loggedInAccounts) const {
		const auto active = activeAccountFor(originAccountId, peerIdRaw);
		if (loggedInAccounts.find(active) != loggedInAccounts.end()) {
			return active;
		}
		return originAccountId;
	}

	void removeEntry(uint64_t originAccountId, uint64_t peerIdRaw) {
		_activeOverride.erase({ originAccountId, peerIdRaw });
	}

	void clear() {
		_activeOverride.clear();
	}

	// Reverse-resolves which Hub entry (originAccountId, peerIdRaw) owns a currently open chat
	// `(currentSessionAccountId, openPeerIdRaw)`.
	// Priority:
	// 1. An entry explicitly switched to `currentSessionAccountId` for `openPeerIdRaw`.
	// 2. An entry whose `originAccountId == currentSessionAccountId` for `openPeerIdRaw`.
	// 3. Fallback: returns nullopt (caller treats currentSessionAccountId as origin).
	[[nodiscard]] std::optional<HubAccountBinding> findBindingForOpenChat(
			uint64_t currentSessionAccountId,
			uint64_t openPeerIdRaw,
			const std::vector<EntryKey> &allHubEntries) const {
		if (!currentSessionAccountId || !openPeerIdRaw) {
			return std::nullopt;
		}
		// 1. Check switched entries matching activeAccountId == currentSessionAccountId
		for (const auto &[originId, peerRaw] : allHubEntries) {
			if (peerRaw != openPeerIdRaw) {
				continue;
			}
			const auto active = activeAccountFor(originId, peerRaw);
			if (active == currentSessionAccountId && originId != currentSessionAccountId) {
				return HubAccountBinding{
					.originAccountId = originId,
					.activeAccountId = active,
					.peerIdRaw = peerRaw,
				};
			}
		}
		// 2. Check native entry where origin == currentSessionAccountId (and active == origin)
		for (const auto &[originId, peerRaw] : allHubEntries) {
			if (peerRaw == openPeerIdRaw && originId == currentSessionAccountId) {
				return HubAccountBinding{
					.originAccountId = originId,
					.activeAccountId = activeAccountFor(originId, peerRaw),
					.peerIdRaw = peerRaw,
				};
			}
		}
		// 3. Fallback: if peer exists under another origin in Hub (e.g., opened externally via switched session)
		for (const auto &[originId, peerRaw] : allHubEntries) {
			if (peerRaw == openPeerIdRaw) {
				return HubAccountBinding{
					.originAccountId = originId,
					.activeAccountId = currentSessionAccountId,
					.peerIdRaw = peerRaw,
				};
			}
		}
		return std::nullopt;
	}

	[[nodiscard]] const std::map<EntryKey, uint64_t> &rawOverrides() const {
		return _activeOverride;
	}

	void loadOverrides(const std::map<EntryKey, uint64_t> &overrides) {
		_activeOverride.clear();
		for (const auto &[k, v] : overrides) {
			if (k.first != 0 && k.second != 0 && v != 0 && v != k.first) {
				_activeOverride[k] = v;
			}
		}
	}

private:
	std::map<EntryKey, uint64_t> _activeOverride;
};

// Pure TTL + In-flight Deduplication + FloodWait backoff cache for cross-account
// `contacts.resolveUsername` requests (isolated per targetAccountId).
class UsernameResolveCacheCore final {
public:
	static constexpr int64_t kDefaultTtlSec = 300; // 5 minutes
	static constexpr std::size_t kMaxCacheEntries = 512;

	[[nodiscard]] static std::string NormalizeUsername(const std::string &raw) {
		std::string s;
		s.reserve(raw.size());
		for (const char ch : raw) {
			if (ch == '@' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
				continue;
			}
			s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
		}
		return s;
	}

	[[nodiscard]] bool isFloodBlocked(uint64_t targetAccountId, int64_t nowSec) const {
		const auto it = _floodUntilByAccount.find(targetAccountId);
		return (it != _floodUntilByAccount.end()) && (nowSec < it->second);
	}

	[[nodiscard]] int64_t floodRemainingSec(uint64_t targetAccountId, int64_t nowSec) const {
		const auto it = _floodUntilByAccount.find(targetAccountId);
		if (it == _floodUntilByAccount.end() || nowSec >= it->second) {
			return 0;
		}
		return it->second - nowSec;
	}

	void recordFloodWait(uint64_t targetAccountId, int64_t waitSec, int64_t nowSec) {
		if (!targetAccountId) {
			return;
		}
		const auto clamped = std::clamp<int64_t>(waitSec, 5, 3600);
		_floodUntilByAccount[targetAccountId] = nowSec + clamped;
	}

	[[nodiscard]] std::optional<uint64_t> lookupCachedPeer(
			uint64_t targetAccountId,
			const std::string &username,
			int64_t nowSec) const {
		const auto norm = NormalizeUsername(username);
		if (!targetAccountId || norm.empty()) {
			return std::nullopt;
		}
		const auto it = _cache.find({ targetAccountId, norm });
		if (it == _cache.end() || it->second.expiresAtSec <= nowSec) {
			return std::nullopt;
		}
		return it->second.resolvedPeerIdRaw;
	}

	void putCachedPeer(
			uint64_t targetAccountId,
			const std::string &username,
			uint64_t resolvedPeerIdRaw,
			int64_t nowSec,
			int64_t ttlSec = kDefaultTtlSec) {
		const auto norm = NormalizeUsername(username);
		if (!targetAccountId || norm.empty() || !resolvedPeerIdRaw) {
			return;
		}
		if (_cache.size() >= kMaxCacheEntries) {
			for (auto it = _cache.begin(); it != _cache.end();) {
				if (it->second.expiresAtSec <= nowSec) {
					it = _cache.erase(it);
				} else {
					++it;
				}
			}
			if (_cache.size() >= kMaxCacheEntries) {
				_cache.erase(_cache.begin());
			}
		}
		_cache[{ targetAccountId, norm }] = CacheEntry{
			.resolvedPeerIdRaw = resolvedPeerIdRaw,
			.expiresAtSec = nowSec + std::max<int64_t>(30, ttlSec),
		};
	}

	[[nodiscard]] bool tryBeginInFlight(uint64_t targetAccountId, const std::string &username) {
		const auto norm = NormalizeUsername(username);
		if (!targetAccountId || norm.empty()) {
			return false;
		}
		return _inFlight.insert({ targetAccountId, norm }).second;
	}

	void endInFlight(uint64_t targetAccountId, const std::string &username) {
		const auto norm = NormalizeUsername(username);
		_inFlight.erase({ targetAccountId, norm });
	}

	void clearAccount(uint64_t targetAccountId) {
		_floodUntilByAccount.erase(targetAccountId);
		for (auto it = _cache.begin(); it != _cache.end();) {
			if (it->first.first == targetAccountId) {
				it = _cache.erase(it);
			} else {
				++it;
			}
		}
		for (auto it = _inFlight.begin(); it != _inFlight.end();) {
			if (it->first == targetAccountId) {
				it = _inFlight.erase(it);
			} else {
				++it;
			}
		}
	}

private:
	struct CacheEntry {
		uint64_t resolvedPeerIdRaw = 0;
		int64_t expiresAtSec = 0;
	};

	using Key = std::pair<uint64_t, std::string>;
	std::map<Key, CacheEntry> _cache;
	std::map<uint64_t, int64_t> _floodUntilByAccount;
	std::set<Key> _inFlight;
};

} // namespace Ayu::UnifiedAccountSwitcher

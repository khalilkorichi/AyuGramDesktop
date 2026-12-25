// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Ayu::CommonChatsTyping {

enum class ActionKind {
	Typing,
	RecordVideo,
	UploadVideo,
	RecordVoice,
	UploadVoice,
	RecordRound,
	UploadRound,
	UploadPhoto,
	UploadFile,
	ChooseLocation,
	ChooseContact,
	PlayGame,
	ChooseSticker,
	EmojiInteraction,
};

struct CommonChatActivity {
	uint64_t chatPeerId = 0;
	ActionKind action = ActionKind::Typing;
	int64_t untilMs = 0;
	int64_t updatedAtMs = 0;
};

struct UserEligibility {
	bool isUser = false;
	bool isSelf = false;
	bool isBot = false;
	bool isService = false;
	bool isInaccessible = false;
};

[[nodiscard]] inline bool IsEligibleTarget(const UserEligibility &e) {
	return e.isUser
		&& !e.isSelf
		&& !e.isBot
		&& !e.isService
		&& !e.isInaccessible;
}

// Strips Telegram action placeholders (**oo**, **), trailing dots/ellipsis,
// and surrounding whitespace from localized action strings (UTF-8).
[[nodiscard]] inline std::string CleanActionTextUtf8(std::string text) {
	const auto eraseAll = [&](const std::string &needle) {
		if (needle.empty()) {
			return;
		}
		std::size_t pos = 0;
		while ((pos = text.find(needle, pos)) != std::string::npos) {
			text.erase(pos, needle.size());
		}
	};
	eraseAll("**oo**");
	eraseAll("**");

	const auto isTrimChar = [](unsigned char c) {
		return c == ' ' || c == '\t' || c == '\r' || c == '\n';
	};
	auto trimSpaces = [&] {
		while (!text.empty() && isTrimChar(static_cast<unsigned char>(text.front()))) {
			text.erase(text.begin());
		}
		while (!text.empty() && isTrimChar(static_cast<unsigned char>(text.back()))) {
			text.pop_back();
		}
	};

	trimSpaces();
	// Strip trailing ASCII '.' and UTF-8 horizontal ellipsis (0xE2 0x80 0xA6).
	while (!text.empty()) {
		if (text.back() == '.') {
			text.pop_back();
			trimSpaces();
		} else if (text.size() >= 3
			&& static_cast<unsigned char>(text[text.size() - 3]) == 0xE2
			&& static_cast<unsigned char>(text[text.size() - 2]) == 0x80
			&& static_cast<unsigned char>(text[text.size() - 1]) == 0xA6) {
			text.resize(text.size() - 3);
			trimSpaces();
		} else {
			break;
		}
	}
	return text;
}

// Pure, UI-independent domain engine for common-chats typing tracking:
// - Strict per-account isolation (all caches keyed by accountId)
// - In-memory TTL cache + in-flight request deduplication
// - Multi-page pagination state (>100 common groups) + FloodWait backoff
// - O(1) event-driven group action store with automatic expiration
// - Absolute priority for direct private-chat typing
class CommonChatsTypingCore final {
public:
	struct Config {
		int64_t cacheTtlMs = 8 * 60 * 1000; // 8 minutes
		int64_t errorBackoffMs = 60 * 1000; // 60s negative cache on non-FloodWait RPC errors
		int pageLimit = 100;
		int maxPages = 20; // up to 2,000 common chats safety cap
		int64_t minFloodCooldownMs = 30 * 1000;
		std::size_t maxCachedUsersPerAccount = 256;
		std::size_t maxActiveActorsPerAccount = 256;
	};

	explicit CommonChatsTypingCore(Config config = {})
	: _config(config) {
	}

	[[nodiscard]] const Config &config() const {
		return _config;
	}

	[[nodiscard]] bool shouldFetchCommonChats(
			uint64_t accountId,
			uint64_t targetUserId,
			int64_t nowMs,
			bool enabled) const {
		if (!enabled || !accountId || !targetUserId) {
			return false;
		}
		const auto accIt = _accounts.find(accountId);
		if (accIt == _accounts.end()) {
			return true;
		}
		const auto &acc = accIt->second;
		if (nowMs < acc.floodUntilMs) {
			return false;
		}
		if (acc.inFlight.find(targetUserId) != acc.inFlight.end()) {
			return false;
		}
		const auto cacheIt = acc.commonChats.find(targetUserId);
		if (cacheIt != acc.commonChats.end() && nowMs < cacheIt->second.expiresAtMs) {
			return false;
		}
		return true;
	}

	[[nodiscard]] bool beginFetch(uint64_t accountId, uint64_t targetUserId) {
		if (!accountId || !targetUserId) {
			return false;
		}
		auto &acc = _accounts[accountId];
		if (acc.inFlight.find(targetUserId) != acc.inFlight.end()) {
			return false;
		}
		acc.inFlight.emplace(targetUserId, InFlightFetch{});
		return true;
	}

	// Returns next max_id to request if pagination should continue,
	// or std::nullopt once caching is complete.
	// Uses server-provided slice metadata (MTPDmessages_chats vs MTPDmessages_chatsSlice)
	// so partial slices (<100 due to migrated/deactivated chats) continue paginating
	// while exact-100 complete responses stop without an extra RPC.
	[[nodiscard]] std::optional<uint64_t> recordFetchPage(
			uint64_t accountId,
			uint64_t targetUserId,
			const std::vector<uint64_t> &pagePeerIds,
			uint64_t lastBareChatId,
			int returnedCount,
			bool isSlice,
			int totalCount,
			int64_t nowMs) {
		auto accIt = _accounts.find(accountId);
		if (accIt == _accounts.end()) {
			return std::nullopt;
		}
		auto &acc = accIt->second;
		auto flIt = acc.inFlight.find(targetUserId);
		if (flIt == acc.inFlight.end()) {
			return std::nullopt;
		}
		auto &fl = flIt->second;
		for (const auto peerId : pagePeerIds) {
			if (peerId != 0) {
				fl.collected.insert(peerId);
			}
		}
		fl.totalReceived += std::max(0, returnedCount);
		++fl.pagesFetched;

		const auto shouldContinue = isSlice
			&& (returnedCount > 0)
			&& (fl.pagesFetched < _config.maxPages)
			&& (lastBareChatId != 0)
			&& (lastBareChatId != fl.lastMaxId)
			&& (totalCount <= 0 || fl.totalReceived < totalCount);
		if (shouldContinue) {
			fl.lastMaxId = lastBareChatId;
			return lastBareChatId;
		}

		CachedCommonChats entry;
		entry.chatPeerIds = std::move(fl.collected);
		entry.expiresAtMs = nowMs + _config.cacheTtlMs;
		acc.commonChats[targetUserId] = std::move(entry);
		acc.inFlight.erase(flIt);
		evictCommonChatsIfNeeded(acc, nowMs, targetUserId);
		return std::nullopt;
	}

	void abortFetch(
			uint64_t accountId,
			uint64_t targetUserId,
			int64_t nowMs,
			int floodWaitSec = 0,
			bool cacheEmptyOnError = true) {
		auto accIt = _accounts.find(accountId);
		if (accIt == _accounts.end()) {
			return;
		}
		auto &acc = accIt->second;
		if (floodWaitSec > 0) {
			const auto cooldown = std::max<int64_t>(
				int64_t(floodWaitSec) * 1000,
				_config.minFloodCooldownMs);
			acc.floodUntilMs = std::max(acc.floodUntilMs, nowMs + cooldown);
		}
		auto flIt = acc.inFlight.find(targetUserId);
		if (flIt != acc.inFlight.end()) {
			// Preserve partial results if we already retrieved >= 1 page before error/FloodWait.
			if (!flIt->second.collected.empty()) {
				CachedCommonChats partial;
				partial.chatPeerIds = std::move(flIt->second.collected);
				partial.expiresAtMs = nowMs + (_config.cacheTtlMs / 2);
				acc.commonChats[targetUserId] = std::move(partial);
				evictCommonChatsIfNeeded(acc, nowMs, targetUserId);
			} else if (floodWaitSec == 0
				&& cacheEmptyOnError
				&& _config.errorBackoffMs > 0) {
				auto existing = acc.commonChats.find(targetUserId);
				if (existing != acc.commonChats.end()) {
					existing->second.expiresAtMs = nowMs + _config.errorBackoffMs;
				} else {
					CachedCommonChats negative;
					negative.expiresAtMs = nowMs + _config.errorBackoffMs;
					acc.commonChats[targetUserId] = std::move(negative);
					evictCommonChatsIfNeeded(acc, nowMs, targetUserId);
				}
			}
			acc.inFlight.erase(flIt);
		}
	}

	void setCommonChatsForTest(
			uint64_t accountId,
			uint64_t targetUserId,
			std::vector<uint64_t> chatPeerIds,
			int64_t nowMs) {
		auto &acc = _accounts[accountId];
		CachedCommonChats entry;
		for (const auto id : chatPeerIds) {
			if (id != 0) {
				entry.chatPeerIds.insert(id);
			}
		}
		entry.expiresAtMs = nowMs + _config.cacheTtlMs;
		acc.commonChats[targetUserId] = std::move(entry);
		evictCommonChatsIfNeeded(acc, nowMs, targetUserId);
	}

	[[nodiscard]] bool isKnownCommonChat(
			uint64_t accountId,
			uint64_t targetUserId,
			uint64_t groupPeerId) const {
		const auto accIt = _accounts.find(accountId);
		if (accIt == _accounts.end()) {
			return false;
		}
		const auto it = accIt->second.commonChats.find(targetUserId);
		if (it == accIt->second.commonChats.end()) {
			return false;
		}
		return it->second.chatPeerIds.find(groupPeerId)
			!= it->second.chatPeerIds.end();
	}

	// Returns true if this group is currently known as a common chat of actorUserId.
	bool recordGroupAction(
			uint64_t accountId,
			uint64_t groupPeerId,
			uint64_t actorUserId,
			ActionKind action,
			int64_t nowMs,
			int64_t durationMs) {
		if (!accountId || !groupPeerId || !actorUserId || durationMs <= 0) {
			return false;
		}
		auto &acc = _accounts[accountId];
		if ((acc.activeGroupActions.size() > 64
				&& (nowMs - acc.lastPruneMs) >= 30000)
			|| (_config.maxActiveActorsPerAccount > 0
				&& acc.activeGroupActions.size() >= _config.maxActiveActorsPerAccount)) {
			pruneAccountActions(acc, nowMs);
		}
		auto &actorMap = acc.activeGroupActions[actorUserId];
		// Opportunistically prune stale entries for this actor to keep memory bounded.
		for (auto it = actorMap.begin(); it != actorMap.end();) {
			if (nowMs >= it->second.untilMs) {
				it = actorMap.erase(it);
			} else {
				++it;
			}
		}
		actorMap[groupPeerId] = CommonChatActivity{
			.chatPeerId = groupPeerId,
			.action = action,
			.untilMs = nowMs + durationMs,
			.updatedAtMs = nowMs,
		};
		enforceActiveActorsCap(acc, actorUserId);
		return isKnownCommonChat(accountId, actorUserId, groupPeerId);
	}

	// Returns true if an active entry existed and was removed.
	bool cancelGroupAction(
			uint64_t accountId,
			uint64_t groupPeerId,
			uint64_t actorUserId) {
		auto accIt = _accounts.find(accountId);
		if (accIt == _accounts.end()) {
			return false;
		}
		auto &actions = accIt->second.activeGroupActions;
		auto actorIt = actions.find(actorUserId);
		if (actorIt == actions.end()) {
			return false;
		}
		const auto removed = actorIt->second.erase(groupPeerId) > 0;
		if (actorIt->second.empty()) {
			actions.erase(actorIt);
		}
		return removed;
	}

	[[nodiscard]] std::optional<CommonChatActivity> findActiveCommonChat(
			uint64_t accountId,
			uint64_t targetUserId,
			bool hasDirectPrivateAction,
			bool enabled,
			int64_t nowMs) const {
		// Rule 3: Zero overhead & zero display when disabled.
		if (!enabled || !accountId || !targetUserId) {
			return std::nullopt;
		}
		// Rule 4: Absolute priority for direct private-chat typing/action.
		if (hasDirectPrivateAction) {
			return std::nullopt;
		}
		const auto accIt = _accounts.find(accountId);
		if (accIt == _accounts.end()) {
			return std::nullopt;
		}
		const auto &acc = accIt->second;
		const auto actorIt = acc.activeGroupActions.find(targetUserId);
		if (actorIt == acc.activeGroupActions.end() || actorIt->second.empty()) {
			return std::nullopt;
		}
		const auto cacheIt = acc.commonChats.find(targetUserId);
		if (cacheIt == acc.commonChats.end() || cacheIt->second.chatPeerIds.empty()) {
			return std::nullopt;
		}

		std::optional<CommonChatActivity> best;
		for (const auto &[groupId, activity] : actorIt->second) {
			if (nowMs >= activity.untilMs) {
				continue;
			}
			if (cacheIt->second.chatPeerIds.find(groupId)
				== cacheIt->second.chatPeerIds.end()) {
				continue;
			}
			if (!best
				|| activity.updatedAtMs > best->updatedAtMs
				|| (activity.updatedAtMs == best->updatedAtMs
					&& activity.chatPeerId < best->chatPeerId)) {
				best = activity;
			}
		}
		return best;
	}

	void pruneExpired(int64_t nowMs) {
		for (auto &[accountId, acc] : _accounts) {
			pruneAccountActions(acc, nowMs);
		}
	}

	[[nodiscard]] std::size_t activeActorBucketCount(uint64_t accountId) const {
		const auto accIt = _accounts.find(accountId);
		return (accIt != _accounts.end())
			? accIt->second.activeGroupActions.size()
			: 0;
	}

	void invalidateUserCache(uint64_t accountId, uint64_t targetUserId) {
		auto accIt = _accounts.find(accountId);
		if (accIt == _accounts.end()) {
			return;
		}
		accIt->second.commonChats.erase(targetUserId);
		accIt->second.inFlight.erase(targetUserId);
	}

	void clearAccount(uint64_t accountId) {
		_accounts.erase(accountId);
	}

	void clearAll() {
		_accounts.clear();
	}

	[[nodiscard]] std::size_t cachedChatCount(
			uint64_t accountId,
			uint64_t targetUserId) const {
		const auto accIt = _accounts.find(accountId);
		if (accIt == _accounts.end()) {
			return 0;
		}
		const auto it = accIt->second.commonChats.find(targetUserId);
		return (it != accIt->second.commonChats.end())
			? it->second.chatPeerIds.size()
			: 0;
	}

	[[nodiscard]] std::size_t cachedUserCount(uint64_t accountId) const {
		const auto accIt = _accounts.find(accountId);
		return (accIt != _accounts.end())
			? accIt->second.commonChats.size()
			: 0;
	}

	[[nodiscard]] bool isInFlight(
			uint64_t accountId,
			uint64_t targetUserId) const {
		const auto accIt = _accounts.find(accountId);
		if (accIt == _accounts.end()) {
			return false;
		}
		return accIt->second.inFlight.find(targetUserId)
			!= accIt->second.inFlight.end();
	}

private:
	struct CachedCommonChats {
		std::unordered_set<uint64_t> chatPeerIds;
		int64_t expiresAtMs = 0;
	};

	struct InFlightFetch {
		std::unordered_set<uint64_t> collected;
		int pagesFetched = 0;
		int totalReceived = 0;
		uint64_t lastMaxId = 0;
	};

	struct AccountState {
		std::unordered_map<uint64_t, CachedCommonChats> commonChats;
		std::unordered_map<uint64_t, InFlightFetch> inFlight;
		std::unordered_map<
			uint64_t,
			std::unordered_map<uint64_t, CommonChatActivity>> activeGroupActions;
		int64_t floodUntilMs = 0;
		int64_t lastPruneMs = 0;
	};

	void evictCommonChatsIfNeeded(
			AccountState &acc,
			int64_t nowMs,
			uint64_t preserveUserId) const {
		if (_config.maxCachedUsersPerAccount == 0
			|| acc.commonChats.size() <= _config.maxCachedUsersPerAccount) {
			return;
		}
		for (auto it = acc.commonChats.begin(); it != acc.commonChats.end();) {
			if (it->first != preserveUserId && nowMs >= it->second.expiresAtMs) {
				it = acc.commonChats.erase(it);
			} else {
				++it;
			}
		}
		while (acc.commonChats.size() > _config.maxCachedUsersPerAccount) {
			auto victim = acc.commonChats.end();
			for (auto it = acc.commonChats.begin(); it != acc.commonChats.end(); ++it) {
				if (it->first == preserveUserId) {
					continue;
				}
				if (victim == acc.commonChats.end()
					|| it->second.expiresAtMs < victim->second.expiresAtMs) {
					victim = it;
				}
			}
			if (victim == acc.commonChats.end()) {
				break;
			}
			acc.commonChats.erase(victim);
		}
	}

	void enforceActiveActorsCap(
			AccountState &acc,
			uint64_t preserveActorId) const {
		if (_config.maxActiveActorsPerAccount == 0) {
			return;
		}
		while (acc.activeGroupActions.size() > _config.maxActiveActorsPerAccount) {
			auto victim = acc.activeGroupActions.end();
			int64_t victimLatest = 0;
			for (auto it = acc.activeGroupActions.begin();
				it != acc.activeGroupActions.end();
				++it) {
				if (it->first == preserveActorId) {
					continue;
				}
				int64_t latest = 0;
				for (const auto &[gid, act] : it->second) {
					latest = std::max(latest, act.updatedAtMs);
				}
				if (victim == acc.activeGroupActions.end() || latest < victimLatest) {
					victim = it;
					victimLatest = latest;
				}
			}
			if (victim == acc.activeGroupActions.end()) {
				break;
			}
			acc.activeGroupActions.erase(victim);
		}
	}

	static void pruneAccountActions(AccountState &acc, int64_t nowMs) {
		acc.lastPruneMs = nowMs;
		for (auto actorIt = acc.activeGroupActions.begin();
			actorIt != acc.activeGroupActions.end();) {
			auto &groups = actorIt->second;
			for (auto gIt = groups.begin(); gIt != groups.end();) {
				if (nowMs >= gIt->second.untilMs) {
					gIt = groups.erase(gIt);
				} else {
					++gIt;
				}
			}
			if (groups.empty()) {
				actorIt = acc.activeGroupActions.erase(actorIt);
			} else {
				++actorIt;
			}
		}
	}

	Config _config;
	std::unordered_map<uint64_t, AccountState> _accounts;

};

} // namespace Ayu::CommonChatsTyping

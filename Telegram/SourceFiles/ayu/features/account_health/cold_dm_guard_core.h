// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>

namespace Ayu::AccountHealth {

struct ColdDmTargetInfo {
	bool isUser = false;
	bool isSelf = false;
	bool isBot = false;
	bool isServiceOrSupport = false;
	bool isSpamBot = false;
	bool isContact = false;
	bool isMutualContact = false;
	bool hasIncomingMessage = false;
};

[[nodiscard]] inline bool IsColdDmStranger(const ColdDmTargetInfo &t) {
	return t.isUser
		&& !t.isSelf
		&& !t.isBot
		&& !t.isServiceOrSupport
		&& !t.isSpamBot
		&& !t.isContact
		&& !t.isMutualContact
		&& !t.hasIncomingMessage;
}

enum class ProtectionMode {
	Protected,
	Frozen,
	Bypassed,
	Disabled,
};

enum class GuardDecisionKind {
	Allow,
	BlockFrozen,
	WarnCooldown,
	WarnDailyLimit,
};

struct GuardDecision {
	GuardDecisionKind kind = GuardDecisionKind::Allow;
	int64_t remainingSec = 0;
	int sentLast24h = 0;
	int dailyThreshold = 20;
};

struct ColdDmGuardConfig {
	bool coldDmGuardEnabled = true;
	bool autoFreezeOnPeerFlood = true;
	int coldDmCooldownSec = 45;
	int coldDmDailyWarnThreshold = 20;
	int autoFreezeMinutes = 20;
	int spamBotAutoCheckDebounceSec = 300; // min 5 min between auto @SpamBot checks
};

// Pure per-account Cold DM Guard + PEER_FLOOD Auto-Freeze engine.
class ColdDmGuardCore final {
public:
	void setConfig(uint64_t accountId, const ColdDmGuardConfig &cfg) {
		if (!accountId) {
			return;
		}
		_accounts[accountId].config = cfg;
	}

	[[nodiscard]] ColdDmGuardConfig config(uint64_t accountId) const {
		const auto it = _accounts.find(accountId);
		return (it != _accounts.end()) ? it->second.config : ColdDmGuardConfig{};
	}

	void setTimedBypass(uint64_t accountId, int64_t nowSec, int64_t durationSec) {
		if (!accountId) {
			return;
		}
		auto &acc = _accounts[accountId];
		acc.bypassUntilSec = (durationSec > 0) ? (nowSec + durationSec) : 0;
		acc.permanentBypass = false;
	}

	void setSessionBypass(uint64_t accountId, bool enabled) {
		if (!accountId) {
			return;
		}
		_accounts[accountId].sessionBypass = enabled;
	}

	void setPermanentBypass(uint64_t accountId, bool enabled) {
		if (!accountId) {
			return;
		}
		auto &acc = _accounts[accountId];
		acc.permanentBypass = enabled;
		if (enabled) {
			acc.bypassUntilSec = 0;
		}
	}

	void clearBypass(uint64_t accountId) {
		const auto it = _accounts.find(accountId);
		if (it != _accounts.end()) {
			it->second.sessionBypass = false;
			it->second.permanentBypass = false;
			it->second.bypassUntilSec = 0;
		}
	}

	void grantOneShotOverride(uint64_t accountId, uint64_t targetUserId) {
		if (!accountId || !targetUserId) {
			return;
		}
		_accounts[accountId].oneShotOverrides.insert(targetUserId);
	}

	[[nodiscard]] bool isBypassed(uint64_t accountId, int64_t nowSec) const {
		const auto it = _accounts.find(accountId);
		if (it == _accounts.end()) {
			return false;
		}
		const auto &acc = it->second;
		return acc.sessionBypass
			|| acc.permanentBypass
			|| (acc.bypassUntilSec > nowSec);
	}

	[[nodiscard]] int64_t freezeRemainingSec(uint64_t accountId, int64_t nowSec) const {
		const auto it = _accounts.find(accountId);
		if (it == _accounts.end()) {
			return 0;
		}
		return std::max<int64_t>(0, it->second.frozenUntilSec - nowSec);
	}

	[[nodiscard]] bool hasPeerFloodFlag(uint64_t accountId) const {
		const auto it = _accounts.find(accountId);
		return (it != _accounts.end()) && it->second.peerFloodFlag;
	}

	[[nodiscard]] int64_t peerFloodAtSec(uint64_t accountId) const {
		const auto it = _accounts.find(accountId);
		return (it != _accounts.end()) ? it->second.peerFloodAtSec : 0;
	}

	[[nodiscard]] ProtectionMode modeFor(uint64_t accountId, int64_t nowSec) const {
		const auto it = _accounts.find(accountId);
		const auto cfg = (it != _accounts.end()) ? it->second.config : ColdDmGuardConfig{};
		if (!cfg.coldDmGuardEnabled && !cfg.autoFreezeOnPeerFlood) {
			return ProtectionMode::Disabled;
		}
		if (isBypassed(accountId, nowSec)) {
			return ProtectionMode::Bypassed;
		}
		if (freezeRemainingSec(accountId, nowSec) > 0) {
			return ProtectionMode::Frozen;
		}
		return ProtectionMode::Protected;
	}

	[[nodiscard]] GuardDecision evaluateSend(
			uint64_t accountId,
			uint64_t targetUserId,
			const ColdDmTargetInfo &target,
			int sentLast24h,
			int64_t nowSec) const {
		// Always allow @SpamBot, self, bots, contacts, and existing conversations.
		if (!accountId || !targetUserId || !IsColdDmStranger(target)) {
			return GuardDecision{ GuardDecisionKind::Allow, 0, sentLast24h, 0 };
		}
		const auto it = _accounts.find(accountId);
		const auto cfg = (it != _accounts.end()) ? it->second.config : ColdDmGuardConfig{};

		// Zero overhead when disabled or manually bypassed.
		if ((!cfg.coldDmGuardEnabled && !cfg.autoFreezeOnPeerFlood)
			|| isBypassed(accountId, nowSec)) {
			return GuardDecision{ GuardDecisionKind::Allow, 0, sentLast24h, cfg.coldDmDailyWarnThreshold };
		}
		// One-shot override for a specific stranger.
		if (it != _accounts.end()
			&& it->second.oneShotOverrides.find(targetUserId) != it->second.oneShotOverrides.end()) {
			return GuardDecision{ GuardDecisionKind::Allow, 0, sentLast24h, cfg.coldDmDailyWarnThreshold };
		}

		// 1. Active PEER_FLOOD freeze takes highest precedence.
		if (cfg.autoFreezeOnPeerFlood && it != _accounts.end()) {
			const auto rem = it->second.frozenUntilSec - nowSec;
			if (rem > 0) {
				return GuardDecision{
					.kind = GuardDecisionKind::BlockFrozen,
					.remainingSec = rem,
					.sentLast24h = sentLast24h,
					.dailyThreshold = cfg.coldDmDailyWarnThreshold,
				};
			}
		}

		if (!cfg.coldDmGuardEnabled) {
			return GuardDecision{ GuardDecisionKind::Allow, 0, sentLast24h, cfg.coldDmDailyWarnThreshold };
		}

		// 2. Inter-stranger cooldown check.
		if (cfg.coldDmCooldownSec > 0 && it != _accounts.end() && it->second.lastColdDmAtSec > 0) {
			const auto elapsed = nowSec - it->second.lastColdDmAtSec;
			if (elapsed < cfg.coldDmCooldownSec) {
				return GuardDecision{
					.kind = GuardDecisionKind::WarnCooldown,
					.remainingSec = cfg.coldDmCooldownSec - elapsed,
					.sentLast24h = sentLast24h,
					.dailyThreshold = cfg.coldDmDailyWarnThreshold,
				};
			}
		}

		// 3. 24-hour cold DM threshold check.
		if (cfg.coldDmDailyWarnThreshold > 0 && sentLast24h >= cfg.coldDmDailyWarnThreshold) {
			return GuardDecision{
				.kind = GuardDecisionKind::WarnDailyLimit,
				.remainingSec = 0,
				.sentLast24h = sentLast24h,
				.dailyThreshold = cfg.coldDmDailyWarnThreshold,
			};
		}

		return GuardDecision{
			.kind = GuardDecisionKind::Allow,
			.remainingSec = 0,
			.sentLast24h = sentLast24h,
			.dailyThreshold = cfg.coldDmDailyWarnThreshold,
		};
	}

	void recordColdDmSent(uint64_t accountId, uint64_t targetUserId, int64_t nowSec) {
		if (!accountId || !targetUserId) {
			return;
		}
		auto &acc = _accounts[accountId];
		acc.oneShotOverrides.erase(targetUserId);
		acc.lastColdDmAtSec = nowSec;
		acc.recentColdDmsSec.push_back(nowSec);
		pruneOldColdDms(acc, nowSec);
	}

	[[nodiscard]] int localColdDmsLast24h(uint64_t accountId, int64_t nowSec) const {
		const auto it = _accounts.find(accountId);
		if (it == _accounts.end()) {
			return 0;
		}
		const auto cutoff = nowSec - 86400;
		auto count = 0;
		for (const auto ts : it->second.recentColdDmsSec) {
			if (ts >= cutoff) {
				++count;
			}
		}
		return count;
	}

	// Returns true if an automatic @SpamBot verification check should be triggered
	// (strictly debounced per account to prevent spamming @SpamBot).
	[[nodiscard]] bool onPeerFlood(
			uint64_t accountId,
			int64_t nowSec,
			int64_t spamBotRestrictionUntilSec = 0) {
		if (!accountId) {
			return false;
		}
		auto &acc = _accounts[accountId];
		acc.peerFloodFlag = true;
		acc.peerFloodAtSec = nowSec;

		if (!acc.config.autoFreezeOnPeerFlood) {
			return false;
		}
		const auto defaultFreezeUntil = nowSec + int64_t(std::max(1, acc.config.autoFreezeMinutes)) * 60;
		const auto targetFreeze = (spamBotRestrictionUntilSec > nowSec)
			? std::max(defaultFreezeUntil, std::min(spamBotRestrictionUntilSec, nowSec + 86400))
			: defaultFreezeUntil;
		acc.frozenUntilSec = std::max(acc.frozenUntilSec, targetFreeze);

		const auto debounce = std::max(30, acc.config.spamBotAutoCheckDebounceSec);
		if (acc.lastAutoSpamBotCheckSec == 0
			|| (nowSec - acc.lastAutoSpamBotCheckSec) >= debounce) {
			acc.lastAutoSpamBotCheckSec = nowSec;
			return true;
		}
		return false;
	}

	void unfreeze(uint64_t accountId) {
		const auto it = _accounts.find(accountId);
		if (it != _accounts.end()) {
			it->second.frozenUntilSec = 0;
		}
	}

	void clearPeerFloodFlag(uint64_t accountId) {
		const auto it = _accounts.find(accountId);
		if (it != _accounts.end()) {
			it->second.peerFloodFlag = false;
			it->second.peerFloodAtSec = 0;
			it->second.frozenUntilSec = 0;
		}
	}

	void clearAccount(uint64_t accountId) {
		_accounts.erase(accountId);
	}

private:
	struct AccountState {
		ColdDmGuardConfig config;
		bool peerFloodFlag = false;
		int64_t peerFloodAtSec = 0;
		int64_t frozenUntilSec = 0;
		int64_t lastAutoSpamBotCheckSec = 0;
		int64_t lastColdDmAtSec = 0;
		int64_t bypassUntilSec = 0;
		bool sessionBypass = false;
		bool permanentBypass = false;
		std::unordered_set<uint64_t> oneShotOverrides;
		std::vector<int64_t> recentColdDmsSec;
	};

	static void pruneOldColdDms(AccountState &acc, int64_t nowSec) {
		const auto cutoff = nowSec - 86400;
		acc.recentColdDmsSec.erase(
			std::remove_if(
				acc.recentColdDmsSec.begin(),
				acc.recentColdDmsSec.end(),
				[&](int64_t ts) { return ts < cutoff; }),
			acc.recentColdDmsSec.end());
	}

	std::unordered_map<uint64_t, AccountState> _accounts;
};

} // namespace Ayu::AccountHealth

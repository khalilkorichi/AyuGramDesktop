// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <QtCore/QString>
#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Ayu::UnifiedSettings {

struct AccountProtectionSettings {
	bool coldDmGuardEnabled = true;
	bool autoFreezeOnPeerFlood = true;
	int coldDmCooldownSec = 45;
	int coldDmDailyWarnThreshold = 20;
	int autoFreezeMinutes = 20;
	int64_t bypassUntilUnixSec = 0; // >now => timed pause; -1 => permanently bypassed
	int64_t lastAppealSubmittedUnixMs = 0; // persisted 24h appeal cooldown lock
	bool appealUnderReview = false;        // persisted 4-state Blue "Under Review" badge
	int64_t appealSubmittedAtSec = 0;      // unix seconds when appeal was submitted
	bool sessionBypass = false;     // in-memory only, resets on app restart
};

enum class ActivityScope : int {
	AllContacts = 0,
	WatchlistOnly = 1,
};

struct ActivityLogSettings {
	bool enabled = true;
	ActivityScope scope = ActivityScope::AllContacts;
	bool trackOnlineOffline = true;
	bool trackTyping = true;
	bool trackProfileChanges = true;
	bool trackGroupActivity = true;
	bool watchlistLiveToastEnabled = true;
	int watchlistToastCooldownSec = 45;
	int retentionDays = 14; // 7 / 14 / 30
	int maxRows = 50000;
	std::unordered_set<uint64_t> watchlistUsers;
	std::unordered_set<uint64_t> excludedUsers;
	std::unordered_set<uint64_t> excludedAccounts;
};

struct SavedSearchPreset {
	QString id;
	QString label;
	QString query;
};

struct IntelligenceSettings {
	bool searchPlusEnabled = true;
	QString multiQueryDelimiter = u"|"_q;
	bool onlineFilterEnabled = true;
	bool channelInspectorEnabled = true;
	bool contactSelfNameEnabled = true;
	bool contactSelfNameLocalMode = false;
	bool roundVideoClientDetectorEnabled = true;
	bool roundVideoShowTechnicalDetails = true;
	std::vector<SavedSearchPreset> savedPresets;
};

struct VisualAndHubSettings {
	bool avatarRecencyRingEnabled = true;
	bool avatarRecencyRingShowHidden = false;
	bool avatarRecencyRingSmoothGradient = true;
	int ringVeryRecentMin = 15;       // < 15m -> Lime
	int ringShortOfflineMin = 120;    // 15m - 2h -> Amber
	int ringMediumOfflineHours = 24;  // 2h - 24h -> Orange
	int ringVeryLongDays = 7;         // > 7d -> Deep Red
	bool unifiedInChatAccountSwitcherEnabled = true;
	bool unifiedHubSortNewestFirst = true;
};

struct PrivacyAutomationSettings {
	bool globalBlurNotifications = false;
	bool hasPersistedGlobalBlur = false;
	bool autoBlurOnScreenShare = false;
	bool autoBlurOnIdle = false;
	int autoBlurIdleMinutes = 5; // 2 / 5 / 10 / 15
	QString autoBlurWatchProcesses = u"obs64.exe, obs32.exe, discord.exe, discordptb.exe, discordcanary.exe, zoom.exe, ms-teams.exe, teams.exe, sharex.exe, bandicam.exe, xsplit.core.exe, streamlabs obs.exe"_q;
	bool bossKeyEnabled = true;
	QString bossKeyShortcut = u"Ctrl+Shift+B"_q;
	int bossKeyActionMode = 0; // 0 = Privacy + Hide to Tray, 1 = Privacy Only
};

class Store final {
public:
	static Store &Instance();

	void initialize();
	void save();

	// Fast lock-free hot-path flags (Zero Overhead when disabled)
	[[nodiscard]] bool isActivityLogEnabledFast() const noexcept {
		return _activityLogEnabledFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] bool isSearchPlusEnabledFast() const noexcept {
		return _searchPlusEnabledFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] bool isChannelInspectorEnabledFast() const noexcept {
		return _channelInspectorEnabledFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] bool isContactSelfNameEnabledFast() const noexcept {
		return _contactSelfNameEnabledFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] bool isRoundVideoDetectorEnabledFast() const noexcept {
		return _roundVideoDetectorEnabledFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] bool isAvatarRecencyRingEnabledFast() const noexcept {
		return _avatarRecencyRingEnabledFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] bool isAvatarRecencyRingShowHiddenFast() const noexcept {
		return _avatarRecencyRingShowHiddenFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] bool isAvatarRecencyRingSmoothGradientFast() const noexcept {
		return _avatarRecencyRingSmoothGradientFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] bool isUnifiedInChatAccountSwitcherEnabledFast() const noexcept {
		return _unifiedInChatAccountSwitcherEnabledFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] bool isUnifiedHubSortNewestFirstFast() const noexcept {
		return _unifiedHubSortNewestFirstFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] bool isWatchlistLiveToastEnabledFast() const noexcept {
		return _watchlistLiveToastEnabledFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] bool hasWatchlistUsersFast() const noexcept {
		return _hasWatchlistUsersFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] int ringVeryRecentMinFast() const noexcept {
		return _ringVeryRecentMinFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] int ringShortOfflineMinFast() const noexcept {
		return _ringShortOfflineMinFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] int ringMediumOfflineHoursFast() const noexcept {
		return _ringMediumOfflineHoursFast.load(std::memory_order_relaxed);
	}
	[[nodiscard]] int ringVeryLongDaysFast() const noexcept {
		return _ringVeryLongDaysFast.load(std::memory_order_relaxed);
	}

	// Suite A — per-account protection settings
	[[nodiscard]] AccountProtectionSettings protectionFor(uint64_t accountId) const;
	void setProtectionFor(uint64_t accountId, const AccountProtectionSettings &cfg);

	// Suite B — Intelligence settings
	[[nodiscard]] IntelligenceSettings intelligence() const;
	void setIntelligence(const IntelligenceSettings &cfg);

	// Suite C — Unified Contacts Activity Log settings
	[[nodiscard]] ActivityLogSettings activityLog() const;
	void setActivityLog(const ActivityLogSettings &cfg);

	// Suite D — Avatar Recency Ring & Unified Hub In-Chat Account Switcher settings
	[[nodiscard]] VisualAndHubSettings visualAndHub() const;
	void setVisualAndHub(const VisualAndHubSettings &cfg);

	// Suite E — Smart System Tray, Auto-Blur (Screen Share / Idle) & Global Boss Key
	[[nodiscard]] PrivacyAutomationSettings privacyAutomation() const;
	void setPrivacyAutomation(const PrivacyAutomationSettings &cfg);

	// Persisted (originAccountId, peerIdRaw) -> activeAccountId overrides for Unified Hub
	[[nodiscard]] std::map<std::pair<uint64_t, uint64_t>, uint64_t> unifiedHubActiveAccounts() const;
	void setUnifiedHubActiveAccounts(const std::map<std::pair<uint64_t, uint64_t>, uint64_t> &overrides);

	[[nodiscard]] rpl::producer<> changes() const {
		return _changes.events();
	}

private:
	Store() = default;

	void loadFromDisk();
	void syncFastAtomicsLocked();

	mutable std::mutex _mutex;
	bool _initialized = false;
	std::unordered_map<uint64_t, AccountProtectionSettings> _protection;
	IntelligenceSettings _intelligence;
	ActivityLogSettings _activityLog;
	VisualAndHubSettings _visualAndHub;
	PrivacyAutomationSettings _privacyAutomation;
	std::map<std::pair<uint64_t, uint64_t>, uint64_t> _unifiedHubActiveAccounts;

	std::atomic<bool> _activityLogEnabledFast{ true };
	std::atomic<bool> _searchPlusEnabledFast{ true };
	std::atomic<bool> _channelInspectorEnabledFast{ true };
	std::atomic<bool> _contactSelfNameEnabledFast{ true };
	std::atomic<bool> _roundVideoDetectorEnabledFast{ true };
	std::atomic<bool> _avatarRecencyRingEnabledFast{ true };
	std::atomic<bool> _avatarRecencyRingShowHiddenFast{ false };
	std::atomic<bool> _avatarRecencyRingSmoothGradientFast{ true };
	std::atomic<bool> _unifiedInChatAccountSwitcherEnabledFast{ true };
	std::atomic<bool> _unifiedHubSortNewestFirstFast{ true };
	std::atomic<bool> _watchlistLiveToastEnabledFast{ true };
	std::atomic<bool> _hasWatchlistUsersFast{ false };
	std::atomic<int> _ringVeryRecentMinFast{ 15 };
	std::atomic<int> _ringShortOfflineMinFast{ 120 };
	std::atomic<int> _ringMediumOfflineHoursFast{ 24 };
	std::atomic<int> _ringVeryLongDaysFast{ 7 };

	rpl::event_stream<> _changes;
};

} // namespace Ayu::UnifiedSettings

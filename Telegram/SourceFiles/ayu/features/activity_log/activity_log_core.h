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
#include <vector>

namespace Ayu::ActivityLog {

enum class EventType : int {
	Online = 0,
	Offline = 1,
	TypingDm = 2,
	TypingGroup = 3,
	NameChange = 4,
	UsernameChange = 5,
	PhotoChange = 6,
	GroupMessage = 7,
	GroupJoinLeave = 8,
};

struct ContactSnapshot {
	uint64_t userId = 0;
	std::string firstName;
	std::string lastName;
	std::string username;
	uint64_t photoId = 0;
	bool isOnline = false;
	bool statusSeeded = false;
	bool profileSeeded = false;
	int64_t onlineSinceMs = 0;
	int64_t updatedAtMs = 0;
};

struct ContactActivityRecord {
	int64_t id = 0;
	int64_t timestampMs = 0;
	uint64_t accountId = 0;
	uint64_t targetUserId = 0;
	EventType type = EventType::Online;
	std::string actionSubtype;
	uint64_t chatId = 0;
	std::string chatTitle;
	int64_t messageId = 0;
	int64_t topicId = 0;
	std::string oldValue;
	std::string newValue;
	int64_t durationSec = 0;
};

struct TrackerScopeConfig {
	bool enabled = true;
	bool watchlistOnly = false;
	bool trackOnlineOffline = true;
	bool trackTyping = true;
	bool trackProfileChanges = true;
	bool trackGroupActivity = true;
	int64_t typingDebounceMs = 18000;
	int64_t crossAccountDedupMs = 5000;
	std::unordered_set<uint64_t> watchlistUsers;
	std::unordered_set<uint64_t> excludedUsers;
	std::unordered_set<uint64_t> excludedAccounts;
};

// Pure diffing, debouncing, online-duration calculation, and multi-account
// deduplication engine for the Unified Contacts Activity Log.
class ActivityDiffEngine final {
public:
	void setConfig(const TrackerScopeConfig &cfg) {
		_cfg = cfg;
	}

	[[nodiscard]] const TrackerScopeConfig &config() const {
		return _cfg;
	}

	[[nodiscard]] bool shouldTrack(
			uint64_t accountId,
			uint64_t targetUserId,
			bool isContact) const {
		if (!_cfg.enabled || !accountId || !targetUserId) {
			return false;
		}
		if (_cfg.excludedAccounts.find(accountId) != _cfg.excludedAccounts.end()) {
			return false;
		}
		if (_cfg.excludedUsers.find(targetUserId) != _cfg.excludedUsers.end()) {
			return false;
		}
		if (_cfg.watchlistOnly) {
			return _cfg.watchlistUsers.find(targetUserId) != _cfg.watchlistUsers.end();
		}
		return isContact || (_cfg.watchlistUsers.find(targetUserId) != _cfg.watchlistUsers.end());
	}

	// Seeds snapshot silently (e.g. loaded from SQLite on boot or first contact hydration)
	// so startup never emits false change events. Never overwrites newer live snapshots.
	void seedSnapshot(ContactSnapshot snap, bool fromPersistentDb = false) {
		if (!snap.userId) {
			return;
		}
		if (fromPersistentDb && _snapshots.find(snap.userId) != _snapshots.end()) {
			return;
		}
		snap.profileSeeded = snap.profileSeeded
			|| !snap.firstName.empty()
			|| !snap.lastName.empty()
			|| !snap.username.empty()
			|| (snap.photoId != 0);
		if (!fromPersistentDb) {
			snap.statusSeeded = true;
		}
		_snapshots[snap.userId] = std::move(snap);
	}

	[[nodiscard]] std::optional<ContactSnapshot> snapshotFor(uint64_t userId) const {
		const auto it = _snapshots.find(userId);
		return (it != _snapshots.end()) ? std::optional(it->second) : std::nullopt;
	}

	// Processes a live status transition; computes online duration on ONLINE -> OFFLINE,
	// suppresses unchanged states, and deduplicates across multiple accounts.
	[[nodiscard]] std::optional<ContactActivityRecord> processStatusUpdate(
			uint64_t accountId,
			uint64_t targetUserId,
			bool isContact,
			bool nowOnline,
			int64_t nowMs) {
		if (!_cfg.trackOnlineOffline || !shouldTrack(accountId, targetUserId, isContact)) {
			return std::nullopt;
		}
		auto &snap = _snapshots[targetUserId];
		snap.userId = targetUserId;
		if (!snap.statusSeeded) {
			// First observation in this session: record baseline silently to avoid
			// boot/contact-hydration flood of fake "Became online" events.
			snap.statusSeeded = true;
			snap.isOnline = nowOnline;
			snap.onlineSinceMs = nowOnline ? nowMs : 0;
			snap.updatedAtMs = nowMs;
			return std::nullopt;
		}

		if (snap.isOnline == nowOnline) {
			return std::nullopt; // No actual transition
		}

		snap.isOnline = nowOnline;
		snap.updatedAtMs = nowMs;
		if (nowOnline) {
			snap.onlineSinceMs = nowMs;
			return emitIfNotDuplicate(ContactActivityRecord{
				.timestampMs = nowMs,
				.accountId = accountId,
				.targetUserId = targetUserId,
				.type = EventType::Online,
			});
		} else {
			const auto dur = (snap.onlineSinceMs > 0 && nowMs > snap.onlineSinceMs)
				? ((nowMs - snap.onlineSinceMs) / 1000)
				: 0;
			snap.onlineSinceMs = 0;
			return emitIfNotDuplicate(ContactActivityRecord{
				.timestampMs = nowMs,
				.accountId = accountId,
				.targetUserId = targetUserId,
				.type = EventType::Offline,
				.durationSec = dur,
			});
		}
	}

	// Compares incoming profile state against stored snapshot; emits only genuine changes.
	[[nodiscard]] std::vector<ContactActivityRecord> processProfileUpdate(
			uint64_t accountId,
			uint64_t targetUserId,
			bool isContact,
			const std::string &firstName,
			const std::string &lastName,
			const std::string &username,
			uint64_t photoId,
			int64_t nowMs) {
		std::vector<ContactActivityRecord> events;
		if (!_cfg.trackProfileChanges || !shouldTrack(accountId, targetUserId, isContact)) {
			return events;
		}
		auto &snap = _snapshots[targetUserId];
		snap.userId = targetUserId;
		if (!snap.profileSeeded) {
			snap.firstName = firstName;
			snap.lastName = lastName;
			snap.username = username;
			snap.photoId = photoId;
			snap.profileSeeded = true;
			snap.updatedAtMs = nowMs;
			return events; // Silent cold seed (even if status was observed earlier)
		}
		const auto oldFull = fullName(snap.firstName, snap.lastName);
		const auto newFull = fullName(firstName, lastName);
		if (!oldFull.empty() && !newFull.empty() && oldFull != newFull) {
			snap.firstName = firstName;
			snap.lastName = lastName;
			if (auto ev = emitIfNotDuplicate(ContactActivityRecord{
					.timestampMs = nowMs,
					.accountId = accountId,
					.targetUserId = targetUserId,
					.type = EventType::NameChange,
					.oldValue = oldFull,
					.newValue = newFull,
				})) {
				events.push_back(std::move(*ev));
			}
		} else if (oldFull.empty() && !newFull.empty()) {
			snap.firstName = firstName;
			snap.lastName = lastName;
		}

		if (snap.username != username) {
			const auto oldU = snap.username;
			snap.username = username;
			if (!oldU.empty() || !username.empty()) {
				if (auto ev = emitIfNotDuplicate(ContactActivityRecord{
						.timestampMs = nowMs,
						.accountId = accountId,
						.targetUserId = targetUserId,
						.type = EventType::UsernameChange,
						.oldValue = oldU,
						.newValue = username,
					})) {
					events.push_back(std::move(*ev));
				}
			}
		}

		if (photoId != 0 && snap.photoId != 0 && snap.photoId != photoId) {
			const auto oldP = std::to_string(snap.photoId);
			const auto newP = std::to_string(photoId);
			snap.photoId = photoId;
			if (auto ev = emitIfNotDuplicate(ContactActivityRecord{
					.timestampMs = nowMs,
					.accountId = accountId,
					.targetUserId = targetUserId,
					.type = EventType::PhotoChange,
					.oldValue = oldP,
					.newValue = newP,
				})) {
				events.push_back(std::move(*ev));
			}
		} else if (snap.photoId == 0 && photoId != 0) {
			snap.photoId = photoId;
		}

		snap.updatedAtMs = nowMs;
		return events;
	}

	// Debounces repeated Typing bursts within typingDebounceMs (default 18s).
	[[nodiscard]] std::optional<ContactActivityRecord> processTyping(
			uint64_t accountId,
			uint64_t targetUserId,
			bool isContact,
			bool isGroup,
			uint64_t chatId,
			const std::string &chatTitle,
			const std::string &actionSubtype,
			int64_t nowMs) {
		if (!_cfg.trackTyping || !shouldTrack(accountId, targetUserId, isContact)) {
			return std::nullopt;
		}
		const auto key = std::to_string(targetUserId) + ":" + std::to_string(isGroup ? chatId : 0);
		if (const auto it = _lastTypingMs.find(key);
			it != _lastTypingMs.end() && (nowMs - it->second) < _cfg.typingDebounceMs) {
			return std::nullopt;
		}
		_lastTypingMs[key] = nowMs;
		pruneOldKeys(_lastTypingMs, nowMs, _cfg.typingDebounceMs * 4);

		return emitIfNotDuplicate(ContactActivityRecord{
			.timestampMs = nowMs,
			.accountId = accountId,
			.targetUserId = targetUserId,
			.type = isGroup ? EventType::TypingGroup : EventType::TypingDm,
			.actionSubtype = actionSubtype,
			.chatId = isGroup ? chatId : 0,
			.chatTitle = isGroup ? chatTitle : std::string{},
		});
	}

	// Records shared group message or join/leave activity with chatId & messageId for deep navigation.
	[[nodiscard]] std::optional<ContactActivityRecord> processGroupActivity(
			uint64_t accountId,
			uint64_t targetUserId,
			bool isContact,
			EventType type,
			uint64_t chatId,
			const std::string &chatTitle,
			int64_t messageId,
			int64_t topicId,
			const std::string &detail,
			int64_t nowMs) {
		if (!_cfg.trackGroupActivity || !shouldTrack(accountId, targetUserId, isContact)) {
			return std::nullopt;
		}
		if (type != EventType::GroupMessage && type != EventType::GroupJoinLeave) {
			return std::nullopt;
		}
		return emitIfNotDuplicate(ContactActivityRecord{
			.timestampMs = nowMs,
			.accountId = accountId,
			.targetUserId = targetUserId,
			.type = type,
			.actionSubtype = detail,
			.chatId = chatId,
			.chatTitle = chatTitle,
			.messageId = messageId,
			.topicId = topicId,
		});
	}

	void clear() {
		_snapshots.clear();
		_lastTypingMs.clear();
		_recentDedupMs.clear();
	}

private:
	[[nodiscard]] static std::string fullName(const std::string &f, const std::string &l) {
		if (f.empty()) return l;
		if (l.empty()) return f;
		return f + " " + l;
	}

	static void pruneOldKeys(
			std::unordered_map<std::string, int64_t> &m,
			int64_t nowMs,
			int64_t maxAgeMs) {
		if (m.size() <= 512) {
			return;
		}
		for (auto it = m.begin(); it != m.end();) {
			if ((nowMs - it->second) > maxAgeMs) {
				it = m.erase(it);
			} else {
				++it;
			}
		}
	}

	[[nodiscard]] std::optional<ContactActivityRecord> emitIfNotDuplicate(
			ContactActivityRecord rec) {
		const auto key = std::to_string(rec.targetUserId)
			+ "|" + std::to_string(int(rec.type))
			+ "|" + std::to_string(rec.chatId)
			+ "|" + std::to_string(rec.messageId)
			+ "|" + rec.newValue;
		const auto it = _recentDedupMs.find(key);
		if (it != _recentDedupMs.end()
			&& (rec.timestampMs - it->second) < _cfg.crossAccountDedupMs) {
			return std::nullopt;
		}
		_recentDedupMs[key] = rec.timestampMs;
		pruneOldKeys(_recentDedupMs, rec.timestampMs, std::max<int64_t>(30000, _cfg.crossAccountDedupMs * 4));
		return rec;
	}

	TrackerScopeConfig _cfg;
	std::unordered_map<uint64_t, ContactSnapshot> _snapshots;
	std::unordered_map<std::string, int64_t> _lastTypingMs;
	std::unordered_map<std::string, int64_t> _recentDedupMs;
};

} // namespace Ayu::ActivityLog

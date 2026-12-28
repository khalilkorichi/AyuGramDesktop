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
#include <unordered_set>
#include <vector>

namespace Ayu::Intelligence {

struct GroupMemberSelectCandidate {
	uint64_t userId = 0;
	std::string displayName;
	std::string firstName;
	std::string username;
	bool isBot = false;
	bool isSelf = false;
	bool isDeleted = false;
	bool isSupport = false;
	bool isContact = false;
	bool hasIncomingMessage = false;
	bool isHidden = false;
	bool isOnline = false;
};

struct BulkSelectSummary {
	std::vector<GroupMemberSelectCandidate> recipients;
	int contactsCount = 0;
	int coldDmCount = 0;
	int skippedInvalidCount = 0;
};

[[nodiscard]] inline bool IsEligibleForManualBulkSelect(
		const GroupMemberSelectCandidate &c) noexcept {
	return c.userId != 0
		&& !c.isBot
		&& !c.isSelf
		&& !c.isDeleted
		&& !c.isSupport;
}

[[nodiscard]] inline bool IsStrictlyOnlineCandidate(
		const GroupMemberSelectCandidate &c) noexcept {
	return IsEligibleForManualBulkSelect(c) && !c.isHidden && c.isOnline;
}

[[nodiscard]] inline bool IsColdDmCandidate(
		const GroupMemberSelectCandidate &c) noexcept {
	return !c.isContact && !c.hasIncomingMessage;
}

// Manages deduplicated multi-selection of group members isolated per (accountId, groupPeerId)
// for instant In-Place Bulk DM handoff from Search+ Online & Members tabs.
class GroupBulkSelectCore final {
public:
	void resetScope(uint64_t accountId, uint64_t groupPeerId) {
		if (_accountId != accountId || _groupPeerId != groupPeerId) {
			_accountId = accountId;
			_groupPeerId = groupPeerId;
			_selected.clear();
			_orderedIds.clear();
		}
	}

	[[nodiscard]] uint64_t accountId() const noexcept {
		return _accountId;
	}
	[[nodiscard]] uint64_t groupPeerId() const noexcept {
		return _groupPeerId;
	}

	bool toggle(uint64_t userId) {
		if (!userId) {
			return false;
		}
		if (const auto it = _selected.find(userId); it != _selected.end()) {
			_selected.erase(it);
			_orderedIds.erase(
				std::remove(_orderedIds.begin(), _orderedIds.end(), userId),
				_orderedIds.end());
			return false;
		}
		_selected.insert(userId);
		_orderedIds.push_back(userId);
		return true;
	}

	void selectMany(const std::vector<uint64_t> &userIds) {
		for (const auto uid : userIds) {
			if (uid && _selected.insert(uid).second) {
				_orderedIds.push_back(uid);
			}
		}
	}

	void deselectMany(const std::vector<uint64_t> &userIds) {
		for (const auto uid : userIds) {
			if (_selected.erase(uid) > 0) {
				_orderedIds.erase(
					std::remove(_orderedIds.begin(), _orderedIds.end(), uid),
					_orderedIds.end());
			}
		}
	}

	void clear() {
		_selected.clear();
		_orderedIds.clear();
	}

	[[nodiscard]] bool isSelected(uint64_t userId) const noexcept {
		return userId != 0 && _selected.find(userId) != _selected.end();
	}

	[[nodiscard]] int count() const noexcept {
		return static_cast<int>(_selected.size());
	}

	[[nodiscard]] const std::unordered_set<uint64_t> &selectedIds() const noexcept {
		return _selected;
	}

	[[nodiscard]] const std::vector<uint64_t> &orderedSelectedIds() const noexcept {
		return _orderedIds;
	}

	[[nodiscard]] BulkSelectSummary buildFilteredSummary(
			const std::vector<GroupMemberSelectCandidate> &allCandidates,
			int maxRecipients = 200) const {
		BulkSelectSummary out;
		const auto limit = std::clamp(maxRecipients, 1, 500);
		std::unordered_set<uint64_t> seen;
		for (const auto &c : allCandidates) {
			if (!isSelected(c.userId)) {
				continue;
			}
			if (!IsEligibleForManualBulkSelect(c)) {
				++out.skippedInvalidCount;
				continue;
			}
			if (!seen.insert(c.userId).second) {
				continue;
			}
			if (static_cast<int>(out.recipients.size()) >= limit) {
				break;
			}
			if (IsColdDmCandidate(c)) {
				++out.coldDmCount;
			} else {
				++out.contactsCount;
			}
			out.recipients.push_back(c);
		}
		return out;
	}

private:
	uint64_t _accountId = 0;
	uint64_t _groupPeerId = 0;
	std::unordered_set<uint64_t> _selected;
	std::vector<uint64_t> _orderedIds;
};

} // namespace Ayu::Intelligence

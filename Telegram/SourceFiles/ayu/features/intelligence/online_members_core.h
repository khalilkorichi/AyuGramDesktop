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
#include <vector>

namespace Ayu::Intelligence {

enum class GroupFilterMode {
	All,
	OnlineNow,
	BySenders,
	LeftMembers,
};

struct GroupMessageRef {
	int64_t msgId = 0;
	uint64_t senderUserId = 0;
	int64_t dateSec = 0;
	bool senderIsCurrentMember = true;
};

struct MemberMessageRank {
	uint64_t userId = 0;
	int messageCount = 0;
	int64_t lastMessageDateSec = 0;
	bool isOnline = false;
};

// Pure event-driven online status tracker and group message filter/sorter.
// Strictly uses server-emitted UserStatusOnline expires timestamps; hidden last-seen
// users are never fabricated as online.
class OnlineMembersTrackerCore final {
public:
	static constexpr std::size_t kMaxUsersPerAccount = 4096;

	void updateUserStatus(
			uint64_t accountId,
			uint64_t userId,
			bool isOnline,
			int64_t onlineUntilUnixSec,
			int64_t nowUnixSec) {
		if (!accountId || !userId) {
			return;
		}
		auto &map = _onlineUntilByAccount[accountId];
		if (!isOnline || onlineUntilUnixSec <= nowUnixSec) {
			map.erase(userId);
			return;
		}
		if (map.size() >= kMaxUsersPerAccount) {
			for (auto it = map.begin(); it != map.end();) {
				if (it->second <= nowUnixSec) {
					it = map.erase(it);
				} else {
					++it;
				}
			}
			while (map.size() >= kMaxUsersPerAccount) {
				auto victim = map.end();
				for (auto it = map.begin(); it != map.end(); ++it) {
					if (it->first != userId
						&& (victim == map.end() || it->second < victim->second)) {
						victim = it;
					}
				}
				if (victim == map.end()) {
					break;
				}
				map.erase(victim);
			}
		}
		map[userId] = onlineUntilUnixSec;
	}

	[[nodiscard]] bool isUserOnline(
			uint64_t accountId,
			uint64_t userId,
			int64_t nowUnixSec) const {
		const auto accIt = _onlineUntilByAccount.find(accountId);
		if (accIt == _onlineUntilByAccount.end()) {
			return false;
		}
		const auto uIt = accIt->second.find(userId);
		return (uIt != accIt->second.end()) && (uIt->second > nowUnixSec);
	}

	[[nodiscard]] int countOnlineAmong(
			uint64_t accountId,
			const std::vector<uint64_t> &userIds,
			int64_t nowUnixSec) const {
		std::unordered_set<uint64_t> unique;
		auto count = 0;
		for (const auto uid : userIds) {
			if (uid && unique.insert(uid).second && isUserOnline(accountId, uid, nowUnixSec)) {
				++count;
			}
		}
		return count;
	}

	[[nodiscard]] std::vector<GroupMessageRef> filterMessages(
			uint64_t accountId,
			const std::vector<GroupMessageRef> &messages,
			GroupFilterMode mode,
			const std::unordered_set<uint64_t> &selectedSenders,
			int64_t nowUnixSec) const {
		std::vector<GroupMessageRef> out;
		out.reserve(messages.size());
		for (const auto &m : messages) {
			switch (mode) {
			case GroupFilterMode::All:
				out.push_back(m);
				break;
			case GroupFilterMode::OnlineNow:
				if (isUserOnline(accountId, m.senderUserId, nowUnixSec)) {
					out.push_back(m);
				}
				break;
			case GroupFilterMode::BySenders:
				if (selectedSenders.find(m.senderUserId) != selectedSenders.end()) {
					out.push_back(m);
				}
				break;
			case GroupFilterMode::LeftMembers:
				if (!m.senderIsCurrentMember) {
					out.push_back(m);
				}
				break;
			}
		}
		return out;
	}

	[[nodiscard]] std::vector<MemberMessageRank> rankMembers(
			uint64_t accountId,
			const std::vector<GroupMessageRef> &messages,
			int64_t nowUnixSec) const {
		std::unordered_map<uint64_t, MemberMessageRank> byUser;
		for (const auto &m : messages) {
			if (!m.senderUserId) {
				continue;
			}
			auto &r = byUser[m.senderUserId];
			r.userId = m.senderUserId;
			++r.messageCount;
			r.lastMessageDateSec = std::max(r.lastMessageDateSec, m.dateSec);
			r.isOnline = isUserOnline(accountId, m.senderUserId, nowUnixSec);
		}
		std::vector<MemberMessageRank> ranked;
		ranked.reserve(byUser.size());
		for (auto &[uid, rank] : byUser) {
			ranked.push_back(rank);
		}
		std::sort(ranked.begin(), ranked.end(), [](const MemberMessageRank &a, const MemberMessageRank &b) {
			if (a.isOnline != b.isOnline) {
				return a.isOnline > b.isOnline;
			}
			if (a.messageCount != b.messageCount) {
				return a.messageCount > b.messageCount;
			}
			return a.lastMessageDateSec > b.lastMessageDateSec;
		});
		return ranked;
	}

	void clearAccount(uint64_t accountId) {
		_onlineUntilByAccount.erase(accountId);
	}

private:
	std::unordered_map<uint64_t, std::unordered_map<uint64_t, int64_t>> _onlineUntilByAccount;
};

} // namespace Ayu::Intelligence

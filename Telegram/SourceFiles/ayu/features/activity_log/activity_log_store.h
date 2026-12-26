// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/activity_log/activity_log_core.h"
#include "ayu/features/activity_log/contact_insights_core.h"

#include <QtCore/QString>
#include <atomic>
#include <crl/crl_queue.h>
#include <functional>
#include <unordered_set>
#include <vector>

struct sqlite3;

namespace Ayu::ActivityLog {

enum class FilterCategory : int {
	All = 0,
	OnlineOffline = 1,
	Typing = 2,
	Profile = 3,
	Groups = 4,
};

struct ActivityQueryFilter {
	uint64_t accountId = 0;    // 0 = all accounts
	uint64_t targetUserId = 0; // 0 = all users
	FilterCategory category = FilterCategory::All;
	QString searchText;
	std::unordered_set<uint64_t> excludedUsers;
};

struct ExportResult {
	bool ok = false;
	int exportedRows = 0;
	QString error;
};

// Dedicated local SQLite store (./tdata/ayu_activity.db) running exclusively
// on a background crl::queue IO thread (Zero UI-thread disk I/O).
class ActivityLogStore final {
public:
	static ActivityLogStore &Instance();

	void initialize(Fn<void(std::vector<ContactSnapshot>)> onSnapshotsLoaded);

	void enqueueBatch(
		std::vector<ContactActivityRecord> events,
		std::vector<ContactSnapshot> snapshots);

	void queryPage(
		ActivityQueryFilter filter,
		int offset,
		int limit,
		Fn<void(std::vector<ContactActivityRecord>)> callbackOnMain);

	void queryTodayEventCount(Fn<void(int)> callbackOnMain);

	void queryContactInsights(
		uint64_t targetUserId,
		Fn<void(ContactInsightsSummary)> callbackOnMain);

	void exportFilteredEvents(
		ActivityQueryFilter filter,
		QString filePath,
		bool asJson,
		Fn<void(ExportResult)> callbackOnMain);

	void pruneRetention(int retentionDays, int maxRows);
	void deleteEventsForUser(uint64_t targetUserId, Fn<void()> doneOnMain = nullptr);
	void clearAll(Fn<void()> doneOnMain = nullptr);
	void shutdown();

private:
	ActivityLogStore() = default;
	~ActivityLogStore();

	bool ensureOpenOnWorker();
	void closeOnWorker();

	crl::queue _ioQueue;
	sqlite3 *_db = nullptr;
	std::atomic<bool> _isShutdown{ false };
};

} // namespace Ayu::ActivityLog

// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/activity_log/activity_log_store.h"

#include "ayu/libs/sqlite/sqlite3.h"

#include <QtCore/QDate>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QSaveFile>
#include <QtCore/QTime>
#include <crl/crl_on_main.h>

namespace Ayu::ActivityLog {
namespace {

constexpr auto kActivityDbPath = "./tdata/ayu_activity.db";

[[nodiscard]] std::string ColText(sqlite3_stmt *stmt, int col) {
	const auto raw = sqlite3_column_text(stmt, col);
	return raw ? std::string(reinterpret_cast<const char*>(raw)) : std::string();
}

[[nodiscard]] std::vector<ContactActivityRecord> QueryFilteredRowsOnWorker(
		sqlite3 *db,
		const ActivityQueryFilter &filter,
		int offset,
		int limit) {
	std::vector<ContactActivityRecord> rows;
	if (!db) {
		return rows;
	}
	std::string sql =
		"SELECT id, timestamp_ms, account_id, target_user_id, event_type, "
		"action_subtype, chat_id, chat_title, message_id, topic_id, old_value, new_value, duration_sec "
		"FROM contact_activity_events WHERE 1=1";
	if (filter.accountId > 0) {
		sql += " AND account_id = ?";
	}
	if (filter.targetUserId > 0) {
		sql += " AND target_user_id = ?";
	}
	std::vector<uint64_t> excludedSqlList;
	if (filter.targetUserId == 0 && !filter.excludedUsers.empty()) {
		excludedSqlList.reserve(std::min<std::size_t>(filter.excludedUsers.size(), 500));
		for (const auto uid : filter.excludedUsers) {
			if (uid > 0 && excludedSqlList.size() < 500) {
				excludedSqlList.push_back(uid);
			}
		}
		if (!excludedSqlList.empty()) {
			sql += " AND target_user_id NOT IN (";
			for (std::size_t i = 0; i < excludedSqlList.size(); ++i) {
				if (i > 0) sql += ",";
				sql += "?";
			}
			sql += ")";
		}
	}
	switch (filter.category) {
	case FilterCategory::OnlineOffline:
		sql += " AND event_type IN (0, 1)";
		break;
	case FilterCategory::Typing:
		sql += " AND event_type IN (2, 3)";
		break;
	case FilterCategory::Profile:
		sql += " AND event_type IN (4, 5, 6)";
		break;
	case FilterCategory::Groups:
		sql += " AND event_type IN (3, 7, 8)";
		break;
	case FilterCategory::All:
	default:
		break;
	}
	const auto hasSearch = !filter.searchText.trimmed().isEmpty();
	const auto likePattern = hasSearch
		? ("%" + filter.searchText.trimmed().toLower().toStdString() + "%")
		: std::string();
	if (hasSearch) {
		sql += " AND (LOWER(COALESCE(chat_title,'')) LIKE ? "
			"OR LOWER(COALESCE(old_value,'')) LIKE ? "
			"OR LOWER(COALESCE(new_value,'')) LIKE ? "
			"OR CAST(target_user_id AS TEXT) LIKE ?)";
	}
	sql += " ORDER BY timestamp_ms DESC LIMIT ? OFFSET ?;";

	sqlite3_stmt *stmt = nullptr;
	if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) == SQLITE_OK) {
		auto bindIdx = 1;
		if (filter.accountId > 0) {
			sqlite3_bind_int64(stmt, bindIdx++, static_cast<sqlite3_int64>(filter.accountId));
		}
		if (filter.targetUserId > 0) {
			sqlite3_bind_int64(stmt, bindIdx++, static_cast<sqlite3_int64>(filter.targetUserId));
		}
		for (const auto exUid : excludedSqlList) {
			sqlite3_bind_int64(stmt, bindIdx++, static_cast<sqlite3_int64>(exUid));
		}
		if (hasSearch) {
			for (int k = 0; k < 4; ++k) {
				sqlite3_bind_text(stmt, bindIdx++, likePattern.c_str(), -1, SQLITE_TRANSIENT);
			}
		}
		sqlite3_bind_int(stmt, bindIdx++, std::clamp(limit, 1, 25000));
		sqlite3_bind_int(stmt, bindIdx++, std::max(0, offset));

		while (sqlite3_step(stmt) == SQLITE_ROW) {
			ContactActivityRecord r;
			r.id = sqlite3_column_int64(stmt, 0);
			r.timestampMs = sqlite3_column_int64(stmt, 1);
			r.accountId = static_cast<uint64_t>(sqlite3_column_int64(stmt, 2));
			r.targetUserId = static_cast<uint64_t>(sqlite3_column_int64(stmt, 3));
			r.type = static_cast<EventType>(sqlite3_column_int(stmt, 4));
			r.actionSubtype = ColText(stmt, 5);
			r.chatId = static_cast<uint64_t>(sqlite3_column_int64(stmt, 6));
			r.chatTitle = ColText(stmt, 7);
			r.messageId = sqlite3_column_int64(stmt, 8);
			r.topicId = sqlite3_column_int64(stmt, 9);
			r.oldValue = ColText(stmt, 10);
			r.newValue = ColText(stmt, 11);
			r.durationSec = sqlite3_column_int64(stmt, 12);
			if (filter.targetUserId == 0
				&& !filter.excludedUsers.empty()
				&& filter.excludedUsers.find(r.targetUserId) != filter.excludedUsers.end()) {
				continue;
			}
			rows.push_back(std::move(r));
		}
		sqlite3_finalize(stmt);
	}
	return rows;
}

} // namespace

ActivityLogStore &ActivityLogStore::Instance() {
	static ActivityLogStore instance;
	return instance;
}

ActivityLogStore::~ActivityLogStore() {
	// Never call blocking _ioQueue.sync() during atexit static teardown (avoids exit deadlock).
	// Core::Application::~Application() calls shutdown() explicitly before Qt/ConCRT teardown.
	if (!_isShutdown.load(std::memory_order_acquire)) {
		closeOnWorker();
	}
}

bool ActivityLogStore::ensureOpenOnWorker() {
	if (_isShutdown.load(std::memory_order_acquire)) {
		return false;
	}
	if (_db) {
		return true;
	}
	QDir().mkpath(u"./tdata"_q);
	if (sqlite3_open(kActivityDbPath, &_db) != SQLITE_OK) {
		if (_db) {
			sqlite3_close(_db);
			_db = nullptr;
		}
		return false;
	}
	static constexpr auto kSchemaSql = R"SQL(
		PRAGMA journal_mode=WAL;
		PRAGMA synchronous=NORMAL;
		PRAGMA busy_timeout=3000;
		PRAGMA cache_size=-8000;
		PRAGMA temp_store=MEMORY;

		CREATE TABLE IF NOT EXISTS contact_activity_events (
			id INTEGER PRIMARY KEY AUTOINCREMENT,
			timestamp_ms INTEGER NOT NULL,
			account_id INTEGER NOT NULL,
			target_user_id INTEGER NOT NULL,
			event_type INTEGER NOT NULL,
			action_subtype TEXT,
			chat_id INTEGER DEFAULT 0,
			chat_title TEXT,
			message_id INTEGER DEFAULT 0,
			topic_id INTEGER DEFAULT 0,
			old_value TEXT,
			new_value TEXT,
			duration_sec INTEGER DEFAULT 0
		);

		CREATE TABLE IF NOT EXISTS contact_snapshots (
			user_id INTEGER PRIMARY KEY,
			first_name TEXT,
			last_name TEXT,
			username TEXT,
			photo_id INTEGER DEFAULT 0,
			last_online_ts INTEGER DEFAULT 0,
			updated_at_ms INTEGER DEFAULT 0
		);

		CREATE INDEX IF NOT EXISTS idx_act_ts
			ON contact_activity_events(timestamp_ms DESC);
		CREATE INDEX IF NOT EXISTS idx_act_user_ts
			ON contact_activity_events(target_user_id, timestamp_ms DESC);
		CREATE INDEX IF NOT EXISTS idx_act_type_ts
			ON contact_activity_events(event_type, timestamp_ms DESC);
		CREATE INDEX IF NOT EXISTS idx_act_acc_ts
			ON contact_activity_events(account_id, timestamp_ms DESC);
	)SQL";
	sqlite3_exec(_db, kSchemaSql, nullptr, nullptr, nullptr);
	return true;
}

void ActivityLogStore::closeOnWorker() {
	if (_db) {
		sqlite3_close(_db);
		_db = nullptr;
	}
}

void ActivityLogStore::initialize(
		Fn<void(std::vector<ContactSnapshot>)> onSnapshotsLoaded) {
	if (_isShutdown.load(std::memory_order_acquire)) {
		return;
	}
	_ioQueue.async([this, cb = std::move(onSnapshotsLoaded)]() mutable {
		std::vector<ContactSnapshot> loaded;
		if (ensureOpenOnWorker()) {
			sqlite3_stmt *stmt = nullptr;
			const auto sql = "SELECT user_id, first_name, last_name, username, photo_id, last_online_ts, updated_at_ms FROM contact_snapshots;";
			if (sqlite3_prepare_v2(_db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
				while (sqlite3_step(stmt) == SQLITE_ROW) {
					ContactSnapshot s;
					s.userId = static_cast<uint64_t>(sqlite3_column_int64(stmt, 0));
					s.firstName = ColText(stmt, 1);
					s.lastName = ColText(stmt, 2);
					s.username = ColText(stmt, 3);
					s.photoId = static_cast<uint64_t>(sqlite3_column_int64(stmt, 4));
					s.onlineSinceMs = sqlite3_column_int64(stmt, 5);
					s.updatedAtMs = sqlite3_column_int64(stmt, 6);
					s.isOnline = false; // Always start conservative across restarts
					loaded.push_back(std::move(s));
				}
				sqlite3_finalize(stmt);
			}
		}
		if (cb && !_isShutdown.load(std::memory_order_acquire)) {
			crl::on_main([cb = std::move(cb), loaded = std::move(loaded)]() mutable {
				cb(std::move(loaded));
			});
		}
	});
}

void ActivityLogStore::enqueueBatch(
		std::vector<ContactActivityRecord> events,
		std::vector<ContactSnapshot> snapshots) {
	if (_isShutdown.load(std::memory_order_acquire)
		|| (events.empty() && snapshots.empty())) {
		return;
	}
	_ioQueue.async([this, events = std::move(events), snapshots = std::move(snapshots)] {
		if (_isShutdown.load(std::memory_order_acquire) || !ensureOpenOnWorker()) {
			return;
		}
		if (sqlite3_exec(_db, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr) != SQLITE_OK) {
			return;
		}

		if (!events.empty()) {
			sqlite3_stmt *stmt = nullptr;
			const auto sql =
				"INSERT INTO contact_activity_events "
				"(timestamp_ms, account_id, target_user_id, event_type, action_subtype, "
				" chat_id, chat_title, message_id, topic_id, old_value, new_value, duration_sec) "
				"VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";
			if (sqlite3_prepare_v2(_db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
				for (const auto &e : events) {
					sqlite3_bind_int64(stmt, 1, e.timestampMs);
					sqlite3_bind_int64(stmt, 2, static_cast<sqlite3_int64>(e.accountId));
					sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(e.targetUserId));
					sqlite3_bind_int(stmt, 4, static_cast<int>(e.type));
					sqlite3_bind_text(stmt, 5, e.actionSubtype.c_str(), -1, SQLITE_TRANSIENT);
					sqlite3_bind_int64(stmt, 6, static_cast<sqlite3_int64>(e.chatId));
					sqlite3_bind_text(stmt, 7, e.chatTitle.c_str(), -1, SQLITE_TRANSIENT);
					sqlite3_bind_int64(stmt, 8, e.messageId);
					sqlite3_bind_int64(stmt, 9, e.topicId);
					sqlite3_bind_text(stmt, 10, e.oldValue.c_str(), -1, SQLITE_TRANSIENT);
					sqlite3_bind_text(stmt, 11, e.newValue.c_str(), -1, SQLITE_TRANSIENT);
					sqlite3_bind_int64(stmt, 12, e.durationSec);
					sqlite3_step(stmt);
					sqlite3_reset(stmt);
				}
				sqlite3_finalize(stmt);
			}
		}

		if (!snapshots.empty()) {
			sqlite3_stmt *stmt = nullptr;
			const auto sql =
				"INSERT OR REPLACE INTO contact_snapshots "
				"(user_id, first_name, last_name, username, photo_id, last_online_ts, updated_at_ms) "
				"VALUES (?, ?, ?, ?, ?, ?, ?);";
			if (sqlite3_prepare_v2(_db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
				for (const auto &s : snapshots) {
					sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(s.userId));
					sqlite3_bind_text(stmt, 2, s.firstName.c_str(), -1, SQLITE_TRANSIENT);
					sqlite3_bind_text(stmt, 3, s.lastName.c_str(), -1, SQLITE_TRANSIENT);
					sqlite3_bind_text(stmt, 4, s.username.c_str(), -1, SQLITE_TRANSIENT);
					sqlite3_bind_int64(stmt, 5, static_cast<sqlite3_int64>(s.photoId));
					sqlite3_bind_int64(stmt, 6, s.onlineSinceMs);
					sqlite3_bind_int64(stmt, 7, s.updatedAtMs);
					sqlite3_step(stmt);
					sqlite3_reset(stmt);
				}
				sqlite3_finalize(stmt);
			}
		}

		if (sqlite3_exec(_db, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK) {
			sqlite3_exec(_db, "ROLLBACK;", nullptr, nullptr, nullptr);
		}
	});
}

void ActivityLogStore::queryPage(
		ActivityQueryFilter filter,
		int offset,
		int limit,
		Fn<void(std::vector<ContactActivityRecord>)> callbackOnMain) {
	if (_isShutdown.load(std::memory_order_acquire)) {
		return;
	}
	_ioQueue.async([this, filter = std::move(filter), offset, limit, cb = std::move(callbackOnMain)]() mutable {
		std::vector<ContactActivityRecord> rows;
		if (ensureOpenOnWorker()) {
			rows = QueryFilteredRowsOnWorker(_db, filter, offset, std::clamp(limit, 1, 200));
		}
		if (cb && !_isShutdown.load(std::memory_order_acquire)) {
			crl::on_main([cb = std::move(cb), rows = std::move(rows)]() mutable {
				cb(std::move(rows));
			});
		}
	});
}

void ActivityLogStore::queryTodayEventCount(Fn<void(int)> callbackOnMain) {
	if (_isShutdown.load(std::memory_order_acquire)) {
		return;
	}
	const auto todayStartMs = QDateTime(QDate::currentDate(), QTime(0, 0, 0)).toMSecsSinceEpoch();
	_ioQueue.async([this, todayStartMs, cb = std::move(callbackOnMain)]() mutable {
		int count = 0;
		if (ensureOpenOnWorker()) {
			sqlite3_stmt *stmt = nullptr;
			if (sqlite3_prepare_v2(
					_db,
					"SELECT COUNT(*) FROM contact_activity_events WHERE timestamp_ms >= ?;",
					-1,
					&stmt,
					nullptr) == SQLITE_OK) {
				sqlite3_bind_int64(stmt, 1, todayStartMs);
				if (sqlite3_step(stmt) == SQLITE_ROW) {
					count = sqlite3_column_int(stmt, 0);
				}
				sqlite3_finalize(stmt);
			}
		}
		if (cb && !_isShutdown.load(std::memory_order_acquire)) {
			crl::on_main([cb = std::move(cb), count]() mutable {
				cb(count);
			});
		}
	});
}

void ActivityLogStore::queryContactInsights(
		uint64_t targetUserId,
		Fn<void(ContactInsightsSummary)> callbackOnMain) {
	if (!targetUserId || _isShutdown.load(std::memory_order_acquire)) {
		return;
	}
	const auto todayStartMs = QDateTime(QDate::currentDate(), QTime(0, 0, 0)).toMSecsSinceEpoch();
	const auto tzOffsetSec = QDateTime::currentDateTime().offsetFromUtc();
	_ioQueue.async([this, targetUserId, todayStartMs, tzOffsetSec, cb = std::move(callbackOnMain)]() mutable {
		ContactInsightsSummary summary;
		if (ensureOpenOnWorker()) {
			ActivityQueryFilter filter;
			filter.targetUserId = targetUserId;
			const auto rows = QueryFilteredRowsOnWorker(_db, filter, 0, 5000);
			summary = ComputeContactInsights(rows, todayStartMs, tzOffsetSec);
		}
		if (cb && !_isShutdown.load(std::memory_order_acquire)) {
			crl::on_main([cb = std::move(cb), summary = std::move(summary)]() mutable {
				cb(summary);
			});
		}
	});
}

void ActivityLogStore::exportFilteredEvents(
		ActivityQueryFilter filter,
		QString filePath,
		bool asJson,
		Fn<void(ExportResult)> callbackOnMain) {
	if (filePath.trimmed().isEmpty() || _isShutdown.load(std::memory_order_acquire)) {
		return;
	}
	_ioQueue.async([this, filter = std::move(filter), filePath = std::move(filePath), asJson, cb = std::move(callbackOnMain)]() mutable {
		ExportResult res;
		if (!ensureOpenOnWorker()) {
			res.error = u"Database unavailable"_q;
		} else {
			const auto rows = QueryFilteredRowsOnWorker(_db, filter, 0, 25000);
			const auto payload = asJson
				? FormatEventsAsJson(rows)
				: FormatEventsAsCsv(rows);
			QSaveFile outFile(filePath);
			if (!outFile.open(QIODevice::WriteOnly)) {
				res.error = outFile.errorString();
			} else {
				const auto written = outFile.write(
					payload.data(),
					static_cast<qint64>(payload.size()));
				if (written == static_cast<qint64>(payload.size()) && outFile.commit()) {
					res.ok = true;
					res.exportedRows = static_cast<int>(rows.size());
				} else {
					res.error = outFile.errorString();
				}
			}
		}
		if (cb && !_isShutdown.load(std::memory_order_acquire)) {
			crl::on_main([cb = std::move(cb), res = std::move(res)]() mutable {
				cb(res);
			});
		}
	});
}

void ActivityLogStore::pruneRetention(int retentionDays, int maxRows) {
	if (_isShutdown.load(std::memory_order_acquire)) {
		return;
	}
	const auto nowMs = QDateTime::currentMSecsSinceEpoch();
	const auto cutoffMs = nowMs - int64_t(std::max(1, retentionDays)) * 86400LL * 1000LL;
	const auto cap = std::max(500, maxRows);
	_ioQueue.async([this, cutoffMs, cap] {
		if (!ensureOpenOnWorker()) {
			return;
		}
		sqlite3_stmt *stmt = nullptr;
		if (sqlite3_prepare_v2(
				_db,
				"DELETE FROM contact_activity_events WHERE timestamp_ms < ?;",
				-1,
				&stmt,
				nullptr) == SQLITE_OK) {
			sqlite3_bind_int64(stmt, 1, cutoffMs);
			sqlite3_step(stmt);
			sqlite3_finalize(stmt);
		}
		if (sqlite3_prepare_v2(
				_db,
				"DELETE FROM contact_activity_events WHERE timestamp_ms < ("
				"SELECT timestamp_ms FROM contact_activity_events ORDER BY timestamp_ms DESC LIMIT 1 OFFSET ?"
				");",
				-1,
				&stmt,
				nullptr) == SQLITE_OK) {
			sqlite3_bind_int(stmt, 1, cap);
			sqlite3_step(stmt);
			sqlite3_finalize(stmt);
		}
	});
}

void ActivityLogStore::deleteEventsForUser(
		uint64_t targetUserId,
		Fn<void()> doneOnMain) {
	if (!targetUserId || _isShutdown.load(std::memory_order_acquire)) {
		return;
	}
	_ioQueue.async([this, targetUserId, cb = std::move(doneOnMain)]() mutable {
		if (!_isShutdown.load(std::memory_order_acquire) && ensureOpenOnWorker()) {
			sqlite3_stmt *stmt = nullptr;
			if (sqlite3_prepare_v2(
					_db,
					"DELETE FROM contact_activity_events WHERE target_user_id = ?;",
					-1,
					&stmt,
					nullptr) == SQLITE_OK) {
				sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(targetUserId));
				sqlite3_step(stmt);
				sqlite3_finalize(stmt);
			}
			stmt = nullptr;
			if (sqlite3_prepare_v2(
					_db,
					"DELETE FROM contact_snapshots WHERE user_id = ?;",
					-1,
					&stmt,
					nullptr) == SQLITE_OK) {
				sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(targetUserId));
				sqlite3_step(stmt);
				sqlite3_finalize(stmt);
			}
		}
		if (cb && !_isShutdown.load(std::memory_order_acquire)) {
			crl::on_main(std::move(cb));
		}
	});
}

void ActivityLogStore::clearAll(Fn<void()> doneOnMain) {
	if (_isShutdown.load(std::memory_order_acquire)) {
		return;
	}
	_ioQueue.async([this, cb = std::move(doneOnMain)]() mutable {
		if (!_isShutdown.load(std::memory_order_acquire) && ensureOpenOnWorker()) {
			sqlite3_exec(_db, "DELETE FROM contact_activity_events;", nullptr, nullptr, nullptr);
		}
		if (cb && !_isShutdown.load(std::memory_order_acquire)) {
			crl::on_main(std::move(cb));
		}
	});
}

void ActivityLogStore::shutdown() {
	if (_isShutdown.exchange(true, std::memory_order_acq_rel)) {
		return;
	}
	_ioQueue.sync([this] {
		closeOnWorker();
	});
}

} // namespace Ayu::ActivityLog

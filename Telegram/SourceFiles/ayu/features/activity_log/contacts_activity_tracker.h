// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/activity_log/activity_log_core.h"
#include "ayu/features/activity_log/watchlist_toast_core.h"
#include "base/basic_types.h"
#include "base/timer.h"

#include <unordered_map>
#include <vector>

namespace Main {
class Session;
} // namespace Main

namespace Ayu::ActivityLog {

// Passive, strictly event-driven multi-account contacts activity tracker.
// Zero polling, Zero UI-thread DB writes (batched flush every 3s on background IO queue).
class ContactsActivityTracker final {
public:
	static ContactsActivityTracker &Instance();

	void initialize();
	void attachSession(not_null<Main::Session*> session);
	void detachSession(uint64 accountId);

	// Called passively from Updates::handleSendActionUpdate (zero polling).
	void onRawSendAction(
		not_null<Main::Session*> session,
		PeerId peerId,
		PeerId fromId,
		const MTPSendMessageAction &action);

	void flushNow();
	void resetTodayCount();
	void shutdown();

	[[nodiscard]] int todayEventsCount() const noexcept {
		return _todayCount.current();
	}
	[[nodiscard]] rpl::producer<int> todayEventsCountValue() const {
		return _todayCount.value();
	}

	[[nodiscard]] rpl::producer<> eventsAdded() const {
		return _eventsAdded.events();
	}
	[[nodiscard]] rpl::producer<std::vector<ContactActivityRecord>> eventsFlushedBatch() const {
		return _eventsFlushedBatch.events();
	}

private:
	ContactsActivityTracker();

	void syncConfig();
	void queueEvent(ContactActivityRecord rec, std::optional<ContactSnapshot> updatedSnap);
	void maybeEmitWatchlistToast(const ContactActivityRecord &rec);

	bool _initialized = false;
	bool _dbSeeded = false;
	ActivityDiffEngine _engine;
	WatchlistToastGate _watchlistToastGate;
	int64_t _todayJulianDay = 0;
	rpl::variable<int> _todayCount = 0;
	base::Timer _flushTimer;
	base::Timer _pruneTimer;
	std::vector<ContactActivityRecord> _pendingEvents;
	std::unordered_map<uint64_t, ContactSnapshot> _pendingSnapshots;
	std::unordered_map<uint64, rpl::lifetime> _sessionLifetimes;
	rpl::event_stream<> _eventsAdded;
	rpl::event_stream<std::vector<ContactActivityRecord>> _eventsFlushedBatch;
	rpl::lifetime _lifetime;
};

} // namespace Ayu::ActivityLog

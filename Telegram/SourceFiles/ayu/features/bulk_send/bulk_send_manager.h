// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base/timer.h"

#include <QtCore/QString>
#include <unordered_set>
#include <vector>

namespace Ayu::BulkSend {

struct Recipient {
	uint64 userId = 0;
	QString displayName;
	QString firstName;
	QString username;
	bool alreadyMessaged = false;
};

enum class JobState {
	Idle,
	Running,
	Paused,
	FloodWait,
	Completed,
	Cancelled,
};

struct StatusSnapshot {
	JobState state = JobState::Idle;
	uint64 accountUserId = 0;
	int total = 0;
	int sent = 0;
	int failed = 0;
	int skipped = 0;
	int currentIndex = 0;
	int nextDelaySec = 0;
	bool peerFloodHit = false;
	QString currentRecipient;
	QString lastStatus;
};

[[nodiscard]] QString RenderMessageTemplate(
	const QString &tmpl,
	const Recipient &recipient);

class Manager final {
public:
	static Manager &Instance();

	void start(
		uint64 accountUserId,
		std::vector<Recipient> recipients,
		QString messageTemplate,
		int minDelaySec,
		int maxDelaySec,
		bool skipPreviouslyMessaged);

	void pause();
	void resume();
	void cancel();

	[[nodiscard]] StatusSnapshot snapshot() const {
		return _status.current();
	}
	[[nodiscard]] rpl::producer<StatusSnapshot> statusValue() const {
		return _status.value();
	}
	[[nodiscard]] bool isActive() const;
	[[nodiscard]] bool hadPeerFlood(uint64 accountUserId) const;

private:
	Manager();
	void scheduleNext(int delaySec);
	void processNext();
	void publishStatus();
	[[nodiscard]] int pickNextDelaySec() const;

	base::Timer _timer;
	uint64 _accountUserId = 0;
	std::vector<Recipient> _recipients;
	QString _messageTemplate;
	int _minDelaySec = 15;
	int _maxDelaySec = 30;
	bool _skipPreviouslyMessaged = true;

	JobState _state = JobState::Idle;
	int _index = 0;
	int _sent = 0;
	int _failed = 0;
	int _skipped = 0;
	int _nextDelaySec = 0;
	bool _inFlight = false;
	bool _peerFloodHit = false;
	QString _currentRecipient;
	QString _lastStatus;
	std::unordered_set<uint64> _peerFloodAccounts;
	rpl::variable<StatusSnapshot> _status;

};

} // namespace Ayu::BulkSend

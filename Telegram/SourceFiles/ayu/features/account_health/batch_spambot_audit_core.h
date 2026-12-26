// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <algorithm>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace Ayu::AccountHealth {

inline constexpr int kBatchMinJitterMs = 3000;
inline constexpr int kBatchMaxJitterMs = 5000;

enum class BatchAuditPhase : int {
	Idle = 0,
	CheckingAccount = 1,
	WaitingJitter = 2,
	Completed = 3,
	Cancelled = 4,
};

struct BatchAuditProgress {
	BatchAuditPhase phase = BatchAuditPhase::Idle;
	int total = 0;
	int completed = 0;
	uint64_t currentAccountId = 0;
	int pendingJitterMs = 0;

	[[nodiscard]] bool isActive() const noexcept {
		return phase == BatchAuditPhase::CheckingAccount
			|| phase == BatchAuditPhase::WaitingJitter;
	}
};

struct BatchKpiSummary {
	int total = 0;
	int clean = 0;
	int limited = 0;
	int unchecked = 0;
	int checking = 0;
	int error = 0;
};

[[nodiscard]] inline int ClampBatchJitterMs(int rawMs) noexcept {
	return std::clamp(rawMs, kBatchMinJitterMs, kBatchMaxJitterMs);
}

[[nodiscard]] inline int PickBatchJitterMs(uint32_t randomVal) noexcept {
	const auto span = static_cast<uint32_t>(kBatchMaxJitterMs - kBatchMinJitterMs + 1);
	return kBatchMinJitterMs + static_cast<int>(randomVal % span);
}

// Aggregates SpamStatus raw enum values (0=Unknown, 1=Checking, 2=Clean, 3=LimitedTemp, 4=LimitedPermanent, 5=Error).
[[nodiscard]] inline BatchKpiSummary ComputeBatchKpi(const std::vector<int> &statusCodes) noexcept {
	BatchKpiSummary out;
	out.total = static_cast<int>(statusCodes.size());
	for (const auto code : statusCodes) {
		switch (code) {
		case 2:
			++out.clean;
			break;
		case 3:
		case 4:
			++out.limited;
			break;
		case 1:
			++out.checking;
			break;
		case 5:
			++out.error;
			break;
		case 0:
		default:
			++out.unchecked;
			break;
		}
	}
	return out;
}

// Pure sequential state machine for multi-account @SpamBot batch audits with 3-5s random jitter.
class BatchAuditQueue final {
public:
	struct FinishStep {
		bool handled = false;
		bool waitJitter = false;
		int jitterMs = 0;
		bool completed = false;
	};

	bool start(const std::vector<uint64_t> &accountIds) {
		_queue.clear();
		std::unordered_set<uint64_t> seen;
		for (const auto id : accountIds) {
			if (id > 0 && seen.insert(id).second) {
				_queue.push_back(id);
			}
		}
		if (_queue.empty()) {
			_progress = {};
			return false;
		}
		_nextIndex = 1;
		_progress.phase = BatchAuditPhase::CheckingAccount;
		_progress.total = static_cast<int>(_queue.size());
		_progress.completed = 0;
		_progress.currentAccountId = _queue[0];
		_progress.pendingJitterMs = 0;
		return true;
	}

	FinishStep onAccountFinished(uint64_t accountId, uint32_t randomVal) {
		FinishStep step;
		if (_progress.phase != BatchAuditPhase::CheckingAccount
			|| accountId == 0
			|| accountId != _progress.currentAccountId) {
			return step;
		}
		step.handled = true;
		++_progress.completed;

		if (_nextIndex < _queue.size()) {
			const auto jitter = PickBatchJitterMs(randomVal);
			_progress.phase = BatchAuditPhase::WaitingJitter;
			_progress.currentAccountId = 0;
			_progress.pendingJitterMs = jitter;
			step.waitJitter = true;
			step.jitterMs = jitter;
			return step;
		}

		_progress.phase = BatchAuditPhase::Completed;
		_progress.currentAccountId = 0;
		_progress.pendingJitterMs = 0;
		step.completed = true;
		return step;
	}

	[[nodiscard]] uint64_t onJitterElapsed() {
		if (_progress.phase != BatchAuditPhase::WaitingJitter
			|| _nextIndex >= _queue.size()) {
			return 0;
		}
		const auto nextId = _queue[_nextIndex++];
		_progress.phase = BatchAuditPhase::CheckingAccount;
		_progress.currentAccountId = nextId;
		_progress.pendingJitterMs = 0;
		return nextId;
	}

	void cancel() {
		if (!_progress.isActive()) {
			return;
		}
		_queue.clear();
		_nextIndex = 0;
		_progress.phase = BatchAuditPhase::Cancelled;
		_progress.currentAccountId = 0;
		_progress.pendingJitterMs = 0;
	}

	void reset() {
		_queue.clear();
		_nextIndex = 0;
		_progress = {};
	}

	[[nodiscard]] const BatchAuditProgress &progress() const noexcept {
		return _progress;
	}

private:
	std::vector<uint64_t> _queue;
	std::size_t _nextIndex = 0;
	BatchAuditProgress _progress;
};

} // namespace Ayu::AccountHealth

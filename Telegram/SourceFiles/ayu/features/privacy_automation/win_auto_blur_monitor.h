// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/privacy_automation/auto_blur_guard_core.h"
#include "base/basic_types.h"
#include "base/timer.h"

#include <QtCore/QString>
#include <atomic>
#include <crl/crl_queue.h>
#include <memory>
#include <string>
#include <vector>

namespace Ayu::PrivacyAutomation {

// Background Win32 monitor for Screen Share / Recording tools and User Idle detection.
// Runs CreateToolhelp32Snapshot + EnumWindows + GetLastInputInfo strictly off the UI thread
// on a dedicated crl::queue, and stops its timer completely (0 Win32 calls, 0 CPU) when disabled.
class WinAutoBlurMonitor final {
public:
	using StateCallback = Fn<void(const AutoBlurGuardOutcome &)>;

	WinAutoBlurMonitor();
	~WinAutoBlurMonitor();

	void setCallback(StateCallback cb);
	void applyConfig(
		bool screenShareEnabled,
		bool idleEnabled,
		int idleThresholdMinutes,
		const QString &customProcessList);
	void shutdown();

	[[nodiscard]] bool isRunning() const noexcept {
		return _pollTimer.isActive();
	}

private:
	void dispatchProbe();
	void handleProbeResult(
		bool screenShareDetected,
		std::string screenShareSource,
		uint32_t idleMs);
	void emitIfChanged(const AutoBlurGuardOutcome &outcome);

	struct SharedState {
		std::atomic<bool> shutdown{ false };
		std::atomic<bool> probeInFlight{ false };
	};

	crl::queue _probeQueue;
	base::Timer _pollTimer;
	AutoBlurGuardStateMachine _stateMachine;
	AutoBlurGuardOutcome _lastEmitted;
	StateCallback _callback;

	bool _hasAppliedConfig = false;
	bool _screenShareEnabled = false;
	bool _idleEnabled = false;
	int _idleThresholdMinutes = 5;
	QString _lastCustomProcessRaw;
	std::vector<std::string> _watchedProcesses;

	std::shared_ptr<SharedState> _shared;
	std::shared_ptr<bool> _alive;
};

} // namespace Ayu::PrivacyAutomation

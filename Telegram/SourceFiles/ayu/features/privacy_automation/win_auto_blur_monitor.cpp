// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/privacy_automation/win_auto_blur_monitor.h"

#include <crl/crl_on_main.h>
#include <unordered_map>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#endif // Q_OS_WIN

namespace Ayu::PrivacyAutomation {
namespace {

constexpr auto kNormalPollIntervalMs = crl::time(4500);
constexpr auto kActiveIdlePollIntervalMs = crl::time(2000);

#ifdef Q_OS_WIN

// Deterministic RAII wrapper guaranteeing CloseHandle on every exit path.
struct ScopedWinHandle final {
	HANDLE handle = INVALID_HANDLE_VALUE;
	explicit ScopedWinHandle(HANDLE h) noexcept : handle(h) {}
	~ScopedWinHandle() {
		if (handle != nullptr && handle != INVALID_HANDLE_VALUE) {
			::CloseHandle(handle);
		}
	}
	ScopedWinHandle(const ScopedWinHandle &) = delete;
	ScopedWinHandle &operator=(const ScopedWinHandle &) = delete;
	[[nodiscard]] bool valid() const noexcept {
		return handle != nullptr && handle != INVALID_HANDLE_VALUE;
	}
};

[[nodiscard]] std::string WideToUtf8(const wchar_t *wide, int len = -1) {
	if (!wide) {
		return {};
	}
	const auto needed = ::WideCharToMultiByte(
		CP_UTF8,
		0,
		wide,
		len,
		nullptr,
		0,
		nullptr,
		nullptr);
	if (needed <= 0) {
		return {};
	}
	std::string out(static_cast<std::size_t>(needed), '\0');
	::WideCharToMultiByte(
		CP_UTF8,
		0,
		wide,
		len,
		out.data(),
		needed,
		nullptr,
		nullptr);
	if (len == -1 && !out.empty() && out.back() == '\0') {
		out.pop_back();
	}
	return out;
}

struct EnumWindowsContext {
	DWORD selfPid = 0;
	const std::unordered_map<DWORD, std::string> *pidToExe = nullptr;
	std::string matchedSource;
};

BOOL CALLBACK EnumVisibleWindowsProc(HWND hwnd, LPARAM lParam) {
	auto *ctx = reinterpret_cast<EnumWindowsContext*>(lParam);
	if (!ctx || !ctx->matchedSource.empty()) {
		return FALSE;
	}
	if (!::IsWindowVisible(hwnd)) {
		return TRUE;
	}
	DWORD wpid = 0;
	::GetWindowThreadProcessId(hwnd, &wpid);
	if (wpid == 0 || wpid == ctx->selfPid) {
		return TRUE;
	}
	const auto textLen = ::GetWindowTextLengthW(hwnd);
	if (textLen <= 0) {
		return TRUE;
	}
	wchar_t titleBuf[512] = {};
	const auto copied = ::GetWindowTextW(hwnd, titleBuf, 511);
	if (copied <= 0) {
		return TRUE;
	}
	std::string procName;
	if (ctx->pidToExe) {
		if (const auto it = ctx->pidToExe->find(wpid); it != ctx->pidToExe->end()) {
			procName = it->second;
		}
	}
	const auto titleUtf8 = WideToUtf8(titleBuf, copied);
	auto matched = MatchScreenShareWindowTitle(titleUtf8, procName, false);
	if (!matched.empty()) {
		ctx->matchedSource = std::move(matched);
		return FALSE;
	}
	return TRUE;
}

struct WinProbeResult {
	bool screenShareDetected = false;
	std::string screenShareSource;
	uint32_t idleMs = 0;
};

[[nodiscard]] WinProbeResult RunWin32ProbeOnWorker(
		bool checkScreenShare,
		bool checkIdle,
		const std::vector<std::string> &watchedProcesses) {
	WinProbeResult res;

	if (checkScreenShare) {
		const auto selfPid = ::GetCurrentProcessId();
		std::unordered_map<DWORD, std::string> pidToExe;
		pidToExe.reserve(256);
		ScopedWinHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
		if (snap.valid()) {
			PROCESSENTRY32W pe = {};
			pe.dwSize = sizeof(pe);
			if (::Process32FirstW(snap.handle, &pe)) {
				do {
					if (pe.th32ProcessID == selfPid) {
						continue;
					}
					const auto exeUtf8 = WideToUtf8(pe.szExeFile);
					if (!exeUtf8.empty()) {
						auto matched = MatchWatchedProcess(exeUtf8, watchedProcesses);
						if (!matched.empty()) {
							res.screenShareDetected = true;
							res.screenShareSource = std::move(matched);
							break;
						}
						pidToExe.emplace(pe.th32ProcessID, exeUtf8);
					}
				} while (::Process32NextW(snap.handle, &pe));
			}
		}

		// If no watched recording/sharing binary matched, inspect visible browser/meeting windows.
		if (!res.screenShareDetected) {
			EnumWindowsContext ctx;
			ctx.selfPid = selfPid;
			ctx.pidToExe = &pidToExe;
			::EnumWindows(&EnumVisibleWindowsProc, reinterpret_cast<LPARAM>(&ctx));
			if (!ctx.matchedSource.empty()) {
				res.screenShareDetected = true;
				res.screenShareSource = std::move(ctx.matchedSource);
			}
		}
	}

	if (checkIdle) {
		LASTINPUTINFO lii = {};
		lii.cbSize = sizeof(lii);
		if (::GetLastInputInfo(&lii)) {
			const auto nowTick = static_cast<uint32_t>(::GetTickCount());
			res.idleMs = ComputeIdleMs32(nowTick, static_cast<uint32_t>(lii.dwTime));
		}
	}

	return res;
}

#endif // Q_OS_WIN

} // namespace

WinAutoBlurMonitor::WinAutoBlurMonitor()
: _pollTimer([=] { dispatchProbe(); })
, _shared(std::make_shared<SharedState>())
, _alive(std::make_shared<bool>(true)) {
}

WinAutoBlurMonitor::~WinAutoBlurMonitor() {
	shutdown();
}

void WinAutoBlurMonitor::setCallback(StateCallback cb) {
	_callback = std::move(cb);
}

void WinAutoBlurMonitor::applyConfig(
		bool screenShareEnabled,
		bool idleEnabled,
		int idleThresholdMinutes,
		const QString &customProcessList) {
	if (!_shared || _shared->shutdown.load(std::memory_order_acquire)) {
		return;
	}
	const auto clampedMin = std::clamp(idleThresholdMinutes, 1, 240);
	if (_hasAppliedConfig
		&& _screenShareEnabled == screenShareEnabled
		&& _idleEnabled == idleEnabled
		&& _idleThresholdMinutes == clampedMin
		&& _lastCustomProcessRaw == customProcessList) {
		return;
	}
	_hasAppliedConfig = true;
	_screenShareEnabled = screenShareEnabled;
	_idleEnabled = idleEnabled;
	_idleThresholdMinutes = clampedMin;
	_lastCustomProcessRaw = customProcessList;

	// Preserve an explicitly saved empty process list (still detects browser meeting window titles).
	_watchedProcesses = ParseCustomProcessList(customProcessList.toStdString());

	// Zero Overhead guarantee: when both features are disabled, stop timer completely (0 Win32 calls).
	if (!_screenShareEnabled && !_idleEnabled) {
		_pollTimer.cancel();
		_stateMachine.reset();
		emitIfChanged(AutoBlurGuardOutcome{});
		return;
	}

	// Immediately clear whichever sub-feature was disabled while keeping the other active.
	if (!_screenShareEnabled || !_idleEnabled) {
		const auto outcome = _stateMachine.evaluate(AutoBlurProbeInput{
			.screenShareEnabled = _screenShareEnabled,
			.idleEnabled = _idleEnabled,
			.idleThresholdMinutes = _idleThresholdMinutes,
			.screenShareDetectedNow = _lastEmitted.screenShareActive && _screenShareEnabled,
			.screenShareSourceNow = _lastEmitted.screenShareReason,
			.idleMsNow = _lastEmitted.idleActive && _idleEnabled
				? static_cast<uint32_t>(_idleThresholdMinutes) * 60000u
				: 0u,
			.monotonicNowMs = static_cast<int64_t>(crl::now()),
		});
		emitIfChanged(outcome);
	}

	const auto interval = _lastEmitted.idleActive
		? kActiveIdlePollIntervalMs
		: kNormalPollIntervalMs;
	_pollTimer.callEach(interval);
	dispatchProbe();
}

void WinAutoBlurMonitor::dispatchProbe() {
	if (!_shared
		|| _shared->shutdown.load(std::memory_order_acquire)
		|| (!_screenShareEnabled && !_idleEnabled)) {
		return;
	}
	auto expected = false;
	if (!_shared->probeInFlight.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
		return;
	}

	const auto checkShare = _screenShareEnabled;
	const auto checkIdle = _idleEnabled;
	auto watchedCopy = _watchedProcesses;
	const auto shared = _shared;
	const auto weakAlive = std::weak_ptr<bool>(_alive);
	auto *self = this;

	_probeQueue.async([self, shared, weakAlive, checkShare, checkIdle, watched = std::move(watchedCopy)]() mutable {
#ifdef Q_OS_WIN
		WinProbeResult probe;
		if (!shared->shutdown.load(std::memory_order_acquire)) {
			probe = RunWin32ProbeOnWorker(checkShare, checkIdle, watched);
		}
#else
		struct {
			bool screenShareDetected = false;
			std::string screenShareSource;
			uint32_t idleMs = 0;
		} probe;
#endif
		shared->probeInFlight.store(false, std::memory_order_release);
		if (shared->shutdown.load(std::memory_order_acquire)) {
			return;
		}
		crl::on_main([self,
				shared,
				weakAlive,
				detected = probe.screenShareDetected,
				source = std::move(probe.screenShareSource),
				idleMs = probe.idleMs]() mutable {
			if (shared->shutdown.load(std::memory_order_acquire) || weakAlive.expired()) {
				return;
			}
			self->handleProbeResult(detected, std::move(source), idleMs);
		});
	});
}

void WinAutoBlurMonitor::handleProbeResult(
		bool screenShareDetected,
		std::string screenShareSource,
		uint32_t idleMs) {
	if (!_screenShareEnabled && !_idleEnabled) {
		return;
	}
	const auto prevIdle = _lastEmitted.idleActive;
	const auto outcome = _stateMachine.evaluate(AutoBlurProbeInput{
		.screenShareEnabled = _screenShareEnabled,
		.idleEnabled = _idleEnabled,
		.idleThresholdMinutes = _idleThresholdMinutes,
		.screenShareDetectedNow = screenShareDetected,
		.screenShareSourceNow = std::move(screenShareSource),
		.idleMsNow = idleMs,
		.monotonicNowMs = static_cast<int64_t>(crl::now()),
	});
	emitIfChanged(outcome);

	// Speed up idle unblur responsiveness (2s) while idle is active, stay relaxed (4.5s) normally.
	if (prevIdle != outcome.idleActive && _pollTimer.isActive()) {
		_pollTimer.callEach(outcome.idleActive
			? kActiveIdlePollIntervalMs
			: kNormalPollIntervalMs);
	}
}

void WinAutoBlurMonitor::emitIfChanged(const AutoBlurGuardOutcome &outcome) {
	if (_lastEmitted.screenShareActive == outcome.screenShareActive
		&& _lastEmitted.screenShareReason == outcome.screenShareReason
		&& _lastEmitted.idleActive == outcome.idleActive
		&& _lastEmitted.idleReason == outcome.idleReason) {
		return;
	}
	_lastEmitted = outcome;
	if (_callback) {
		_callback(outcome);
	}
}

void WinAutoBlurMonitor::shutdown() {
	if (!_shared || _shared->shutdown.exchange(true, std::memory_order_acq_rel)) {
		return;
	}
	_pollTimer.cancel();
	_alive.reset();
	_callback = nullptr;
	_stateMachine.reset();
	_lastEmitted = {};
	// Drain any in-flight ConcRT worker task before Application::~Application() completes
	// so no background thread can touch _probeQueue during static teardown.
	_probeQueue.sync([] {});
}

} // namespace Ayu::PrivacyAutomation

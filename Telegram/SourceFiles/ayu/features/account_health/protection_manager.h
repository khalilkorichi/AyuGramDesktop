// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/account_health/cold_dm_guard_core.h"
#include "base/basic_types.h"

#include <QtCore/QString>
#include <functional>

class History;

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::AccountHealth {

class ProtectionManager final {
public:
	static ProtectionManager &Instance();

	void initialize();
	void syncConfigFromSettings(uint64 accountId);
	void clearSession(uint64 accountId);

	// Pre-send gate for user messages.
	// Returns true immediately (Zero Overhead) when allowed.
	// Returns false and displays an interactive warning/override modal when blocked or warned;
	// if the user chooses "Override Once", invokes `proceedCallback`.
	[[nodiscard]] bool checkAndConfirmSend(
		Window::SessionController *controller,
		not_null<History*> history,
		Fn<void()> proceedCallback);

	// Hard synchronous check (for background Bulk DM engine).
	[[nodiscard]] GuardDecision evaluateForTarget(
		uint64 accountId,
		not_null<History*> history) const;

	void onPeerFloodDetected(
		uint64 accountId,
		Window::SessionController *controller = nullptr);

	[[nodiscard]] ProtectionMode modeFor(uint64 accountId) const;
	[[nodiscard]] QString modeBadgeText(uint64 accountId) const;
	[[nodiscard]] int64 freezeRemainingSec(uint64 accountId) const;
	[[nodiscard]] bool hasPeerFloodFlag(uint64 accountId) const;
	[[nodiscard]] int64 peerFloodAtSec(uint64 accountId) const;
	[[nodiscard]] int coldDmsLast24h(uint64 accountId) const;

	void unfreeze(uint64 accountId);
	void clearPeerFloodFlag(uint64 accountId);
	void setTimedBypass(uint64 accountId, int64 durationSec);
	void setSessionBypass(uint64 accountId, bool enabled);
	void setPermanentBypass(uint64 accountId, bool enabled);
	void clearBypass(uint64 accountId);

	[[nodiscard]] rpl::producer<> changes() const {
		return _changes.events();
	}

private:
	ProtectionManager() = default;

	[[nodiscard]] ColdDmTargetInfo inspectTarget(not_null<History*> history) const;

	bool _initialized = false;
	ColdDmGuardCore _core;
	rpl::event_stream<> _changes;
	rpl::lifetime _lifetime;
};

} // namespace Ayu::AccountHealth

// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/unified_account_switcher/unified_account_switcher_core.h"
#include "data/data_peer_id.h"

#include <QtCore/QString>
#include <map>
#include <optional>
#include <unordered_set>
#include <utility>

class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::UnifiedAccountSwitcher {

class Controller final {
public:
	static Controller &Instance();

	void initialize();
	void shutdown();

	// Resolves permanent originAccountId vs activeAccountId for an open chat in Unified Hub.
	// Zero-allocation fast path. Returns std::nullopt when the chat is NOT a Unified Hub entry.
	[[nodiscard]] std::optional<HubAccountBinding> findHubBindingForOpenChat(
		uint64_t currentSessionAccountId,
		PeerId openPeerId) const;

	[[nodiscard]] HubAccountBinding resolveBindingForOpenChat(
		uint64_t currentSessionAccountId,
		PeerId openPeerId) const;

	// Returns the effective logged-in account ID for a Unified Hub entry
	// (uses activeAccountId override if logged in, else falls back to originAccountId).
	[[nodiscard]] uint64_t effectiveAccountForEntry(
		uint64_t originAccountId,
		PeerId peerId) const;

	[[nodiscard]] bool isEntrySwitched(
		uint64_t originAccountId,
		PeerId peerId) const;

	void setActiveAccountForEntry(
		uint64_t originAccountId,
		PeerId peerId,
		uint64_t targetAccountId);

	void resetEntryToOriginal(
		uint64_t originAccountId,
		PeerId peerId);

	void removeEntry(
		uint64_t originAccountId,
		PeerId peerId);

	// Switches the active messaging account for a Unified Hub chat while preserving originAccountId.
	void switchOpenChatToAccount(
		not_null<Window::SessionController*> controller,
		uint64_t originAccountId,
		PeerId currentPeerId,
		uint64_t targetAccountId);

	// Opens the sleek First-Pass UI/UX Account Switcher modal for the active Unified Hub chat.
	// Pass explicitOriginAccountId when invoked from a specific Unified Hub sidebar row.
	void showAccountPickerBox(
		not_null<Window::SessionController*> controller,
		PeerData *peer,
		uint64_t explicitOriginAccountId = 0);

	[[nodiscard]] rpl::producer<> changes() const {
		return _changes.events();
	}

private:
	Controller() = default;

	void ensureInitialized() const;
	void persistOverrides();
	void cancelPendingForAccount(uint64_t targetAccountId);
	void ensureLogoutCleanupHook(not_null<Main::Session*> targetSession, uint64_t targetAccountId);

	mutable bool _initialized = false;
	mutable SwitchBindingTable _bindings;
	UsernameResolveCacheCore _resolveCache;
	std::map<std::pair<uint64_t, std::string>, mtpRequestId> _pendingRequests;
	std::unordered_set<Main::Session*> _watchedSessions;
	rpl::event_stream<> _changes;
};

} // namespace Ayu::UnifiedAccountSwitcher

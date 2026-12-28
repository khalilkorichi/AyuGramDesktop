// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/privacy_automation/global_boss_key_core.h"
#include "base/basic_types.h"

#include <QtCore/QAbstractNativeEventFilter>
#include <QtCore/QString>
#include <memory>

namespace Ayu::PrivacyAutomation {

struct HotkeyRegistrationStatus {
	bool enabled = false;
	bool registered = false;
	bool conflict = false;
	QString shortcut;
	QString errorText;
};

// System-wide Windows Global Hotkey manager (RegisterHotKey + QAbstractNativeEventFilter)
// for Global Boss Key (default Ctrl+Shift+B). Works even when minimized to System Tray.
// Deterministically calls UnregisterHotKey and removes the event filter on disable/shutdown.
class WinGlobalHotkeyManager final : public QAbstractNativeEventFilter {
public:
	WinGlobalHotkeyManager() = default;
	~WinGlobalHotkeyManager() override;

	void setTriggerCallback(Fn<void()> callback);
	void applyConfig(bool enabled, const QString &shortcutText);
	void shutdown();

	[[nodiscard]] HotkeyRegistrationStatus status() const {
		return _status;
	}

	bool nativeEventFilter(
		const QByteArray &eventType,
		void *message,
		native_event_filter_result *result) override;

private:
	void unregisterCurrent();

	Fn<void()> _onTriggered;
	HotkeyRegistrationStatus _status;
	bool _hasAppliedConfig = false;
	bool _lastRequestedEnabled = false;
	QString _lastRequestedShortcut;
	bool _filterInstalled = false;
	bool _shutdown = false;
	std::shared_ptr<bool> _alive = std::make_shared<bool>(true);
};

} // namespace Ayu::PrivacyAutomation

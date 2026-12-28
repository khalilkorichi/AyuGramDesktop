// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/privacy_automation/win_global_hotkey.h"

#include "core/sandbox.h"

#include <QtCore/QCoreApplication>
#include <crl/crl_on_main.h>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif // Q_OS_WIN

namespace Ayu::PrivacyAutomation {
namespace {

constexpr int kBossKeyWinHotkeyId = 0x4159; // 'AY'

} // namespace

WinGlobalHotkeyManager::~WinGlobalHotkeyManager() {
	shutdown();
}

void WinGlobalHotkeyManager::setTriggerCallback(Fn<void()> callback) {
	_onTriggered = std::move(callback);
}

void WinGlobalHotkeyManager::unregisterCurrent() {
#ifdef Q_OS_WIN
	if (_status.registered) {
		::UnregisterHotKey(nullptr, kBossKeyWinHotkeyId);
	}
#endif // Q_OS_WIN
	if (_filterInstalled && qApp) {
		qApp->removeNativeEventFilter(this);
		_filterInstalled = false;
	}
	_status.registered = false;
}

void WinGlobalHotkeyManager::applyConfig(bool enabled, const QString &shortcutText) {
	if (_shutdown) {
		return;
	}
	const auto normalizedInput = shortcutText.trimmed().isEmpty()
		? u"Ctrl+Shift+B"_q
		: shortcutText.trimmed();
	// Avoid unnecessary UnregisterHotKey/RegisterHotKey churn on unrelated Store::changes()!
	if (_hasAppliedConfig
		&& _lastRequestedEnabled == enabled
		&& _lastRequestedShortcut.compare(normalizedInput, Qt::CaseInsensitive) == 0
		&& (!enabled || _status.registered)) {
		return;
	}
	_hasAppliedConfig = true;
	_lastRequestedEnabled = enabled;
	_lastRequestedShortcut = normalizedInput;

	unregisterCurrent();
	_status.enabled = enabled;
	_status.conflict = false;
	_status.errorText.clear();
	_status.shortcut = normalizedInput;

	if (!enabled) {
		return;
	}

	const auto spec = ParseBossKeyShortcut(_status.shortcut.toStdString());
	if (!spec.valid) {
		_status.conflict = true;
		_status.errorText = u"Invalid shortcut format"_q;
		return;
	}
	_status.shortcut = QString::fromStdString(spec.canonicalName);

#ifdef Q_OS_WIN
	if (!::RegisterHotKey(
			nullptr,
			kBossKeyWinHotkeyId,
			static_cast<UINT>(spec.winModifiers),
			static_cast<UINT>(spec.virtualKey))) {
		const auto err = ::GetLastError();
		_status.conflict = true;
		_status.errorText = (err == ERROR_HOTKEY_ALREADY_REGISTERED)
			? u"Already used by another app"_q
			: u"Win32 error %1"_q.arg(static_cast<qulonglong>(err));
		return;
	}
	_status.registered = true;
	if (qApp && !_filterInstalled) {
		qApp->installNativeEventFilter(this);
		_filterInstalled = true;
	}
#endif // Q_OS_WIN
}

bool WinGlobalHotkeyManager::nativeEventFilter(
		const QByteArray &eventType,
		void *message,
		native_event_filter_result *result) {
#ifdef Q_OS_WIN
	if (_shutdown || !_status.registered || !message) {
		return false;
	}
	if (eventType != "windows_generic_MSG" && eventType != "windows_dispatcher_MSG") {
		return false;
	}
	const auto msg = static_cast<const MSG*>(message);
	if (msg->message == WM_HOTKEY
		&& msg->wParam == static_cast<WPARAM>(kBossKeyWinHotkeyId)) {
		return Core::Sandbox::Instance().customEnterFromEventLoop([&] {
			if (result) {
				*result = 0;
			}
			const auto weakAlive = std::weak_ptr<bool>(_alive);
			crl::on_main([this, weakAlive] {
				if (!weakAlive.expired() && !_shutdown && _onTriggered) {
					_onTriggered();
				}
			});
			return true;
		});
	}
#endif // Q_OS_WIN
	return false;
}

void WinGlobalHotkeyManager::shutdown() {
	if (_shutdown) {
		return;
	}
	_shutdown = true;
	_alive.reset();
	_onTriggered = nullptr;
	unregisterCurrent();
	_status.enabled = false;
	_status.conflict = false;
	_status.errorText.clear();
}

} // namespace Ayu::PrivacyAutomation

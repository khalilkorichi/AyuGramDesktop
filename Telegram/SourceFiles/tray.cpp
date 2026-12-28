/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "tray.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "core/version.h"
#include "lang/lang_keys.h"
#include "platform/platform_notifications_manager.h"
#include "platform/platform_specific.h"
#include "tray_accounts_menu.h"

#include <QtWidgets/QApplication>

// AyuGram includes
#include "ayu/ayu_settings.h"
#include "ayu/features/privacy_automation/privacy_automation_controller.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "lang/lang_instance.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "window/window_controller.h"
#include "lang_auto.h"


namespace Core {

QString TrayIconToolTip() {
	if (Core::IsAppLaunched()) {
		return Ayu::PrivacyAutomation::Controller::Instance().formattedTrayTooltip();
	}
	const auto counter = Core::App().unreadBadge();
	return (counter > 0)
		? u"%1 (%2)"_q.arg(AppName.utf16()).arg(counter)
		: AppName.utf16();
}

Tray::Tray()
: _tooltipCoalesceTimer([=] {
#ifdef Q_OS_WIN
	_tray.updateTooltip();
#else // Q_OS_WIN
	_tray.updateIcon();
#endif // Q_OS_WIN
})
, _reattachGhostWatchersTimer([=] {
	attachGhostTooltipWatchers();
	updateTooltip();
}) {
}

void Tray::create() {
	rebuildMenu();
	using WorkMode = Settings::WorkMode;
	if (Core::App().settings().workMode() != WorkMode::WindowOnly) {
		_tray.createIcon();
	}

	Core::App().settings().workModeValue(
	) | rpl::combine_previous(
	) | rpl::on_next([=](WorkMode previous, WorkMode state) {
		const auto wasHasIcon = (previous != WorkMode::WindowOnly);
		const auto nowHasIcon = (state != WorkMode::WindowOnly);
		if (wasHasIcon != nowHasIcon) {
			if (nowHasIcon) {
				_tray.createIcon();
			} else {
				_tray.destroyIcon();
			}
		}
	}, _tray.lifetime());

	Core::App().settings().trayIconMonochromeChanges(
	) | rpl::on_next([=] {
		updateIconCounters();
	}, _tray.lifetime());

	Core::App().passcodeLockChanges(
	) | rpl::on_next([=] {
		rebuildMenu();
	}, _tray.lifetime());

	const auto &ayuSettings = AyuSettings::getInstance();
	rpl::merge(
		ayuSettings.showGhostToggleInTrayValue() | rpl::skip(1) | rpl::to_empty,
		ayuSettings.showStreamerToggleInTrayValue() | rpl::skip(1) | rpl::to_empty
	) | rpl::on_next([=] {
		rebuildMenu();
	}, _tray.lifetime());

	// Event-driven dynamic tray tooltip sync (Unread count, Language, Ghost Mode across all accounts, Blur/Auto-Blur/Boss Key)
	Core::App().unreadBadgeChanges(
	) | rpl::on_next([=] {
		updateTooltip();
	}, _tray.lifetime());

	Lang::GetInstance().updated(
	) | rpl::on_next([=] {
		updateMenuText();
		updateTooltip();
	}, _tray.lifetime());

	Ayu::PrivacyAutomation::Controller::Instance().changes(
	) | rpl::on_next([=] {
		updateMenuText();
		updateTooltip();
	}, _tray.lifetime());

	ayuSettings.useGlobalGhostModeValue(
	) | rpl::on_next([=](bool) {
		if (!_reattachGhostWatchersTimer.isActive()) {
			_reattachGhostWatchersTimer.callOnce(0);
		}
	}, _tray.lifetime());

	Core::App().domain().accountsChanges(
	) | rpl::on_next([=] {
		if (!_reattachGhostWatchersTimer.isActive()) {
			_reattachGhostWatchersTimer.callOnce(0);
		}
	}, _tray.lifetime());
	attachGhostTooltipWatchers();

	TrayAccountsMenu::SetupChangesSubscription(
		[=] { rebuildMenu(); },
		_tray.lifetime());

	_tray.iconClicks(
	) | rpl::on_next([=] {
		const auto skipTrayClick = (_lastTrayClickTime > 0)
			&& (crl::now() - _lastTrayClickTime
				< QApplication::doubleClickInterval());
		if (!skipTrayClick) {
			_activeForTrayIconAction = Core::App().isActiveForTrayMenu();
			_minimizeMenuItemClicks.fire({});
			_lastTrayClickTime = crl::now();
		}
	}, _tray.lifetime());
}

void Tray::rebuildMenu() {
	_tray.destroyMenu();
	_tray.createMenu();

	{
		auto minimizeText = _textUpdates.events(
		) | rpl::map([=] {
			_activeForTrayIconAction = Core::App().isActiveForTrayMenu();
			return _activeForTrayIconAction
				? tr::lng_minimize_to_tray(tr::now)
				: tr::lng_open_from_tray(tr::now).replace(
					u"Telegram"_q,
					u"AyuGram"_q);
		});

		_tray.addAction(
			std::move(minimizeText),
			[=] { _minimizeMenuItemClicks.fire({}); });
	}

	if (!Core::App().passcodeLocked()) {
		auto openHubText = _textUpdates.events(
		) | rpl::map([] {
			return Ayu::UnifiedI18n::Tr(
				u"Open Unified Hub"_q,
				u"فتح Unified Hub"_q);
		});
		_tray.addAction(
			std::move(openHubText),
			[=] { _openUnifiedHubClicks.fire({}); });

		auto notificationsText = _textUpdates.events(
		) | rpl::map([=] {
			return Core::App().settings().desktopNotify()
				? tr::lng_disable_notifications_from_tray(tr::now)
				: tr::lng_enable_notifications_from_tray(tr::now);
		});

		_tray.addAction(
			std::move(notificationsText),
			[=] { toggleSoundNotifications(); });

		auto blurNotificationsText = _textUpdates.events_starting_with({})
		| rpl::map([] {
			using Ayu::UnifiedI18n::Tr;
			const auto snap = Ayu::PrivacyAutomation::Controller::Instance().blurSnapshot();
			if (snap.manualBlur) {
				return Tr(
					u"Disable Blur Notifications"_q,
					u"إيقاف تضبيب الإشعارات"_q);
			}
			if (snap.bossKeyBlurLock) {
				return Tr(
					u"Disable Blur Notifications (Boss Key)"_q,
					u"إيقاف تضبيب الإشعارات (طوارئ)"_q);
			}
			if (snap.autoBlurScreenShare || snap.autoBlurIdle) {
				const auto src = QString::fromStdString(snap.autoReasonLabel);
				return src.isEmpty()
					? Tr(
						u"Blur Notifications (Auto) — Lock ON"_q,
						u"تضبيب الإشعارات (تلقائي) — تثبيت التشغيل"_q)
					: Tr(
						u"Blur Notifications (Auto: %1) — Lock ON"_q,
						u"تضبيب الإشعارات (تلقائي: %1) — تثبيت التشغيل"_q).arg(src);
			}
			return Tr(
				u"Enable Blur Notifications"_q,
				u"تفعيل تضبيب الإشعارات"_q);
		});

		_tray.addAction(
			std::move(blurNotificationsText),
			[] {
				Ayu::PrivacyAutomation::Controller::Instance().toggleManualBlur();
			});
	}

	const auto &settings = AyuSettings::getInstance();

	if (settings.showGhostToggleInTray()) {
		auto ghostActiveChanges = settings.useGlobalGhostModeValue(
		) | rpl::map([](bool) {
			return AyuSettings::ghost().ghostModeActiveValue();
		}) | rpl::flatten_latest();

		auto turnGhostModeText = rpl::combine(
			_textUpdates.events_starting_with({}),
			std::move(ghostActiveChanges)
		) | rpl::map([=](auto, bool active) {
			return active
				? tr::ayu_DisableGhostModeTray(tr::now)
				: tr::ayu_EnableGhostModeTray(tr::now);
		});
		_tray.addAction(std::move(turnGhostModeText), [] {
			auto &ghost = AyuSettings::ghost();
			ghost.setGhostModeEnabled(!ghost.isGhostModeActive());
		});
	}

	if (settings.showStreamerToggleInTray()) {
		auto turnStreamerModeText = rpl::combine(
			_textUpdates.events_starting_with({}),
			settings.streamerModeValue()
		) | rpl::map([=](auto, bool enabled) {
			return enabled
				? tr::ayu_DisableStreamerModeTray(tr::now)
				: tr::ayu_EnableStreamerModeTray(tr::now);
		});
		_tray.addAction(std::move(turnStreamerModeText), [] {
			auto &ayuSettings = AyuSettings::getInstance();
			ayuSettings.setStreamerMode(!ayuSettings.streamerMode());
		});
	}

	auto quitText = _textUpdates.events(
	) | rpl::map([] {
		return tr::lng_quit_from_tray(tr::now).replace(
			u"Telegram"_q,
			u"AyuGram"_q);
	});
	_tray.addAction(std::move(quitText), [] { Core::Quit(); });

	TrayAccountsMenu::Fill(_tray);

	updateMenuText();
}

void Tray::attachGhostTooltipWatchers() {
	_ghostWatchLifetime.destroy();
	AyuSettings::ghost().ghostModeActiveValue(
	) | rpl::skip(1) | rpl::on_next([=](bool) {
		updateTooltip();
	}, _ghostWatchLifetime);

	if (!Core::IsAppLaunched() || !Core::App().domain().started()) {
		return;
	}
	for (const auto &[idx, account] : Core::App().domain().accounts()) {
		const auto accPtr = account.get();
		accPtr->sessionChanges(
		) | rpl::on_next([=] {
			if (!_reattachGhostWatchersTimer.isActive()) {
				_reattachGhostWatchersTimer.callOnce(0);
			}
		}, _ghostWatchLifetime);
		if (const auto s = accPtr->maybeSession()) {
			AyuSettings::ghost(s).ghostModeActiveValue(
			) | rpl::skip(1) | rpl::on_next([=](bool) {
				updateTooltip();
			}, _ghostWatchLifetime);
		}
	}
}

void Tray::updateMenuText() {
	_textUpdates.fire({});
}

void Tray::updateIconCounters() {
	_tray.updateIcon();
}

void Tray::updateTooltip() {
	if (!_tooltipCoalesceTimer.isActive()) {
		_tooltipCoalesceTimer.callOnce(50);
	}
}

rpl::producer<> Tray::aboutToShowRequests() const {
	return _tray.aboutToShowRequests();
}

rpl::producer<> Tray::showFromTrayRequests() const {
	return rpl::merge(
		_tray.showFromTrayRequests(),
		_minimizeMenuItemClicks.events() | rpl::filter([=] {
			return !_activeForTrayIconAction;
		})
	);
}

rpl::producer<> Tray::openUnifiedHubRequests() const {
	return _openUnifiedHubClicks.events();
}

rpl::producer<> Tray::hideToTrayRequests() const {
	auto triggers = rpl::merge(
		_tray.hideToTrayRequests(),
		_minimizeMenuItemClicks.events() | rpl::filter([=] {
			return _activeForTrayIconAction;
		})
	);
	if (_tray.hasTrayMessageSupport()) {
		return std::move(triggers) | rpl::map([=]() -> rpl::empty_value {
			_tray.showTrayMessage();
			return {};
		});
	} else {
		return triggers;
	}
}

void Tray::toggleSoundNotifications() {
	auto soundNotifyChanged = false;
	auto flashBounceNotifyChanged = false;
	auto &settings = Core::App().settings();
	settings.setDesktopNotify(!settings.desktopNotify());
	if (settings.desktopNotify()) {
		if (settings.rememberedSoundNotifyFromTray()
			&& !settings.soundNotify()) {
			settings.setSoundNotify(true);
			settings.setRememberedSoundNotifyFromTray(false);
			soundNotifyChanged = true;
		}
		if (settings.rememberedFlashBounceNotifyFromTray()
			&& !settings.flashBounceNotify()) {
			settings.setFlashBounceNotify(true);
			settings.setRememberedFlashBounceNotifyFromTray(false);
			flashBounceNotifyChanged = true;
		}
	} else {
		if (settings.soundNotify()) {
			settings.setSoundNotify(false);
			settings.setRememberedSoundNotifyFromTray(true);
			soundNotifyChanged = true;
		} else {
			settings.setRememberedSoundNotifyFromTray(false);
		}
		if (settings.flashBounceNotify()) {
			settings.setFlashBounceNotify(false);
			settings.setRememberedFlashBounceNotifyFromTray(true);
			flashBounceNotifyChanged = true;
		} else {
			settings.setRememberedFlashBounceNotifyFromTray(false);
		}
	}
	Core::App().saveSettingsDelayed();
	using Change = Window::Notifications::ChangeType;
	auto &notifications = Core::App().notifications();
	notifications.notifySettingsChanged(Change::DesktopEnabled);
	if (soundNotifyChanged) {
		notifications.notifySettingsChanged(Change::SoundEnabled);
	}
	if (flashBounceNotifyChanged) {
		notifications.notifySettingsChanged(Change::FlashBounceEnabled);
	}
}

bool Tray::has() const {
	return _tray.hasIcon() && Platform::TrayIconSupported();
}

} // namespace Core

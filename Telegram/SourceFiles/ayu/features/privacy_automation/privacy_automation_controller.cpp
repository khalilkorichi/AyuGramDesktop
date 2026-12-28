// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/privacy_automation/privacy_automation_controller.h"

#include "ayu/ayu_settings.h"
#include "ayu/ayu_worker.h"
#include "ayu/features/privacy_automation/tray_tooltip_core.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "core/application.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "tray.h"
#include "window/notifications_manager.h"
#include "window/window_controller.h"

#include <crl/crl_on_main.h>

namespace Ayu::PrivacyAutomation {

Controller &Controller::Instance() {
	static Controller instance;
	return instance;
}

void Controller::initialize() {
	if (_initialized || _shutdown) {
		return;
	}
	_initialized = true;

	auto &ayu = AyuSettings::getInstance();
	auto &store = Ayu::UnifiedSettings::Store::Instance();
	auto cfg = store.privacyAutomation();

	// First migration: inherit existing AyuSettings manual blur value if not yet persisted in JSON.
	if (!cfg.hasPersistedGlobalBlur) {
		cfg.globalBlurNotifications = ayu.notificationBlurEnabled();
		cfg.hasPersistedGlobalBlur = true;
		_syncingSettings = true;
		store.setPrivacyAutomation(cfg);
		_syncingSettings = false;
	} else if (ayu.notificationBlurEnabled() != cfg.globalBlurNotifications) {
		_syncingSettings = true;
		ayu.setNotificationBlurEnabled(cfg.globalBlurNotifications);
		_syncingSettings = false;
	}

	_blurCore.setManualBlur(cfg.globalBlurNotifications);
	_blurCore.setStreamerModeBlur(
		ayu.notificationBlurInStreamerMode() && ayu.streamerMode());
	const auto eff = _blurCore.effectiveBlur();
	_effectiveBlurFast.store(eff, std::memory_order_relaxed);
	_effectiveBlurVar = eff;

	_autoBlurMonitor.setCallback([this](const AutoBlurGuardOutcome &outcome) {
		if (_shutdown) {
			return;
		}
		const auto c1 = _blurCore.setAutoBlurScreenShare(
			outcome.screenShareActive,
			outcome.screenShareReason);
		const auto c2 = _blurCore.setAutoBlurIdle(
			outcome.idleActive,
			outcome.idleReason);
		syncEffectiveAndNotify(c1 || c2);
	});

	_hotkeyManager.setTriggerCallback([this] {
		triggerBossKey();
	});

	// Keep manual blur synchronized if changed from AyuGram Settings > Notifications.
	ayu.notificationBlurEnabledValue(
	) | rpl::skip(1) | rpl::on_next([this](bool enabled) {
		if (_syncingSettings || _shutdown) {
			return;
		}
		setManualBlur(enabled);
	}, _lifetime);

	// Track Streamer Mode blur flag cleanly.
	rpl::combine(
		ayu.streamerModeValue(),
		ayu.notificationBlurInStreamerModeValue()
	) | rpl::skip(1) | rpl::on_next([this](bool streamer, bool blurInStreamer) {
		if (_shutdown) {
			return;
		}
		const auto changed = _blurCore.setStreamerModeBlur(streamer && blurInStreamer);
		syncEffectiveAndNotify(changed);
	}, _lifetime);

	store.changes(
	) | rpl::on_next([this] {
		if (_syncingSettings || _shutdown) {
			return;
		}
		syncFromSettings();
	}, _lifetime);

	syncFromSettings();
}

void Controller::shutdown() {
	if (_shutdown) {
		return;
	}
	_shutdown = true;
	_lifetime.destroy();
	_autoBlurMonitor.shutdown();
	_hotkeyManager.shutdown();
	_initialized = false;
}

void Controller::syncFromSettings() {
	if (_shutdown) {
		return;
	}
	const auto cfg = Ayu::UnifiedSettings::Store::Instance().privacyAutomation();
	auto changed = false;
	if (_blurCore.manualBlur() != cfg.globalBlurNotifications) {
		changed = _blurCore.setManualBlur(cfg.globalBlurNotifications) || changed;
		auto &ayu = AyuSettings::getInstance();
		if (ayu.notificationBlurEnabled() != cfg.globalBlurNotifications) {
			_syncingSettings = true;
			ayu.setNotificationBlurEnabled(cfg.globalBlurNotifications);
			_syncingSettings = false;
		}
	}

	_autoBlurMonitor.applyConfig(
		cfg.autoBlurOnScreenShare,
		cfg.autoBlurOnIdle,
		cfg.autoBlurIdleMinutes,
		cfg.autoBlurWatchProcesses);

	const auto prevHk = _hotkeyManager.status();
	_hotkeyManager.applyConfig(cfg.bossKeyEnabled, cfg.bossKeyShortcut);
	const auto nextHk = _hotkeyManager.status();
	const auto hkChanged = (prevHk.enabled != nextHk.enabled)
		|| (prevHk.registered != nextHk.registered)
		|| (prevHk.conflict != nextHk.conflict)
		|| (prevHk.shortcut != nextHk.shortcut);

	syncEffectiveAndNotify(changed || hkChanged);
}

void Controller::syncEffectiveAndNotify(bool changed) {
	if (_shutdown) {
		return;
	}
	const auto eff = _blurCore.effectiveBlur();
	const auto effChanged = (_effectiveBlurFast.exchange(eff, std::memory_order_relaxed) != eff);
	if (_effectiveBlurVar.current() != eff) {
		_effectiveBlurVar = eff;
	}
	if (!changed && !effChanged) {
		return;
	}
	_changes.fire({});

	if (Core::IsAppLaunched()) {
		if (effChanged) {
			Core::App().notifications().updateAll();
		}
		Core::App().tray().updateMenuText();
		Core::App().tray().updateTooltip();
	}
}

PrivacyBlurSnapshot Controller::blurSnapshot() const {
	return _blurCore.snapshot();
}

void Controller::setManualBlur(bool enabled) {
	if (_shutdown) {
		return;
	}
	if (!enabled && _bossKeyState.isPanicActive()) {
		_bossKeyState.clearPanicExternally();
	}
	const auto changed = _blurCore.setManualBlur(enabled);

	_syncingSettings = true;
	auto &ayu = AyuSettings::getInstance();
	if (ayu.notificationBlurEnabled() != enabled) {
		ayu.setNotificationBlurEnabled(enabled);
	}
	auto &store = Ayu::UnifiedSettings::Store::Instance();
	auto cfg = store.privacyAutomation();
	if (cfg.globalBlurNotifications != enabled || !cfg.hasPersistedGlobalBlur) {
		cfg.globalBlurNotifications = enabled;
		cfg.hasPersistedGlobalBlur = true;
		store.setPrivacyAutomation(cfg);
	}
	_syncingSettings = false;

	syncEffectiveAndNotify(changed);
}

void Controller::toggleManualBlur() {
	const auto snap = _blurCore.snapshot();
	if (snap.manualBlur || snap.bossKeyBlurLock) {
		setManualBlur(false);
	} else {
		setManualBlur(true);
	}
}

bool Controller::isAnyGhostModeActive() const {
	const auto &ayu = AyuSettings::getInstance();
	if (ayu.useGlobalGhostMode()) {
		return AyuSettings::ghost().isGhostModeActive();
	}
	if (Core::IsAppLaunched() && Core::App().domain().started()) {
		for (const auto &[idx, acc] : Core::App().domain().accounts()) {
			if (const auto s = acc->maybeSession()) {
				if (AyuSettings::ghost(s).isGhostModeActive()) {
					return true;
				}
			}
		}
		return false;
	}
	return AyuSettings::ghost().isGhostModeActive();
}

void Controller::applyGhostModeAllAccounts(
		bool targetEnabled,
		bool snapshotPrePanic,
		bool restoreFromSnapshot) {
	const auto &ayu = AyuSettings::getInstance();
	if (snapshotPrePanic) {
		_prePanicPerAccountGhost.clear();
		_prePanicStayOnline.clear();
		_prePanicGlobalGhost = AyuSettings::ghost().isGhostModeActive();
	}

	if (ayu.useGlobalGhostMode()) {
		auto &g = AyuSettings::ghost();
		const auto desired = restoreFromSnapshot ? _prePanicGlobalGhost : targetEnabled;
		if (g.isGhostModeActive() != desired) {
			g.setGhostModeEnabled(desired);
		}
		// Ensure Stay Online is disabled across ALL accounts (including background / tray-hidden)
		// and mark offline packets immediately when entering panic; restore on disarm.
		if (Core::IsAppLaunched() && Core::App().domain().started()) {
			for (const auto &[idx, acc] : Core::App().domain().accounts()) {
				if (const auto s = acc->maybeSession()) {
					const auto uid = s->userId().bare;
					if (snapshotPrePanic) {
						_prePanicStayOnline[uid] = AyuSettings::stayOnline(uid).enabled();
					}
					if (!restoreFromSnapshot && desired) {
						AyuSettings::disableStayOnlineIfActive(uid);
						AyuWorker::markAsOnline(s);
					} else if (restoreFromSnapshot) {
						if (const auto it = _prePanicStayOnline.find(uid);
							it != _prePanicStayOnline.end() && it->second) {
							AyuSettings::setStayOnlineEnabled(uid, true);
						}
					}
				}
			}
		}
		return;
	}

	if (Core::IsAppLaunched() && Core::App().domain().started()) {
		for (const auto &[idx, acc] : Core::App().domain().accounts()) {
			if (const auto s = acc->maybeSession()) {
				const auto uid = s->userId().bare;
				auto &g = AyuSettings::ghost(s);
				if (snapshotPrePanic) {
					_prePanicPerAccountGhost[uid] = g.isGhostModeActive();
					_prePanicStayOnline[uid] = AyuSettings::stayOnline(uid).enabled();
				}
				auto desired = targetEnabled;
				if (restoreFromSnapshot) {
					const auto it = _prePanicPerAccountGhost.find(uid);
					desired = (it != _prePanicPerAccountGhost.end()) ? it->second : false;
				}
				if (g.isGhostModeActive() != desired) {
					g.setGhostModeEnabled(desired);
				}
				if (!restoreFromSnapshot && desired) {
					AyuSettings::disableStayOnlineIfActive(uid);
					AyuWorker::markAsOnline(s);
				} else if (restoreFromSnapshot) {
					if (const auto it = _prePanicStayOnline.find(uid);
						it != _prePanicStayOnline.end() && it->second) {
						AyuSettings::setStayOnlineEnabled(uid, true);
					}
				}
			}
		}
	}
}

void Controller::triggerBossKey() {
	if (_shutdown || !Core::IsAppLaunched()) {
		return;
	}
	const auto cfg = Ayu::UnifiedSettings::Store::Instance().privacyAutomation();
	const auto mode = (cfg.bossKeyActionMode == int(BossKeyActionMode::PrivacyOnly))
		? BossKeyActionMode::PrivacyOnly
		: BossKeyActionMode::PrivacyAndHideToTray;

	auto anyWindowVisible = false;
	Core::App().enumerateWindows([&](not_null<Window::Controller*> w) {
		if (w->widget()->isVisible() && !w->widget()->isMinimized()) {
			anyWindowVisible = true;
		}
	});

	const auto decision = _bossKeyState.onTrigger(
		mode,
		_blurCore.manualBlur(),
		isAnyGhostModeActive(),
		anyWindowVisible);

	(void)_blurCore.setBossKeyBlurLock(decision.targetBlurLock);
	if (!decision.enterPanic && _blurCore.manualBlur() != decision.restoreManualBlur) {
		// Keep _blurCore, AyuSettings, and UnifiedSettings::Store strictly synchronized!
		_blurCore.setManualBlur(decision.restoreManualBlur);
		_syncingSettings = true;
		auto &ayu = AyuSettings::getInstance();
		if (ayu.notificationBlurEnabled() != decision.restoreManualBlur) {
			ayu.setNotificationBlurEnabled(decision.restoreManualBlur);
		}
		auto &store = Ayu::UnifiedSettings::Store::Instance();
		auto nextCfg = store.privacyAutomation();
		if (nextCfg.globalBlurNotifications != decision.restoreManualBlur) {
			nextCfg.globalBlurNotifications = decision.restoreManualBlur;
			nextCfg.hasPersistedGlobalBlur = true;
			store.setPrivacyAutomation(nextCfg);
		}
		_syncingSettings = false;
	}

	if (decision.enterPanic) {
		applyGhostModeAllAccounts(true, true, false);
	} else {
		applyGhostModeAllAccounts(decision.targetGhostMode, false, true);
	}

	syncEffectiveAndNotify(true);

	if (decision.hideWindowToTray) {
		Core::App().hideMediaView();
		Core::App().enumerateWindows([](not_null<Window::Controller*> w) {
			if (!w->widget()->minimizeToTray()) {
				w->widget()->showMinimized();
			}
		});
	} else if (decision.restoreWindowFromTray) {
		Core::App().activate();
	}
}

QString Controller::formattedTrayTooltip() const {
	if (!Core::IsAppLaunched()) {
		return u"AyuGramUnified"_q;
	}
	const auto snap = _blurCore.snapshot();
	const auto unread = AyuSettings::getInstance().hideNotificationBadge()
		? 0
		: Core::App().unreadBadge();
	const auto utf8 = FormatTrayTooltipUtf8(TrayTooltipInput{
		.unreadCount = unread,
		.ghostActive = isAnyGhostModeActive(),
		.effectiveBlur = snap.effectiveBlur,
		.manualBlur = snap.manualBlur,
		.autoBlurActive = snap.autoBlurScreenShare || snap.autoBlurIdle,
		.bossKeyActive = snap.bossKeyBlurLock,
		.autoReason = snap.autoReasonLabel,
		.arabicUi = Ayu::UnifiedI18n::IsArabic(),
	});
	return QString::fromUtf8(utf8.data(), int(utf8.size()));
}

QString Controller::liveAutoBlurStatusText() const {
	using Ayu::UnifiedI18n::Tr;
	const auto snap = _blurCore.snapshot();
	if (snap.bossKeyBlurLock) {
		return Tr(
			u"Boss Key Panic Active (Blur + Ghost ON)"_q,
			u"وضع الطوارئ نشط (التضبيب + الشبح مفعّلان)"_q);
	}
	if (snap.autoBlurScreenShare) {
		const auto src = QString::fromStdString(snap.autoReasonLabel);
		return Tr(
			u"Auto-Blur Active: %1 detected"_q,
			u"التعتيم التلقائي نشط: تم رصد %1"_q).arg(src);
	}
	if (snap.autoBlurIdle) {
		const auto src = QString::fromStdString(snap.autoReasonLabel);
		return Tr(
			u"Auto-Blur Active: %1"_q,
			u"التعتيم التلقائي نشط: %1"_q).arg(src);
	}
	if (snap.manualBlur) {
		return Tr(
			u"Manual Blur Notifications: ON (All Accounts)"_q,
			u"تضبيب الإشعارات اليدوي: مفعّل (كل الحسابات)"_q);
	}
	const auto cfg = Ayu::UnifiedSettings::Store::Instance().privacyAutomation();
	if (!cfg.autoBlurOnScreenShare && !cfg.autoBlurOnIdle) {
		return Tr(
			u"Auto-Blur Standby: Disabled (0% CPU)"_q,
			u"التعتيم التلقائي: معطّل (صفر استهلاك)"_q);
	}
	return Tr(
		u"Auto-Blur Armed: Monitoring in background"_q,
		u"التعتيم التلقائي جاهز: يراقب بالخلفية"_q);
}

} // namespace Ayu::PrivacyAutomation

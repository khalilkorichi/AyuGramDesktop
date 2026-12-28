// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/unified_settings/unified_feature_settings.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>

namespace Ayu::UnifiedSettings {
namespace {

constexpr auto kSettingsRelativePath = "./tdata/ayu_unified_settings.json";

QJsonArray ToJsonUint64Set(const std::unordered_set<uint64_t> &set) {
	QJsonArray arr;
	for (const auto v : set) {
		arr.append(QString::number(v));
	}
	return arr;
}

std::unordered_set<uint64_t> FromJsonUint64Set(const QJsonArray &arr) {
	std::unordered_set<uint64_t> out;
	out.reserve(arr.size());
	for (const auto &v : arr) {
		auto ok = false;
		const auto id = v.isString()
			? v.toString().toULongLong(&ok)
			: static_cast<uint64_t>(v.toDouble());
		if ((v.isString() && ok && id > 0) || (!v.isString() && id > 0)) {
			out.insert(id);
		}
	}
	return out;
}

} // namespace

Store &Store::Instance() {
	static Store instance;
	return instance;
}

void Store::initialize() {
	std::lock_guard lock(_mutex);
	if (_initialized) {
		return;
	}
	_initialized = true;
	loadFromDisk();
	syncFastAtomicsLocked();
}

void Store::syncFastAtomicsLocked() {
	_activityLogEnabledFast.store(_activityLog.enabled, std::memory_order_relaxed);
	_searchPlusEnabledFast.store(_intelligence.searchPlusEnabled, std::memory_order_relaxed);
	_channelInspectorEnabledFast.store(_intelligence.channelInspectorEnabled, std::memory_order_relaxed);
	_contactSelfNameEnabledFast.store(_intelligence.contactSelfNameEnabled, std::memory_order_relaxed);
	_roundVideoDetectorEnabledFast.store(_intelligence.roundVideoClientDetectorEnabled, std::memory_order_relaxed);
	_avatarRecencyRingEnabledFast.store(_visualAndHub.avatarRecencyRingEnabled, std::memory_order_relaxed);
	_avatarRecencyRingShowHiddenFast.store(_visualAndHub.avatarRecencyRingShowHidden, std::memory_order_relaxed);
	_avatarRecencyRingSmoothGradientFast.store(_visualAndHub.avatarRecencyRingSmoothGradient, std::memory_order_relaxed);
	_unifiedInChatAccountSwitcherEnabledFast.store(_visualAndHub.unifiedInChatAccountSwitcherEnabled, std::memory_order_relaxed);
	_unifiedHubSortNewestFirstFast.store(_visualAndHub.unifiedHubSortNewestFirst, std::memory_order_relaxed);
	_watchlistLiveToastEnabledFast.store(_activityLog.watchlistLiveToastEnabled, std::memory_order_relaxed);
	_hasWatchlistUsersFast.store(!_activityLog.watchlistUsers.empty(), std::memory_order_relaxed);
	_ringVeryRecentMinFast.store(std::clamp(_visualAndHub.ringVeryRecentMin, 1, 120), std::memory_order_relaxed);
	_ringShortOfflineMinFast.store(std::clamp(_visualAndHub.ringShortOfflineMin, 5, 720), std::memory_order_relaxed);
	_ringMediumOfflineHoursFast.store(std::clamp(_visualAndHub.ringMediumOfflineHours, 2, 168), std::memory_order_relaxed);
	_ringVeryLongDaysFast.store(std::clamp(_visualAndHub.ringVeryLongDays, 2, 60), std::memory_order_relaxed);
}

void Store::loadFromDisk() {
	QFile file(QString::fromLatin1(kSettingsRelativePath));
	if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	if (!doc.isObject()) {
		return;
	}
	const auto root = doc.object();

	if (const auto protObj = root.value(u"protection"_q).toObject(); !protObj.isEmpty()) {
		for (auto it = protObj.begin(); it != protObj.end(); ++it) {
			auto ok = false;
			const auto accId = it.key().toULongLong(&ok);
			if (!ok || !accId || !it.value().isObject()) {
				continue;
			}
			const auto o = it.value().toObject();
			AccountProtectionSettings cfg;
			cfg.coldDmGuardEnabled = o.value(u"coldDmGuardEnabled"_q).toBool(true);
			cfg.autoFreezeOnPeerFlood = o.value(u"autoFreezeOnPeerFlood"_q).toBool(true);
			cfg.coldDmCooldownSec = std::clamp(o.value(u"coldDmCooldownSec"_q).toInt(45), 5, 600);
			cfg.coldDmDailyWarnThreshold = std::clamp(o.value(u"coldDmDailyWarnThreshold"_q).toInt(20), 1, 500);
			cfg.autoFreezeMinutes = std::clamp(o.value(u"autoFreezeMinutes"_q).toInt(20), 5, 1440);
			cfg.bypassUntilUnixSec = static_cast<int64_t>(o.value(u"bypassUntilUnixSec"_q).toDouble(0));
			cfg.lastAppealSubmittedUnixMs = static_cast<int64_t>(o.value(u"lastAppealSubmittedUnixMs"_q).toDouble(0));
			cfg.appealUnderReview = o.value(u"appealUnderReview"_q).toBool(false);
			cfg.appealSubmittedAtSec = static_cast<int64_t>(o.value(u"appealSubmittedAtSec"_q).toDouble(0));
			if (cfg.appealUnderReview && cfg.appealSubmittedAtSec <= 0 && cfg.lastAppealSubmittedUnixMs > 0) {
				cfg.appealSubmittedAtSec = cfg.lastAppealSubmittedUnixMs / 1000LL;
			}
			cfg.sessionBypass = false;
			_protection[accId] = cfg;
		}
	}

	if (const auto intel = root.value(u"intelligence"_q).toObject(); !intel.isEmpty()) {
		_intelligence.searchPlusEnabled = intel.value(u"searchPlusEnabled"_q).toBool(true);
		const auto delim = intel.value(u"multiQueryDelimiter"_q).toString(u"|"_q);
		_intelligence.multiQueryDelimiter = delim.isEmpty() ? u"|"_q : delim.left(4);
		_intelligence.onlineFilterEnabled = intel.value(u"onlineFilterEnabled"_q).toBool(true);
		_intelligence.channelInspectorEnabled = intel.value(u"channelInspectorEnabled"_q).toBool(true);
		_intelligence.contactSelfNameEnabled = intel.value(u"contactSelfNameEnabled"_q).toBool(true);
		_intelligence.contactSelfNameLocalMode = intel.value(u"contactSelfNameLocalMode"_q).toBool(false);
		_intelligence.roundVideoClientDetectorEnabled = intel.value(u"roundVideoClientDetectorEnabled"_q).toBool(true);
		_intelligence.roundVideoShowTechnicalDetails = intel.value(u"roundVideoShowTechnicalDetails"_q).toBool(true);
		_intelligence.savedPresets.clear();
		for (const auto &pv : intel.value(u"savedPresets"_q).toArray()) {
			if (!pv.isObject()) continue;
			const auto po = pv.toObject();
			const auto query = po.value(u"query"_q).toString().trimmed();
			if (query.isEmpty()) continue;
			SavedSearchPreset p;
			p.id = po.value(u"id"_q).toString().trimmed();
			p.label = po.value(u"label"_q).toString().trimmed();
			p.query = query;
			if (p.label.isEmpty()) p.label = query.left(24);
			if (p.id.isEmpty()) p.id = u"p_%1"_q.arg(int(_intelligence.savedPresets.size()) + 1);
			_intelligence.savedPresets.push_back(std::move(p));
			if (_intelligence.savedPresets.size() >= 30) break;
		}
	}

	if (const auto act = root.value(u"activityLog"_q).toObject(); !act.isEmpty()) {
		_activityLog.enabled = act.value(u"enabled"_q).toBool(true);
		const auto sc = act.value(u"scope"_q).toInt(0);
		_activityLog.scope = (sc == int(ActivityScope::WatchlistOnly))
			? ActivityScope::WatchlistOnly
			: ActivityScope::AllContacts;
		_activityLog.trackOnlineOffline = act.value(u"trackOnlineOffline"_q).toBool(true);
		_activityLog.trackTyping = act.value(u"trackTyping"_q).toBool(true);
		_activityLog.trackProfileChanges = act.value(u"trackProfileChanges"_q).toBool(true);
		_activityLog.trackGroupActivity = act.value(u"trackGroupActivity"_q).toBool(true);
		_activityLog.watchlistLiveToastEnabled = act.value(u"watchlistLiveToastEnabled"_q).toBool(true);
		_activityLog.watchlistToastCooldownSec = std::clamp(act.value(u"watchlistToastCooldownSec"_q).toInt(45), 10, 600);
		_activityLog.retentionDays = std::clamp(act.value(u"retentionDays"_q).toInt(14), 1, 90);
		_activityLog.maxRows = std::clamp(act.value(u"maxRows"_q).toInt(50000), 1000, 200000);
		_activityLog.watchlistUsers = FromJsonUint64Set(act.value(u"watchlistUsers"_q).toArray());
		_activityLog.excludedUsers = FromJsonUint64Set(act.value(u"excludedUsers"_q).toArray());
		_activityLog.excludedAccounts = FromJsonUint64Set(act.value(u"excludedAccounts"_q).toArray());
	}

	if (const auto vh = root.value(u"visualAndHub"_q).toObject(); !vh.isEmpty()) {
		_visualAndHub.avatarRecencyRingEnabled = vh.value(u"avatarRecencyRingEnabled"_q).toBool(true);
		_visualAndHub.avatarRecencyRingShowHidden = vh.value(u"avatarRecencyRingShowHidden"_q).toBool(false);
		_visualAndHub.avatarRecencyRingSmoothGradient = vh.value(u"avatarRecencyRingSmoothGradient"_q).toBool(true);
		_visualAndHub.ringVeryRecentMin = std::clamp(vh.value(u"ringVeryRecentMin"_q).toInt(15), 1, 120);
		_visualAndHub.ringShortOfflineMin = std::clamp(vh.value(u"ringShortOfflineMin"_q).toInt(120), 5, 720);
		_visualAndHub.ringMediumOfflineHours = std::clamp(vh.value(u"ringMediumOfflineHours"_q).toInt(24), 2, 168);
		_visualAndHub.ringVeryLongDays = std::clamp(vh.value(u"ringVeryLongDays"_q).toInt(7), 2, 60);
		_visualAndHub.unifiedInChatAccountSwitcherEnabled = vh.value(u"unifiedInChatAccountSwitcherEnabled"_q).toBool(true);
		_visualAndHub.unifiedHubSortNewestFirst = vh.value(u"unifiedHubSortNewestFirst"_q).toBool(true);
	}

	if (const auto pa = root.value(u"privacyAutomation"_q).toObject(); !pa.isEmpty()) {
		_privacyAutomation.hasPersistedGlobalBlur = pa.contains(u"globalBlurNotifications"_q);
		_privacyAutomation.globalBlurNotifications = pa.value(u"globalBlurNotifications"_q).toBool(false);
		_privacyAutomation.autoBlurOnScreenShare = pa.value(u"autoBlurOnScreenShare"_q).toBool(false);
		_privacyAutomation.autoBlurOnIdle = pa.value(u"autoBlurOnIdle"_q).toBool(false);
		_privacyAutomation.autoBlurIdleMinutes = std::clamp(pa.value(u"autoBlurIdleMinutes"_q).toInt(5), 1, 240);
		if (pa.contains(u"autoBlurWatchProcesses"_q)) {
			_privacyAutomation.autoBlurWatchProcesses = pa.value(u"autoBlurWatchProcesses"_q).toString();
		}
		_privacyAutomation.bossKeyEnabled = pa.value(u"bossKeyEnabled"_q).toBool(true);
		const auto shortcut = pa.value(u"bossKeyShortcut"_q).toString().trimmed();
		_privacyAutomation.bossKeyShortcut = shortcut.isEmpty() ? u"Ctrl+Shift+B"_q : shortcut;
		_privacyAutomation.bossKeyActionMode = std::clamp(pa.value(u"bossKeyActionMode"_q).toInt(0), 0, 1);
	}

	if (const auto sw = root.value(u"unifiedHubActiveAccounts"_q).toObject(); !sw.isEmpty()) {
		_unifiedHubActiveAccounts.clear();
		for (auto it = sw.begin(); it != sw.end(); ++it) {
			const auto parts = it.key().split(':');
			if (parts.size() != 2) {
				continue;
			}
			auto ok1 = false;
			auto ok2 = false;
			auto ok3 = false;
			const auto originId = parts[0].toULongLong(&ok1);
			const auto peerRaw = parts[1].toULongLong(&ok2);
			const auto activeId = it.value().isString()
				? it.value().toString().toULongLong(&ok3)
				: static_cast<uint64_t>(it.value().toDouble(0));
			if (ok1 && ok2 && originId > 0 && peerRaw > 0 && activeId > 0 && activeId != originId
				&& (!it.value().isString() || ok3)) {
				_unifiedHubActiveAccounts[{ originId, peerRaw }] = activeId;
			}
		}
	}
}

void Store::save() {
	QJsonObject root;
	{
		std::lock_guard lock(_mutex);
		QJsonObject protObj;
		for (const auto &[accId, cfg] : _protection) {
			QJsonObject o;
			o[u"coldDmGuardEnabled"_q] = cfg.coldDmGuardEnabled;
			o[u"autoFreezeOnPeerFlood"_q] = cfg.autoFreezeOnPeerFlood;
			o[u"coldDmCooldownSec"_q] = cfg.coldDmCooldownSec;
			o[u"coldDmDailyWarnThreshold"_q] = cfg.coldDmDailyWarnThreshold;
			o[u"autoFreezeMinutes"_q] = cfg.autoFreezeMinutes;
			o[u"bypassUntilUnixSec"_q] = static_cast<double>(cfg.bypassUntilUnixSec);
			o[u"lastAppealSubmittedUnixMs"_q] = static_cast<double>(cfg.lastAppealSubmittedUnixMs);
			o[u"appealUnderReview"_q] = cfg.appealUnderReview;
			o[u"appealSubmittedAtSec"_q] = static_cast<double>(cfg.appealSubmittedAtSec);
			protObj[QString::number(accId)] = o;
		}
		root[u"protection"_q] = protObj;

		QJsonObject intel;
		intel[u"searchPlusEnabled"_q] = _intelligence.searchPlusEnabled;
		intel[u"multiQueryDelimiter"_q] = _intelligence.multiQueryDelimiter;
		intel[u"onlineFilterEnabled"_q] = _intelligence.onlineFilterEnabled;
		intel[u"channelInspectorEnabled"_q] = _intelligence.channelInspectorEnabled;
		intel[u"contactSelfNameEnabled"_q] = _intelligence.contactSelfNameEnabled;
		intel[u"contactSelfNameLocalMode"_q] = _intelligence.contactSelfNameLocalMode;
		intel[u"roundVideoClientDetectorEnabled"_q] = _intelligence.roundVideoClientDetectorEnabled;
		intel[u"roundVideoShowTechnicalDetails"_q] = _intelligence.roundVideoShowTechnicalDetails;
		QJsonArray presetArr;
		for (const auto &p : _intelligence.savedPresets) {
			if (p.query.trimmed().isEmpty()) continue;
			QJsonObject po;
			po[u"id"_q] = p.id;
			po[u"label"_q] = p.label;
			po[u"query"_q] = p.query;
			presetArr.append(po);
		}
		intel[u"savedPresets"_q] = presetArr;
		root[u"intelligence"_q] = intel;

		QJsonObject act;
		act[u"enabled"_q] = _activityLog.enabled;
		act[u"scope"_q] = int(_activityLog.scope);
		act[u"trackOnlineOffline"_q] = _activityLog.trackOnlineOffline;
		act[u"trackTyping"_q] = _activityLog.trackTyping;
		act[u"trackProfileChanges"_q] = _activityLog.trackProfileChanges;
		act[u"trackGroupActivity"_q] = _activityLog.trackGroupActivity;
		act[u"watchlistLiveToastEnabled"_q] = _activityLog.watchlistLiveToastEnabled;
		act[u"watchlistToastCooldownSec"_q] = _activityLog.watchlistToastCooldownSec;
		act[u"retentionDays"_q] = _activityLog.retentionDays;
		act[u"maxRows"_q] = _activityLog.maxRows;
		act[u"watchlistUsers"_q] = ToJsonUint64Set(_activityLog.watchlistUsers);
		act[u"excludedUsers"_q] = ToJsonUint64Set(_activityLog.excludedUsers);
		act[u"excludedAccounts"_q] = ToJsonUint64Set(_activityLog.excludedAccounts);
		root[u"activityLog"_q] = act;

		QJsonObject vh;
		vh[u"avatarRecencyRingEnabled"_q] = _visualAndHub.avatarRecencyRingEnabled;
		vh[u"avatarRecencyRingShowHidden"_q] = _visualAndHub.avatarRecencyRingShowHidden;
		vh[u"avatarRecencyRingSmoothGradient"_q] = _visualAndHub.avatarRecencyRingSmoothGradient;
		vh[u"ringVeryRecentMin"_q] = _visualAndHub.ringVeryRecentMin;
		vh[u"ringShortOfflineMin"_q] = _visualAndHub.ringShortOfflineMin;
		vh[u"ringMediumOfflineHours"_q] = _visualAndHub.ringMediumOfflineHours;
		vh[u"ringVeryLongDays"_q] = _visualAndHub.ringVeryLongDays;
		vh[u"unifiedInChatAccountSwitcherEnabled"_q] = _visualAndHub.unifiedInChatAccountSwitcherEnabled;
		vh[u"unifiedHubSortNewestFirst"_q] = _visualAndHub.unifiedHubSortNewestFirst;
		root[u"visualAndHub"_q] = vh;

		QJsonObject pa;
		pa[u"globalBlurNotifications"_q] = _privacyAutomation.globalBlurNotifications;
		pa[u"autoBlurOnScreenShare"_q] = _privacyAutomation.autoBlurOnScreenShare;
		pa[u"autoBlurOnIdle"_q] = _privacyAutomation.autoBlurOnIdle;
		pa[u"autoBlurIdleMinutes"_q] = _privacyAutomation.autoBlurIdleMinutes;
		pa[u"autoBlurWatchProcesses"_q] = _privacyAutomation.autoBlurWatchProcesses;
		pa[u"bossKeyEnabled"_q] = _privacyAutomation.bossKeyEnabled;
		pa[u"bossKeyShortcut"_q] = _privacyAutomation.bossKeyShortcut;
		pa[u"bossKeyActionMode"_q] = _privacyAutomation.bossKeyActionMode;
		root[u"privacyAutomation"_q] = pa;

		QJsonObject sw;
		for (const auto &[k, activeId] : _unifiedHubActiveAccounts) {
			if (k.first > 0 && k.second > 0 && activeId > 0 && activeId != k.first) {
				sw[u"%1:%2"_q.arg(k.first).arg(k.second)] = QString::number(activeId);
			}
		}
		root[u"unifiedHubActiveAccounts"_q] = sw;
	}

	QDir().mkpath(u"./tdata"_q);
	QSaveFile file(QString::fromLatin1(kSettingsRelativePath));
	if (file.open(QIODevice::WriteOnly)) {
		file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
		file.commit();
	}
}

AccountProtectionSettings Store::protectionFor(uint64_t accountId) const {
	std::lock_guard lock(_mutex);
	const auto it = _protection.find(accountId);
	return (it != _protection.end()) ? it->second : AccountProtectionSettings{};
}

void Store::setProtectionFor(
		uint64_t accountId,
		const AccountProtectionSettings &cfg) {
	if (!accountId) {
		return;
	}
	{
		std::lock_guard lock(_mutex);
		_protection[accountId] = cfg;
	}
	save();
	_changes.fire({});
}

IntelligenceSettings Store::intelligence() const {
	std::lock_guard lock(_mutex);
	return _intelligence;
}

void Store::setIntelligence(const IntelligenceSettings &cfg) {
	{
		std::lock_guard lock(_mutex);
		_intelligence = cfg;
		syncFastAtomicsLocked();
	}
	save();
	_changes.fire({});
}

ActivityLogSettings Store::activityLog() const {
	std::lock_guard lock(_mutex);
	return _activityLog;
}

void Store::setActivityLog(const ActivityLogSettings &cfg) {
	{
		std::lock_guard lock(_mutex);
		_activityLog = cfg;
		syncFastAtomicsLocked();
	}
	save();
	_changes.fire({});
}

VisualAndHubSettings Store::visualAndHub() const {
	std::lock_guard lock(_mutex);
	return _visualAndHub;
}

void Store::setVisualAndHub(const VisualAndHubSettings &cfg) {
	{
		std::lock_guard lock(_mutex);
		_visualAndHub = cfg;
		syncFastAtomicsLocked();
	}
	save();
	_changes.fire({});
}

PrivacyAutomationSettings Store::privacyAutomation() const {
	std::lock_guard lock(_mutex);
	return _privacyAutomation;
}

void Store::setPrivacyAutomation(const PrivacyAutomationSettings &cfg) {
	{
		std::lock_guard lock(_mutex);
		_privacyAutomation = cfg;
		_privacyAutomation.hasPersistedGlobalBlur = true;
		_privacyAutomation.autoBlurIdleMinutes = std::clamp(_privacyAutomation.autoBlurIdleMinutes, 1, 240);
		_privacyAutomation.bossKeyActionMode = std::clamp(_privacyAutomation.bossKeyActionMode, 0, 1);
		if (_privacyAutomation.bossKeyShortcut.trimmed().isEmpty()) {
			_privacyAutomation.bossKeyShortcut = u"Ctrl+Shift+B"_q;
		}
		syncFastAtomicsLocked();
	}
	save();
	_changes.fire({});
}

std::map<std::pair<uint64_t, uint64_t>, uint64_t> Store::unifiedHubActiveAccounts() const {
	std::lock_guard lock(_mutex);
	return _unifiedHubActiveAccounts;
}

void Store::setUnifiedHubActiveAccounts(
		const std::map<std::pair<uint64_t, uint64_t>, uint64_t> &overrides) {
	{
		std::lock_guard lock(_mutex);
		_unifiedHubActiveAccounts = overrides;
	}
	save();
}

} // namespace Ayu::UnifiedSettings

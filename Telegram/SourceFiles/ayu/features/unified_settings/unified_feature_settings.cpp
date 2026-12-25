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
		_activityLog.retentionDays = std::clamp(act.value(u"retentionDays"_q).toInt(14), 1, 90);
		_activityLog.maxRows = std::clamp(act.value(u"maxRows"_q).toInt(50000), 1000, 200000);
		_activityLog.watchlistUsers = FromJsonUint64Set(act.value(u"watchlistUsers"_q).toArray());
		_activityLog.excludedUsers = FromJsonUint64Set(act.value(u"excludedUsers"_q).toArray());
		_activityLog.excludedAccounts = FromJsonUint64Set(act.value(u"excludedAccounts"_q).toArray());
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
		root[u"intelligence"_q] = intel;

		QJsonObject act;
		act[u"enabled"_q] = _activityLog.enabled;
		act[u"scope"_q] = int(_activityLog.scope);
		act[u"trackOnlineOffline"_q] = _activityLog.trackOnlineOffline;
		act[u"trackTyping"_q] = _activityLog.trackTyping;
		act[u"trackProfileChanges"_q] = _activityLog.trackProfileChanges;
		act[u"trackGroupActivity"_q] = _activityLog.trackGroupActivity;
		act[u"retentionDays"_q] = _activityLog.retentionDays;
		act[u"maxRows"_q] = _activityLog.maxRows;
		act[u"watchlistUsers"_q] = ToJsonUint64Set(_activityLog.watchlistUsers);
		act[u"excludedUsers"_q] = ToJsonUint64Set(_activityLog.excludedUsers);
		act[u"excludedAccounts"_q] = ToJsonUint64Set(_activityLog.excludedAccounts);
		root[u"activityLog"_q] = act;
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

} // namespace Ayu::UnifiedSettings

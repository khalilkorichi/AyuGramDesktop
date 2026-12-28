// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/unified_hub/unified_hub_manager.h"

#include "apiwrap.h"
#include "ayu/data/ayu_database.h"
#include "ayu/features/unified_account_switcher/unified_account_switcher.h"
#include "ayu/features/unified_hub/unified_hub_preview_core.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_key.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <unordered_map>

namespace Ayu::UnifiedHub {
namespace {

constexpr auto kUnreadRefreshInterval = crl::time(15000);
constexpr auto kUnreadDebounceMs = crl::time(60);

[[nodiscard]] MediaPreviewKind ClassifyItemMedia(not_null<HistoryItem*> item) {
	const auto media = item->media();
	if (!media) {
		return MediaPreviewKind::None;
	}
	if (media->photo()) {
		return MediaPreviewKind::Photo;
	}
	if (const auto doc = media->document()) {
		if (doc->isVoiceMessage()) {
			return MediaPreviewKind::Voice;
		}
		if (doc->isVideoMessage()) {
			return MediaPreviewKind::RoundVideo;
		}
		if (doc->sticker()) {
			return MediaPreviewKind::Sticker;
		}
		if (doc->isGifv() || doc->isAnimation()) {
			return MediaPreviewKind::Gif;
		}
		if (doc->isVideoFile()) {
			return MediaPreviewKind::Video;
		}
		if (doc->isSong() || doc->isAudioFile()) {
			return MediaPreviewKind::Audio;
		}
		return MediaPreviewKind::Document;
	}
	if (media->poll()) {
		return MediaPreviewKind::Poll;
	}
	if (media->sharedContact()) {
		return MediaPreviewKind::Contact;
	}
	if (media->location()) {
		return MediaPreviewKind::Location;
	}
	if (media->call()) {
		return MediaPreviewKind::Call;
	}
	if (media->webpage()) {
		return MediaPreviewKind::None;
	}
	return MediaPreviewKind::Other;
}

const std::array<QColor, 8> kAccentPalette = {
	QColor(0x3B, 0x82, 0xF6), // Blue
	QColor(0x10, 0xB9, 0x81), // Emerald
	QColor(0xF5, 0x9E, 0x0B), // Amber
	QColor(0xEF, 0x44, 0x44), // Red
	QColor(0x8B, 0x5C, 0xF6), // Violet
	QColor(0xEC, 0x48, 0x99), // Pink
	QColor(0x06, 0xB6, 0xD4), // Cyan
	QColor(0xF9, 0x73, 0x16), // Orange
};

} // namespace

Manager &Manager::Instance() {
	static Manager instance;
	return instance;
}

Manager::Manager()
: _refreshTimer([=] { refreshUnreadCount(); })
, _unreadDebounceTimer([=] { refreshUnreadCount(); }) {
}

void Manager::rebuildTrackedPeerIndex() {
	_trackedPeerIds.clear();
	_trackedAccountPeers.clear();
	_trackedPeerIds.reserve(_entries.size());
	auto &switcher = Ayu::UnifiedAccountSwitcher::Controller::Instance();
	for (const auto &e : _entries) {
		if (e.peerId) {
			const auto rawPeer = static_cast<uint64>(e.peerId);
			const auto peerId = PeerIdFromRaw(e.peerId);
			_trackedPeerIds.insert(rawPeer);
			_trackedAccountPeers.insert({ e.userId, rawPeer });
			const auto effUid = static_cast<ID>(switcher.effectiveAccountForEntry(
				static_cast<uint64_t>(e.userId),
				peerId));
			if (effUid) {
				_trackedAccountPeers.insert({ effUid, rawPeer });
			}
		}
	}
}

std::optional<InstantPreview> Manager::instantPreviewFor(
		ID accId,
		PeerId peerId) const {
	if (!accId || !peerId) {
		return std::nullopt;
	}
	const auto it = _instantPreviews.find({ accId, peerId.value });
	if (it == _instantPreviews.end()) {
		return std::nullopt;
	}
	return it->second;
}

QString Manager::formatItemPreview(not_null<HistoryItem*> item) const {
	const auto arabic = Ayu::UnifiedI18n::IsArabic();
	if (item->isService()) {
		const auto raw = item->notificationText().text.toUtf8();
		const auto clean = SanitizeSingleLineUtf8(
			std::string_view(raw.constData(), static_cast<size_t>(raw.size())),
			140);
		return QString::fromUtf8(clean.data(), int(clean.size()));
	}
	const auto mediaKind = ClassifyItemMedia(item);
	auto rawText = item->originalText().text;
	if (rawText.isEmpty() && mediaKind == MediaPreviewKind::None) {
		rawText = item->notificationText().text;
	}
	const auto utf8 = rawText.toUtf8();
	const auto peer = item->history()->peer;
	const auto showOut = item->out() && !peer->isSelf() && !peer->isBroadcast();
	const auto formatted = FormatHubMessagePreview(
		showOut,
		std::string_view(utf8.constData(), static_cast<size_t>(utf8.size())),
		mediaKind,
		arabic);
	if (!formatted.empty()) {
		return QString::fromUtf8(formatted.data(), int(formatted.size()));
	}
	const auto fallback = item->notificationText().text.toUtf8();
	const auto clean = SanitizeSingleLineUtf8(
		std::string_view(
			fallback.constData(),
			static_cast<size_t>(fallback.size())),
		140);
	return QString::fromUtf8(clean.data(), int(clean.size()));
}

void Manager::scheduleUnreadRefresh() {
	if (!_unreadDebounceTimer.isActive()) {
		_unreadDebounceTimer.callOnce(kUnreadDebounceMs);
	}
}

void Manager::attachSessions() {
	if (!Core::IsAppLaunched() || !Core::App().domain().started()) {
		return;
	}
	std::unordered_set<Main::Account*> liveAccounts;
	std::unordered_set<ID> liveIds;
	for (const auto &[idx, account] : Core::App().domain().accounts()) {
		const auto accPtr = account.get();
		liveAccounts.insert(accPtr);
		if (_accountLifetimes.find(accPtr) == _accountLifetimes.end()) {
			auto &accLife = _accountLifetimes[accPtr];
			accPtr->sessionChanges(
			) | rpl::on_next([=] {
				attachSessions();
			}, accLife);
		}
		const auto session = accPtr->maybeSession();
		if (!session) {
			continue;
		}
		const auto accId = static_cast<ID>(session->userId().bare);
		liveIds.insert(accId);
		if (const auto it = _attachedSessions.find(accId);
			it != _attachedSessions.end() && it->second.session == session) {
			continue;
		}
		auto &slot = _attachedSessions[accId];
		slot.lifetime.destroy();
		slot.session = session;
		// Event-driven instant notification when any message is sent or received (< 16ms Hub resort!)
		// Note: History::newItemAdded notifies BEFORE updating unreadCount and chatListMessage(),
		// so we snapshot the formatted preview directly from `item` and defer firing `_activityUpdates`
		// to the next main-loop tick via crl::on_main(session, ...) when unreadCount is already updated.
		session->data().newItemAdded(
		) | rpl::on_next([=](not_null<HistoryItem*> item) {
			if (!item->isHistoryEntry()
				|| item->isScheduled()
				|| item->isSponsored()
				|| item->isAdminLogEntry()) {
				return;
			}
			const auto history = item->history();
			const auto peerId = history->peer->id;
			if (!isAccountPeerTracked(accId, peerId)) {
				return;
			}
			const auto itemDate = item->date();
			const auto chatLast = history->chatListMessage();
			const auto key = std::make_pair(accId, peerId.value);
			const auto existingIt = _instantPreviews.find(key);
			const auto minAllowedDate = std::max<TimeId>(
				chatLast ? chatLast->date() : TimeId(0),
				(existingIt != _instantPreviews.end()) ? existingIt->second.date : TimeId(0));
			if (itemDate >= minAllowedDate) {
				_instantPreviews[key] = InstantPreview{
					.text = formatItemPreview(item),
					.date = itemDate,
					.isOut = item->out(),
					.msgId = item->id,
				};
			}
			crl::on_main(session, [this, accId, peerId] {
				if (!_initialized || !isAccountPeerTracked(accId, peerId)) {
					return;
				}
				_activityUpdates.fire({ accId, peerId });
			});
			scheduleUnreadRefresh();
		}, slot.lifetime);

		session->data().itemIdChanged(
		) | rpl::on_next([=](Data::Session::IdChange change) {
			const auto peerId = change.newId.peer;
			if (!isAccountPeerTracked(accId, peerId)) {
				return;
			}
			const auto it = _instantPreviews.find({ accId, peerId.value });
			if (it != _instantPreviews.end() && it->second.msgId == change.oldId) {
				it->second.msgId = change.newId.msg;
			}
		}, slot.lifetime);

		const auto syncCacheFromChatLast = [this](ID uid, PeerId pid, HistoryItem *last) {
			if (!last) {
				return;
			}
			const auto key = std::make_pair(uid, pid.value);
			const auto it = _instantPreviews.find(key);
			const auto shouldUpdate = (it == _instantPreviews.end())
				|| (last->date() > it->second.date)
				|| (last->id == it->second.msgId)
				|| (last->date() == it->second.date
					&& IsServerMsgId(last->id)
					&& IsServerMsgId(it->second.msgId)
					&& last->id > it->second.msgId);
			if (shouldUpdate) {
				_instantPreviews[key] = InstantPreview{
					.text = formatItemPreview(last),
					.date = last->date(),
					.isOut = last->out(),
					.msgId = last->id,
				};
			}
		};

		session->changes().historyUpdates(
			Data::HistoryUpdate::Flag::MessageSent
				| Data::HistoryUpdate::Flag::UnreadView
				| Data::HistoryUpdate::Flag::ClientSideMessages
				| Data::HistoryUpdate::Flag::OutboxRead
		) | rpl::on_next([=](const Data::HistoryUpdate &upd) {
			const auto peerId = upd.history->peer->id;
			if (!isAccountPeerTracked(accId, peerId)) {
				return;
			}
			syncCacheFromChatLast(accId, peerId, upd.history->chatListMessage());
			_activityUpdates.fire({ accId, peerId });
			scheduleUnreadRefresh();
		}, slot.lifetime);

		session->data().chatListEntryRefreshes(
		) | rpl::on_next([=](const Data::Session::ChatListEntryRefresh &upd) {
			const auto history = upd.key.history();
			if (!history) {
				return;
			}
			const auto peerId = history->peer->id;
			if (!isAccountPeerTracked(accId, peerId)) {
				return;
			}
			syncCacheFromChatLast(accId, peerId, history->chatListMessage());
			_activityUpdates.fire({ accId, peerId });
		}, slot.lifetime);

		session->changes().messageUpdates(
			Data::MessageUpdate::Flag::Edited
				| Data::MessageUpdate::Flag::DialogRowRefresh
				| Data::MessageUpdate::Flag::DialogRowRepaint
		) | rpl::on_next([=](const Data::MessageUpdate &upd) {
			const auto history = upd.item->history();
			const auto peerId = history->peer->id;
			if (!isAccountPeerTracked(accId, peerId)) {
				return;
			}
			const auto key = std::make_pair(accId, peerId.value);
			const auto it = _instantPreviews.find(key);
			const auto isCached = (it != _instantPreviews.end() && it->second.msgId == upd.item->id);
			const auto isChatLast = (history->chatListMessage() == upd.item.get());
			if (!isCached && !isChatLast) {
				return;
			}
			_instantPreviews[key] = InstantPreview{
				.text = formatItemPreview(upd.item),
				.date = upd.item->date(),
				.isOut = upd.item->out(),
				.msgId = upd.item->id,
			};
			_activityUpdates.fire({ accId, peerId });
		}, slot.lifetime);

		session->data().itemRemoved(
		) | rpl::on_next([=](not_null<const HistoryItem*> item) {
			const auto peerId = item->history()->peer->id;
			if (!isAccountPeerTracked(accId, peerId)) {
				return;
			}
			const auto key = std::make_pair(accId, peerId.value);
			const auto it = _instantPreviews.find(key);
			const auto wasCached = (it != _instantPreviews.end() && it->second.msgId == item->id);
			if (wasCached) {
				_instantPreviews.erase(it);
			}
			if (wasCached || item->history()->chatListMessage() == item.get()) {
				crl::on_main(session, [this, accId, peerId] {
					if (!_initialized || !isAccountPeerTracked(accId, peerId)) {
						return;
					}
					_activityUpdates.fire({ accId, peerId });
				});
				scheduleUnreadRefresh();
			}
		}, slot.lifetime);

		session->data().historyCleared(
		) | rpl::on_next([=](not_null<const History*> history) {
			const auto peerId = history->peer->id;
			if (!isAccountPeerTracked(accId, peerId)) {
				return;
			}
			_instantPreviews.erase({ accId, peerId.value });
			crl::on_main(session, [this, accId, peerId] {
				if (!_initialized || !isAccountPeerTracked(accId, peerId)) {
					return;
				}
				_activityUpdates.fire({ accId, peerId });
			});
			scheduleUnreadRefresh();
		}, slot.lifetime);

		session->changes().peerUpdates(
			Data::PeerUpdate::Flag::Photo
				| Data::PeerUpdate::Flag::Name
				| Data::PeerUpdate::Flag::OnlineStatus
		) | rpl::on_next([=](const Data::PeerUpdate &upd) {
			if (!upd.peer || !isAccountPeerTracked(accId, upd.peer->id)) {
				return;
			}
			if (upd.flags & (Data::PeerUpdate::Flag::Photo | Data::PeerUpdate::Flag::Name)) {
				_peerVisualUpdates.fire({ accId, upd.peer->id });
			}
			if (upd.flags & Data::PeerUpdate::Flag::OnlineStatus) {
				_onlineStatusUpdates.fire_copy(upd.peer->id);
			}
		}, slot.lifetime);

		session->data().unreadBadgeChanges(
		) | rpl::on_next([=] {
			if (!_entries.empty()) {
				scheduleUnreadRefresh();
			}
		}, slot.lifetime);
	}
	for (auto it = _attachedSessions.begin(); it != _attachedSessions.end();) {
		if (liveIds.find(it->first) == liveIds.end()) {
			it = _attachedSessions.erase(it);
		} else {
			++it;
		}
	}
	for (auto pit = _instantPreviews.begin(); pit != _instantPreviews.end();) {
		if (liveIds.find(pit->first.first) == liveIds.end()) {
			pit = _instantPreviews.erase(pit);
		} else {
			++pit;
		}
	}
	for (auto it = _accountLifetimes.begin(); it != _accountLifetimes.end();) {
		if (liveAccounts.find(it->first) == liveAccounts.end()) {
			it = _accountLifetimes.erase(it);
		} else {
			++it;
		}
	}
}

void Manager::shutdown() {
	_refreshTimer.cancel();
	_unreadDebounceTimer.cancel();
	_instantPreviews.clear();
	_attachedSessions.clear();
	_accountLifetimes.clear();
	_lifetime.destroy();
	_initialized = false;
}

void Manager::initialize() {
	if (_initialized) {
		return;
	}
	_initialized = true;
	Ayu::UnifiedAccountSwitcher::Controller::Instance().initialize();
	_entries = AyuDatabase::getAllUnifiedChats();
	std::sort(_entries.begin(), _entries.end(), [](
			const UnifiedChatEntry &a,
			const UnifiedChatEntry &b) {
		if (a.pinnedOrder != b.pinnedOrder) {
			return a.pinnedOrder < b.pinnedOrder;
		}
		return a.fakeId < b.fakeId;
	});
	rebuildTrackedPeerIndex();

	_meta.clear();
	for (const auto &row : AyuDatabase::getAllUnifiedChatMeta()) {
		_meta[{ row.userId, row.peerId }] = ChatMeta{
			.category = QString::fromStdString(row.category),
			.crmTag = QString::fromStdString(row.crmTag),
			.crmNote = QString::fromStdString(row.crmNote),
			.crmColor = row.crmColor,
			.pinned = row.pinned,
		};
	}

	attachSessions();
	Ayu::UnifiedAccountSwitcher::Controller::Instance().changes(
	) | rpl::on_next([=] {
		rebuildTrackedPeerIndex();
	}, _lifetime);
	if (Core::IsAppLaunched() && Core::App().domain().started()) {
		Core::App().domain().accountsChanges(
		) | rpl::on_next([=] {
			attachSessions();
		}, _lifetime);
		Core::App().domain().activeValue(
		) | rpl::on_next([=] {
			attachSessions();
		}, _lifetime);
	}

	refreshUnreadCount();
	if (!_entries.empty()) {
		_refreshTimer.callEach(kUnreadRefreshInterval);
	}
}

bool Manager::contains(ID userId, PeerId peerId) const {
	const auto rawPeer = RawFromPeerId(peerId);
	return std::any_of(_entries.begin(), _entries.end(), [&](
			const UnifiedChatEntry &entry) {
		return entry.userId == userId && entry.peerId == rawPeer;
	});
}

void Manager::addChat(ID userId, PeerId peerId, int customColor) {
	if (!userId || !peerId) {
		return;
	}
	if (contains(userId, peerId)) {
		return;
	}
	auto nextOrder = 0;
	for (const auto &existing : _entries) {
		nextOrder = std::max(nextOrder, existing.pinnedOrder + 1);
	}
	UnifiedChatEntry entry;
	entry.userId = userId;
	entry.peerId = RawFromPeerId(peerId);
	entry.pinnedOrder = nextOrder;
	entry.customColor = customColor;
	entry.entityCreateDate = base::unixtime::now();

	_entries.push_back(entry);
	rebuildTrackedPeerIndex();
	attachSessions();
	AyuDatabase::addUnifiedChat(entry);
	refreshUnreadCount();
	if (!_refreshTimer.isActive()) {
		_refreshTimer.callEach(kUnreadRefreshInterval);
	}
	_changes.fire({});
}

void Manager::removeChat(ID userId, PeerId peerId) {
	const auto rawPeer = RawFromPeerId(peerId);
	const auto it = std::remove_if(_entries.begin(), _entries.end(), [&](
			const UnifiedChatEntry &entry) {
		return entry.userId == userId && entry.peerId == rawPeer;
	});
	if (it == _entries.end()) {
		return;
	}
	const auto effUid = static_cast<ID>(
		Ayu::UnifiedAccountSwitcher::Controller::Instance().effectiveAccountForEntry(
			static_cast<uint64_t>(userId),
			peerId));
	_entries.erase(it, _entries.end());
	AyuDatabase::removeUnifiedChat(userId, rawPeer);
	Ayu::UnifiedAccountSwitcher::Controller::Instance().removeEntry(
		static_cast<uint64_t>(userId),
		peerId);
	rebuildTrackedPeerIndex();
	if (!isAccountPeerTracked(userId, peerId)) {
		_instantPreviews.erase({ userId, peerId.value });
	}
	if (effUid && effUid != userId && !isAccountPeerTracked(effUid, peerId)) {
		_instantPreviews.erase({ effUid, peerId.value });
	}
	persistOrder();
	refreshUnreadCount();
	if (_entries.empty()) {
		_refreshTimer.cancel();
	}
	_changes.fire({});
}

void Manager::toggleChat(ID userId, PeerId peerId) {
	if (contains(userId, peerId)) {
		removeChat(userId, peerId);
	} else {
		addChat(userId, peerId);
	}
}

void Manager::moveChat(ID userId, PeerId peerId, int delta) {
	if (!delta || _entries.size() < 2) {
		return;
	}
	const auto rawPeer = RawFromPeerId(peerId);
	auto index = -1;
	for (auto i = 0; i < int(_entries.size()); ++i) {
		if (_entries[i].userId == userId && _entries[i].peerId == rawPeer) {
			index = i;
			break;
		}
	}
	if (index < 0) {
		return;
	}
	const auto target = std::clamp(
		index + delta,
		0,
		int(_entries.size()) - 1);
	if (target == index) {
		return;
	}
	std::swap(_entries[index], _entries[target]);
	persistOrder();
	_changes.fire({});
}

void Manager::setChatColor(ID userId, PeerId peerId, int customColor) {
	const auto rawPeer = RawFromPeerId(peerId);
	for (auto &entry : _entries) {
		if (entry.userId == userId && entry.peerId == rawPeer) {
			entry.customColor = customColor;
			AyuDatabase::updateUnifiedChatColor(userId, rawPeer, customColor);
			_changes.fire({});
			return;
		}
	}
}

ChatMeta Manager::chatMeta(ID userId, PeerId peerId) const {
	const auto it = _meta.find({ userId, RawFromPeerId(peerId) });
	return (it != _meta.end()) ? it->second : ChatMeta{};
}

void Manager::setChatMeta(ID userId, PeerId peerId, const ChatMeta &meta) {
	if (!userId || !peerId) {
		return;
	}
	const auto rawPeer = RawFromPeerId(peerId);
	if (meta.category.trimmed().isEmpty()
		&& meta.crmTag.trimmed().isEmpty()
		&& meta.crmNote.trimmed().isEmpty()
		&& meta.crmColor < 0
		&& !meta.pinned) {
		_meta.erase({ userId, rawPeer });
		AyuDatabase::removeUnifiedChatMeta(userId, rawPeer);
	} else {
		auto clean = meta;
		clean.category = clean.category.trimmed();
		clean.crmTag = clean.crmTag.trimmed();
		clean.crmNote = clean.crmNote.trimmed();
		_meta[{ userId, rawPeer }] = clean;

		UnifiedChatMeta dbRow;
		dbRow.userId = userId;
		dbRow.peerId = rawPeer;
		dbRow.category = clean.category.toStdString();
		dbRow.crmTag = clean.crmTag.toStdString();
		dbRow.crmNote = clean.crmNote.toStdString();
		dbRow.crmColor = clean.crmColor;
		dbRow.pinned = clean.pinned;
		AyuDatabase::upsertUnifiedChatMeta(dbRow);
	}
	_changes.fire({});
}

void Manager::toggleChatPinned(ID userId, PeerId peerId) {
	auto meta = chatMeta(userId, peerId);
	meta.pinned = !meta.pinned;
	setChatMeta(userId, peerId, meta);
}

std::vector<QString> Manager::allCategories() const {
	std::vector<QString> result;
	for (const auto &entry : _entries) {
		const auto it = _meta.find({ entry.userId, entry.peerId });
		if (it == _meta.end() || it->second.category.isEmpty()) {
			continue;
		}
		if (std::find(result.begin(), result.end(), it->second.category)
			== result.end()) {
			result.push_back(it->second.category);
		}
	}
	return result;
}

void Manager::persistOrder() {
	for (auto i = 0; i < int(_entries.size()); ++i) {
		_entries[i].pinnedOrder = i;
		AyuDatabase::updateUnifiedChatOrder(
			_entries[i].userId,
			_entries[i].peerId,
			i);
	}
}

Main::Account *Manager::resolveAccount(ID userId) const {
	if (!userId || !Core::IsAppLaunched()) {
		return nullptr;
	}
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (const auto session = account->maybeSession()) {
			if (session->userId().bare == userId) {
				return account.get();
			}
		}
	}
	return nullptr;
}

Main::Session *Manager::resolveSession(ID userId) const {
	if (const auto account = resolveAccount(userId)) {
		return account->maybeSession();
	}
	return nullptr;
}

PeerData *Manager::resolvePeer(ID userId, PeerId peerId) const {
	if (!peerId) {
		return nullptr;
	}
	if (const auto session = resolveSession(userId)) {
		return session->data().peerLoaded(peerId);
	}
	return nullptr;
}

History *Manager::resolveHistory(ID userId, PeerId peerId) const {
	if (!peerId) {
		return nullptr;
	}
	if (const auto session = resolveSession(userId)) {
		return session->data().historyLoaded(peerId);
	}
	return nullptr;
}

QString Manager::accountDisplayName(ID userId) const {
	if (const auto session = resolveSession(userId)) {
		const auto name = session->user()->name();
		if (!name.isEmpty()) {
			return name;
		}
	}
	return u"Account %1"_q.arg(userId);
}

QColor Manager::accountAccentColor(ID userId, int customColor) const {
	if (customColor >= 0) {
		return QColor::fromRgb(static_cast<QRgb>(customColor));
	}
	const auto idx = static_cast<size_t>(std::abs(userId))
		% kAccentPalette.size();
	return kAccentPalette[idx];
}

int Manager::totalUnreadCount() const {
	auto total = 0;
	auto &switcher = Ayu::UnifiedAccountSwitcher::Controller::Instance();
	for (const auto &entry : _entries) {
		const auto peerId = PeerIdFromRaw(entry.peerId);
		const auto effUid = static_cast<ID>(switcher.effectiveAccountForEntry(
			static_cast<uint64_t>(entry.userId),
			peerId));
		if (const auto history = resolveHistory(effUid, peerId)) {
			const auto unread = history->unreadCount();
			if (unread > 0) {
				total += unread;
			}
		}
	}
	return total;
}

int Manager::accountUnreadCount(ID userId) const {
	auto total = 0;
	auto &switcher = Ayu::UnifiedAccountSwitcher::Controller::Instance();
	for (const auto &entry : _entries) {
		const auto peerId = PeerIdFromRaw(entry.peerId);
		const auto effUid = static_cast<ID>(switcher.effectiveAccountForEntry(
			static_cast<uint64_t>(entry.userId),
			peerId));
		if (effUid != userId) {
			continue;
		}
		if (const auto history = resolveHistory(effUid, peerId)) {
			const auto unread = history->unreadCount();
			if (unread > 0) {
				total += unread;
			}
		}
	}
	return total;
}

bool Manager::isUserOnline(ID userId, PeerId peerId) const {
	const auto effUid = static_cast<ID>(
		Ayu::UnifiedAccountSwitcher::Controller::Instance().effectiveAccountForEntry(
			static_cast<uint64_t>(userId),
			peerId));
	const auto peer = resolvePeer(effUid, peerId);
	const auto user = peer ? peer->asUser() : nullptr;
	if (!user || user->isBot() || user->isSelf()) {
		return false;
	}
	const auto ls = user->lastseen();
	return !ls.isHidden() && ls.isOnline(base::unixtime::now());
}

int Manager::onlineUsersCount() const {
	auto count = 0;
	const auto nowSec = base::unixtime::now();
	auto &switcher = Ayu::UnifiedAccountSwitcher::Controller::Instance();
	for (const auto &entry : _entries) {
		const auto peerId = PeerIdFromRaw(entry.peerId);
		const auto effUid = static_cast<ID>(switcher.effectiveAccountForEntry(
			static_cast<uint64_t>(entry.userId),
			peerId));
		const auto peer = resolvePeer(effUid, peerId);
		const auto user = peer ? peer->asUser() : nullptr;
		if (!user || user->isBot() || user->isSelf()) {
			continue;
		}
		const auto ls = user->lastseen();
		if (!ls.isHidden() && ls.isOnline(nowSec)) {
			++count;
		}
	}
	return count;
}

void Manager::refreshOnlineStatuses(bool force) {
	if (!Core::IsAppLaunched() || !Core::App().domain().started() || _entries.empty()) {
		return;
	}
	const auto nowMs = crl::now();
	if (nowMs < _onlineFloodUntilMs) {
		return;
	}
	const auto minGap = force ? crl::time(5000) : crl::time(30000);
	if (_lastOnlineRefreshMs > 0 && (nowMs - _lastOnlineRefreshMs) < minGap) {
		return;
	}
	_lastOnlineRefreshMs = nowMs;

	std::unordered_map<ID, QVector<MTPInputUser>> batches;
	auto &switcher = Ayu::UnifiedAccountSwitcher::Controller::Instance();
	for (const auto &entry : _entries) {
		const auto peerId = PeerIdFromRaw(entry.peerId);
		if (!peerIsUser(peerId)) {
			continue;
		}
		const auto effUid = static_cast<ID>(switcher.effectiveAccountForEntry(
			static_cast<uint64_t>(entry.userId),
			peerId));
		const auto peer = resolvePeer(effUid, peerId);
		const auto user = peer ? peer->asUser() : nullptr;
		if (!user || user->isBot() || user->isSelf() || user->isInaccessible()) {
			continue;
		}
		auto &vec = batches[effUid];
		if (vec.size() < 100) {
			vec.push_back(user->inputUser());
		}
	}

	for (auto &[uid, inputUsers] : batches) {
		if (inputUsers.isEmpty()) {
			continue;
		}
		const auto session = resolveSession(uid);
		if (!session) {
			continue;
		}
		const auto weakSession = base::make_weak(session);
		session->api().request(MTPusers_GetUsers(
			MTP_vector<MTPInputUser>(inputUsers)
		)).done([=](const MTPVector<MTPUser> &users) {
			if (const auto s = weakSession.get()) {
				s->data().processUsers(users);
				_changes.fire({});
			}
		}).fail([=](const MTP::Error &err) {
			if (err.type().startsWith(u"FLOOD_WAIT_"_q)) {
				const auto idx = err.type().lastIndexOf('_');
				auto ok = false;
				const auto sec = (idx >= 0) ? err.type().mid(idx + 1).toInt(&ok) : 30;
				_onlineFloodUntilMs = crl::now() + crl::time((ok && sec > 0 ? sec : 30) * 1000);
			}
		}).handleFloodErrors().send();
	}
}

void Manager::refreshUnreadCount() {
	if (!Core::IsAppLaunched() || !Core::App().domain().started()) {
		return;
	}
	if (_entries.empty()) {
		if (_unreadCount.current() != 0) {
			_unreadCount = 0;
		}
		return;
	}
	const auto next = totalUnreadCount();
	if (_unreadCount.current() != next) {
		_unreadCount = next;
	}
	_unreadBadgeUpdates.fire({});
}

} // namespace Ayu::UnifiedHub

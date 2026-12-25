// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/common_chats_typing/common_chats_typing_tracker.h"

#include "apiwrap.h"
#include "ayu/ayu_settings.h"
#include "ayu/features/filters/filters_controller.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "lang/lang_instance.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"

namespace Ayu::CommonChatsTyping {
namespace {

constexpr auto kActionDefaultDurationMs = int64_t(6000);
constexpr auto kActionPlayGameDurationMs = int64_t(10000);

[[nodiscard]] bool IsFeatureEnabled() {
	return AyuSettings::getInstance().showCommonChatsTyping();
}

[[nodiscard]] UserEligibility EligibilityFor(not_null<UserData*> user) {
	return UserEligibility{
		.isUser = true,
		.isSelf = user->isSelf(),
		.isBot = user->isBot(),
		.isService = user->isServiceUser()
			|| user->isRepliesChat()
			|| user->isSupport(),
		.isInaccessible = user->isInaccessible(),
	};
}

[[nodiscard]] Api::SendProgressType ToSendProgressType(ActionKind kind) {
	using Type = Api::SendProgressType;
	switch (kind) {
	case ActionKind::Typing: return Type::Typing;
	case ActionKind::RecordVideo: return Type::RecordVideo;
	case ActionKind::UploadVideo: return Type::UploadVideo;
	case ActionKind::RecordVoice: return Type::RecordVoice;
	case ActionKind::UploadVoice: return Type::UploadVoice;
	case ActionKind::RecordRound: return Type::RecordRound;
	case ActionKind::UploadRound: return Type::UploadRound;
	case ActionKind::UploadPhoto: return Type::UploadPhoto;
	case ActionKind::UploadFile: return Type::UploadFile;
	case ActionKind::ChooseLocation: return Type::ChooseLocation;
	case ActionKind::ChooseContact: return Type::ChooseContact;
	case ActionKind::PlayGame: return Type::PlayGame;
	case ActionKind::ChooseSticker: return Type::ChooseSticker;
	case ActionKind::EmojiInteraction: return Type::ChooseSticker;
	}
	return Type::Typing;
}

[[nodiscard]] QString RawLocalizedAction(ActionKind kind) {
	switch (kind) {
	case ActionKind::RecordVideo: return tr::lng_send_action_record_video(tr::now);
	case ActionKind::UploadVideo: return tr::lng_send_action_upload_video(tr::now);
	case ActionKind::RecordVoice: return tr::lng_send_action_record_audio(tr::now);
	case ActionKind::UploadVoice: return tr::lng_send_action_upload_audio(tr::now);
	case ActionKind::RecordRound: return tr::lng_send_action_record_round(tr::now);
	case ActionKind::UploadRound: return tr::lng_send_action_upload_round(tr::now);
	case ActionKind::UploadPhoto: return tr::lng_send_action_upload_photo(tr::now);
	case ActionKind::UploadFile: return tr::lng_send_action_upload_file(tr::now);
	case ActionKind::PlayGame: return tr::lng_playing_game(tr::now);
	case ActionKind::ChooseSticker:
	case ActionKind::EmojiInteraction:
		return tr::lng_send_action_choose_sticker(tr::now);
	case ActionKind::ChooseLocation:
	case ActionKind::ChooseContact:
	case ActionKind::Typing:
	default:
		return tr::lng_typing(tr::now);
	}
}

[[nodiscard]] QString ActiveLanguageCode() {
	const auto id = Lang::GetInstance().id().toLower();
	if (!id.isEmpty()) {
		return id;
	}
	return Lang::GetInstance().baseId().toLower();
}

[[nodiscard]] QString LocalizedInPreposition() {
	const auto localized = tr::ayu_CommonChatsTypingIn(tr::now).trimmed();
	const auto lang = ActiveLanguageCode();
	if (!localized.isEmpty()
		&& (localized != u"in"_q || lang.startsWith(u"en"_q) || lang.isEmpty())) {
		return localized;
	}
	if (lang.startsWith(u"ar"_q)) {
		return u"في"_q;
	}
	if (lang.startsWith(u"ru"_q) || lang.startsWith(u"uk"_q) || lang.startsWith(u"be"_q)) {
		return u"в"_q;
	}
	if (lang.startsWith(u"es"_q)) {
		return u"en"_q;
	}
	if (lang.startsWith(u"fr"_q)) {
		return u"dans"_q;
	}
	if (lang.startsWith(u"de"_q) || lang.startsWith(u"nl"_q) || lang.startsWith(u"it"_q)) {
		return u"in"_q;
	}
	if (lang.startsWith(u"pt"_q)) {
		return u"em"_q;
	}
	if (lang.startsWith(u"tr"_q)) {
		return u"·"_q;
	}
	return localized.isEmpty() ? u"in"_q : localized;
}

[[nodiscard]] QString FallbackCommonChatTitle() {
	const auto localized = tr::ayu_CommonChatsTypingFallback(tr::now).trimmed();
	const auto lang = ActiveLanguageCode();
	if (!localized.isEmpty()
		&& (localized != u"common chat"_q || lang.startsWith(u"en"_q) || lang.isEmpty())) {
		return localized;
	}
	if (lang.startsWith(u"ar"_q)) {
		return u"مجموعة مشتركة"_q;
	}
	if (lang.startsWith(u"ru"_q)) {
		return u"общем чате"_q;
	}
	return localized.isEmpty() ? u"common chat"_q : localized;
}

[[nodiscard]] QString FormatSubtitle(ActionKind kind, const QString &rawTitle) {
	const auto cleanedAction = QString::fromStdString(
		CleanActionTextUtf8(RawLocalizedAction(kind).toStdString()));
	const auto title = rawTitle.trimmed().isEmpty()
		? FallbackCommonChatTitle()
		: rawTitle.trimmed();
	const auto prep = LocalizedInPreposition();

	// Wrap group title in Unicode First-Strong Isolate (U+2068 ... U+2069)
	// so mixed Arabic/English titles render cleanly in both RTL and LTR layouts.
	const auto isolatedTitle = QChar(0x2068) + title + QChar(0x2069);
	return u"%1 %2 %3"_q.arg(cleanedAction, prep, isolatedTitle);
}

[[nodiscard]] int ParseFloodWaitSeconds(const QString &type) {
	if (!type.startsWith(u"FLOOD_WAIT_"_q)
		&& !type.startsWith(u"FLOOD_PREMIUM_WAIT_"_q)) {
		return 0;
	}
	const auto sep = type.lastIndexOf('_');
	if (sep < 0) {
		return 30;
	}
	auto ok = false;
	const auto seconds = type.mid(sep + 1).toInt(&ok);
	return (ok && seconds > 0) ? seconds : 30;
}

} // namespace

CommonChatsTypingTracker &CommonChatsTypingTracker::Instance() {
	static CommonChatsTypingTracker instance;
	return instance;
}

void CommonChatsTypingTracker::initialize() {
	if (_initialized) {
		return;
	}
	_initialized = true;
	AyuSettings::getInstance().showCommonChatsTypingChanges(
	) | rpl::on_next([=](bool enabled) {
		if (!enabled) {
			cancelAllRequests();
			_core.clearAll();
		}
		_updates.fire(ActivityUpdate{});
	}, _lifetime);
}

void CommonChatsTypingTracker::cancelAllRequests() {
	const auto requests = base::take(_activeRequests);
	for (const auto &[key, req] : requests) {
		if (const auto s = req.session.get(); s && req.requestId) {
			s->api().request(req.requestId).cancel();
		}
	}
}

void CommonChatsTypingTracker::cancelSessionRequests(uint64 accountUserId) {
	for (auto it = _activeRequests.begin(); it != _activeRequests.end();) {
		if (it->first.first == accountUserId) {
			const auto req = std::move(it->second);
			it = _activeRequests.erase(it);
			if (const auto s = req.session.get(); s && req.requestId) {
				s->api().request(req.requestId).cancel();
			}
		} else {
			++it;
		}
	}
}

void CommonChatsTypingTracker::ensureCommonChatsLoaded(
		not_null<Main::Session*> session,
		not_null<UserData*> user) {
	if (!IsFeatureEnabled()) {
		return;
	}
	if (!IsEligibleTarget(EligibilityFor(user)) || FiltersController::isBlocked(user)) {
		return;
	}
	const auto accountId = session->userId().bare;
	const auto targetUserId = peerToUser(user->id).bare;
	const auto nowMs = static_cast<int64_t>(crl::now());

	if (!_core.shouldFetchCommonChats(accountId, targetUserId, nowMs, true)) {
		return;
	}
	if (!_core.beginFetch(accountId, targetUserId)) {
		return;
	}
	const auto weakSession = base::make_weak(session.get());
	const auto generation = ++_nextGeneration;
	_activeRequests[std::make_pair(accountId, targetUserId)] = ActiveRequest{
		.session = weakSession,
		.requestId = 0,
		.generation = generation,
	};
	fetchPage(
		weakSession,
		accountId,
		targetUserId,
		peerToUser(user->id),
		0,
		generation);
}

void CommonChatsTypingTracker::fetchPage(
		base::weak_ptr<Main::Session> weakSession,
		uint64 accountUserId,
		uint64 targetUserId,
		UserId userId,
		uint64 maxId,
		uint64 generation) {
	const auto key = std::make_pair(accountUserId, targetUserId);
	const auto activeIt = _activeRequests.find(key);
	if (activeIt == _activeRequests.end()
		|| activeIt->second.generation != generation) {
		return;
	}
	const auto session = weakSession.get();
	if (!session || !IsFeatureEnabled()) {
		_activeRequests.erase(activeIt);
		_core.abortFetch(
			accountUserId,
			targetUserId,
			static_cast<int64_t>(crl::now()),
			0,
			/*cacheEmptyOnError=*/false);
		return;
	}
	const auto user = session->data().userLoaded(userId);
	if (!user
		|| !IsEligibleTarget(EligibilityFor(user))
		|| FiltersController::isBlocked(user)) {
		_activeRequests.erase(activeIt);
		_core.abortFetch(
			accountUserId,
			targetUserId,
			static_cast<int64_t>(crl::now()),
			0,
			/*cacheEmptyOnError=*/false);
		return;
	}

	const auto reqId = session->api().request(MTPmessages_GetCommonChats(
		user->inputUser(),
		MTP_long(maxId),
		MTP_int(_core.config().pageLimit)
	)).done([=](const MTPmessages_Chats &result) {
		const auto it = _activeRequests.find(key);
		if (it == _activeRequests.end() || it->second.generation != generation) {
			return;
		}
		it->second.requestId = 0;

		const auto s = weakSession.get();
		if (!s || !IsFeatureEnabled()) {
			_activeRequests.erase(it);
			_core.abortFetch(
				accountUserId,
				targetUserId,
				static_cast<int64_t>(crl::now()),
				0,
				/*cacheEmptyOnError=*/false);
			return;
		}
		auto isSlice = false;
		auto totalCount = 0;
		const QVector<MTPChat> *chatsPtr = nullptr;
		result.match([&](const MTPDmessages_chats &data) {
			isSlice = false;
			chatsPtr = &data.vchats().v;
			totalCount = int(chatsPtr->size());
		}, [&](const MTPDmessages_chatsSlice &data) {
			isSlice = true;
			chatsPtr = &data.vchats().v;
			totalCount = data.vcount().v;
		});

		std::vector<uint64_t> pagePeerIds;
		pagePeerIds.reserve(chatsPtr->size());
		uint64_t lastBareId = 0;
		auto &owner = s->data();
		for (const auto &chat : *chatsPtr) {
			if (const auto peer = owner.processChat(chat)) {
				if ((peer->isChat() || peer->isMegagroup()) && !peer->migrateTo()) {
					pagePeerIds.push_back(peer->id.value);
				}
				lastBareId = peerIsChat(peer->id)
					? peerToChat(peer->id).bare
					: peerIsChannel(peer->id)
					? peerToChannel(peer->id).bare
					: 0;
			}
		}

		const auto nextMaxId = _core.recordFetchPage(
			accountUserId,
			targetUserId,
			pagePeerIds,
			lastBareId,
			int(chatsPtr->size()),
			isSlice,
			totalCount,
			static_cast<int64_t>(crl::now()));
		if (nextMaxId.has_value()) {
			fetchPage(
				weakSession,
				accountUserId,
				targetUserId,
				userId,
				*nextMaxId,
				generation);
		} else {
			_activeRequests.erase(key);
			_updates.fire(ActivityUpdate{
				.accountUserId = accountUserId,
				.targetUserId = targetUserId,
			});
		}
	}).fail([=](const MTP::Error &error) {
		const auto it = _activeRequests.find(key);
		if (it == _activeRequests.end() || it->second.generation != generation) {
			return;
		}
		_activeRequests.erase(it);
		const auto floodSec = ParseFloodWaitSeconds(error.type());
		_core.abortFetch(
			accountUserId,
			targetUserId,
			static_cast<int64_t>(crl::now()),
			floodSec,
			/*cacheEmptyOnError=*/(floodSec == 0));
	}).handleFloodErrors().send();

	if (const auto it = _activeRequests.find(key);
		it != _activeRequests.end() && it->second.generation == generation) {
		it->second.requestId = reqId;
	}
}

void CommonChatsTypingTracker::onRawGroupSendAction(
		not_null<Main::Session*> session,
		PeerId groupPeerId,
		PeerId fromId,
		const MTPSendMessageAction &action) {
	// Zero-overhead fast path when disabled or non-group/non-user/self.
	if (!IsFeatureEnabled()
		|| (!peerIsChat(groupPeerId) && !peerIsChannel(groupPeerId))
		|| !peerIsUser(fromId)
		|| (fromId == session->userPeerId())) {
		return;
	}
	if (const auto groupPeer = session->data().peerLoaded(groupPeerId)) {
		if (groupPeer->isBroadcast()) {
			return;
		}
	}
	const auto actorUserId = peerToUser(fromId).bare;
	if (const auto user = session->data().userLoaded(peerToUser(fromId))) {
		if (!IsEligibleTarget(EligibilityFor(user))
			|| FiltersController::isBlocked(user)) {
			return;
		}
	}

	const auto accountId = session->userId().bare;
	const auto rawGroupPeerId = groupPeerId.value;

	if (action.type() == mtpc_sendMessageCancelAction) {
		if (_core.cancelGroupAction(accountId, rawGroupPeerId, actorUserId)) {
			_updates.fire(ActivityUpdate{
				.accountUserId = accountId,
				.targetUserId = actorUserId,
			});
		}
		return;
	}

	std::optional<ActionKind> mapped;
	auto durationMs = kActionDefaultDurationMs;
	action.match([&](const MTPDsendMessageTypingAction &) {
		mapped = ActionKind::Typing;
	}, [&](const MTPDsendMessageRecordVideoAction &) {
		mapped = ActionKind::RecordVideo;
	}, [&](const MTPDsendMessageUploadVideoAction &) {
		mapped = ActionKind::UploadVideo;
	}, [&](const MTPDsendMessageRecordAudioAction &) {
		mapped = ActionKind::RecordVoice;
	}, [&](const MTPDsendMessageUploadAudioAction &) {
		mapped = ActionKind::UploadVoice;
	}, [&](const MTPDsendMessageRecordRoundAction &) {
		mapped = ActionKind::RecordRound;
	}, [&](const MTPDsendMessageUploadRoundAction &) {
		mapped = ActionKind::UploadRound;
	}, [&](const MTPDsendMessageUploadPhotoAction &) {
		mapped = ActionKind::UploadPhoto;
	}, [&](const MTPDsendMessageUploadDocumentAction &) {
		mapped = ActionKind::UploadFile;
	}, [&](const MTPDsendMessageGeoLocationAction &) {
		mapped = ActionKind::ChooseLocation;
	}, [&](const MTPDsendMessageChooseContactAction &) {
		mapped = ActionKind::ChooseContact;
	}, [&](const MTPDsendMessageGamePlayAction &) {
		mapped = ActionKind::PlayGame;
		durationMs = kActionPlayGameDurationMs;
	}, [&](const MTPDsendMessageChooseStickerAction &) {
		mapped = ActionKind::ChooseSticker;
	}, [&](const auto &) {
	});

	if (!mapped.has_value()) {
		return;
	}

	const auto affectsKnownCommonChat = _core.recordGroupAction(
		accountId,
		rawGroupPeerId,
		actorUserId,
		*mapped,
		static_cast<int64_t>(crl::now()),
		durationMs);
	if (affectsKnownCommonChat) {
		_updates.fire(ActivityUpdate{
			.accountUserId = accountId,
			.targetUserId = actorUserId,
		});
	}
}

void CommonChatsTypingTracker::onActionCleared(
		not_null<History*> history,
		not_null<UserData*> user) {
	if (!IsFeatureEnabled()
		|| (!history->peer->isChat() && !history->peer->isMegagroup())) {
		return;
	}
	const auto accountId = history->session().userId().bare;
	const auto groupPeerId = history->peer->id.value;
	const auto actorUserId = peerToUser(user->id).bare;
	if (_core.cancelGroupAction(accountId, groupPeerId, actorUserId)) {
		_updates.fire(ActivityUpdate{
			.accountUserId = accountId,
			.targetUserId = actorUserId,
		});
	}
}

void CommonChatsTypingTracker::clearSession(uint64 accountUserId) {
	cancelSessionRequests(accountUserId);
	_core.clearAccount(accountUserId);
}

std::optional<ResolvedActivity> CommonChatsTypingTracker::activeActivity(
		not_null<Main::Session*> session,
		not_null<UserData*> user,
		bool hasDirectPrivateAction) const {
	if (!IsFeatureEnabled()
		|| !IsEligibleTarget(EligibilityFor(user))
		|| FiltersController::isBlocked(user)) {
		return std::nullopt;
	}
	const auto accountId = session->userId().bare;
	const auto targetUserId = peerToUser(user->id).bare;
	const auto found = _core.findActiveCommonChat(
		accountId,
		targetUserId,
		hasDirectPrivateAction,
		true,
		static_cast<int64_t>(crl::now()));
	if (!found.has_value()) {
		return std::nullopt;
	}

	const auto chatPeerId = PeerId(found->chatPeerId);
	const auto peer = session->data().peerLoaded(chatPeerId);
	const auto title = peer ? peer->name() : QString();
	return ResolvedActivity{
		.chatPeerId = chatPeerId,
		.chatTitle = title,
		.progressType = ToSendProgressType(found->action),
		.formattedSubtitle = FormatSubtitle(found->action, title),
		.until = static_cast<crl::time>(found->untilMs),
	};
}

} // namespace Ayu::CommonChatsTyping

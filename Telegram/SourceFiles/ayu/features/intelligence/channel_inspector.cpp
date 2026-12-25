// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/intelligence/channel_inspector.h"

#include "apiwrap.h"
#include "ayu/features/intelligence/multi_query_search_core.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "base/unixtime.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_peer.h"
#include "data/data_photo.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

#include "styles/style_layers.h"
#include "styles/style_settings.h"

#include <QtCore/QDateTime>
#include <QtCore/QPointer>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>

namespace Ayu::Intelligence {
namespace {

using Ayu::UnifiedI18n::Tr;

[[nodiscard]] bool IsStrictlyServerOnline(not_null<UserData*> user, int nowSec) {
	const auto ls = user->lastseen();
	return !ls.isHidden() && ls.isOnline(nowSec);
}

[[nodiscard]] QString FormatUnixDate(int ts) {
	if (ts <= 0) {
		return u"-"_q;
	}
	return base::unixtime::parse(ts).toString(u"yyyy-MM-dd HH:mm"_q);
}

[[nodiscard]] QString FormatUserStatus(not_null<UserData*> user, int nowSec) {
	if (user->isBot()) {
		return u"Bot"_q;
	}
	const auto ls = user->lastseen();
	if (!ls.isHidden() && ls.isOnline(nowSec)) {
		return Tr(u"Online"_q, u"متصل الآن"_q);
	}
	if (ls.isRecently()) {
		return Tr(u"Recently"_q, u"قريباً"_q);
	}
	if (ls.isWithinWeek()) {
		return Tr(u"Within week"_q, u"خلال أسبوع"_q);
	}
	if (ls.isWithinMonth()) {
		return Tr(u"Within month"_q, u"خلال شهر"_q);
	}
	return Tr(u"Long ago / Hidden"_q, u"مخفي / منذ مدة"_q);
}

[[nodiscard]] int ParseFloodSec(const QString &type) {
	if (!type.startsWith(u"FLOOD_WAIT_"_q)
		&& !type.startsWith(u"FLOOD_PREMIUM_WAIT_"_q)) {
		return 0;
	}
	const auto idx = type.lastIndexOf('_');
	auto ok = false;
	const auto s = (idx >= 0) ? type.mid(idx + 1).toInt(&ok) : 30;
	return (ok && s > 0) ? s : 30;
}

} // namespace

ChannelInspector &ChannelInspector::Instance() {
	static ChannelInspector instance;
	return instance;
}

QString ChannelInspector::buildInviteSummaryText(const InvitePreviewFacts &f) const {
	QStringList lines;
	const auto entityType = f.isBroadcast
		? Tr(u"Broadcast Channel"_q, u"قناة بث"_q)
		: f.isMegagroup
		? Tr(u"Supergroup"_q, u"مجموعة خارقة"_q)
		: f.isChannel
		? Tr(u"Channel"_q, u"قناة"_q)
		: Tr(u"Basic Group"_q, u"مجموعة عادية"_q);

	const auto joinMode = f.isRequestNeeded
		? Tr(u"Approval Required"_q, u"يتطلب موافقة الإدارة"_q)
		: Tr(u"Direct Join"_q, u"انضمام مباشر"_q);

	lines.append(Tr(u"Type: %1  |  Join: %2"_q, u"النوع: %1  |  الانضمام: %2"_q)
		.arg(entityType, joinMode));
	lines.append(Tr(u"Members: %1  |  Data Center: %2"_q, u"الأعضاء: %1  |  مركز البيانات: %2"_q)
		.arg(f.participantsCount)
		.arg(QString::fromStdString(DatacenterLabel(f.dcId))));

	if (f.photoId > 0) {
		lines.append(Tr(
			u"Avatar ID: %1  |  Uploaded: %2 (exists since ≥)"_q,
			u"معرّف الصورة: %1  |  تاريخ الرفع: %2"_q)
			.arg(f.photoId)
			.arg(FormatUnixDate(f.photoDate)));
	}

	QStringList badges;
	if (f.isVerified) badges.append(u"Verified"_q);
	if (f.isScam) badges.append(u"SCAM"_q);
	if (f.isFake) badges.append(u"FAKE"_q);
	if (f.isPublic) badges.append(u"Public"_q);
	if (f.subscriptionStars > 0) {
		badges.append(u"Paid: %1 Stars / %2d"_q.arg(f.subscriptionStars).arg(f.subscriptionPeriodDays));
	}
	if (!badges.isEmpty()) {
		lines.append(Tr(u"Flags: %1"_q, u"الشارات: %1"_q).arg(badges.join(u" · "_q)));
	}

	if (!f.visibleParticipants.empty()) {
		auto bots = 0;
		auto prem = 0;
		auto online = 0;
		const auto nowSec = base::unixtime::now();
		for (const auto u : f.visibleParticipants) {
			if (!u) continue;
			if (u->isBot()) ++bots;
			if (u->isPremium()) ++prem;
			if (IsStrictlyServerOnline(u, nowSec)) ++online;
		}
		lines.append(Tr(
			u"Visible Sample: %1 (Online: %2, Premium: %3, Bots: %4)"_q,
			u"العينة الظاهرة: %1 (متصل: %2، بريميوم: %3، بوتات: %4)"_q)
			.arg(int(f.visibleParticipants.size()))
			.arg(online)
			.arg(prem)
			.arg(bots));
	}

	const auto refs = ExtractAboutReferences(f.about.toStdString());
	if (!refs.usernames.empty() || !refs.inviteHashes.empty() || !refs.domains.empty()) {
		QStringList refParts;
		if (!refs.usernames.empty()) {
			refParts.append(u"%1 @mentions"_q.arg(int(refs.usernames.size())));
		}
		if (!refs.inviteHashes.empty()) {
			refParts.append(u"%1 invite links"_q.arg(int(refs.inviteHashes.size())));
		}
		if (!refs.domains.empty()) {
			refParts.append(u"%1 external domains"_q.arg(int(refs.domains.size())));
		}
		lines.append(Tr(u"Bio References: %1"_q, u"روابط بالوصف: %1"_q).arg(refParts.join(u", "_q)));
	}
	return lines.join('\n');
}

void ChannelInspector::showFullInspectorBox(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	if (!UnifiedSettings::Store::Instance().isChannelInspectorEnabledFast()) {
		controller->showToast(Tr(
			u"Channel Inspector is disabled in Unified Tools settings."_q,
			u"محقق القنوات معطّل في الإعدادات."_q));
		return;
	}
	const auto session = &controller->session();
	const auto accountId = session->userId().bare;
	const auto weakSession = base::make_weak(session);
	const auto weakCtrl = base::make_weak(controller);
	const auto peerTitle = peer->name();
	const auto cacheKey = "peer:" + std::to_string(peer->id.value);
	const auto nowMs = static_cast<int64_t>(crl::now());

	if (const auto cached = _cache.getCached(accountId, cacheKey, nowMs)) {
		controller->show(Box([=](not_null<Ui::GenericBox*> box) {
			box->setTitle(rpl::single(Tr(
				u"Channel Inspector (Cached) — %1"_q,
				u"محقّق القناة (مخزّن) — %1"_q).arg(peerTitle)));
			box->setWidth(st::boxWideWidth);
			const auto lbl = box->verticalLayout()->add(
				object_ptr<Ui::FlatLabel>(box, QString::fromStdString(*cached), st::boxLabel),
				QMargins(16, 10, 16, 12));
			lbl->setSelectable(true);
			box->addButton(
				rpl::single(Tr(u"Copy Report"_q, u"نسخ التقرير"_q)),
				[=] {
					if (const auto cb = QGuiApplication::clipboard()) {
						cb->setText(QString::fromStdString(*cached));
					}
					if (const auto c = weakCtrl.get()) {
						c->showToast(Tr(u"Report copied"_q, u"تم نسخ التقرير"_q));
					}
				});
			box->addButton(tr::lng_close(), [=] { box->closeBox(); });
		}));
		return;
	}
	if (!_cache.canStartRequest(accountId, cacheKey, nowMs)) {
		controller->showToast(Tr(
			u"Inspector is cooling down (FloodWait or already loading)."_q,
			u"الفحص قيد التحميل أو بانتظار تهدئة FloodWait."_q));
		return;
	}
	if (!_cache.beginRequest(accountId, cacheKey)) {
		return;
	}

	struct State {
		QString baseInfo;
		QString mediaStats = u"Loading media distribution..."_q;
		QString adminsInfo = u"Loading admins..."_q;
		QString joinLogInfo = u"Loading recent members..."_q;
		QString avatarsInfo = u"Loading avatar history..."_q;
		int pending = 0;
		bool hadFloodError = false;
		std::vector<mtpRequestId> reqIds;
		rpl::event_stream<> updated;
	};
	const auto st = std::make_shared<State>();

	// Immediate O(1) metadata from loaded PeerData
	{
		QStringList b;
		b.append(Tr(u"Title: %1"_q, u"الاسم: %1"_q).arg(peerTitle));
		const auto uname = peer->username();
		b.append(Tr(u"Username: %1  |  Peer ID: %2"_q, u"المعرّف: %1  |  المعرّف الرقمي: %2"_q)
			.arg(uname.isEmpty() ? u"(private)"_q : (u"@"_q + uname))
			.arg(peer->id.value));
		if (const auto ch = peer->asChannel()) {
			const auto kind = ch->isBroadcast()
				? Tr(u"Broadcast Channel"_q, u"قناة بث"_q)
				: Tr(u"Supergroup"_q, u"مجموعة خارقة"_q);
			b.append(Tr(u"Type: %1  |  Members: %2  |  Admins: %3"_q, u"النوع: %1  |  الأعضاء: %2  |  المشرفون: %3"_q)
				.arg(kind)
				.arg(ch->membersCount())
				.arg(ch->adminsCount()));
			b.append(Tr(u"Slowmode: %1s  |  Created/Date: %2"_q, u"الوضع البطيء: %1ث  |  التاريخ: %2"_q)
				.arg(ch->slowmodeSeconds())
				.arg(FormatUnixDate(ch->date)));
		} else if (const auto chat = peer->asChat()) {
			b.append(Tr(u"Type: Basic Group  |  Members: %1"_q, u"النوع: مجموعة عادية  |  الأعضاء: %1"_q)
				.arg(chat->count));
		}
		if (!peer->about().isEmpty()) {
			const auto refs = ExtractAboutReferences(peer->about().toStdString());
			b.append(Tr(u"About: %1"_q, u"الوصف: %1"_q).arg(peer->about().left(220)));
			if (!refs.usernames.empty() || !refs.domains.empty()) {
				QStringList rl;
				for (const auto &u : refs.usernames) rl.append(u"@"_q + QString::fromStdString(u));
				for (const auto &d : refs.domains) rl.append(QString::fromStdString(d));
				b.append(Tr(u"Extracted Refs: %1"_q, u"روابط مستخرجة: %1"_q).arg(rl.join(u", "_q)));
			}
		}
		st->baseInfo = b.join('\n');
	}

	const auto finalizeIfDone = [=] {
		if (st->pending > 0) {
			--st->pending;
		}
		if (st->pending == 0) {
			if (st->hadFloodError) {
				_cache.failRequest(accountId, cacheKey, static_cast<int64_t>(crl::now()), 0);
			} else {
				const auto fullReport = st->baseInfo
					+ u"\n\n[Media]\n"_q + st->mediaStats
					+ u"\n\n[Avatars]\n"_q + st->avatarsInfo
					+ u"\n\n[Admins]\n"_q + st->adminsInfo
					+ u"\n\n[Join Log]\n"_q + st->joinLogInfo;
				_cache.finishRequest(accountId, cacheKey, fullReport.toStdString(), static_cast<int64_t>(crl::now()));
			}
		}
		st->updated.fire({});
	};

	const auto isChannel = (peer->asChannel() != nullptr);
	st->pending = isChannel ? 4 : 2;

	// 1. Media Distribution via messages.getSearchCounters (8 filters)
	{
		QVector<MTPMessagesFilter> filters;
		filters.push_back(MTP_inputMessagesFilterPhotos());
		filters.push_back(MTP_inputMessagesFilterVideo());
		filters.push_back(MTP_inputMessagesFilterRoundVideo());
		filters.push_back(MTP_inputMessagesFilterGif());
		filters.push_back(MTP_inputMessagesFilterDocument());
		filters.push_back(MTP_inputMessagesFilterMusic());
		filters.push_back(MTP_inputMessagesFilterVoice());
		filters.push_back(MTP_inputMessagesFilterUrl());

		const auto reqId = session->api().request(MTPmessages_GetSearchCounters(
			MTP_flags(0),
			peer->input(),
			MTPInputPeer(),
			MTP_int(0),
			MTP_vector<MTPMessagesFilter>(filters)
		)).done([=](const MTPVector<MTPmessages_SearchCounter> &res) {
			QStringList parts;
			const QString labels[] = {
				u"Photos"_q, u"Videos"_q, u"Round Videos"_q, u"GIFs"_q,
				u"Files"_q, u"Music"_q, u"Voice"_q, u"Links"_q,
			};
			auto idx = 0;
			for (const auto &c : res.v) {
				const auto count = c.c_messages_searchCounter().vcount().v;
				if (idx < 8) {
					parts.append(u"%1: %2"_q.arg(labels[idx]).arg(count));
				}
				++idx;
			}
			st->mediaStats = parts.isEmpty()
				? Tr(u"No media statistics available."_q, u"لا تتوفر إحصائيات وسائط."_q)
				: parts.join(u"   |   "_q);
			finalizeIfDone();
		}).fail([=](const MTP::Error &err) {
			const auto fs = ParseFloodSec(err.type());
			if (fs > 0) {
				st->hadFloodError = true;
				_cache.failRequest(accountId, cacheKey, static_cast<int64_t>(crl::now()), fs);
			}
			st->mediaStats = Tr(u"Media counters unavailable (%1)"_q, u"تعذّر جلب إحصائيات الوسائط (%1)"_q).arg(err.type());
			finalizeIfDone();
		}).handleFloodErrors().send();
		st->reqIds.push_back(reqId);
	}

	// 2. Avatar History via messages.search(ChatPhotos)
	{
		const auto reqId = session->api().request(MTPmessages_Search(
			MTP_flags(0),
			peer->input(),
			MTP_string(""),
			MTP_inputPeerEmpty(),
			MTPInputPeer(),
			MTPVector<MTPReaction>(),
			MTP_int(0),
			MTP_inputMessagesFilterChatPhotos(),
			MTP_int(0),
			MTP_int(0),
			MTP_int(0),
			MTP_int(0),
			MTP_int(50),
			MTP_int(0),
			MTP_int(0),
			MTP_long(0)
		)).done([=](const MTPmessages_Messages &res) {
			auto total = 0;
			res.match([&](const MTPDmessages_messages &d) {
				total = int(d.vmessages().v.size());
			}, [&](const MTPDmessages_messagesSlice &d) {
				total = d.vcount().v;
			}, [&](const MTPDmessages_channelMessages &d) {
				total = d.vcount().v;
			}, [&](const MTPDmessages_messagesNotModified &) {
			});
			st->avatarsInfo = Tr(
				u"Chat Photo History: %1 avatar change events recorded."_q,
				u"سجل صور المجموعة/القناة: %1 صورة مسجّلة."_q).arg(total);
			finalizeIfDone();
		}).fail([=](const MTP::Error &err) {
			const auto fs = ParseFloodSec(err.type());
			if (fs > 0) {
				st->hadFloodError = true;
				_cache.failRequest(accountId, cacheKey, static_cast<int64_t>(crl::now()), fs);
			}
			st->avatarsInfo = Tr(u"Avatar history restricted."_q, u"سجل الصور غير متاح."_q);
			finalizeIfDone();
		}).handleFloodErrors().send();
		st->reqIds.push_back(reqId);
	}

	// 3 & 4. Admins & Recent Join Log for Channels/Supergroups
	if (const auto ch = peer->asChannel()) {
		const auto req1 = session->api().request(MTPchannels_GetParticipants(
			ch->inputChannel(),
			MTP_channelParticipantsAdmins(),
			MTP_int(0),
			MTP_int(50),
			MTP_long(0)
		)).done([=](const MTPchannels_ChannelParticipants &res) {
			const auto s = weakSession.get();
			if (!s) return;
			QStringList admins;
			res.match([&](const MTPDchannels_channelParticipants &d) {
				s->data().processUsers(d.vusers());
				for (const auto &p : d.vparticipants().v) {
					p.match([&](const MTPDchannelParticipantCreator &c) {
						const auto u = s->data().userLoaded(UserId(c.vuser_id().v));
						const auto rank = c.vrank() ? qs(*c.vrank()) : u"Owner"_q;
						admins.append(u"★ %1 (%2)"_q.arg(u ? u->name() : QString::number(c.vuser_id().v), rank));
					}, [&](const MTPDchannelParticipantAdmin &a) {
						const auto u = s->data().userLoaded(UserId(a.vuser_id().v));
						const auto rank = a.vrank() ? qs(*a.vrank()) : u"Admin"_q;
						admins.append(u"• %1 (%2)"_q.arg(u ? u->name() : QString::number(a.vuser_id().v), rank));
					}, [&](const auto &) {
					});
				}
			}, [&](const MTPDchannels_channelParticipantsNotModified &) {
			});
			st->adminsInfo = admins.isEmpty()
				? Tr(u"Admins list hidden by channel privacy."_q, u"قائمة المشرفين مخفية."_q)
				: admins.mid(0, 15).join('\n');
			finalizeIfDone();
		}).fail([=](const MTP::Error &err) {
			const auto fs = ParseFloodSec(err.type());
			if (fs > 0) {
				st->hadFloodError = true;
				_cache.failRequest(accountId, cacheKey, static_cast<int64_t>(crl::now()), fs);
			}
			st->adminsInfo = Tr(u"Admins list unavailable (insufficient rights)."_q, u"قائمة المشرفين غير متاحة (صلاحيات غير كافية)."_q);
			finalizeIfDone();
		}).handleFloodErrors().send();
		st->reqIds.push_back(req1);

		const auto req2 = session->api().request(MTPchannels_GetParticipants(
			ch->inputChannel(),
			MTP_channelParticipantsRecent(),
			MTP_int(0),
			MTP_int(100),
			MTP_long(0)
		)).done([=](const MTPchannels_ChannelParticipants &res) {
			const auto s = weakSession.get();
			if (!s) return;
			const auto nowSec = base::unixtime::now();
			auto joined1d = 0;
			auto joined7d = 0;
			auto joined30d = 0;
			QStringList recent;
			res.match([&](const MTPDchannels_channelParticipants &d) {
				s->data().processUsers(d.vusers());
				for (const auto &p : d.vparticipants().v) {
					p.match([&](const MTPDchannelParticipant &m) {
						const auto dt = m.vdate().v;
						const auto age = nowSec - dt;
						if (age <= 86400) ++joined1d;
						if (age <= 7 * 86400) ++joined7d;
						if (age <= 30 * 86400) ++joined30d;
						if (recent.size() < 10) {
							const auto u = s->data().userLoaded(UserId(m.vuser_id().v));
							recent.append(u"• %1 — %2 (%3)"_q
								.arg(u ? u->name() : QString::number(m.vuser_id().v))
								.arg(FormatUnixDate(dt))
								.arg(u ? FormatUserStatus(u, nowSec) : u"-"_q));
						}
					}, [&](const auto &) {
					});
				}
			}, [&](const MTPDchannels_channelParticipantsNotModified &) {
			});
			st->joinLogInfo = recent.isEmpty()
				? Tr(u"Member join log hidden by group privacy."_q, u"سجل الانضمام مخفي."_q)
				: (Tr(u"Joined: 24h=%1 | 7d=%2 | 30d=%3\n"_q, u"المنضمون: 24س=%1 | 7أ=%2 | 30ي=%3\n"_q)
					.arg(joined1d).arg(joined7d).arg(joined30d) + recent.join('\n'));
			finalizeIfDone();
		}).fail([=](const MTP::Error &err) {
			const auto fs = ParseFloodSec(err.type());
			if (fs > 0) {
				st->hadFloodError = true;
				_cache.failRequest(accountId, cacheKey, static_cast<int64_t>(crl::now()), fs);
			}
			st->joinLogInfo = Tr(u"Member join log unavailable."_q, u"سجل الانضمام غير متاح."_q);
			finalizeIfDone();
		}).handleFloodErrors().send();
		st->reqIds.push_back(req2);
	} else {
		st->adminsInfo = Tr(u"Basic group admin details shown in chat info."_q, u"تفاصيل المشرفين متاحة في معلومات المجموعة."_q);
		st->joinLogInfo = Tr(u"Join timestamps are available for supergroups."_q, u"تواريخ الانضمام متوفرة للمجموعات الخارقة."_q);
	}

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Tr(
			u"Channel Inspector — %1"_q,
			u"محقّق القناة/المجموعة — %1"_q).arg(peerTitle)));
		box->setWidth(st::boxWideWidth);

		// Cancel in-flight MTP requests if user closes box early
		box->lifetime().add([=] {
			if (st->pending > 0) {
				_cache.failRequest(accountId, cacheKey, static_cast<int64_t>(crl::now()), 0);
			}
			if (const auto s = weakSession.get()) {
				for (const auto id : st->reqIds) {
					if (id) s->api().request(id).cancel();
				}
			}
		});

		const auto content = box->verticalLayout()->add(
			object_ptr<Ui::VerticalLayout>(box));

		const auto rebuild = [=] {
			content->clear();
			const auto addSec = [&](const QString &heading, const QString &body) {
				content->add(
					object_ptr<Ui::FlatLabel>(content, heading, st::defaultSubsectionTitle),
					QMargins(16, 10, 16, 4));
				const auto lbl = content->add(
					object_ptr<Ui::FlatLabel>(content, body, st::boxLabel),
					QMargins(16, 0, 16, 6));
				lbl->setSelectable(true);
			};
			addSec(Tr(u"Overview"_q, u"نظرة عامة"_q), st->baseInfo);
			addSec(Tr(u"Media Distribution"_q, u"توزيع الرسائل والوسائط"_q), st->mediaStats);
			addSec(Tr(u"Avatars"_q, u"الصور الشخصية"_q), st->avatarsInfo);
			addSec(Tr(u"Administrators"_q, u"المشرفون"_q), st->adminsInfo);
			addSec(Tr(u"Recent Join Log"_q, u"سجل الانضمام الأخير"_q), st->joinLogInfo);
			content->resizeToWidth(box->width());
		};

		st->updated.events(
		) | rpl::on_next([=] {
			rebuild();
		}, box->lifetime());

		rebuild();

		box->addButton(
			rpl::single(Tr(u"Copy Report"_q, u"نسخ التقرير"_q)),
			[=] {
				const auto report = st->baseInfo
					+ u"\n\n[Media]\n"_q + st->mediaStats
					+ u"\n\n[Avatars]\n"_q + st->avatarsInfo
					+ u"\n\n[Admins]\n"_q + st->adminsInfo
					+ u"\n\n[Join Log]\n"_q + st->joinLogInfo;
				if (const auto cb = QGuiApplication::clipboard()) {
					cb->setText(report);
				}
				if (const auto c = weakCtrl.get()) {
					c->showToast(Tr(u"Inspector report copied"_q, u"تم نسخ التقرير"_q));
				}
			});
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

void ChannelInspector::showInviteInspectorBox(
		not_null<Window::SessionController*> controller,
		const QString &inviteHash) {
	if (!UnifiedSettings::Store::Instance().isChannelInspectorEnabledFast()) {
		return;
	}
	const auto session = &controller->session();
	const auto accountId = session->userId().bare;
	const auto key = "inv:" + inviteHash.toStdString();
	const auto nowMs = static_cast<int64_t>(crl::now());
	const auto weakCtrl = base::make_weak(controller);
	const auto weakSession = base::make_weak(session);

	if (const auto cached = _cache.getCached(accountId, key, nowMs)) {
		controller->show(Box([=](not_null<Ui::GenericBox*> box) {
			box->setTitle(rpl::single(Tr(u"Invite Link Inspector (Cached)"_q, u"فحص رابط الدعوة (مخزّن)"_q)));
			box->setWidth(st::boxWideWidth);
			const auto lbl = box->verticalLayout()->add(
				object_ptr<Ui::FlatLabel>(box, QString::fromStdString(*cached), st::boxLabel),
				QMargins(16, 10, 16, 12));
			lbl->setSelectable(true);
			box->addButton(tr::lng_close(), [=] { box->closeBox(); });
		}));
		return;
	}
	if (!_cache.canStartRequest(accountId, key, nowMs)) {
		controller->showToast(Tr(
			u"Invite check is cooling down (FloodWait or already loading)."_q,
			u"فحص الدعوة قيد التحميل أو بانتظار تهدئة FloodWait."_q));
		return;
	}
	if (!_cache.beginRequest(accountId, key)) {
		return;
	}

	session->api().request(MTPmessages_CheckChatInvite(
		MTP_string(inviteHash)
	)).done([=](const MTPChatInvite &result) {
		const auto s = weakSession.get();
		const auto c = weakCtrl.get();
		if (!s || !c) {
			_cache.failRequest(accountId, key, static_cast<int64_t>(crl::now()), 0);
			return;
		}
		result.match([&](const MTPDchatInviteAlready &d) {
			// Do NOT store placeholder string in cache; delegate directly to full peer inspector.
			_cache.failRequest(accountId, key, static_cast<int64_t>(crl::now()), 0);
			if (const auto peer = s->data().processChat(d.vchat())) {
				showFullInspectorBox(c, peer);
			}
		}, [&](const MTPDchatInvitePeek &d) {
			_cache.failRequest(accountId, key, static_cast<int64_t>(crl::now()), 0);
			if (const auto peer = s->data().processChat(d.vchat())) {
				showFullInspectorBox(c, peer);
			}
		}, [&](const MTPDchatInvite &d) {
			InvitePreviewFacts f;
			f.hash = inviteHash;
			f.title = qs(d.vtitle());
			f.about = d.vabout().value_or_empty();
			f.participantsCount = d.vparticipants_count().v;
			f.isPublic = d.is_public();
			f.isChannel = d.is_channel();
			f.isMegagroup = d.is_megagroup();
			f.isBroadcast = d.is_broadcast();
			f.isRequestNeeded = d.is_request_needed();
			f.isVerified = d.is_verified();
			f.isScam = d.is_scam();
			f.isFake = d.is_fake();
			d.vphoto().match([&](const MTPDphoto &p) {
				f.photoId = p.vid().v;
				f.photoDate = p.vdate().v;
				f.dcId = p.vdc_id().v;
			}, [&](const auto &) {
			});
			if (const auto sub = d.vsubscription_pricing()) {
				const auto &sp = sub->c_starsSubscriptionPricing();
				f.subscriptionStars = int(sp.vamount().v);
				f.subscriptionPeriodDays = sp.vperiod().v / 86400;
			}
			std::vector<UserId> participantIds;
			if (const auto parts = d.vparticipants()) {
				for (const auto &u : parts->v) {
					if (const auto user = s->data().processUser(u)) {
						f.visibleParticipants.push_back(user);
						participantIds.push_back(peerToUser(user->id));
					}
				}
			}
			const auto summary = buildInviteSummaryText(f);
			_cache.finishRequest(accountId, key, summary.toStdString(), static_cast<int64_t>(crl::now()));

			c->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setTitle(rpl::single(Tr(
					u"Pre-Join Channel Inspector — %1"_q,
					u"فحص ما قبل الانضمام — %1"_q).arg(f.title)));
				box->setWidth(st::boxWideWidth);

				const auto lbl = box->verticalLayout()->add(
					object_ptr<Ui::FlatLabel>(box, summary, st::boxLabel),
					QMargins(16, 10, 16, 10));
				lbl->setSelectable(true);

				if (!participantIds.empty()) {
					box->verticalLayout()->add(
						object_ptr<Ui::FlatLabel>(
							box,
							Tr(u"Visible Members (Click to Open Profile):"_q, u"الأعضاء الظاهرون (انقر لفتح الملف الشخصي):"_q),
							st::defaultSubsectionTitle),
						QMargins(16, 6, 16, 4));
					const auto nowSec = base::unixtime::now();
					for (const auto uid : participantIds) {
						const auto ss = weakSession.get();
						const auto u = ss ? ss->data().userLoaded(uid) : nullptr;
						if (!u) continue;
						const auto uname = u->username().isEmpty()
							? u"ID %1"_q.arg(uid.bare)
							: (u"@"_q + u->username());
						const auto rowBtn = box->verticalLayout()->add(
							object_ptr<Ui::SettingsButton>(
								box,
								rpl::single(u"%1  (%2)  ·  %3"_q.arg(u->name(), uname, FormatUserStatus(u, nowSec))),
								st::settingsButtonNoIcon));
						rowBtn->setClickedCallback([=] {
							box->closeBox();
							const auto ss2 = weakSession.get();
							const auto cc2 = weakCtrl.get();
							if (ss2 && cc2) {
								if (const auto user2 = ss2->data().userLoaded(uid)) {
									cc2->showPeerInfo(user2);
								}
							}
						});
					}
				}

				box->addButton(
					rpl::single(Tr(u"Copy Report"_q, u"نسخ التقرير"_q)),
					[=] {
						if (const auto cb = QGuiApplication::clipboard()) {
							cb->setText(f.title + '\n' + summary);
						}
						if (const auto cc2 = weakCtrl.get()) {
							cc2->showToast(Tr(u"Report copied"_q, u"تم نسخ التقرير"_q));
						}
					});
				box->addButton(tr::lng_close(), [=] { box->closeBox(); });
			}));
		});
	}).fail([=](const MTP::Error &err) {
		_cache.failRequest(accountId, key, static_cast<int64_t>(crl::now()), ParseFloodSec(err.type()));
		if (const auto c = weakCtrl.get()) {
			c->showToast(Tr(
				u"Invite check failed: %1"_q,
				u"فشل فحص رابط الدعوة: %1"_q).arg(err.type()));
		}
	}).handleFloodErrors().send();
}

bool ChannelInspector::tryHandleChatCommand(
		not_null<Window::SessionController*> controller,
		not_null<History*> history,
		const QString &text) {
	if (!UnifiedSettings::Store::Instance().isChannelInspectorEnabledFast()) {
		return false;
	}
	const auto trimmed = text.trimmed();
	if (!trimmed.startsWith(u".chinfo"_q, Qt::CaseInsensitive)
		&& !trimmed.startsWith(u".chstats"_q, Qt::CaseInsensitive)
		&& !trimmed.startsWith(u".avatars"_q, Qt::CaseInsensitive)) {
		return false;
	}
	const auto space = trimmed.indexOf(' ');
	const auto arg = (space > 0) ? trimmed.mid(space + 1).trimmed() : QString();
	if (arg.isEmpty()) {
		showFullInspectorBox(controller, history->peer);
		return true;
	}
	const auto lookup = MultiQueryParser::ParseDirectLookup(arg.toStdString());
	if (lookup.kind == DirectLookupKind::InviteHash) {
		showInviteInspectorBox(controller, QString::fromStdString(lookup.value));
		return true;
	}
	if (lookup.kind == DirectLookupKind::Username) {
		const auto uname = QString::fromStdString(lookup.value);
		const auto session = &controller->session();
		if (const auto existing = session->data().peerByUsername(uname)) {
			showFullInspectorBox(controller, existing);
			return true;
		}
		const auto weakSession = base::make_weak(session);
		const auto weakCtrl = base::make_weak(controller);
		session->api().request(MTPcontacts_ResolveUsername(
			MTP_flags(0),
			MTP_string(uname),
			MTPstring()
		)).done([=](const MTPcontacts_ResolvedPeer &res) {
			const auto s = weakSession.get();
			const auto c = weakCtrl.get();
			if (!s || !c) return;
			const auto &d = res.c_contacts_resolvedPeer();
			s->data().processUsers(d.vusers());
			s->data().processChats(d.vchats());
			if (const auto p = s->data().peerLoaded(peerFromMTP(d.vpeer()))) {
				showFullInspectorBox(c, p);
			}
		}).fail([=](const MTP::Error &e) {
			if (const auto c = weakCtrl.get()) {
				c->showToast(Tr(u"Resolve failed: %1"_q, u"تعذّر العثور على المعرّف: %1"_q).arg(e.type()));
			}
		}).handleFloodErrors().send();
		return true;
	}
	showFullInspectorBox(controller, history->peer);
	return true;
}

void ChannelInspector::clearSession(uint64 accountId) {
	_cache.clearAccount(accountId);
}

} // namespace Ayu::Intelligence

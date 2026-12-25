// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/intelligence/advanced_search_box.h"

#include "apiwrap.h"
#include "ayu/features/intelligence/channel_inspector.h"
#include "ayu/features/intelligence/multi_query_search_core.h"
#include "ayu/features/intelligence/online_members_core.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "base/timer.h"
#include "base/unixtime.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_entity.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"

#include <QtCore/QDateTime>
#include <QtCore/QPointer>
#include <algorithm>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace Ayu::Intelligence {
namespace {

using Ayu::UnifiedI18n::Tr;

struct SearchResultEntry {
	PeerId peerId = 0;
	MsgId msgId = 0;
	int dateSec = 0;
	QString meta;
	QString text;
};

[[nodiscard]] TextWithEntities BuildHighlightedSnippet(
		const QString &raw,
		const std::vector<std::string> &terms) {
	const auto compact = raw.simplified().left(160);
	const auto utf8 = compact.toStdString();
	const auto spans = MultiQueryParser::FindHighlightSpans(utf8, terms);
	TextWithEntities out;
	out.text = compact;
	if (spans.empty()) {
		return out;
	}
	for (const auto &sp : spans) {
		const auto prefixU16 = QString::fromUtf8(utf8.data(), int(sp.start)).size();
		const auto lenU16 = QString::fromUtf8(utf8.data() + sp.start, int(sp.length)).size();
		if (lenU16 > 0 && prefixU16 + lenU16 <= compact.size()) {
			out.entities.push_back(EntityInText(EntityType::Bold, prefixU16, lenU16));
		}
	}
	return out;
}

} // namespace

void ShowSearchPlusBox(
		not_null<Window::SessionController*> controller,
		History *targetHistory) {
	const auto intel = UnifiedSettings::Store::Instance().intelligence();
	if (!intel.searchPlusEnabled) {
		controller->showToast(Tr(
			u"Search+ is disabled in Unified Tools settings."_q,
			u"البحث المتقدم معطّل في الإعدادات."_q));
		return;
	}

	const auto session = &controller->session();
	const auto accountId = session->userId().bare;
	const auto weakCtrl = base::make_weak(controller);
	const auto weakSession = base::make_weak(session);
	const auto targetPeerId = targetHistory ? targetHistory->peer->id : PeerId(0);
	const auto isGroup = targetHistory
		&& (targetHistory->peer->isChat() || targetHistory->peer->isMegagroup());
	const auto targetTitle = targetHistory ? targetHistory->peer->name() : QString();

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(isGroup
			? Tr(u"Search+ & Online Group Filter — %1"_q, u"البحث المتقدم وفلتر الأونلاين — %1"_q).arg(targetTitle)
			: Tr(u"Search+ (Multi-Query & Direct Lookup)"_q, u"البحث المتقدم والبحث بالمعرّف/الرقم"_q)));
		box->setWidth(st::boxWideWidth);

		struct State {
			OnlineMembersTrackerCore onlineTracker;
			GroupFilterMode filterMode = GroupFilterMode::All;
			uint64 selectedSenderId = 0;
			std::vector<GroupMessageRef> loadedGroupMsgs;
			std::unordered_map<int64_t, QString> msgSnippets;
			std::unordered_map<int64_t, QString> msgSenderNames;
			std::map<std::pair<uint64, int64_t>, SearchResultEntry> mergedMap;
			std::vector<SearchResultEntry> sortedResults;
			std::vector<std::string> activeTerms;
			std::vector<UserId> leftUserCandidateIds;
			std::vector<mtpRequestId> activeRequests;
			std::unique_ptr<base::Timer> staggerTimer;
			std::shared_ptr<Fn<void()>> activeDispatch;
			int pendingRequests = 0;
			uint64 searchGen = 0;
			bool rebuildPending = false;
		};
		const auto st = std::make_shared<State>();
		st->staggerTimer = std::make_unique<base::Timer>();

		const auto cancelActiveRequests = [=] {
			if (st->staggerTimer) {
				st->staggerTimer->cancel();
			}
			if (st->activeDispatch) {
				*st->activeDispatch = nullptr;
				st->activeDispatch.reset();
			}
			if (const auto s = weakSession.get()) {
				for (const auto reqId : st->activeRequests) {
					if (reqId) s->api().request(reqId).cancel();
				}
			}
			st->activeRequests.clear();
		};
		box->lifetime().add([=] {
			++st->searchGen;
			cancelActiveRequests();
		});

		const auto delim = intel.multiQueryDelimiter.isEmpty() ? u"|"_q : intel.multiQueryDelimiter;
		const auto queryField = box->verticalLayout()->add(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(Tr(
					u"word1%1word2  OR  @user / ID / +phone / t.me/+invite"_q,
					u"كلمة1%1كلمة2  أو  معرّف / ID / رقم هاتف / رابط دعوة"_q).arg(delim)),
				QString()),
			QMargins(16, 8, 16, 8));

		const auto resultsWrap = box->verticalLayout()->add(
			object_ptr<Ui::VerticalLayout>(box));

		const auto seedGroupMessages = [=] {
			const auto s = weakSession.get();
			if (!isGroup || !s || !targetPeerId) {
				return;
			}
			const auto history = s->data().historyLoaded(targetPeerId);
			if (!history) {
				return;
			}
			st->loadedGroupMsgs.clear();
			st->msgSnippets.clear();
			st->msgSenderNames.clear();
			const auto nowSec = base::unixtime::now();

			std::unordered_set<uint64> currentMembers;
			if (const auto chat = history->peer->asChat()) {
				for (const auto &u : chat->participants) {
					currentMembers.insert(peerToUser(u->id).bare);
				}
			} else if (const auto ch = history->peer->asChannel()) {
				if (ch->mgInfo) {
					for (const auto &u : ch->mgInfo->lastParticipants) {
						currentMembers.insert(peerToUser(u->id).bare);
					}
				}
			}

			for (auto bIt = history->blocks.rbegin();
				bIt != history->blocks.rend() && st->loadedGroupMsgs.size() < 250;
				++bIt) {
				for (auto mIt = (*bIt)->messages.rbegin();
					mIt != (*bIt)->messages.rend() && st->loadedGroupMsgs.size() < 250;
					++mIt) {
					const auto item = (*mIt)->data();
					if (!item->isRegular()) continue;
					const auto from = item->from();
					const auto user = from ? from->asUser() : nullptr;
					if (!user) continue;
					const auto uid = peerToUser(user->id).bare;
					const auto ls = user->lastseen();
					// Strictly server-emitted UserStatusOnline (never pseudo-online hidden users!)
					const auto strictlyOnline = !ls.isHidden() && ls.isOnline(nowSec);
					st->onlineTracker.updateUserStatus(
						accountId,
						uid,
						strictlyOnline,
						strictlyOnline ? int64_t(ls.onlineTill()) : 0,
						nowSec);

					auto isMember = true;
					if (!currentMembers.empty()) {
						isMember = (currentMembers.find(uid) != currentMembers.end());
					} else if (user->isInaccessible()) {
						isMember = false;
					}
					st->loadedGroupMsgs.push_back(GroupMessageRef{
						.msgId = item->id.bare,
						.senderUserId = uid,
						.dateSec = item->date(),
						.senderIsCurrentMember = isMember,
					});
					const auto txt = item->originalText().text.simplified().left(110);
					st->msgSnippets[item->id.bare] = txt.isEmpty() ? u"[Media]"_q : txt;
					st->msgSenderNames[item->id.bare] = user->name();
				}
			}
		};

		const auto weakBox = QPointer<Ui::GenericBox>(box.get());
		const auto rebuildFn = std::make_shared<Fn<void()>>();
		const auto weakRebuild = std::weak_ptr<Fn<void()>>(rebuildFn);
		box->lifetime().add([rebuildFn] {
			*rebuildFn = nullptr;
		});
		const auto scheduleRebuild = [=] {
			if (st->rebuildPending) {
				return;
			}
			st->rebuildPending = true;
			crl::on_main([=] {
				if (!weakBox) {
					return;
				}
				st->rebuildPending = false;
				if (const auto fn = weakRebuild.lock(); fn && *fn) {
					(*fn)();
				}
			});
		};

		const auto rebuildSortedResults = [=] {
			st->sortedResults.clear();
			st->sortedResults.reserve(st->mergedMap.size());
			for (const auto &[k, entry] : st->mergedMap) {
				st->sortedResults.push_back(entry);
			}
			std::sort(st->sortedResults.begin(), st->sortedResults.end(), [](
					const SearchResultEntry &a,
					const SearchResultEntry &b) {
				if (a.dateSec != b.dateSec) return a.dateSec > b.dateSec;
				return a.msgId > b.msgId;
			});
		};

		*rebuildFn = [=] {
			if (!weakBox) return;
			const auto s = weakSession.get();
			if (!s) return;

			resultsWrap->clear();
			const auto nowSec = base::unixtime::now();

			// 1. Multi-query search results section
			if (!st->activeTerms.empty()) {
				const auto headerText = (st->pendingRequests > 0)
					? Tr(u"Multi-Query Results (loading... %1 found)"_q, u"نتائج البحث المتعدد (جارٍ التحميل... %1)"_q)
						.arg(int(st->sortedResults.size()))
					: Tr(u"Multi-Query Results (%1 matches across %2 terms)"_q, u"نتائج البحث المتعدد (%1 نتيجة عبر %2 كلمة)"_q)
						.arg(int(st->sortedResults.size()))
						.arg(int(st->activeTerms.size()));
				resultsWrap->add(
					object_ptr<Ui::FlatLabel>(resultsWrap, headerText, st::defaultSubsectionTitle),
					QMargins(16, 6, 16, 4));

				if (st->sortedResults.empty() && st->pendingRequests == 0) {
					resultsWrap->add(
						object_ptr<Ui::FlatLabel>(
							resultsWrap,
							Tr(u"No matching messages found."_q, u"لم يتم العثور على رسائل مطابقة."_q),
							st::boxLabel),
						QMargins(16, 2, 16, 8));
				} else {
					const auto limit = std::min<std::size_t>(40, st->sortedResults.size());
					for (std::size_t i = 0; i < limit; ++i) {
						const auto &entry = st->sortedResults[i];
						const auto snippet = BuildHighlightedSnippet(entry.text, st->activeTerms);
						const auto rowLbl = resultsWrap->add(
							object_ptr<Ui::FlatLabel>(
								resultsWrap,
								rpl::single(TextWithEntities{ entry.meta + u"\n"_q }.append(snippet)),
								st::boxLabel),
							QMargins(16, 4, 16, 2));
						rowLbl->setSelectable(true);
						if (entry.peerId && entry.msgId) {
							const auto jumpPeerId = entry.peerId;
							const auto jumpMsgId = entry.msgId;
							const auto jumpBtn = resultsWrap->add(
								object_ptr<Ui::SettingsButton>(
									resultsWrap,
									rpl::single(Tr(u"↗ Jump to Message #%1"_q, u"↗ الانتقال للرسالة #%1"_q).arg(jumpMsgId.bare)),
									st::settingsButtonNoIcon));
							jumpBtn->setClickedCallback([=] {
								if (weakBox) weakBox->closeBox();
								const auto c = weakCtrl.get();
								const auto ss = weakSession.get();
								if (c && ss) {
									if (const auto p = ss->data().peerLoaded(jumpPeerId)) {
										c->showPeerHistory(
											p,
											Window::SectionShow::Way::Forward,
											jumpMsgId);
									}
								}
							});
						}
					}
				}
			}

			// 2. Group Online Filter & Member Sorting section
			if (isGroup && targetPeerId) {
				std::vector<uint64_t> allSenders;
				for (const auto &m : st->loadedGroupMsgs) {
					allSenders.push_back(m.senderUserId);
				}
				const auto onlineCount = st->onlineTracker.countOnlineAmong(accountId, allSenders, nowSec);

				resultsWrap->add(
					object_ptr<Ui::FlatLabel>(
						resultsWrap,
						Tr(
							u"Group Messages Filter  ·  Online Now: %1 members"_q,
							u"فلترة رسائل المجموعة  ·  المتصلون الآن: %1 عضو"_q).arg(onlineCount),
						st::defaultSubsectionTitle),
					QMargins(16, 10, 16, 4));

				const auto addModeBtn = [&](const QString &label, GroupFilterMode m) {
					const auto active = (st->filterMode == m);
					const auto btn = resultsWrap->add(
						object_ptr<Ui::SettingsButton>(
							resultsWrap,
							rpl::single((active ? u"● "_q : u"○ "_q) + label),
							st::settingsButtonNoIcon));
					btn->setClickedCallback([=] {
						st->filterMode = m;
						if (m != GroupFilterMode::BySenders) {
							st->selectedSenderId = 0;
						}
						scheduleRebuild();
					});
				};
				addModeBtn(Tr(u"All Loaded Messages"_q, u"جميع الرسائل المحمّلة"_q), GroupFilterMode::All);
				addModeBtn(
					Tr(u"Online Members Only (Live · %1 online)"_q, u"رسائل الأونلاين الآن (لحظي · %1 متصل)"_q).arg(onlineCount),
					GroupFilterMode::OnlineNow);
				addModeBtn(
					Tr(u"Left / Former Members Messages"_q, u"رسائل الأعضاء المغادرين"_q),
					GroupFilterMode::LeftMembers);

				const auto ranked = st->onlineTracker.rankMembers(accountId, st->loadedGroupMsgs, nowSec);
				if (!ranked.empty()) {
					resultsWrap->add(
						object_ptr<Ui::FlatLabel>(
							resultsWrap,
							Tr(u"Sort / Filter by Member (Online First):"_q, u"فرز وتصفية حسب العضو (المتصلون أولاً):"_q),
							st::boxLabel),
						QMargins(16, 6, 16, 2));
					const auto topN = std::min<std::size_t>(8, ranked.size());
					for (std::size_t i = 0; i < topN; ++i) {
						const auto &r = ranked[i];
						const auto u = s->data().userLoaded(UserId(r.userId));
						const auto name = u ? u->name() : u"User %1"_q.arg(r.userId);
						const auto dot = r.isOnline ? u"🟢 "_q : u"⚪ "_q;
						const auto senderId = r.userId;
						const auto btn = resultsWrap->add(
							object_ptr<Ui::SettingsButton>(
								resultsWrap,
								rpl::single(u"%1%2  (%3 msgs)"_q.arg(dot, name).arg(r.messageCount)),
								st::settingsButtonNoIcon));
						btn->setClickedCallback([=] {
							st->filterMode = GroupFilterMode::BySenders;
							st->selectedSenderId = senderId;
							scheduleRebuild();
						});
					}
				}

				std::unordered_set<uint64_t> sel;
				if (st->selectedSenderId) {
					sel.insert(st->selectedSenderId);
				}
				const auto filtered = st->onlineTracker.filterMessages(
					accountId,
					st->loadedGroupMsgs,
					st->filterMode,
					sel,
					nowSec);
				resultsWrap->add(
					object_ptr<Ui::FlatLabel>(
						resultsWrap,
						Tr(u"Filtered Messages (%1):"_q, u"الرسائل المصفّاة (%1):"_q).arg(int(filtered.size())),
						st::defaultSubsectionTitle),
					QMargins(16, 8, 16, 4));
				if (filtered.empty()) {
					resultsWrap->add(
						object_ptr<Ui::FlatLabel>(
							resultsWrap,
							Tr(
								u"No messages match this filter (users hiding last-seen are not classified as Online)."_q,
								u"لا توجد رسائل مطابقة لهذا الفلتر (الأشخاص المخفون لآخر ظهور لا يُصنّفون كأونلاين)."_q),
							st::boxLabel),
						QMargins(16, 2, 16, 8));
				} else {
					const auto maxShow = std::min<std::size_t>(25, filtered.size());
					for (std::size_t i = 0; i < maxShow; ++i) {
						const auto &m = filtered[i];
						const auto ts = base::unixtime::parse(int(m.dateSec)).toString(u"HH:mm"_q);
						const auto sender = st->msgSenderNames[m.msgId];
						const auto snip = st->msgSnippets[m.msgId];
						const auto jumpId = MsgId(m.msgId);
						const auto btn = resultsWrap->add(
							object_ptr<Ui::SettingsButton>(
								resultsWrap,
								rpl::single(u"[%1] %2: %3"_q.arg(ts, sender, snip)),
								st::settingsButtonNoIcon));
						btn->setClickedCallback([=] {
							if (weakBox) weakBox->closeBox();
							const auto c = weakCtrl.get();
							const auto ss = weakSession.get();
							if (c && ss) {
								if (const auto p = ss->data().peerLoaded(targetPeerId)) {
									c->showPeerHistory(p, Window::SectionShow::Way::Forward, jumpId);
								}
							}
						});
					}
				}
			}

			// 3. Global / Left-member sender candidates
			if (!st->leftUserCandidateIds.empty() && isGroup && targetPeerId) {
				resultsWrap->add(
					object_ptr<Ui::FlatLabel>(
						resultsWrap,
						Tr(u"Search Messages by User (incl. Left Members):"_q, u"بحث رسائل عضو (بما فيهم المغادرون):"_q),
						st::defaultSubsectionTitle),
					QMargins(16, 8, 16, 4));
				for (const auto candUid : st->leftUserCandidateIds) {
					const auto u = s->data().userLoaded(candUid);
					if (!u) continue;
					const auto uname = u->username().isEmpty()
						? u"ID %1"_q.arg(candUid.bare)
						: (u"@"_q + u->username());
					const auto uNameCopy = u->name();
					const auto btn = resultsWrap->add(
						object_ptr<Ui::SettingsButton>(
							resultsWrap,
							rpl::single(u"%1  (%2) — Search in Group"_q.arg(uNameCopy, uname)),
							st::settingsButtonNoIcon));
					btn->setClickedCallback([=] {
						const auto ss = weakSession.get();
						if (!ss) return;
						const auto gp = ss->data().peerLoaded(targetPeerId);
						const auto usr = ss->data().userLoaded(candUid);
						if (!gp || !usr) return;
						const auto gen = ++st->searchGen;
						cancelActiveRequests();
						const auto reqId = ss->api().request(MTPmessages_Search(
							MTP_flags(MTPmessages_Search::Flag::f_from_id),
							gp->input(),
							MTP_string(""),
							usr->input(),
							MTPInputPeer(),
							MTPVector<MTPReaction>(),
							MTP_int(0),
							MTP_inputMessagesFilterEmpty(),
							MTP_int(0),
							MTP_int(0),
							MTP_int(0),
							MTP_int(0),
							MTP_int(40),
							MTP_int(0),
							MTP_int(0),
							MTP_long(0)
						)).done([=](const MTPmessages_Messages &res) {
							if (!weakBox || st->searchGen != gen) return;
							st->activeTerms = { uNameCopy.toStdString() };
							st->mergedMap.clear();
							const auto collect = [&](const QVector<MTPMessage> &msgs) {
								for (const auto &m : msgs) {
									if (m.type() != mtpc_message) continue;
									const auto &d = m.c_message();
									const auto mid = MsgId(d.vid().v);
									st->mergedMap[{ targetPeerId.value, mid.bare }] = SearchResultEntry{
										.peerId = targetPeerId,
										.msgId = mid,
										.dateSec = d.vdate().v,
										.meta = u"%1 · %2"_q.arg(
											uNameCopy,
											base::unixtime::parse(d.vdate().v).toString(u"yyyy-MM-dd HH:mm"_q)),
										.text = qs(d.vmessage()).isEmpty() ? u"[Media]"_q : qs(d.vmessage()),
									};
								}
							};
							res.match(
								[&](const MTPDmessages_messages &d) { collect(d.vmessages().v); },
								[&](const MTPDmessages_messagesSlice &d) { collect(d.vmessages().v); },
								[&](const MTPDmessages_channelMessages &d) { collect(d.vmessages().v); },
								[&](const MTPDmessages_messagesNotModified &) {});
							rebuildSortedResults();
							scheduleRebuild();
						}).fail([=](const MTP::Error &err) {
							if (const auto c = weakCtrl.get()) {
								c->showToast(Tr(u"Sender search failed: %1"_q, u"فشل البحث: %1"_q).arg(err.type()));
							}
						}).handleFloodErrors().send();
						st->activeRequests.push_back(reqId);
					});
				}
			}

			resultsWrap->resizeToWidth(box->width());
		};

		const auto runSearch = [=] {
			const auto s = weakSession.get();
			const auto c = weakCtrl.get();
			if (!s || !c) return;

			const auto raw = queryField->getLastText().trimmed();
			if (raw.isEmpty()) {
				return;
			}
			const auto direct = MultiQueryParser::ParseDirectLookup(raw.toStdString());
			if (direct.kind == DirectLookupKind::InviteHash) {
				ChannelInspector::Instance().showInviteInspectorBox(
					c,
					QString::fromStdString(direct.value));
				return;
			}
			if (direct.kind == DirectLookupKind::NumericId) {
				const auto uid = UserId(direct.numericId);
				if (const auto user = s->data().userLoaded(uid)) {
					if (isGroup && targetPeerId) {
						st->leftUserCandidateIds = { uid };
						scheduleRebuild();
					} else {
						if (weakBox) weakBox->closeBox();
						c->showPeerInfo(user);
					}
				} else if (const auto ch = s->data().channelLoaded(ChannelId(direct.numericId))) {
					if (weakBox) weakBox->closeBox();
					c->showPeerInfo(ch);
				} else if (const auto cg = s->data().chatLoaded(ChatId(direct.numericId))) {
					if (weakBox) weakBox->closeBox();
					c->showPeerInfo(cg);
				} else {
					c->showToast(Tr(
						u"ID %1 is not in local cache/contacts/common groups (Telegram API requires prior entity access)."_q,
						u"المعرّف %1 غير موجود في الكاش أو جهات الاتصال أو المجموعات المشتركة (قيود Telegram)."_q).arg(direct.numericId));
				}
				return;
			}
			if (direct.kind == DirectLookupKind::PhoneNumber) {
				const auto phone = QString::fromStdString(direct.value);
				const auto reqId = s->api().request(MTPcontacts_ResolvePhone(
					MTP_string(phone)
				)).done([=](const MTPcontacts_ResolvedPeer &res) {
					const auto ss = weakSession.get();
					const auto cc = weakCtrl.get();
					if (!ss || !cc) return;
					const auto &d = res.c_contacts_resolvedPeer();
					ss->data().processUsers(d.vusers());
					ss->data().processChats(d.vchats());
					if (const auto p = ss->data().peerLoaded(peerFromMTP(d.vpeer()))) {
						if (weakBox) weakBox->closeBox();
						cc->showPeerInfo(p);
					}
				}).fail([=](const MTP::Error &e) {
					if (const auto cc = weakCtrl.get()) {
						cc->showToast(Tr(u"Phone lookup failed: %1"_q, u"تعذّر البحث بالرقم: %1"_q).arg(e.type()));
					}
				}).handleFloodErrors().send();
				st->activeRequests.push_back(reqId);
				return;
			}
			if (direct.kind == DirectLookupKind::Username) {
				const auto uname = QString::fromStdString(direct.value);
				const auto reqId = s->api().request(MTPcontacts_ResolveUsername(
					MTP_flags(0),
					MTP_string(uname),
					MTPstring()
				)).done([=](const MTPcontacts_ResolvedPeer &res) {
					const auto ss = weakSession.get();
					const auto cc = weakCtrl.get();
					if (!ss || !cc) return;
					const auto &d = res.c_contacts_resolvedPeer();
					ss->data().processUsers(d.vusers());
					ss->data().processChats(d.vchats());
					if (const auto p = ss->data().peerLoaded(peerFromMTP(d.vpeer()))) {
						if (isGroup && targetPeerId && p->isUser()) {
							st->leftUserCandidateIds = { peerToUser(p->id) };
							scheduleRebuild();
						} else {
							if (weakBox) weakBox->closeBox();
							cc->showPeerInfo(p);
						}
					}
				}).fail([=](const MTP::Error &e) {
					if (const auto cc = weakCtrl.get()) {
						cc->showToast(Tr(u"Username not found: %1"_q, u"لم يُعثر على المعرّف: %1"_q).arg(e.type()));
					}
				}).handleFloodErrors().send();
				st->activeRequests.push_back(reqId);
				return;
			}

			// Multi-Query search (word1|word2|word3) — staggered 180ms to protect against FloodWait
			const auto terms = MultiQueryParser::ParseTerms(raw.toStdString(), delim.toStdString());
			if (terms.empty()) {
				return;
			}
			const auto gen = ++st->searchGen;
			cancelActiveRequests();
			st->activeTerms = terms;
			st->mergedMap.clear();
			st->sortedResults.clear();
			st->pendingRequests = int(terms.size());
			scheduleRebuild();

			// Global contact lookup in group mode for departed members
			if (isGroup && targetPeerId && terms.size() == 1) {
				const auto reqId = s->api().request(MTPcontacts_Search(
					MTP_flags(0),
					MTP_string(QString::fromStdString(terms[0])),
					MTP_int(10)
				)).done([=](const MTPcontacts_Found &found) {
					const auto ss = weakSession.get();
					if (!weakBox || !ss || st->searchGen != gen) return;
					const auto &d = found.c_contacts_found();
					ss->data().processUsers(d.vusers());
					st->leftUserCandidateIds.clear();
					std::unordered_set<uint64> seen;
					const auto addPeers = [&](const QVector<MTPPeer> &peers) {
						for (const auto &mp : peers) {
							const auto pid = peerFromMTP(mp);
							if (peerIsUser(pid)) {
								const auto uid = peerToUser(pid);
								if (const auto u = ss->data().userLoaded(uid)) {
									if (!u->isInaccessible() && seen.insert(uid.bare).second) {
										st->leftUserCandidateIds.push_back(uid);
									}
								}
							}
						}
					};
					addPeers(d.vmy_results().v);
					addPeers(d.vresults().v);
					scheduleRebuild();
				}).handleFloodErrors().send();
				st->activeRequests.push_back(reqId);
			}

			const auto nextIdx = std::make_shared<std::size_t>(0);
			const auto dispatchOne = std::make_shared<Fn<void()>>();
			st->activeDispatch = dispatchOne;
			const auto weakDispatch = std::weak_ptr<Fn<void()>>(dispatchOne);
			*dispatchOne = [=] {
				const auto ss = weakSession.get();
				if (!weakBox || !ss || st->searchGen != gen || *nextIdx >= terms.size()) {
					const auto selfSt = st;
					selfSt->activeDispatch.reset();
					return;
				}
				const auto idx = (*nextIdx)++;
				const auto q = QString::fromStdString(terms[idx]);
				if (targetPeerId) {
					const auto tp = ss->data().peerLoaded(targetPeerId);
					if (!tp) {
						st->pendingRequests = std::max(0, st->pendingRequests - 1);
						scheduleRebuild();
						return;
					}
					const auto reqId = ss->api().request(MTPmessages_Search(
						MTP_flags(0),
						tp->input(),
						MTP_string(q),
						MTP_inputPeerEmpty(),
						MTPInputPeer(),
						MTPVector<MTPReaction>(),
						MTP_int(0),
						MTP_inputMessagesFilterEmpty(),
						MTP_int(0),
						MTP_int(0),
						MTP_int(0),
						MTP_int(0),
						MTP_int(30),
						MTP_int(0),
						MTP_int(0),
						MTP_long(0)
					)).done([=](const MTPmessages_Messages &res) {
						const auto s2 = weakSession.get();
						if (!weakBox || !s2 || st->searchGen != gen) return;
						const auto collect = [&](const QVector<MTPMessage> &msgs, const MTPVector<MTPUser> &users) {
							s2->data().processUsers(users);
							for (const auto &m : msgs) {
								if (m.type() != mtpc_message) continue;
								const auto &d = m.c_message();
								const auto mid = MsgId(d.vid().v);
								QString who;
								if (const auto fi = d.vfrom_id()) {
									if (const auto p = s2->data().peerLoaded(peerFromMTP(*fi))) {
										who = p->name();
									}
								}
								st->mergedMap[{ targetPeerId.value, mid.bare }] = SearchResultEntry{
									.peerId = targetPeerId,
									.msgId = mid,
									.dateSec = d.vdate().v,
									.meta = u"%1 · %2"_q.arg(
										who.isEmpty() ? targetTitle : who,
										base::unixtime::parse(d.vdate().v).toString(u"yyyy-MM-dd HH:mm"_q)),
									.text = qs(d.vmessage()),
								};
							}
						};
						res.match(
							[&](const MTPDmessages_messages &d) { collect(d.vmessages().v, d.vusers()); },
							[&](const MTPDmessages_messagesSlice &d) { collect(d.vmessages().v, d.vusers()); },
							[&](const MTPDmessages_channelMessages &d) { collect(d.vmessages().v, d.vusers()); },
							[&](const MTPDmessages_messagesNotModified &) {});
						st->pendingRequests = std::max(0, st->pendingRequests - 1);
						rebuildSortedResults();
						scheduleRebuild();
					}).fail([=](const MTP::Error &err) {
						if (!weakBox || st->searchGen != gen) return;
						st->pendingRequests = std::max(0, st->pendingRequests - 1);
						if (err.type().startsWith(u"FLOOD_WAIT_"_q)) {
							if (const auto cc = weakCtrl.get()) {
								cc->showToast(Tr(u"Search rate-limited (%1)."_q, u"تقييد مؤقت للبحث (%1)."_q).arg(err.type()));
							}
						}
						scheduleRebuild();
					}).handleFloodErrors().send();
					st->activeRequests.push_back(reqId);
				} else {
					const auto reqId = ss->api().request(MTPmessages_SearchGlobal(
						MTP_flags(0),
						MTP_int(0),
						MTP_inputChannelEmpty(),
						MTP_string(q),
						MTP_inputMessagesFilterEmpty(),
						MTP_int(0),
						MTP_int(0),
						MTP_int(0),
						MTP_inputPeerEmpty(),
						MTP_int(0),
						MTP_int(25)
					)).done([=](const MTPmessages_Messages &res) {
						const auto s2 = weakSession.get();
						if (!weakBox || !s2 || st->searchGen != gen) return;
						const auto collect = [&](const QVector<MTPMessage> &msgs, const MTPVector<MTPUser> &users, const MTPVector<MTPChat> &chats) {
							s2->data().processUsers(users);
							s2->data().processChats(chats);
							for (const auto &m : msgs) {
								if (m.type() != mtpc_message) continue;
								const auto &d = m.c_message();
								const auto pid = peerFromMTP(d.vpeer_id());
								const auto mid = MsgId(d.vid().v);
								const auto p = s2->data().peerLoaded(pid);
								st->mergedMap[{ pid.value, mid.bare }] = SearchResultEntry{
									.peerId = pid,
									.msgId = mid,
									.dateSec = d.vdate().v,
									.meta = u"%1 · %2"_q.arg(
										p ? p->name() : u"Chat"_q,
										base::unixtime::parse(d.vdate().v).toString(u"yyyy-MM-dd HH:mm"_q)),
									.text = qs(d.vmessage()),
								};
							}
						};
						res.match(
							[&](const MTPDmessages_messages &d) { collect(d.vmessages().v, d.vusers(), d.vchats()); },
							[&](const MTPDmessages_messagesSlice &d) { collect(d.vmessages().v, d.vusers(), d.vchats()); },
							[&](const MTPDmessages_channelMessages &d) { collect(d.vmessages().v, d.vusers(), d.vchats()); },
							[&](const MTPDmessages_messagesNotModified &) {});
						st->pendingRequests = std::max(0, st->pendingRequests - 1);
						rebuildSortedResults();
						scheduleRebuild();
					}).fail([=](const MTP::Error &err) {
						if (!weakBox || st->searchGen != gen) return;
						st->pendingRequests = std::max(0, st->pendingRequests - 1);
						if (err.type().startsWith(u"FLOOD_WAIT_"_q)) {
							if (const auto cc = weakCtrl.get()) {
								cc->showToast(Tr(u"Search rate-limited (%1)."_q, u"تقييد مؤقت للبحث (%1)."_q).arg(err.type()));
							}
						}
						scheduleRebuild();
					}).handleFloodErrors().send();
					st->activeRequests.push_back(reqId);
				}

				if (*nextIdx < terms.size() && st->staggerTimer) {
					st->staggerTimer->setCallback([weakDispatch] {
						if (const auto d = weakDispatch.lock(); d && *d) {
							(*d)();
						}
					});
					st->staggerTimer->callOnce(180);
				} else {
					const auto selfSt = st;
					selfSt->activeDispatch.reset();
				}
			};
			(*dispatchOne)();
		};

		queryField->submits(
		) | rpl::on_next([=] {
			runSearch();
		}, box->lifetime());

		// Real-time event-driven OnlineStatus updates for Online Now filter
		if (isGroup && targetPeerId) {
			seedGroupMessages();
			const auto refreshThrottle = box->lifetime().make_state<base::Timer>([=] {
				scheduleRebuild();
			});
			session->changes().peerUpdates(
				Data::PeerUpdate::Flag::OnlineStatus
			) | rpl::on_next([=](const Data::PeerUpdate &upd) {
				const auto u = upd.peer->asUser();
				if (!u) return;
				const auto nowSec = base::unixtime::now();
				const auto ls = u->lastseen();
				const auto strictlyOnline = !ls.isHidden() && ls.isOnline(nowSec);
				st->onlineTracker.updateUserStatus(
					accountId,
					peerToUser(u->id).bare,
					strictlyOnline,
					strictlyOnline ? int64_t(ls.onlineTill()) : 0,
					nowSec);
				if (st->filterMode == GroupFilterMode::OnlineNow && !refreshThrottle->isActive()) {
					refreshThrottle->callOnce(1200);
				}
			}, box->lifetime());
		}

		(*rebuildFn)();

		box->addButton(
			rpl::single(Tr(u"Search"_q, u"بحث"_q)),
			[=] { runSearch(); });
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

} // namespace Ayu::Intelligence

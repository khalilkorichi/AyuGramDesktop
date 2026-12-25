// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/activity_log/activity_timeline_box.h"

#include "ayu/features/activity_log/activity_log_store.h"
#include "ayu/features/activity_log/contacts_activity_tracker.h"
#include "ayu/features/unified_hub/unified_hub_manager.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_forum.h"
#include "data/data_forum_topic.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/userpic_view.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_chat.h"
#include "styles/style_dialogs.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"

#include <QtCore/QDate>
#include <QtCore/QDateTime>
#include <QtCore/QPointer>
#include <QtGui/QMouseEvent>

namespace Ayu::ActivityLog {
namespace {

using Ayu::UnifiedI18n::Tr;

constexpr auto kPageSize = 50;

[[nodiscard]] QString FormatDurationReadable(int64_t sec) {
	if (sec <= 0) return QString();
	if (sec < 60) return Tr(u"%1s"_q, u"%1ث"_q).arg(sec);
	const auto m = sec / 60;
	if (m < 60) return Tr(u"%1m"_q, u"%1د"_q).arg(m);
	return Tr(u"%1h %2m"_q, u"%1س %2د"_q).arg(m / 60).arg(m % 60);
}

[[nodiscard]] QColor EventAccentColor(EventType t) {
	switch (t) {
	case EventType::Online: return QColor(0x22, 0xC5, 0x5E);
	case EventType::Offline: return QColor(0x64, 0x74, 0x8B);
	case EventType::TypingDm:
	case EventType::TypingGroup: return QColor(0x3B, 0x82, 0xF6);
	case EventType::NameChange:
	case EventType::UsernameChange:
	case EventType::PhotoChange: return QColor(0x8B, 0x5C, 0xF6);
	case EventType::GroupMessage:
	case EventType::GroupJoinLeave: return QColor(0xF5, 0x9E, 0x0B);
	}
	return QColor(0x64, 0x74, 0x8B);
}

[[nodiscard]] QString DescribeEvent(const ContactActivityRecord &r) {
	const auto chat = QString::fromStdString(r.chatTitle);
	const auto sub = QString::fromStdString(r.actionSubtype);
	const auto oldV = QString::fromStdString(r.oldValue);
	const auto newV = QString::fromStdString(r.newValue);

	switch (r.type) {
	case EventType::Online:
		return Tr(u"● Became online"_q, u"● أصبح متصلاً الآن"_q);
	case EventType::Offline: {
		const auto d = FormatDurationReadable(r.durationSec);
		return d.isEmpty()
			? Tr(u"○ Went offline"_q, u"○ غادر الاتصال"_q)
			: Tr(u"○ Went offline (online for %1)"_q, u"○ غادر (بقي متصلاً %1)"_q).arg(d);
	}
	case EventType::TypingDm:
		return Tr(u"✎ %1 in private chat"_q, u"✎ نشاط (%1) في المحادثة الخاصة"_q)
			.arg(sub.isEmpty() ? u"typing"_q : sub);
	case EventType::TypingGroup:
		return Tr(u"✎ %1 in %2"_q, u"✎ نشاط (%1) في %2"_q)
			.arg(sub.isEmpty() ? u"typing"_q : sub, chat.isEmpty() ? u"shared group"_q : chat);
	case EventType::NameChange:
		return Tr(u"👤 Name changed: %1 → %2"_q, u"👤 غيّر اسمه: %1 ← %2"_q).arg(oldV, newV);
	case EventType::UsernameChange:
		return Tr(u"@ Username changed: @%1 → @%2"_q, u"@ غيّر معرّفه: @%1 ← @%2"_q).arg(oldV, newV);
	case EventType::PhotoChange:
		return Tr(u"🖼 Changed profile photo"_q, u"🖼 غيّر صورته الشخصية"_q);
	case EventType::GroupMessage:
		return Tr(u"💬 Sent message in %1"_q, u"💬 أرسل رسالة في %1"_q)
			.arg(chat.isEmpty() ? u"shared group"_q : chat);
	case EventType::GroupJoinLeave:
		return Tr(u"👥 Join/Leave in %1"_q, u"👥 انضمام/مغادرة في %1"_q)
			.arg(chat.isEmpty() ? u"shared group"_q : chat);
	}
	return QString();
}

[[nodiscard]] QString DateHeaderLabel(const QDate &d) {
	const auto today = QDate::currentDate();
	if (d == today) {
		return Tr(u"Today"_q, u"اليوم"_q, u"Сегодня"_q);
	}
	if (d == today.addDays(-1)) {
		return Tr(u"Yesterday"_q, u"أمس"_q, u"Вчера"_q);
	}
	return d.toString(u"yyyy-MM-dd"_q);
}

void NavigateToEvent(
		not_null<Window::SessionController*> controller,
		const ContactActivityRecord &r) {
	auto &hub = Ayu::UnifiedHub::Manager::Instance();
	const auto accId = static_cast<ID>(r.accountId);
	const auto targetAccount = hub.resolveAccount(accId);
	if (!targetAccount) {
		controller->showToast(Tr(
			u"Observer account is not currently logged in."_q,
			u"الحساب الراصد غير مسجل الدخول حالياً."_q));
		return;
	}

	auto &window = controller->window();
	if (window.unifiedHubMode()) {
		window.setUnifiedHubMode(false);
	}

	const auto openInSession = [=](not_null<Window::SessionController*> activeCtrl) {
		auto &data = activeCtrl->session().data();
		if (r.type == EventType::GroupMessage
			|| r.type == EventType::TypingGroup
			|| r.type == EventType::GroupJoinLeave) {
			if (const auto gp = data.peerLoaded(PeerId(r.chatId))) {
				if (r.topicId > 0) {
					if (const auto forum = gp->forum()) {
						if (const auto topic = forum->topicFor(MsgId(r.topicId))) {
							activeCtrl->showTopic(
								topic,
								r.messageId > 0 ? MsgId(r.messageId) : ShowAtUnreadMsgId,
								Window::SectionShow::Way::Forward);
							return;
						}
					}
				}
				if (r.messageId > 0) {
					activeCtrl->showPeerHistory(
						gp,
						Window::SectionShow::Way::Forward,
						MsgId(r.messageId));
				} else {
					activeCtrl->showPeerHistory(gp);
				}
				return;
			}
		}
		if (const auto u = data.userLoaded(UserId(r.targetUserId))) {
			if (r.type == EventType::NameChange
				|| r.type == EventType::UsernameChange
				|| r.type == EventType::PhotoChange) {
				activeCtrl->showPeerInfo(u);
			} else {
				activeCtrl->showPeerHistory(u);
			}
			return;
		}
		activeCtrl->showToast(Tr(
			u"Target user/chat is not cached in this session yet."_q,
			u"لم يتم تحميل هذه المحادثة في الجلسة بعد."_q));
	};

	if (controller->session().userId().bare != r.accountId) {
		Core::App().domain().activate(targetAccount);
		crl::on_main(&window, [w = &window, openInSession] {
			if (const auto nextCtrl = w->sessionController()) {
				openInSession(nextCtrl);
			}
		});
	} else {
		openInSession(controller);
	}
}

class TimelineEventRow final : public Ui::RpWidget {
public:
	TimelineEventRow(
		QWidget *parent,
		const ContactActivityRecord &rec,
		const QString &displayName,
		const QString &accountName,
		QColor accountColor,
		bool isOnlineNow,
		bool multiAccount,
		Fn<void()> onClick)
	: RpWidget(parent)
	, _accountId(static_cast<ID>(rec.accountId))
	, _targetUid(UserId(rec.targetUserId))
	, _displayName(displayName)
	, _description(DescribeEvent(rec))
	, _timeText(QDateTime::fromMSecsSinceEpoch(rec.timestampMs).toString(u"HH:mm:ss"_q))
	, _accountName(accountName)
	, _accountColor(accountColor)
	, _eventColor(EventAccentColor(rec.type))
	, _isOnlineNow(isOnlineNow)
	, _multiAccount(multiAccount)
	, _onClick(std::move(onClick)) {
		setCursor(style::cur_pointer);
		setMouseTracking(true);
		resize(width(), 62);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), _hovered ? st::windowBgOver : st::windowBg);

		// Left accent bar
		p.fillRect(0, 6, 3, height() - 12, _eventColor);

		// Dynamically resolve PeerData* on paint (ZERO dangling pointer if session logs out!)
		PeerData *livePeer = nullptr;
		if (const auto s = Ayu::UnifiedHub::Manager::Instance().resolveSession(_accountId)) {
			livePeer = s->data().userLoaded(_targetUid);
		}

		const auto avSize = 38;
		const auto avX = 12;
		const auto avY = (height() - avSize) / 2;
		if (livePeer) {
			livePeer->paintUserpicLeft(p, _userpic, avX, avY, width(), avSize);
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(_eventColor);
			p.drawEllipse(avX, avY, avSize, avSize);
			p.setPen(Qt::white);
			p.setFont(st::dialogsTextFont);
			p.drawText(QRect(avX, avY, avSize, avSize), Qt::AlignCenter, _displayName.left(1).toUpper());
		}

		if (_isOnlineNow) {
			p.setPen(QPen(st::windowBg->c, 2.0));
			p.setBrush(QColor(0x22, 0xC5, 0x5E));
			p.drawEllipse(avX + avSize - 10, avY + avSize - 10, 10, 10);
		}

		const auto textLeft = avX + avSize + 10;
		const auto timeW = st::dialogsDateFont->width(_timeText) + 12;
		const auto rightEdge = width() - 12;

		p.setFont(st::dialogsDateFont);
		p.setPen(st::dialogsDateFg);
		p.drawText(
			QRect(rightEdge - timeW, 10, timeW, 18),
			Qt::AlignRight | Qt::AlignVCenter,
			_timeText);

		auto nameRight = rightEdge - timeW - 6;
		if (_multiAccount && !_accountName.isEmpty()) {
			const auto pillTxt = st::dialogsDateFont->elided(_accountName, 90);
			const auto pillW = st::dialogsDateFont->width(pillTxt) + 12;
			const auto pillRect = QRect(nameRight - pillW, 10, pillW, 18);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(_accountColor.red(), _accountColor.green(), _accountColor.blue(), 40));
			p.drawRoundedRect(pillRect, 5, 5);
			p.setPen(_accountColor);
			p.drawText(pillRect, Qt::AlignCenter, pillTxt);
			nameRight -= (pillW + 6);
		}

		p.setFont(st::msgNameStyle.font);
		p.setPen(st::dialogsNameFg);
		const auto elidedName = st::msgNameStyle.font->elided(
			_displayName,
			std::max(0, nameRight - textLeft));
		p.drawText(
			QRect(textLeft, 9, std::max(0, nameRight - textLeft), 20),
			Qt::AlignLeft | Qt::AlignVCenter,
			elidedName);

		p.setFont(st::dialogsTextFont);
		p.setPen(_eventColor);
		const auto elidedDesc = st::dialogsTextFont->elided(
			_description,
			std::max(0, rightEdge - textLeft));
		p.drawText(
			QRect(textLeft, 32, std::max(0, rightEdge - textLeft), 20),
			Qt::AlignLeft | Qt::AlignVCenter,
			elidedDesc);

		p.fillRect(textLeft, height() - 1, width() - textLeft - 12, 1, st::windowBgOver);
	}

	void enterEventHook(QEnterEvent *) override {
		_hovered = true;
		update();
	}

	void leaveEventHook(QEvent *) override {
		_hovered = false;
		update();
	}

	void mouseReleaseEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton && rect().contains(e->pos()) && _onClick) {
			_onClick();
		}
	}

private:
	ID _accountId = 0;
	UserId _targetUid = 0;
	Ui::PeerUserpicView _userpic;
	QString _displayName;
	QString _description;
	QString _timeText;
	QString _accountName;
	QColor _accountColor;
	QColor _eventColor;
	bool _isOnlineNow = false;
	bool _multiAccount = false;
	bool _hovered = false;
	Fn<void()> _onClick;
};

} // namespace

void ShowActivityTimelineBox(
		not_null<Window::SessionController*> controller,
		uint64 filterTargetUserId) {
	ContactsActivityTracker::Instance().flushNow();
	const auto weakCtrl = base::make_weak(controller);

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(filterTargetUserId
			? Tr(u"Contact Activity Timeline"_q, u"الخط الزمني لنشاط جهة الاتصال"_q)
			: Tr(u"Unified Contacts Activity Timeline"_q, u"سجل نشاط جهات الاتصال الموحّد"_q)));
		box->setWidth(st::boxWideWidth);

		struct State {
			ActivityQueryFilter filter;
			std::vector<ContactActivityRecord> loaded;
			bool hasMore = false;
			int accountIdx = 0;
			uint64 queryGen = 0;
			bool controlsPending = false;
			std::vector<uint64> accountIds;
		};
		const auto st = std::make_shared<State>();
		st->filter.targetUserId = filterTargetUserId;
		st->accountIds.push_back(0);
		if (Core::IsAppLaunched()) {
			for (const auto &acc : Core::App().domain().orderedAccounts()) {
				if (const auto s = acc->maybeSession()) {
					st->accountIds.push_back(s->userId().bare);
				}
			}
		}
		const auto multiAccount = (st->accountIds.size() > 2);

		const auto searchField = box->verticalLayout()->add(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(Tr(
					u"Search by group, @username, or ID..."_q,
					u"بحث باسم المجموعة أو المعرّف أو ID..."_q)),
				QString()),
			QMargins(16, 6, 16, 6));

		const auto controlsWrap = box->verticalLayout()->add(
			object_ptr<Ui::VerticalLayout>(box));
		const auto timelineWrap = box->verticalLayout()->add(
			object_ptr<Ui::VerticalLayout>(box));

		const auto weakBox = QPointer<Ui::GenericBox>(box.get());
		const auto loadPageFn = std::make_shared<Fn<void(bool)>>();
		const auto renderTimelineFn = std::make_shared<Fn<void()>>();
		const auto renderControlsFn = std::make_shared<Fn<void()>>();
		const auto weakLoadPage = std::weak_ptr<Fn<void(bool)>>(loadPageFn);
		const auto weakRenderTimeline = std::weak_ptr<Fn<void()>>(renderTimelineFn);
		const auto weakRenderControls = std::weak_ptr<Fn<void()>>(renderControlsFn);
		box->lifetime().add([loadPageFn, renderTimelineFn, renderControlsFn] {
			*loadPageFn = nullptr;
			*renderTimelineFn = nullptr;
			*renderControlsFn = nullptr;
		});

		const auto scheduleRenderControls = [=] {
			if (st->controlsPending) return;
			st->controlsPending = true;
			crl::on_main([=] {
				if (!weakBox) return;
				st->controlsPending = false;
				if (const auto f = weakRenderControls.lock(); f && *f) (*f)();
			});
		};

		*renderTimelineFn = [=] {
			if (!weakBox) return;
			timelineWrap->clear();
			const auto nowSec = base::unixtime::now();
			auto &hub = Ayu::UnifiedHub::Manager::Instance();

			if (st->loaded.empty()) {
				timelineWrap->add(
					object_ptr<Ui::FlatLabel>(
						timelineWrap,
						Tr(
							u"No activity events recorded yet. Events (Online/Offline, Typing, Name/Photo changes, Shared Group messages) are logged passively in real time across all accounts."_q,
							u"لا توجد أحداث مسجّلة بعد. يتم رصد الأحداث (أونلاين/أوفلاين، الكتابة، تغييرات الاسم/الصورة، ورسائل المجموعات المشتركة) لحظياً وبشكل سلبي عبر جميع الحسابات."_q),
						st::boxLabel),
					QMargins(16, 14, 16, 14));
				timelineWrap->resizeToWidth(box->width());
				return;
			}

			QDate lastDate;
			for (const auto &rec : st->loaded) {
				const auto dt = QDateTime::fromMSecsSinceEpoch(rec.timestampMs).date();
				if (dt != lastDate) {
					lastDate = dt;
					timelineWrap->add(
						object_ptr<Ui::FlatLabel>(
							timelineWrap,
							DateHeaderLabel(dt),
							st::defaultSubsectionTitle),
						QMargins(16, 10, 16, 4));
				}

				const auto sess = hub.resolveSession(static_cast<ID>(rec.accountId));
				const auto user = sess ? sess->data().userLoaded(UserId(rec.targetUserId)) : nullptr;
				QString dispName = user ? user->name() : u"User #%1"_q.arg(rec.targetUserId);
				if (user && !user->username().isEmpty()) {
					dispName += u" (@%1)"_q.arg(user->username());
				}
				const auto onlineNow = user
					&& !user->lastseen().isHidden()
					&& user->lastseen().isOnline(nowSec);
				const auto accName = hub.accountDisplayName(static_cast<ID>(rec.accountId));
				const auto accColor = hub.accountAccentColor(static_cast<ID>(rec.accountId));

				timelineWrap->add(object_ptr<TimelineEventRow>(
					timelineWrap,
					rec,
					dispName,
					accName,
					accColor,
					onlineNow,
					multiAccount,
					[=] {
						if (weakBox) weakBox->closeBox();
						if (const auto c = weakCtrl.get()) {
							NavigateToEvent(c, rec);
						}
					}));
			}

			if (st->hasMore) {
				const auto moreBtn = timelineWrap->add(
					object_ptr<Ui::SettingsButton>(
						timelineWrap,
						rpl::single(Tr(u"Load More Events..."_q, u"تحميل المزيد من الأحداث..."_q)),
						st::settingsButtonNoIcon));
				moreBtn->setClickedCallback([=] {
					crl::on_main([=] {
						if (weakBox) {
							if (const auto f = weakLoadPage.lock(); f && *f) (*f)(false);
						}
					});
				});
			}

			timelineWrap->resizeToWidth(box->width());
		};

		*loadPageFn = [=](bool reset) {
			if (!weakBox) return;
			if (reset) {
				st->loaded.clear();
			}
			const auto gen = ++st->queryGen;
			const auto offset = int(st->loaded.size());
			ActivityLogStore::Instance().queryPage(
				st->filter,
				offset,
				kPageSize,
				[=](std::vector<ContactActivityRecord> page) {
					if (!weakBox || st->queryGen != gen) {
						return; // Drop stale query response!
					}
					st->hasMore = (int(page.size()) == kPageSize);
					for (auto &r : page) {
						st->loaded.push_back(std::move(r));
					}
					if (const auto f = weakRenderTimeline.lock(); f && *f) (*f)();
				});
		};

		*renderControlsFn = [=] {
			if (!weakBox) return;
			controlsWrap->clear();
			const auto catLabel = [&] {
				switch (st->filter.category) {
				case FilterCategory::OnlineOffline: return Tr(u"Online / Offline"_q, u"أونلاين / أوفلاين"_q);
				case FilterCategory::Typing: return Tr(u"Typing"_q, u"الكتابة"_q);
				case FilterCategory::Profile: return Tr(u"Profile Changes"_q, u"تغييرات الملف الشخصي"_q);
				case FilterCategory::Groups: return Tr(u"Group Activity"_q, u"نشاط المجموعات"_q);
				case FilterCategory::All:
				default: return Tr(u"All Events"_q, u"كل الأحداث"_q);
				}
			}();
			const auto catBtn = controlsWrap->add(
				object_ptr<Ui::SettingsButton>(
					controlsWrap,
					rpl::single(Tr(u"Filter Type: %1 (Click to Switch)"_q, u"نوع الحدث: %1 (انقر للتبديل)"_q).arg(catLabel)),
					st::settingsButtonNoIcon));
			catBtn->setClickedCallback([=] {
				st->filter.category = static_cast<FilterCategory>((int(st->filter.category) + 1) % 5);
				scheduleRenderControls();
				if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true);
			});

			if (multiAccount) {
				const auto accId = st->accountIds[st->accountIdx];
				const auto accText = (accId == 0)
					? Tr(u"All Logged-In Accounts"_q, u"جميع الحسابات المسجّلة"_q)
					: Ayu::UnifiedHub::Manager::Instance().accountDisplayName(static_cast<ID>(accId));
				const auto accBtn = controlsWrap->add(
					object_ptr<Ui::SettingsButton>(
						controlsWrap,
						rpl::single(Tr(u"Account Scope: %1 (Click to Switch)"_q, u"الحساب: %1 (انقر للتبديل)"_q).arg(accText)),
						st::settingsButtonNoIcon));
				accBtn->setClickedCallback([=] {
					st->accountIdx = (st->accountIdx + 1) % int(st->accountIds.size());
					st->filter.accountId = st->accountIds[st->accountIdx];
					scheduleRenderControls();
					if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true);
				});
			}
			controlsWrap->resizeToWidth(box->width());
		};

		searchField->submits(
		) | rpl::on_next([=] {
			st->filter.searchText = searchField->getLastText().trimmed();
			if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true);
		}, box->lifetime());

		ContactsActivityTracker::Instance().eventsAdded(
		) | rpl::on_next([=] {
			if (st->loaded.size() <= kPageSize) {
				if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true);
			}
		}, box->lifetime());

		(*renderControlsFn)();
		(*loadPageFn)(true);

		box->addLeftButton(
			rpl::single(Tr(u"Settings"_q, u"الإعدادات"_q)),
			[=] {
				if (const auto c = weakCtrl.get()) {
					ShowUnifiedToolsSettingsBox(c);
				}
			});
		box->addButton(
			rpl::single(Tr(u"Refresh"_q, u"تحديث"_q)),
			[=] {
				ContactsActivityTracker::Instance().flushNow();
				if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true);
			});
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

void ShowUnifiedToolsSettingsBox(not_null<Window::SessionController*> controller) {
	const auto weakCtrl = base::make_weak(controller);
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Tr(
			u"Unified Intelligence & Activity Settings"_q,
			u"إعدادات الحماية والبحث وسجل النشاط"_q)));
		box->setWidth(st::boxWideWidth);

		const auto v = box->verticalLayout();
		auto intel = UnifiedSettings::Store::Instance().intelligence();
		auto act = UnifiedSettings::Store::Instance().activityLog();

		const auto addToggle = [&](const QString &label, bool initial, Fn<void(bool)> onToggle) {
			const auto btn = v->add(
				object_ptr<Ui::SettingsButton>(v, rpl::single(label), st::settingsButtonNoIcon));
			btn->toggleOn(rpl::single(initial));
			btn->toggledChanges(
			) | rpl::on_next(std::move(onToggle), btn->lifetime());
		};

		v->add(
			object_ptr<Ui::FlatLabel>(
				v,
				Tr(u"Search+ & Intelligence Tools"_q, u"أدوات البحث المتقدم والاستخبارات"_q),
				st::defaultSubsectionTitle),
			QMargins(16, 10, 16, 4));

		addToggle(Tr(u"Enable Search+ (Multi-Query & ID Lookup)"_q, u"تفعيل البحث المتقدم والبحث بالمعرّف"_q),
			intel.searchPlusEnabled, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().intelligence();
				s.searchPlusEnabled = on;
				UnifiedSettings::Store::Instance().setIntelligence(s);
			});
		addToggle(Tr(u"Enable Real-Time Online Members Filter"_q, u"تفعيل فلتر الأونلاين اللحظي"_q),
			intel.onlineFilterEnabled, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().intelligence();
				s.onlineFilterEnabled = on;
				UnifiedSettings::Store::Instance().setIntelligence(s);
			});
		addToggle(Tr(u"Enable Channel Inspector (Invite Cards & Stats)"_q, u"تفعيل محقّق القنوات وروابط الدعوة"_q),
			intel.channelInspectorEnabled, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().intelligence();
				s.channelInspectorEnabled = on;
				UnifiedSettings::Store::Instance().setIntelligence(s);
			});
		addToggle(Tr(u"Enable Contact Self Name (Tap Profile Name)"_q, u"تفعيل الاسم الحقيقي لجهات الاتصال (النقر على الاسم)"_q),
			intel.contactSelfNameEnabled, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().intelligence();
				s.contactSelfNameEnabled = on;
				UnifiedSettings::Store::Instance().setIntelligence(s);
			});
		addToggle(Tr(u"Show Round Video Client Badge (iOS/Android/PC)"_q, u"إظهار شارة جهاز الفيديوهات الدائرية"_q),
			intel.roundVideoClientDetectorEnabled, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().intelligence();
				s.roundVideoClientDetectorEnabled = on;
				UnifiedSettings::Store::Instance().setIntelligence(s);
			});

		v->add(
			object_ptr<Ui::FlatLabel>(
				v,
				Tr(u"Unified Contacts Activity Log (All Accounts)"_q, u"سجل نشاط جهات الاتصال الموحّد (كل الحسابات)"_q),
				st::defaultSubsectionTitle),
			QMargins(16, 12, 16, 4));

		addToggle(Tr(u"Enable Passive Multi-Account Activity Log"_q, u"تفعيل سجل النشاط السلبي متعدد الحسابات"_q),
			act.enabled, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().activityLog();
				s.enabled = on;
				UnifiedSettings::Store::Instance().setActivityLog(s);
			});
		addToggle(Tr(u"Track Online / Offline & Session Duration"_q, u"رصد الاتصال/المغادرة ومدة الأونلاين"_q),
			act.trackOnlineOffline, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().activityLog();
				s.trackOnlineOffline = on;
				UnifiedSettings::Store::Instance().setActivityLog(s);
			});
		addToggle(Tr(u"Track Typing / Recording Activity"_q, u"رصد الكتابة والتسجيل (مع تجميع الضوضاء)"_q),
			act.trackTyping, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().activityLog();
				s.trackTyping = on;
				UnifiedSettings::Store::Instance().setActivityLog(s);
			});
		addToggle(Tr(u"Track Profile Changes (Name / @username / Photo)"_q, u"رصد تغييرات الاسم والمعرّف والصورة"_q),
			act.trackProfileChanges, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().activityLog();
				s.trackProfileChanges = on;
				UnifiedSettings::Store::Instance().setActivityLog(s);
			});
		addToggle(Tr(u"Track Shared Group Messages & Events"_q, u"رصد نشاط المجموعات المشتركة"_q),
			act.trackGroupActivity, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().activityLog();
				s.trackGroupActivity = on;
				UnifiedSettings::Store::Instance().setActivityLog(s);
			});

		const auto retLabel = box->lifetime().make_state<rpl::variable<QString>>(
			Tr(u"Retention: %1 days (Click to cycle 7 / 14 / 30)"_q, u"مدة الاحتفاظ: %1 يوماً (انقر للتبديل 7 / 14 / 30)"_q).arg(act.retentionDays));
		const auto retBtn = v->add(
			object_ptr<Ui::SettingsButton>(
				v,
				retLabel->value(),
				st::settingsButtonNoIcon));
		retBtn->setClickedCallback([=] {
			auto s = UnifiedSettings::Store::Instance().activityLog();
			s.retentionDays = (s.retentionDays == 7) ? 14 : (s.retentionDays == 14) ? 30 : 7;
			UnifiedSettings::Store::Instance().setActivityLog(s);
			ActivityLogStore::Instance().pruneRetention(s.retentionDays, s.maxRows);
			*retLabel = Tr(u"Retention: %1 days (Click to cycle 7 / 14 / 30)"_q, u"مدة الاحتفاظ: %1 يوماً (انقر للتبديل 7 / 14 / 30)"_q).arg(s.retentionDays);
			if (const auto c = weakCtrl.get()) {
				c->showToast(Tr(u"Retention updated to %1 days"_q, u"تم ضبط الاحتفاظ على %1 يوماً"_q).arg(s.retentionDays));
			}
		});

		const auto clearBtn = v->add(
			object_ptr<Ui::SettingsButton>(
				v,
				rpl::single(Tr(u"Clear Entire Activity Log"_q, u"مسح سجل النشاط بالكامل"_q)),
				st::settingsButtonNoIcon));
		clearBtn->setClickedCallback([=] {
			ActivityLogStore::Instance().clearAll([=] {
				if (const auto c = weakCtrl.get()) {
					c->showToast(Tr(u"Activity Log cleared"_q, u"تم مسح سجل النشاط بالكامل"_q));
				}
			});
		});

		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

} // namespace Ayu::ActivityLog

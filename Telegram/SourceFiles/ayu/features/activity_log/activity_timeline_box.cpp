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
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "dialogs/dialogs_row.h"
#include "history/history.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "settings/settings_common.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/userpic_view.h"
#include "ui/widgets/box_content_divider.h"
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
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

#include <QtCore/QDate>
#include <QtCore/QDateTime>
#include <QtCore/QPointer>
#include <QtGui/QMouseEvent>
#include <QtGui/QPen>
#include <algorithm>
#include <unordered_map>

namespace Ayu::ActivityLog {
namespace {

using Ayu::UnifiedI18n::Tr;

constexpr auto kPageSize = 50;

[[nodiscard]] QString IsolateBidi(const QString &s) {
	return QChar(0x2068) + s + QChar(0x2069);
}

[[nodiscard]] UserData *FindUserAcrossAccounts(uint64_t targetUid, ID *outAccountId = nullptr) {
	if (!targetUid || !Core::IsAppLaunched() || !Core::App().domain().started()) {
		return nullptr;
	}
	for (const auto &acc : Core::App().domain().orderedAccounts()) {
		if (const auto s = acc->maybeSession()) {
			if (const auto u = s->data().userLoaded(UserId(targetUid))) {
				if (outAccountId) {
					*outAccountId = static_cast<ID>(s->userId().bare);
				}
				return u;
			}
		}
	}
	return nullptr;
}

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
		Fn<void()> onClick,
		Fn<void()> onIgnore = nullptr)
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
	, _onClick(std::move(onClick))
	, _onIgnore(std::move(onIgnore)) {
		setCursor(style::cur_pointer);
		setMouseTracking(true);
		resize(width(), 62);
	}

protected:
	int resizeGetHeight(int newWidth) override {
		return 62;
	}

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
			const auto pillTxt = st::dialogsDateFont->elided(IsolateBidi(_accountName), 90);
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
			IsolateBidi(_displayName),
			std::max(0, nameRight - textLeft));
		p.drawText(
			QRect(textLeft, 9, std::max(0, nameRight - textLeft), 20),
			Qt::AlignLeft | Qt::AlignVCenter,
			elidedName);

		auto descRight = rightEdge;
		if (_onIgnore) {
			const auto igLbl = Tr(u"Ignore"_q, u"تجاهل"_q);
			p.setFont(st::dialogsDateFont);
			const auto igW = st::dialogsDateFont->width(igLbl) + 12;
			_ignoreRect = QRect(rightEdge - igW, 33, igW, 18);
			const auto red = QColor(0xEF, 0x44, 0x44);
			p.setPen(Qt::NoPen);
			p.setBrush(_hoverIgnore
				? red
				: QColor(red.red(), red.green(), red.blue(), _hovered ? 38 : 22));
			p.drawRoundedRect(_ignoreRect, 5, 5);
			p.setPen(_hoverIgnore ? Qt::white : red);
			p.drawText(_ignoreRect, Qt::AlignCenter, igLbl);
			descRight = _ignoreRect.left() - 6;
		} else {
			_ignoreRect = QRect();
		}

		p.setFont(st::dialogsTextFont);
		p.setPen(_eventColor);
		const auto elidedDesc = st::dialogsTextFont->elided(
			_description,
			std::max(0, descRight - textLeft));
		p.drawText(
			QRect(textLeft, 32, std::max(0, descRight - textLeft), 20),
			Qt::AlignLeft | Qt::AlignVCenter,
			elidedDesc);

		p.fillRect(textLeft, height() - 1, std::max(0, width() - textLeft - 12), 1, st::windowBgOver);
	}

	void enterEventHook(QEnterEvent *) override {
		_hovered = true;
		update();
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto overIg = _onIgnore && _ignoreRect.contains(e->pos());
		if (_hoverIgnore != overIg) {
			_hoverIgnore = overIg;
			setToolTip(overIg
				? Tr(u"Ignore this contact (stop tracking & hide from timeline)"_q,
					 u"تجاهل جهة الاتصال هذه (إيقاف التتبع وإخفاء نشاطها)"_q)
				: QString());
			update();
		}
	}

	void leaveEventHook(QEvent *) override {
		_hovered = false;
		_hoverIgnore = false;
		setToolTip(QString());
		update();
	}

	void mouseReleaseEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton || !rect().contains(e->pos())) {
			return;
		}
		if (_onIgnore && _ignoreRect.contains(e->pos())) {
			_onIgnore();
			return;
		}
		if (_onClick) {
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
	bool _hoverIgnore = false;
	QRect _ignoreRect;
	Fn<void()> _onClick;
	Fn<void()> _onIgnore;
};

// Sleek 56px Contact Card inside Ignored Contacts Manager
class ContactExcludeCard final : public Ui::RpWidget {
public:
	ContactExcludeCard(
		QWidget *parent,
		uint64_t userId,
		ID ownerAccountId,
		QString name,
		QString subtitle,
		bool isIgnored,
		Fn<void()> onToggle,
		Fn<void()> onPurge = nullptr)
	: RpWidget(parent)
	, _userId(userId)
	, _ownerAccountId(ownerAccountId)
	, _name(std::move(name))
	, _subtitle(std::move(subtitle))
	, _isIgnored(isIgnored)
	, _onToggle(std::move(onToggle))
	, _onPurge(std::move(onPurge)) {
		setMouseTracking(true);
		resize(width(), 56);
	}

protected:
	int resizeGetHeight(int newWidth) override {
		return 56;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto card = rect().adjusted(16, 3, -16, -3);
		p.setPen(QPen(_hovered ? st::windowBgActive->c : st::windowBgOver->c, 1.0));
		p.setBrush(_hovered ? st::windowBgOver : st::windowBg);
		p.drawRoundedRect(card, 10, 10);

		const auto avSize = 36;
		const auto avX = card.left() + 10;
		const auto avY = card.top() + (card.height() - avSize) / 2;

		UserData *liveUser = nullptr;
		if (_ownerAccountId) {
			if (const auto s = Ayu::UnifiedHub::Manager::Instance().resolveSession(_ownerAccountId)) {
				liveUser = s->data().userLoaded(UserId(_userId));
			}
		}
		if (!liveUser) {
			liveUser = FindUserAcrossAccounts(_userId);
		}
		if (liveUser) {
			liveUser->paintUserpicLeft(p, _userpic, avX, avY, width(), avSize);
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(_isIgnored ? QColor(0xEF, 0x44, 0x44) : st::windowBgActive->c);
			p.drawEllipse(avX, avY, avSize, avSize);
			p.setPen(Qt::white);
			p.setFont(st::semiboldFont);
			p.drawText(QRect(avX, avY, avSize, avSize), Qt::AlignCenter, _name.left(1).toUpper());
		}

		const auto left = avX + avSize + 10;
		auto right = card.right() - 10;
		p.setFont(st::dialogsDateFont);

		if (_isIgnored && _onPurge) {
			const auto pLbl = Tr(u"Purge"_q, u"حذف"_q);
			const auto pW = st::dialogsDateFont->width(pLbl) + 14;
			_purgeRect = QRect(right - pW, card.top() + (card.height() - 22) / 2, pW, 22);
			const auto red = QColor(0xEF, 0x44, 0x44);
			p.setPen(Qt::NoPen);
			p.setBrush(_hoverPurge ? red : QColor(red.red(), red.green(), red.blue(), 30));
			p.drawRoundedRect(_purgeRect, 7, 7);
			p.setPen(_hoverPurge ? Qt::white : red);
			p.drawText(_purgeRect, Qt::AlignCenter, pLbl);
			right = _purgeRect.left() - 6;
		} else {
			_purgeRect = QRect();
		}

		const auto actLbl = _isIgnored
			? Tr(u"Unignore"_q, u"إلغاء التجاهل"_q)
			: Tr(u"+ Ignore"_q, u"+ تجاهل"_q);
		const auto actCol = _isIgnored
			? QColor(0x22, 0xC5, 0x5E)
			: QColor(0xEF, 0x44, 0x44);
		const auto actW = st::dialogsDateFont->width(actLbl) + 14;
		_actionRect = QRect(right - actW, card.top() + (card.height() - 22) / 2, actW, 22);
		p.setPen(Qt::NoPen);
		p.setBrush(_hoverAction ? actCol : QColor(actCol.red(), actCol.green(), actCol.blue(), 32));
		p.drawRoundedRect(_actionRect, 7, 7);
		p.setPen(_hoverAction ? Qt::white : actCol);
		p.drawText(_actionRect, Qt::AlignCenter, actLbl);
		right = _actionRect.left() - 8;

		const auto avail = std::max(0, right - left);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(left, card.top() + 7, avail, 19),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(IsolateBidi(_name), avail));

		p.setFont(st::dialogsDateFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(left, card.top() + 27, avail, 17),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(_subtitle, avail));
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto pos = e->pos();
		const auto hc = rect().adjusted(16, 3, -16, -3).contains(pos);
		const auto ha = _actionRect.contains(pos);
		const auto hp = !_purgeRect.isEmpty() && _purgeRect.contains(pos);
		if (hc != _hovered || ha != _hoverAction || hp != _hoverPurge) {
			_hovered = hc;
			_hoverAction = ha;
			_hoverPurge = hp;
			setCursor((ha || hp) ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *) override {
		if (_hovered || _hoverAction || _hoverPurge) {
			_hovered = _hoverAction = _hoverPurge = false;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) return;
		if (!_purgeRect.isEmpty() && _purgeRect.contains(e->pos())) {
			if (_onPurge) _onPurge();
			return;
		}
		if (_actionRect.contains(e->pos())) {
			if (_onToggle) _onToggle();
		}
	}

private:
	uint64_t _userId = 0;
	ID _ownerAccountId = 0;
	QString _name;
	QString _subtitle;
	bool _isIgnored = false;
	Fn<void()> _onToggle;
	Fn<void()> _onPurge;
	mutable Ui::PeerUserpicView _userpic;
	QRect _actionRect;
	QRect _purgeRect;
	bool _hovered = false;
	bool _hoverAction = false;
	bool _hoverPurge = false;
};

} // namespace

void ShowIgnoredContactsBox(not_null<Window::SessionController*> controller) {
	const auto weakCtrl = base::make_weak(controller);

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Tr(
			u"Ignored Contacts (Activity Timeline)"_q,
			u"جهات الاتصال المُتجاهلة (سجل النشاط)"_q)));
		box->setWidth(st::boxWideWidth);

		const auto weakBox = QPointer<Ui::GenericBox>(box.get());

		auto pinnedTop = object_ptr<Ui::VerticalLayout>(box);
		const auto searchField = pinnedTop->add(
			object_ptr<Ui::InputField>(
				pinnedTop,
				st::defaultInputField,
				rpl::single(Tr(
					u"Search contacts by name, @username, or ID..."_q,
					u"ابحث عن جهة اتصال بالاسم أو @username أو ID..."_q)),
				QString()),
			QMargins(16, 8, 16, 8));
		const auto weakSearch = QPointer<Ui::InputField>(searchField);
		pinnedTop->add(object_ptr<Ui::BoxContentDivider>(pinnedTop, 6));
		box->setPinnedToTopContent(std::move(pinnedTop));

		const auto listWrap = box->verticalLayout()->add(
			object_ptr<Ui::VerticalLayout>(box));
		const auto weakList = QPointer<Ui::VerticalLayout>(listWrap);

		const auto rebuildPending = std::make_shared<bool>(false);
		const auto rebuildFn = std::make_shared<Fn<void()>>();
		const auto weakRebuild = std::weak_ptr<Fn<void()>>(rebuildFn);
		box->lifetime().add([rebuildFn] { *rebuildFn = nullptr; });

		const auto scheduleRebuild = [=] {
			if (!weakBox || *rebuildPending) return;
			*rebuildPending = true;
			crl::on_main([=] {
				if (!weakBox) return;
				*rebuildPending = false;
				if (const auto fn = weakRebuild.lock(); fn && *fn) {
					(*fn)();
				}
			});
		};

		*rebuildFn = [=] {
			if (!weakBox || !weakList || !weakSearch) return;
			const auto wrap = weakList.data();
			wrap->clear();

			const auto qRaw = weakSearch->getLastText().trimmed();
			const auto q = qRaw.toLower();
			const auto actCfg = UnifiedSettings::Store::Instance().activityLog();
			const auto &excluded = actCfg.excludedUsers;

			// ---- Section 1: Currently Ignored Contacts ----
			wrap->add(
				object_ptr<Ui::FlatLabel>(
					wrap,
					Tr(u"Ignored Contacts (%1) — Hidden & Not Tracked"_q,
					   u"جهات الاتصال المُتجاهلة (%1) — مخفية ولا يتم تتبعها"_q)
						.arg(int(excluded.size())),
					st::defaultSubsectionTitle),
				QMargins(16, 10, 16, 6));

			if (excluded.empty()) {
				wrap->add(
					object_ptr<Ui::FlatLabel>(
						wrap,
						Tr(u"No contacts are ignored yet. Select any contact below to hide & stop tracking their activity."_q,
						   u"لم يتم تجاهل أي جهة اتصال بعد. اختر أي جهة اتصال أدناه لإيقاف تتبعها وإخفاء نشاطها."_q),
						st::boxLabel),
					QMargins(16, 4, 16, 8));
			} else {
				struct ExItem {
					uint64_t uid = 0;
					ID ownerAcc = 0;
					QString name;
					QString sub;
				};
				std::vector<ExItem> exItems;
				exItems.reserve(excluded.size());
				for (const auto uid : excluded) {
					ID ownerAcc = 0;
					const auto u = FindUserAcrossAccounts(uid, &ownerAcc);
					const auto name = u ? u->name() : u"User #%1"_q.arg(uid);
					const auto sub = (u && !u->username().isEmpty())
						? u"@%1 · ID %2"_q.arg(u->username()).arg(uid)
						: u"ID %1"_q.arg(uid);
					if (!q.isEmpty()
						&& !name.toLower().contains(q)
						&& !sub.toLower().contains(q)) {
						continue;
					}
					exItems.push_back(ExItem{ uid, ownerAcc, name, sub });
				}
				std::sort(exItems.begin(), exItems.end(), [](const ExItem &a, const ExItem &b) {
					return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
				});
				for (const auto &item : exItems) {
					const auto uid = item.uid;
					const auto nameCopy = item.name;
					wrap->add(object_ptr<ContactExcludeCard>(
						wrap,
						uid,
						item.ownerAcc,
						item.name,
						item.sub,
						true,
						[=] {
							auto s = UnifiedSettings::Store::Instance().activityLog();
							s.excludedUsers.erase(uid);
							UnifiedSettings::Store::Instance().setActivityLog(s);
							if (const auto c = weakCtrl.get()) {
								c->showToast(Tr(
									u"Resumed tracking %1"_q,
									u"تم استئناف تتبع %1"_q).arg(nameCopy));
							}
							scheduleRebuild();
						},
						[=] {
							ActivityLogStore::Instance().deleteEventsForUser(uid, [=] {
								if (const auto c = weakCtrl.get()) {
									c->showToast(Tr(
										u"Purged saved activity history for %1"_q,
										u"تم حذف السجل السابق لـ %1"_q).arg(nameCopy));
								}
							});
						}));
				}
			}

			wrap->add(object_ptr<Ui::BoxContentDivider>(wrap, 6));

			// ---- Section 2: Pick Contacts Across All Accounts to Ignore ----
			wrap->add(
				object_ptr<Ui::FlatLabel>(
					wrap,
					Tr(u"Select Contacts to Ignore (All Accounts)"_q,
					   u"اختر جهات اتصال لتجاهل نشاطها (جميع الحسابات)"_q),
					st::defaultSubsectionTitle),
				QMargins(16, 10, 16, 6));

			// Direct numeric ID option if user typed a numeric ID not yet ignored
			auto okNum = false;
			const auto typedUid = qRaw.toULongLong(&okNum);
			if (okNum && typedUid >= 1000 && excluded.find(typedUid) == excluded.end()) {
				ID foundAcc = 0;
				const auto foundU = FindUserAcrossAccounts(typedUid, &foundAcc);
				const auto disp = foundU ? foundU->name() : u"User #%1"_q.arg(typedUid);
				wrap->add(object_ptr<ContactExcludeCard>(
					wrap,
					typedUid,
					foundAcc,
					disp,
					Tr(u"Direct ID %1"_q, u"معرّف مباشر %1"_q).arg(typedUid),
					false,
					[=] {
						auto s = UnifiedSettings::Store::Instance().activityLog();
						s.excludedUsers.insert(typedUid);
						UnifiedSettings::Store::Instance().setActivityLog(s);
						if (const auto c = weakCtrl.get()) {
							c->showToast(Tr(
								u"Ignored %1 — hidden from Activity Timeline"_q,
								u"تم تجاهل %1 وإخفاؤه من سجل النشاط"_q).arg(disp));
						}
						scheduleRebuild();
					}));
			}

			struct CandItem {
				uint64_t uid = 0;
				ID ownerAcc = 0;
				QString name;
				QString sub;
				bool isContact = false;
			};
			std::unordered_map<uint64_t, CandItem> candById;
			if (Core::IsAppLaunched() && Core::App().domain().started()) {
				for (const auto &acc : Core::App().domain().orderedAccounts()) {
					const auto s = acc->maybeSession();
					if (!s) continue;
					const auto accId = static_cast<ID>(s->userId().bare);

					const auto collectIndexed = [&](const Dialogs::IndexedList *idxList, bool contactFlag) {
						if (!idxList) return;
						auto scanned = 0;
						for (const auto &row : idxList->all()) {
							if (++scanned > 600) break;
							const auto h = row->history();
							const auto u = (h && h->peer) ? h->peer->asUser() : nullptr;
							if (!u || u->isSelf() || u->isBot() || u->isInaccessible() || u->isSupport()) {
								continue;
							}
							const auto uid = peerToUser(u->id).bare;
							if (excluded.find(uid) != excluded.end()) continue;
							if (okNum && uid == typedUid) continue;
							if (candById.find(uid) != candById.end()) continue;
							const auto name = u->name();
							const auto sub = u->username().isEmpty()
								? u"ID %1"_q.arg(uid)
								: u"@%1 · ID %2"_q.arg(u->username()).arg(uid);
							if (!q.isEmpty()
								&& !name.toLower().contains(q)
								&& !sub.toLower().contains(q)) {
								continue;
							}
							candById.emplace(uid, CandItem{ uid, accId, name, sub, contactFlag || u->isContact() });
						}
					};
					collectIndexed(s->data().contactsList(), true);
					collectIndexed(s->data().chatsList()->indexed(), false);
				}
			}

			std::vector<CandItem> cands;
			cands.reserve(candById.size());
			for (auto &[uid, item] : candById) {
				cands.push_back(std::move(item));
			}
			std::sort(cands.begin(), cands.end(), [](const CandItem &a, const CandItem &b) {
				if (a.isContact != b.isContact) return a.isContact > b.isContact;
				return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
			});

			if (cands.empty()) {
				wrap->add(
					object_ptr<Ui::FlatLabel>(
						wrap,
						Tr(u"No matching contacts found. You can also paste any numeric User ID above."_q,
						   u"لا توجد جهات اتصال مطابقة. يمكنك أيضاً إدخال رقم ID مباشرة أعلاه."_q),
						st::boxLabel),
					QMargins(16, 4, 16, 12));
			} else {
				const auto limit = std::min<std::size_t>(50, cands.size());
				for (std::size_t i = 0; i < limit; ++i) {
					const auto &cItem = cands[i];
					const auto uid = cItem.uid;
					const auto nameCopy = cItem.name;
					wrap->add(object_ptr<ContactExcludeCard>(
						wrap,
						uid,
						cItem.ownerAcc,
						cItem.name,
						cItem.sub,
						false,
						[=] {
							auto s = UnifiedSettings::Store::Instance().activityLog();
							s.excludedUsers.insert(uid);
							UnifiedSettings::Store::Instance().setActivityLog(s);
							if (const auto c = weakCtrl.get()) {
								c->showToast(Tr(
									u"Ignored %1 — hidden from Activity Timeline"_q,
									u"تم تجاهل %1 وإخفاؤه من سجل النشاط"_q).arg(nameCopy));
							}
							scheduleRebuild();
						}));
				}
			}

			wrap->resizeToWidth(weakBox->width());
		};

		searchField->changes(
		) | rpl::on_next([=] {
			scheduleRebuild();
		}, box->lifetime());

		UnifiedSettings::Store::Instance().changes(
		) | rpl::on_next([=] {
			scheduleRebuild();
		}, box->lifetime());

		(*rebuildFn)();
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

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

				const auto targetUidCopy = rec.targetUserId;
				const auto dispNameShort = user ? user->name() : u"User #%1"_q.arg(rec.targetUserId);
				Fn<void()> onIgnoreCb;
				if (filterTargetUserId == 0 && targetUidCopy > 0) {
					onIgnoreCb = [=] {
						auto s = UnifiedSettings::Store::Instance().activityLog();
						s.excludedUsers.insert(targetUidCopy);
						UnifiedSettings::Store::Instance().setActivityLog(s);
						if (const auto c = weakCtrl.get()) {
							c->showToast(Tr(
								u"Ignored %1 — hidden from Activity Timeline"_q,
								u"تم تجاهل %1 وإخفاؤه من سجل النشاط"_q).arg(dispNameShort));
						}
					};
				}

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
					},
					std::move(onIgnoreCb)));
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
			// Always hide ignored contacts from the unified timeline
			if (filterTargetUserId == 0) {
				st->filter.excludedUsers = UnifiedSettings::Store::Instance().activityLog().excludedUsers;
			} else {
				st->filter.excludedUsers.clear();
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
			const auto catBtn = Settings::AddButtonWithIcon(
				controlsWrap,
				rpl::single(Tr(u"Filter Type: %1"_q, u"نوع الحدث: %1"_q).arg(catLabel)),
				st::settingsButton,
				{ &st::menuIconStats });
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
				const auto accBtn = Settings::AddButtonWithIcon(
					controlsWrap,
					rpl::single(Tr(u"Account: %1"_q, u"الحساب: %1"_q).arg(accText)),
					st::settingsButton,
					{ &st::menuIconProfile });
				accBtn->setClickedCallback([=] {
					st->accountIdx = (st->accountIdx + 1) % int(st->accountIds.size());
					st->filter.accountId = st->accountIds[st->accountIdx];
					scheduleRenderControls();
					if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true);
				});
			}

			const auto actCfg = UnifiedSettings::Store::Instance().activityLog();
			if (filterTargetUserId > 0) {
				const auto isIgnored = (actCfg.excludedUsers.find(filterTargetUserId)
					!= actCfg.excludedUsers.end());
				const auto toggleSelfBtn = Settings::AddButtonWithIcon(
					controlsWrap,
					rpl::single(isIgnored
						? Tr(u"Ignored — Tap to Resume Tracking"_q, u"مُتجاهل — انقر لاستئناف التتبع"_q)
						: Tr(u"Ignore This Contact in Timeline"_q, u"تجاهل جهة الاتصال هذه في السجل"_q)),
					st::settingsButton,
					{ isIgnored ? &st::menuIconRestore : &st::menuIconBlock });
				toggleSelfBtn->setClickedCallback([=] {
					auto s = UnifiedSettings::Store::Instance().activityLog();
					if (isIgnored) {
						s.excludedUsers.erase(filterTargetUserId);
					} else {
						s.excludedUsers.insert(filterTargetUserId);
					}
					UnifiedSettings::Store::Instance().setActivityLog(s);
					if (const auto c = weakCtrl.get()) {
						c->showToast(isIgnored
							? Tr(u"Resumed tracking this contact"_q, u"تم استئناف تتبع جهة الاتصال"_q)
							: Tr(u"Ignored contact — hidden from Activity Timeline"_q, u"تم تجاهل جهة الاتصال وإخفاء نشاطها"_q));
					}
					scheduleRenderControls();
				});
			} else {
				const auto ignoredCnt = int(actCfg.excludedUsers.size());
				const auto igBtn = Settings::AddButtonWithIcon(
					controlsWrap,
					rpl::single(Tr(u"Ignored Contacts (%1)"_q, u"جهات الاتصال المُتجاهلة (%1)"_q).arg(ignoredCnt)),
					st::settingsButton,
					{ &st::menuIconBlock });
				igBtn->setClickedCallback([=] {
					if (const auto c = weakCtrl.get()) {
						ShowIgnoredContactsBox(c);
					}
				});
			}
			controlsWrap->add(object_ptr<Ui::BoxContentDivider>(controlsWrap, 6));
			controlsWrap->resizeToWidth(box->width());
		};

		UnifiedSettings::Store::Instance().changes(
		) | rpl::on_next([=] {
			scheduleRenderControls();
			if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true);
		}, box->lifetime());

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
		auto vh = UnifiedSettings::Store::Instance().visualAndHub();

		const auto addToggle = [=](
				const QString &label,
				bool initial,
				const style::icon *icon,
				Fn<void(bool)> onToggle) {
			const auto btn = Settings::AddButtonWithIcon(
				v,
				rpl::single(label),
				st::settingsButton,
				{ icon });
			btn->toggleOn(rpl::single(initial));
			btn->toggledChanges(
			) | rpl::on_next(std::move(onToggle), btn->lifetime());
		};

		v->add(
			object_ptr<Ui::FlatLabel>(
				v,
				Tr(u"Unified Hub & Avatar Activity Ring"_q, u"حلقة نشاط الصور ومبدّل حسابات Unified Hub"_q),
				st::defaultSubsectionTitle),
			QMargins(16, 10, 16, 4));

		addToggle(
			Tr(u"Avatar Activity & Offline Ring"_q, u"حلقة حالة النشاط والأوفلاين حول الصور"_q),
			vh.avatarRecencyRingEnabled,
			&st::menuIconPalette,
			[=](bool on) {
				auto s = UnifiedSettings::Store::Instance().visualAndHub();
				s.avatarRecencyRingEnabled = on;
				UnifiedSettings::Store::Instance().setVisualAndHub(s);
			});
		addToggle(
			Tr(u"Smooth Recency Color Gradient"_q, u"تدرّج لوني سلس حسب مدة الأوفلاين"_q),
			vh.avatarRecencyRingSmoothGradient,
			&st::menuIconCustomize,
			[=](bool on) {
				auto s = UnifiedSettings::Store::Instance().visualAndHub();
				s.avatarRecencyRingSmoothGradient = on;
				UnifiedSettings::Store::Instance().setVisualAndHub(s);
			});
		addToggle(
			Tr(u"Show Muted Ring for Hidden Status"_q, u"إظهار حلقة رمادية خافتة للظهور المخفي"_q),
			vh.avatarRecencyRingShowHidden,
			&st::menuIconStealth,
			[=](bool on) {
				auto s = UnifiedSettings::Store::Instance().visualAndHub();
				s.avatarRecencyRingShowHidden = on;
				UnifiedSettings::Store::Instance().setVisualAndHub(s);
			});
		addToggle(
			Tr(u"In-Chat Account Switcher (Unified Hub)"_q, u"مبدّل الحساب الفوري داخل محادثات Unified Hub"_q),
			vh.unifiedInChatAccountSwitcherEnabled,
			&st::menuIconProfile,
			[=](bool on) {
				auto s = UnifiedSettings::Store::Instance().visualAndHub();
				s.unifiedInChatAccountSwitcherEnabled = on;
				UnifiedSettings::Store::Instance().setVisualAndHub(s);
			});
		addToggle(
			Tr(u"Sort Unified Hub Chats Newest First"_q, u"ترتيب محادثات Unified Hub من الأحدث للأقدم"_q),
			vh.unifiedHubSortNewestFirst,
			&st::menuIconSchedule,
			[=](bool on) {
				auto s = UnifiedSettings::Store::Instance().visualAndHub();
				s.unifiedHubSortNewestFirst = on;
				UnifiedSettings::Store::Instance().setVisualAndHub(s);
			});

		v->add(object_ptr<Ui::BoxContentDivider>(v, 6));
		v->add(
			object_ptr<Ui::FlatLabel>(
				v,
				Tr(u"Search+ & Intelligence Tools"_q, u"أدوات البحث المتقدم والاستخبارات"_q),
				st::defaultSubsectionTitle),
			QMargins(16, 10, 16, 4));

		addToggle(Tr(u"Search+ (Multi-Query & ID Lookup)"_q, u"البحث المتقدم والبحث بالمعرّف"_q),
			intel.searchPlusEnabled, &st::menuIconSearch, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().intelligence();
				s.searchPlusEnabled = on;
				UnifiedSettings::Store::Instance().setIntelligence(s);
			});
		addToggle(Tr(u"Real-Time Online Members Filter"_q, u"فلتر الأونلاين اللحظي"_q),
			intel.onlineFilterEnabled, &st::menuIconGroups, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().intelligence();
				s.onlineFilterEnabled = on;
				UnifiedSettings::Store::Instance().setIntelligence(s);
			});
		addToggle(Tr(u"Channel Inspector (Invite Cards)"_q, u"محقّق القنوات وروابط الدعوة"_q),
			intel.channelInspectorEnabled, &st::menuIconStats, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().intelligence();
				s.channelInspectorEnabled = on;
				UnifiedSettings::Store::Instance().setIntelligence(s);
			});
		addToggle(Tr(u"Contact Self Name (Tap Profile)"_q, u"الاسم الحقيقي لجهات الاتصال"_q),
			intel.contactSelfNameEnabled, &st::menuIconInfo, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().intelligence();
				s.contactSelfNameEnabled = on;
				UnifiedSettings::Store::Instance().setIntelligence(s);
			});
		addToggle(Tr(u"Round Video Client Badge"_q, u"شارة جهاز الفيديوهات الدائرية"_q),
			intel.roundVideoClientDetectorEnabled, &st::menuIconStoriesPosted, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().intelligence();
				s.roundVideoClientDetectorEnabled = on;
				UnifiedSettings::Store::Instance().setIntelligence(s);
			});

		v->add(object_ptr<Ui::BoxContentDivider>(v, 6));
		v->add(
			object_ptr<Ui::FlatLabel>(
				v,
				Tr(u"Unified Contacts Activity Log"_q, u"سجل نشاط جهات الاتصال الموحّد"_q),
				st::defaultSubsectionTitle),
			QMargins(16, 10, 16, 4));

		addToggle(Tr(u"Passive Multi-Account Activity Log"_q, u"سجل النشاط السلبي متعدد الحسابات"_q),
			act.enabled, &st::menuIconSchedule, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().activityLog();
				s.enabled = on;
				UnifiedSettings::Store::Instance().setActivityLog(s);
			});
		addToggle(Tr(u"Online / Offline & Duration"_q, u"الاتصال/المغادرة ومدة الأونلاين"_q),
			act.trackOnlineOffline, &st::menuIconStats, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().activityLog();
				s.trackOnlineOffline = on;
				UnifiedSettings::Store::Instance().setActivityLog(s);
			});
		addToggle(Tr(u"Typing / Recording Activity"_q, u"رصد الكتابة والتسجيل"_q),
			act.trackTyping, &st::menuIconEdit, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().activityLog();
				s.trackTyping = on;
				UnifiedSettings::Store::Instance().setActivityLog(s);
			});
		addToggle(Tr(u"Profile Changes (Name / Photo)"_q, u"تغييرات الاسم والمعرّف والصورة"_q),
			act.trackProfileChanges, &st::menuIconProfile, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().activityLog();
				s.trackProfileChanges = on;
				UnifiedSettings::Store::Instance().setActivityLog(s);
			});
		addToggle(Tr(u"Shared Group Activity"_q, u"نشاط المجموعات المشتركة"_q),
			act.trackGroupActivity, &st::menuIconGroups, [=](bool on) {
				auto s = UnifiedSettings::Store::Instance().activityLog();
				s.trackGroupActivity = on;
				UnifiedSettings::Store::Instance().setActivityLog(s);
			});

		v->add(object_ptr<Ui::BoxContentDivider>(v, 6));
		const auto ignoredBtn = Settings::AddButtonWithIcon(
			v,
			rpl::single(Tr(u"Manage Ignored Contacts (%1)"_q, u"إدارة جهات الاتصال المُتجاهلة (%1)"_q)
				.arg(int(act.excludedUsers.size()))),
			st::settingsButton,
			{ &st::menuIconBlock });
		ignoredBtn->setClickedCallback([=] {
			if (const auto c = weakCtrl.get()) {
				ShowIgnoredContactsBox(c);
			}
		});

		const auto retLabel = box->lifetime().make_state<rpl::variable<QString>>(
			Tr(u"Retention: %1 days (7 / 14 / 30)"_q, u"مدة الاحتفاظ: %1 يوماً (7 / 14 / 30)"_q).arg(act.retentionDays));
		const auto retBtn = Settings::AddButtonWithIcon(
			v,
			retLabel->value(),
			st::settingsButton,
			{ &st::menuIconSchedule });
		retBtn->setClickedCallback([=] {
			auto s = UnifiedSettings::Store::Instance().activityLog();
			s.retentionDays = (s.retentionDays == 7) ? 14 : (s.retentionDays == 14) ? 30 : 7;
			UnifiedSettings::Store::Instance().setActivityLog(s);
			ActivityLogStore::Instance().pruneRetention(s.retentionDays, s.maxRows);
			*retLabel = Tr(u"Retention: %1 days (7 / 14 / 30)"_q, u"مدة الاحتفاظ: %1 يوماً (7 / 14 / 30)"_q).arg(s.retentionDays);
			if (const auto c = weakCtrl.get()) {
				c->showToast(Tr(u"Retention updated to %1 days"_q, u"تم ضبط الاحتفاظ على %1 يوماً"_q).arg(s.retentionDays));
			}
		});

		const auto clearBtn = Settings::AddButtonWithIcon(
			v,
			rpl::single(Tr(u"Clear Entire Activity Log"_q, u"مسح سجل النشاط بالكامل"_q)),
			st::settingsButton,
			{ &st::menuIconDelete });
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

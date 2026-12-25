// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/power_tools/power_tools_boxes.h"

#include "ayu/ayu_settings.h"
#include "ayu/data/ayu_database.h"
#include "ayu/features/account_health/protection_manager.h"
#include "ayu/features/account_health/spambot_appeal_manager.h"
#include "ayu/features/account_health/spambot_checker.h"
#include "ayu/features/bulk_send/bulk_send_manager.h"
#include "ayu/features/unified_hub/unified_hub_manager.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "base/unixtime.h"
#include "core/application.h"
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
#include "ui/layers/generic_box.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/painter.h"
#include "ui/userpic_view.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_dialogs.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtCore/QDateTime>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtGui/QMouseEvent>
#include <QtGui/QPen>
#include <algorithm>

namespace Ayu::PowerTools {
namespace {

using Ayu::AccountHealth::SpamBotChecker;
using Ayu::AccountHealth::SpamStatus;

struct StatusStyle {
	QString pill;
	QColor color;
};

[[nodiscard]] StatusStyle StyleForSpamStatus(SpamStatus status) {
	switch (status) {
	case SpamStatus::Clean:
		return { u"Free (No Limits)"_q, QColor(0x22, 0xC5, 0x5E) };
	case SpamStatus::LimitedTemp:
		return { u"Temp Limited"_q, QColor(0xF5, 0x9E, 0x0B) };
	case SpamStatus::LimitedPermanent:
		return { u"Restricted"_q, QColor(0xEF, 0x44, 0x44) };
	case SpamStatus::Checking:
		return { u"Checking..."_q, QColor(0x3B, 0x82, 0xF6) };
	case SpamStatus::Error:
		return { u"Check Error"_q, QColor(0xEF, 0x44, 0x44) };
	case SpamStatus::Unknown:
	default:
		return { u"Not Checked"_q, QColor(0x64, 0x74, 0x8B) };
	}
}

[[nodiscard]] QString FormatCheckedAgo(int checkedAt) {
	if (!checkedAt) {
		return u"Never checked"_q;
	}
	const auto diff = std::max(0, base::unixtime::now() - checkedAt);
	if (diff < 60) {
		return u"Checked just now"_q;
	}
	if (diff < 3600) {
		return u"Checked %1m ago"_q.arg(diff / 60);
	}
	if (diff < 86400) {
		return u"Checked %1h ago"_q.arg(diff / 3600);
	}
	const auto dt = base::unixtime::parse(checkedAt);
	return u"Checked %1"_q.arg(dt.toString(u"dd MMM HH:mm"_q));
}

struct AccountTelemetry {
	uint64 userId = 0;
	QString name;
	QString username;
	QColor accent;
	QString modeLabel;
	QColor modeColor;
	int privateUnread = 0;
	int totalUnread = 0;
	int bulkSentToday = 0;
	bool peerFlood = false;
	Ayu::AccountHealth::HealthInfo health;
};

[[nodiscard]] AccountTelemetry CollectAccountTelemetry(
		not_null<Main::Session*> session) {
	const auto uid = session->userId().bare;
	const auto id = static_cast<ID>(uid);
	auto &hub = Ayu::UnifiedHub::Manager::Instance();
	auto &bulk = Ayu::BulkSend::Manager::Instance();

	auto privateUnread = 0;
	auto totalUnread = 0;
	const auto &rows = session->data().chatsList()->indexed()->all();
	for (const auto &row : rows) {
		const auto history = row->history();
		if (!history || !history->peer) {
			continue;
		}
		const auto u = std::max(0, history->unreadCount());
		totalUnread += u;
		if (history->peer->isUser() && !history->peer->isBot()) {
			privateUnread += u;
		}
	}

	const auto stayActive = AyuSettings::stayOnline(session).isEffectiveActive();
	const auto ghostActive = AyuSettings::ghost(session).isGhostModeActive();

	AccountTelemetry t;
	t.userId = uid;
	t.name = hub.accountDisplayName(id);
	const auto uname = session->user()->username();
	t.username = uname.isEmpty() ? u"ID %1"_q.arg(uid) : (u"@"_q + uname);
	t.accent = hub.accountAccentColor(id);
	if (stayActive) {
		t.modeLabel = u"Stay Online"_q;
		t.modeColor = QColor(0x22, 0xC5, 0x5E);
	} else if (ghostActive) {
		t.modeLabel = u"Ghost"_q;
		t.modeColor = QColor(0x8B, 0x5C, 0xF6);
	} else {
		t.modeLabel = u"Normal"_q;
		t.modeColor = QColor(0x64, 0x74, 0x8B);
	}
	t.privateUnread = privateUnread;
	t.totalUnread = totalUnread;
	t.bulkSentToday = Ayu::AccountHealth::ProtectionManager::Instance()
		.coldDmsLast24h(uid);
	t.peerFlood = bulk.hadPeerFlood(uid)
		|| Ayu::AccountHealth::ProtectionManager::Instance().hasPeerFloodFlag(uid);
	t.health = SpamBotChecker::Instance().healthFor(uid);
	return t;
}

class HealthSummaryHeader final : public Ui::RpWidget {
public:
	HealthSummaryHeader(QWidget *parent, Fn<void()> onCheckAll)
	: RpWidget(parent)
	, _onCheckAll(std::move(onCheckAll)) {
		setMouseTracking(true);
		resize(width(), 64);
	}

	void setStats(int total, int clean, int limited, int unchecked, bool checking) {
		_total = total;
		_clean = clean;
		_limited = limited;
		_unchecked = unchecked;
		_checking = checking;
		update();
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		// Right-side "Check All (@SpamBot)" pill button
		p.setFont(st::semiboldFont);
		const auto btnText = _checking
			? u"Checking @SpamBot..."_q
			: u"Check All (@SpamBot)"_q;
		const auto btnW = std::min(190, st::semiboldFont->width(btnText) + 24);
		_checkAllRect = QRect(width() - 16 - btnW, 14, btnW, 34);

		const auto btnBg = _checking
			? QColor(0x3B, 0x82, 0xF6, 150)
			: _hoverBtn
			? st::windowBgActive->c.lighter(110)
			: st::windowBgActive->c;
		p.setPen(Qt::NoPen);
		p.setBrush(btnBg);
		p.drawRoundedRect(_checkAllRect, 10, 10);
		p.setPen(Qt::white);
		p.drawText(_checkAllRect, Qt::AlignCenter, btnText);

		// Left-side compact KPI badges
		struct StatPill {
			QString text;
			QColor color;
		};
		const std::vector<StatPill> stats = {
			{ u"Free: %1"_q.arg(_clean), QColor(0x22, 0xC5, 0x5E) },
			{ u"Limited: %1"_q.arg(_limited), QColor(0xEF, 0x44, 0x44) },
			{ u"Unchecked: %1"_q.arg(_unchecked), QColor(0x64, 0x74, 0x8B) },
		};
		p.setFont(st::dialogsDateFont);
		auto x = 16;
		const auto maxRight = _checkAllRect.left() - 10;
		for (const auto &s : stats) {
			const auto w = st::dialogsDateFont->width(s.text) + 16;
			if (x + w > maxRight) {
				break;
			}
			const auto r = QRect(x, 18, w, 26);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(s.color.red(), s.color.green(), s.color.blue(), 32));
			p.drawRoundedRect(r, 8, 8);
			p.setPen(s.color);
			p.drawText(r, Qt::AlignCenter, s.text);
			x += w + 6;
		}

		p.fillRect(0, height() - st::lineWidth, width(), st::lineWidth, st::windowBgOver);
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto over = !_checking && _checkAllRect.contains(e->pos());
		if (_hoverBtn != over) {
			_hoverBtn = over;
			setCursor(over ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hoverBtn) {
			_hoverBtn = false;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton && !_checking && _checkAllRect.contains(e->pos())) {
			if (_onCheckAll) {
				_onCheckAll();
			}
		}
	}

private:
	Fn<void()> _onCheckAll;
	QRect _checkAllRect;
	int _total = 0;
	int _clean = 0;
	int _limited = 0;
	int _unchecked = 0;
	bool _checking = false;
	bool _hoverBtn = false;

};

class AccountHealthCard final : public Ui::RpWidget {
public:
	AccountHealthCard(
		QWidget *parent,
		AccountTelemetry info,
		Fn<void()> onCheck,
		Fn<void()> onOpenDetails)
	: RpWidget(parent)
	, _info(std::move(info))
	, _onCheck(std::move(onCheck))
	, _onOpenDetails(std::move(onOpenDetails)) {
		setMouseTracking(true);
		resize(width(), 98);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto cardRect = rect().adjusted(14, 5, -14, -5);
		const auto stStyle = StyleForSpamStatus(_info.health.status);

		// Card surface
		p.setPen(QPen(
			_hoverCard ? stStyle.color : st::windowBgOver->c,
			_hoverCard ? 1.2 : 1.0));
		p.setBrush(_hoverCard ? st::windowBgOver : st::windowBg);
		p.drawRoundedRect(cardRect, 12, 12);

		// Left vertical status accent bar
		p.setPen(Qt::NoPen);
		p.setBrush(stStyle.color);
		p.drawRoundedRect(
			QRect(cardRect.left() + 4, cardRect.top() + 10, 4, cardRect.height() - 20),
			2,
			2);

		// Account avatar
		const auto photoSize = 40;
		const auto photoX = cardRect.left() + 16;
		const auto photoY = cardRect.top() + 12;
		auto &hub = Ayu::UnifiedHub::Manager::Instance();
		if (const auto session = hub.resolveSession(_info.userId)) {
			session->user()->paintUserpicLeft(
				p,
				_userpic,
				photoX,
				photoY,
				width(),
				photoSize);
		} else {
			p.setBrush(_info.accent);
			p.drawEllipse(photoX, photoY, photoSize, photoSize);
			p.setPen(Qt::white);
			p.setFont(st::semiboldFont);
			p.drawText(
				QRect(photoX, photoY, photoSize, photoSize),
				Qt::AlignCenter,
				_info.name.left(1).toUpper());
		}

		const auto contentLeft = photoX + photoSize + 12;
		const auto contentRight = cardRect.right() - 12;

		// Top-right: SpamBot status pill
		p.setFont(st::dialogsDateFont);
		const auto statusW = st::dialogsDateFont->width(stStyle.pill) + 16;
		const auto statusRect = QRect(contentRight - statusW, cardRect.top() + 10, statusW, 22);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(stStyle.color.red(), stStyle.color.green(), stStyle.color.blue(), 36));
		p.drawRoundedRect(statusRect, 7, 7);
		p.setPen(stStyle.color);
		p.drawText(statusRect, Qt::AlignCenter, stStyle.pill);

		// Top-left: Account Name + Mode chip
		const auto modeW = st::dialogsDateFont->width(_info.modeLabel) + 12;
		const auto nameMaxW = std::max(0, statusRect.left() - contentLeft - modeW - 14);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		const auto nameElided = st::semiboldFont->elided(_info.name, nameMaxW);
		const auto nameW = st::semiboldFont->width(nameElided);
		p.drawText(
			QRect(contentLeft, cardRect.top() + 10, nameW + 2, 22),
			Qt::AlignVCenter | Qt::AlignLeft,
			nameElided);

		const auto modeRect = QRect(contentLeft + nameW + 8, cardRect.top() + 12, modeW, 18);
		p.setFont(st::dialogsDateFont);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(_info.modeColor.red(), _info.modeColor.green(), _info.modeColor.blue(), 32));
		p.drawRoundedRect(modeRect, 6, 6);
		p.setPen(_info.modeColor);
		p.drawText(modeRect, Qt::AlignCenter, _info.modeLabel);

		// Line 2: SpamBot summary text
		p.setFont(st::dialogsDateFont);
		p.setPen((_info.health.status == SpamStatus::LimitedPermanent
			|| _info.health.status == SpamStatus::LimitedTemp
			|| _info.peerFlood)
			? stStyle.color
			: st::windowSubTextFg->c);
		const auto summaryText = _info.health.summary.isEmpty()
			? u"Click Check to inspect status via @SpamBot"_q
			: _info.health.summary;
		p.drawText(
			QRect(contentLeft, cardRect.top() + 35, std::max(0, contentRight - contentLeft), 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(summaryText, std::max(0, contentRight - contentLeft)));

		// Line 3: Bottom inline action pills (right) + Telemetry (left)
		const auto isChecking = (_info.health.status == SpamStatus::Checking);
		const auto checkLabel = isChecking ? u"Checking..."_q : u"Check @SpamBot"_q;
		const auto checkW = st::dialogsDateFont->width(checkLabel) + 16;
		const auto detailsLabel = u"Details"_q;
		const auto detailsW = st::dialogsDateFont->width(detailsLabel) + 16;

		_detailsRect = QRect(contentRight - detailsW, cardRect.bottom() - 28, detailsW, 22);
		_checkRect = QRect(_detailsRect.left() - 6 - checkW, cardRect.bottom() - 28, checkW, 22);

		p.setPen(Qt::NoPen);
		p.setBrush(_hoverCheck && !isChecking
			? st::windowBgActive->c
			: QColor(st::windowBgActive->c.red(), st::windowBgActive->c.green(), st::windowBgActive->c.blue(), 34));
		p.drawRoundedRect(_checkRect, 7, 7);
		p.setPen(_hoverCheck && !isChecking ? Qt::white : st::windowBgActive->c);
		p.drawText(_checkRect, Qt::AlignCenter, checkLabel);

		p.setPen(Qt::NoPen);
		p.setBrush(_hoverDetails ? st::windowBgOver : st::boxBg);
		p.drawRoundedRect(_detailsRect, 7, 7);
		p.setPen(st::windowFg);
		p.drawText(_detailsRect, Qt::AlignCenter, detailsLabel);

		// Bottom-left telemetry
		const auto metaAvail = std::max(0, _checkRect.left() - contentLeft - 8);
		const auto metaText = u"%1  ·  Private: %2  ·  Bulk 24h: %3"_q
			.arg(FormatCheckedAgo(_info.health.checkedAt))
			.arg(Lang::FormatCountToShort(_info.privateUnread).string)
			.arg(_info.bulkSentToday);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(contentLeft, cardRect.bottom() - 27, metaAvail, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(metaText, metaAvail));
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto pos = e->pos();
		const auto overCheck = _checkRect.contains(pos);
		const auto overDetails = _detailsRect.contains(pos);
		const auto overCard = rect().adjusted(14, 5, -14, -5).contains(pos);
		if (overCheck != _hoverCheck
			|| overDetails != _hoverDetails
			|| overCard != _hoverCard) {
			_hoverCheck = overCheck;
			_hoverDetails = overDetails;
			_hoverCard = overCard;
			setCursor(overCard ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hoverCheck || _hoverDetails || _hoverCard) {
			_hoverCheck = false;
			_hoverDetails = false;
			_hoverCard = false;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		if (_checkRect.contains(e->pos())) {
			if (_onCheck && _info.health.status != SpamStatus::Checking) {
				_onCheck();
			}
			return;
		}
		if (rect().adjusted(14, 5, -14, -5).contains(e->pos())) {
			if (_onOpenDetails) {
				_onOpenDetails();
			}
		}
	}

private:
	AccountTelemetry _info;
	Fn<void()> _onCheck;
	Fn<void()> _onOpenDetails;
	mutable Ui::PeerUserpicView _userpic;
	QRect _checkRect;
	QRect _detailsRect;
	bool _hoverCheck = false;
	bool _hoverDetails = false;
	bool _hoverCard = false;

};

class SingleHealthBanner final : public Ui::RpWidget {
public:
	SingleHealthBanner(QWidget *parent, AccountTelemetry info)
	: RpWidget(parent)
	, _info(std::move(info)) {
		resize(width(), 92);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto bannerRect = rect().adjusted(16, 6, -16, -6);
		const auto stStyle = StyleForSpamStatus(_info.health.status);

		p.setPen(QPen(QColor(stStyle.color.red(), stStyle.color.green(), stStyle.color.blue(), 110), 1.2));
		p.setBrush(QColor(stStyle.color.red(), stStyle.color.green(), stStyle.color.blue(), 26));
		p.drawRoundedRect(bannerRect, 12, 12);

		// Avatar
		const auto photoSize = 46;
		const auto photoX = bannerRect.left() + 14;
		const auto photoY = bannerRect.top() + (bannerRect.height() - photoSize) / 2;
		auto &hub = Ayu::UnifiedHub::Manager::Instance();
		if (const auto session = hub.resolveSession(_info.userId)) {
			session->user()->paintUserpicLeft(
				p,
				_userpic,
				photoX,
				photoY,
				width(),
				photoSize);
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(_info.accent);
			p.drawEllipse(photoX, photoY, photoSize, photoSize);
		}

		const auto left = photoX + photoSize + 12;
		const auto right = bannerRect.right() - 14;

		p.setFont(st::dialogsDateFont);
		const auto badgeW = st::dialogsDateFont->width(stStyle.pill) + 18;
		const auto badgeRect = QRect(right - badgeW, bannerRect.top() + 14, badgeW, 24);
		p.setPen(Qt::NoPen);
		p.setBrush(stStyle.color);
		p.drawRoundedRect(badgeRect, 8, 8);
		p.setPen(Qt::white);
		p.drawText(badgeRect, Qt::AlignCenter, stStyle.pill);

		const auto nameAvail = std::max(0, badgeRect.left() - left - 8);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(left, bannerRect.top() + 14, nameAvail, 22),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(_info.name, nameAvail));

		p.setFont(st::dialogsDateFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(left, bannerRect.top() + 38, std::max(0, right - left), 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			u"%1  ·  %2"_q.arg(_info.username, FormatCheckedAgo(_info.health.checkedAt)));

		p.setPen(stStyle.color);
		p.drawText(
			QRect(left, bannerRect.top() + 56, std::max(0, right - left), 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(_info.health.summary, std::max(0, right - left)));
	}

private:
	AccountTelemetry _info;
	mutable Ui::PeerUserpicView _userpic;

};

} // namespace

void ShowQuickRepliesBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Global Quick Replies (All Accounts)"_q));
		box->setWidth(st::boxWideWidth);

		const auto container = box->verticalLayout();

		container->add(
			object_ptr<Ui::FlatLabel>(
				container,
				u"Add a shared template (click any saved reply below to copy it):"_q,
				st::boxLabel),
			QMargins(16, 8, 16, 4));

		const auto shortcutField = container->add(
			object_ptr<Ui::InputField>(
				container,
				st::defaultInputField,
				rpl::single(u"Shortcut (e.g. /price)"_q)),
			QMargins(16, 0, 16, 6));

		const auto titleField = container->add(
			object_ptr<Ui::InputField>(
				container,
				st::defaultInputField,
				rpl::single(u"Title (e.g. Pricing Details)"_q)),
			QMargins(16, 0, 16, 6));

		const auto textField = container->add(
			object_ptr<Ui::InputField>(
				container,
				st::defaultInputField,
				Ui::InputField::Mode::MultiLine,
				rpl::single(u"Reply message text..."_q)),
			QMargins(16, 0, 16, 8));

		const auto addBtn = container->add(
			object_ptr<Ui::SettingsButton>(
				container,
				rpl::single(u"+ Save New Quick Reply"_q),
				st::settingsButtonNoIcon));

		const auto listWrap = container->add(
			object_ptr<Ui::VerticalLayout>(container));

		const auto rebuild = std::make_shared<Fn<void()>>();
		*rebuild = [=] {
			listWrap->clear();
			const auto items = AyuDatabase::getAllQuickReplies();
			if (items.empty()) {
				listWrap->add(
					object_ptr<Ui::FlatLabel>(
						listWrap,
						u"No global quick replies saved yet."_q,
						st::boxLabel),
					QMargins(16, 12, 16, 12));
			} else {
				for (const auto &item : items) {
					const auto id = item.fakeId;
					const auto shortcut = QString::fromStdString(item.shortcut);
					const auto title = QString::fromStdString(item.title);
					const auto body = QString::fromStdString(item.text);

					const auto label = u"%1 — %2"_q.arg(
						shortcut.isEmpty() ? u"Snippet"_q : shortcut,
						title.isEmpty() ? body.left(32) : title);
					const auto rowBtn = listWrap->add(
						object_ptr<Ui::SettingsButton>(
							listWrap,
							rpl::single(label),
							st::settingsButtonNoIcon));
					rowBtn->setClickedCallback([=] {
						QGuiApplication::clipboard()->setText(body);
						controller->showToast(
							u"Copied '%1' to clipboard!"_q.arg(label));
					});

					const auto delBtn = listWrap->add(
						object_ptr<Ui::SettingsButton>(
							listWrap,
							rpl::single(u"   Delete '%1'"_q.arg(label)),
							st::settingsAttentionButton));
					delBtn->setClickedCallback([=] {
						AyuDatabase::removeQuickReply(id);
						(*rebuild)();
					});
				}
			}
			listWrap->resizeToWidth(box->width());
		};

		addBtn->setClickedCallback([=] {
			const auto body = textField->getLastText().trimmed();
			if (body.isEmpty()) {
				controller->showToast(u"Reply text cannot be empty."_q);
				return;
			}
			QuickReplySnippet sn;
			sn.shortcut = shortcutField->getLastText().trimmed().toStdString();
			sn.title = titleField->getLastText().trimmed().toStdString();
			sn.text = body.toStdString();
			AyuDatabase::addQuickReply(sn);
			shortcutField->setText(QString());
			titleField->setText(QString());
			textField->setText(QString());
			(*rebuild)();
			controller->showToast(u"Quick Reply saved!"_q);
		});

		(*rebuild)();

		box->addButton(tr::lng_close(), [=] {
			box->closeBox();
		});
	}));
}

void ShowSingleAccountHealthBox(
		not_null<Window::SessionController*> controller,
		uint64 userId) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Account Health — @SpamBot"_q));
		box->setWidth(st::boxWideWidth);

		const auto content = box->verticalLayout()->add(
			object_ptr<Ui::VerticalLayout>(box));

		const auto rebuild = [=] {
			content->clear();
			const auto session = Ayu::UnifiedHub::Manager::Instance().resolveSession(
				static_cast<ID>(userId));
			if (!session) {
				content->add(
					object_ptr<Ui::FlatLabel>(
						content,
						u"This account session is currently not active."_q,
						st::boxLabel),
					QMargins(16, 16, 16, 16));
				content->resizeToWidth(box->width());
				return;
			}

			const auto info = CollectAccountTelemetry(session);
			content->add(object_ptr<SingleHealthBanner>(content, info));

			content->add(
				object_ptr<Ui::FlatLabel>(
					content,
					u"Official @SpamBot Response:"_q,
					st::boxLabel),
				QMargins(16, 10, 16, 4));

			const auto replyText = !info.health.rawReply.isEmpty()
				? info.health.rawReply
				: (info.health.status == SpamStatus::Checking
					? u"Contacting @SpamBot and waiting for response..."_q
					: u"No @SpamBot report yet. Click 'Check via @SpamBot' below to inspect whether this account is restricted from messaging non-contacts."_q);
			const auto replyLabel = content->add(
				object_ptr<Ui::FlatLabel>(content, replyText, st::boxLabel),
				QMargins(16, 4, 16, 12));
			replyLabel->setSelectable(true);

			const auto &prot = Ayu::AccountHealth::ProtectionManager::Instance();
			const auto &appealMgr = Ayu::AccountHealth::SpamBotAppealManager::Instance();
			const auto protBadge = prot.modeBadgeText(userId);
			const auto protCfg = Ayu::UnifiedSettings::Store::Instance().protectionFor(userId);
			const auto appealSnap = appealMgr.snapshotFor(userId);

			const auto metricsText = u"Status Mode: %1   |   Protection: %2\nPrivate Unread: %3   |   Total Unread: %4\nBulk / Cold DMs Sent (Last 24h): %5 (warn: %6)\nLocal PEER_FLOOD Flag: %7"_q
				.arg(info.modeLabel)
				.arg(protBadge)
				.arg(Lang::FormatCountToShort(info.privateUnread).string)
				.arg(Lang::FormatCountToShort(info.totalUnread).string)
				.arg(info.bulkSentToday)
				.arg(protCfg.coldDmDailyWarnThreshold)
				.arg(info.peerFlood ? u"Detected (Caution)"_q : u"None"_q);
			content->add(
				object_ptr<Ui::FlatLabel>(content, metricsText, st::boxLabel),
				QMargins(16, 4, 16, 8));

			// --- Guided @SpamBot Appeal Section (with Human-in-the-Loop Captcha Handoff) ---
			if (!appealSnap.statusMessage.isEmpty()) {
				content->add(
					object_ptr<Ui::FlatLabel>(
						content,
						Ayu::UnifiedI18n::Tr(
							u"Appeal Assistant: %1"_q,
							u"مُساعد الطعن: %1"_q).arg(appealSnap.statusMessage),
						st::boxLabel),
					QMargins(16, 6, 16, 6));
			}

			if (appealSnap.state == Ayu::AccountHealth::AppealState::AwaitingCaptchaUser) {
				if (!appealSnap.captchaUrl.isEmpty()) {
					const auto urlLbl = content->add(
						object_ptr<Ui::FlatLabel>(
							content,
							Ayu::UnifiedI18n::Tr(
								u"Verification URL (complete in browser, then click Resume):\n%1"_q,
								u"رابط التحقق (أكمله في المتصفح ثم اضغط استئناف):\n%1"_q).arg(appealSnap.captchaUrl),
							st::boxLabel),
						QMargins(16, 4, 16, 6));
					urlLbl->setSelectable(true);

					const auto openCapBtn = content->add(
						object_ptr<Ui::SettingsButton>(
							content,
							rpl::single(Ayu::UnifiedI18n::Tr(
								u"Open Verification Link (Captcha)"_q,
								u"فتح رابط التحقق (Captcha)"_q)),
							st::settingsButtonNoIcon));
					openCapBtn->setClickedCallback([=] {
						Ayu::AccountHealth::SpamBotAppealManager::Instance().openCaptchaUrl(userId);
					});

					const auto copyCapBtn = content->add(
						object_ptr<Ui::SettingsButton>(
							content,
							rpl::single(Ayu::UnifiedI18n::Tr(
								u"Copy Verification Link"_q,
								u"نسخ رابط التحقق"_q)),
							st::settingsButtonNoIcon));
					copyCapBtn->setClickedCallback([=] {
						Ayu::AccountHealth::SpamBotAppealManager::Instance().copyCaptchaUrl(userId);
						controller->showToast(Ayu::UnifiedI18n::Tr(
							u"Verification link copied"_q,
							u"تم نسخ رابط التحقق"_q));
					});
				} else {
					content->add(
						object_ptr<Ui::FlatLabel>(
							content,
							Ayu::UnifiedI18n::Tr(
								u"Open @SpamBot chat below to complete the verification prompt, then click Resume Appeal."_q,
								u"افتح محادثة @SpamBot أدناه لإكمال التحقق البشري، ثم اضغط استئناف الطعن."_q),
							st::boxLabel),
						QMargins(16, 4, 16, 6));
				}

				const auto resumeCapBtn = content->add(
					object_ptr<Ui::SettingsButton>(
						content,
						rpl::single(Ayu::UnifiedI18n::Tr(
							u"I Completed Captcha — Resume Appeal"_q,
							u"أكملت التحقق — استئناف الطعن"_q)),
						st::settingsButtonNoIcon));
				resumeCapBtn->setClickedCallback([=] {
					Ayu::AccountHealth::SpamBotAppealManager::Instance().resumeAfterCaptcha(userId);
				});
			}

			if (appealSnap.active) {
				const auto cancelAppealBtn = content->add(
					object_ptr<Ui::SettingsButton>(
						content,
						rpl::single(Ayu::UnifiedI18n::Tr(
							u"Cancel Guided Appeal"_q,
							u"إلغاء الطعن المؤتمت"_q)),
						st::settingsButtonNoIcon));
				cancelAppealBtn->setClickedCallback([=] {
					Ayu::AccountHealth::SpamBotAppealManager::Instance().cancelAppeal(userId);
				});
			} else if (appealSnap.cooldownRemainingSec > 0) {
				const auto hrs = appealSnap.cooldownRemainingSec / 3600;
				const auto mins = (appealSnap.cooldownRemainingSec % 3600) / 60;
				content->add(
					object_ptr<Ui::FlatLabel>(
						content,
						Ayu::UnifiedI18n::Tr(
							u"Appeal cooldown active: next attempt available in %1h %2m."_q,
							u"قفل التكرار نشط: المحاولة التالية متاحة بعد %1 ساعة و %2 دقيقة."_q)
							.arg(hrs).arg(mins),
						st::boxLabel),
					QMargins(16, 4, 16, 8));
			} else if (info.health.status == SpamStatus::LimitedTemp
				|| info.health.status == SpamStatus::LimitedPermanent
				|| info.peerFlood) {
				const auto submitAppealBtn = content->add(
					object_ptr<Ui::SettingsButton>(
						content,
						rpl::single(Ayu::UnifiedI18n::Tr(
							u"Submit Guided Appeal via @SpamBot"_q,
							u"تقديم طعن مُوجّه عبر @SpamBot"_q)),
						st::settingsButtonNoIcon));
				submitAppealBtn->setClickedCallback([=] {
					controller->show(Box([=](not_null<Ui::GenericBox*> abox) {
						abox->setTitle(rpl::single(Ayu::UnifiedI18n::Tr(
							u"Guided @SpamBot Appeal"_q,
							u"مُساعد الطعن عبر @SpamBot"_q)));
						abox->setWidth(st::boxWidth);
						abox->verticalLayout()->add(
							object_ptr<Ui::FlatLabel>(
								abox,
								Ayu::UnifiedI18n::Tr(
									u"Edit your explanation below. The assistant adds 2–5s natural delays and pauses for your manual verification if @SpamBot requests a Captcha. Approval is solely decided by Telegram reviewers."_q,
									u"عدّل نص الطعن أدناه. يضيف المُساعد تأخيراً طبيعياً (2–5 ثوانٍ) ويتوقف لتكمل الكابتشا بنفسك إن طلبها @SpamBot. قرار القبول يعود حصراً لمراجعي Telegram."_q),
								st::boxLabel),
							QMargins(16, 8, 16, 8));
						const auto field = abox->verticalLayout()->add(
							object_ptr<Ui::InputField>(
								abox,
								st::defaultInputField,
								Ui::InputField::Mode::MultiLine,
								rpl::single(Ayu::UnifiedI18n::Tr(
									u"Appeal explanation..."_q,
									u"نص الطعن..."_q)),
								Ayu::AccountHealth::SpamBotAppealManager::Instance().defaultDraftText()),
							QMargins(16, 0, 16, 12));
						abox->addButton(
							rpl::single(Ayu::UnifiedI18n::Tr(u"Start Appeal"_q, u"بدء الطعن"_q)),
							[=] {
								const auto txt = field->getLastText().trimmed();
								if (txt.isEmpty()) {
									return;
								}
								abox->closeBox();
								Ayu::AccountHealth::SpamBotAppealManager::Instance()
									.startAppeal(userId, txt);
							});
						abox->addButton(tr::lng_cancel(), [=] { abox->closeBox(); });
					}));
				});
			}

			// --- Proactive Cold DM Guard & PEER_FLOOD Auto-Freeze Controls ---
			const auto guardBtn = content->add(
				object_ptr<Ui::SettingsButton>(
					content,
					rpl::single(Ayu::UnifiedI18n::Tr(
						u"Enable Cold DM Guard (Cooldown %1s)"_q,
						u"تفعيل مراقب رسائل الغرباء (فاصل %1 ث)"_q).arg(protCfg.coldDmCooldownSec)),
					st::settingsButtonNoIcon));
			guardBtn->toggleOn(rpl::single(protCfg.coldDmGuardEnabled));
			guardBtn->toggledChanges(
			) | rpl::on_next([=](bool on) {
				auto next = Ayu::UnifiedSettings::Store::Instance().protectionFor(userId);
				next.coldDmGuardEnabled = on;
				Ayu::UnifiedSettings::Store::Instance().setProtectionFor(userId, next);
			}, guardBtn->lifetime());

			const auto freezeBtn = content->add(
				object_ptr<Ui::SettingsButton>(
					content,
					rpl::single(Ayu::UnifiedI18n::Tr(
						u"Auto-Freeze on PEER_FLOOD (%1 min)"_q,
						u"التجميد التلقائي عند PEER_FLOOD (%1 د)"_q).arg(protCfg.autoFreezeMinutes)),
					st::settingsButtonNoIcon));
			freezeBtn->toggleOn(rpl::single(protCfg.autoFreezeOnPeerFlood));
			freezeBtn->toggledChanges(
			) | rpl::on_next([=](bool on) {
				auto next = Ayu::UnifiedSettings::Store::Instance().protectionFor(userId);
				next.autoFreezeOnPeerFlood = on;
				Ayu::UnifiedSettings::Store::Instance().setProtectionFor(userId, next);
			}, freezeBtn->lifetime());

			const auto protMode = prot.modeFor(userId);
			if (protMode == Ayu::AccountHealth::ProtectionMode::Frozen) {
				const auto unfreezeBtn = content->add(
					object_ptr<Ui::SettingsButton>(
						content,
						rpl::single(Ayu::UnifiedI18n::Tr(
							u"Unfreeze Cold DMs Now (Manual Override)"_q,
							u"إلغاء التجميد الآن (استثناء يدوي)"_q)),
						st::settingsButtonNoIcon));
				unfreezeBtn->setClickedCallback([=] {
					Ayu::AccountHealth::ProtectionManager::Instance().unfreeze(userId);
				});
			} else if (protMode == Ayu::AccountHealth::ProtectionMode::Bypassed) {
				const auto resumeProtBtn = content->add(
					object_ptr<Ui::SettingsButton>(
						content,
						rpl::single(Ayu::UnifiedI18n::Tr(
							u"Resume Protection (End Bypass)"_q,
							u"استئناف الحماية (إنهاء التجاوز)"_q)),
						st::settingsButtonNoIcon));
				resumeProtBtn->setClickedCallback([=] {
					Ayu::AccountHealth::ProtectionManager::Instance().clearBypass(userId);
				});
			} else if (protMode == Ayu::AccountHealth::ProtectionMode::Protected) {
				const auto bypassBtn = content->add(
					object_ptr<Ui::SettingsButton>(
						content,
						rpl::single(Ayu::UnifiedI18n::Tr(
							u"Pause Protection for 1 Hour (Emergency Bypass)"_q,
							u"إيقاف الحماية مؤقتاً لمدة ساعة (تجاوز استثنائي)"_q)),
						st::settingsButtonNoIcon));
				bypassBtn->setClickedCallback([=] {
					Ayu::AccountHealth::ProtectionManager::Instance().setTimedBypass(userId, 3600);
				});
			}

			const auto openBotBtn = content->add(
				object_ptr<Ui::SettingsButton>(
					content,
					rpl::single(u"Open @SpamBot Chat in This Account"_q),
					st::settingsButtonNoIcon));
			openBotBtn->setClickedCallback([=] {
				box->closeBox();
				SpamBotChecker::Instance().openSpamBotChat(controller, userId);
			});

			const auto allDashBtn = content->add(
				object_ptr<Ui::SettingsButton>(
					content,
					rpl::single(u"View All Accounts Health Dashboard"_q),
					st::settingsButtonNoIcon));
			allDashBtn->setClickedCallback([=] {
				box->closeBox();
				ShowAccountHealthBox(controller);
			});

			content->resizeToWidth(box->width());
		};

		const auto rebuildPending = box->lifetime().make_state<bool>(false);
		const auto scheduleRebuild = [=] {
			if (*rebuildPending) {
				return;
			}
			*rebuildPending = true;
			const auto weakBox = QPointer<Ui::GenericBox>(box.get());
			crl::on_main([=] {
				if (!weakBox) {
					return;
				}
				*rebuildPending = false;
				rebuild();
			});
		};

		SpamBotChecker::Instance().changes(
		) | rpl::on_next([=] {
			scheduleRebuild();
		}, box->lifetime());

		Ayu::AccountHealth::ProtectionManager::Instance().changes(
		) | rpl::on_next([=] {
			scheduleRebuild();
		}, box->lifetime());

		Ayu::AccountHealth::SpamBotAppealManager::Instance().changes(
		) | rpl::on_next([=] {
			scheduleRebuild();
		}, box->lifetime());

		rebuild();

		box->addButton(rpl::single(u"Check via @SpamBot"_q), [=] {
			SpamBotChecker::Instance().checkAccount(userId);
		});
		box->addButton(tr::lng_close(), [=] {
			box->closeBox();
		});
	}));
}

void ShowAccountHealthBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Account Health Dashboard (@SpamBot)"_q));
		box->setWidth(st::boxWideWidth);

		const auto header = box->setPinnedToTopContent(
			object_ptr<HealthSummaryHeader>(box, [] {
				SpamBotChecker::Instance().checkAllAccounts();
			}));

		const auto listWrap = box->verticalLayout()->add(
			object_ptr<Ui::VerticalLayout>(box));

		const auto rebuild = [=] {
			listWrap->clear();
			const auto accounts = Core::App().domain().orderedAccounts();
			auto total = 0;
			auto clean = 0;
			auto limited = 0;
			auto unchecked = 0;

			for (const auto &account : accounts) {
				const auto session = account->maybeSession();
				if (!session) {
					continue;
				}
				const auto uid = session->userId().bare;
				const auto info = CollectAccountTelemetry(session);
				++total;
				if (info.health.status == SpamStatus::Clean) {
					++clean;
				} else if (info.health.status == SpamStatus::LimitedTemp
					|| info.health.status == SpamStatus::LimitedPermanent
					|| info.peerFlood) {
					++limited;
				} else if (info.health.status != SpamStatus::Checking) {
					++unchecked;
				}

				listWrap->add(object_ptr<AccountHealthCard>(
					listWrap,
					info,
					[=] { SpamBotChecker::Instance().checkAccount(uid); },
					[=] { ShowSingleAccountHealthBox(controller, uid); }));
			}

			header->setStats(
				total,
				clean,
				limited,
				unchecked,
				SpamBotChecker::Instance().isAnyChecking());
			listWrap->resizeToWidth(box->width());
		};

		SpamBotChecker::Instance().changes(
		) | rpl::on_next([=] {
			rebuild();
		}, box->lifetime());

		rebuild();

		box->addButton(tr::lng_close(), [=] {
			box->closeBox();
		});
	}));
}

void ShowStayOnlineScheduleBox(
		not_null<Window::SessionController*> controller,
		uint64 userId) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		auto &s = AyuSettings::stayOnline(userId);
		box->setTitle(rpl::single(u"Stay Online Active Hours"_q));
		box->setWidth(st::boxWidth);

		const auto container = box->verticalLayout();
		container->add(
			object_ptr<Ui::FlatLabel>(
				container,
				u"Keep account online only during these local hours (0–23):"_q,
				st::boxLabel),
			QMargins(16, 10, 16, 6));

		const auto startField = container->add(
			object_ptr<Ui::InputField>(
				container,
				st::defaultInputField,
				rpl::single(u"Start hour (0–23, e.g. 9)"_q),
				QString::number(s.startHour())),
			QMargins(16, 0, 16, 8));

		const auto endField = container->add(
			object_ptr<Ui::InputField>(
				container,
				st::defaultInputField,
				rpl::single(u"End hour (0–23, e.g. 23)"_q),
				QString::number(s.endHour())),
			QMargins(16, 0, 16, 10));

		box->addButton(tr::lng_settings_save(), [=] {
			auto ok1 = false;
			auto ok2 = false;
			const auto sh = startField->getLastText().trimmed().toInt(&ok1);
			const auto eh = endField->getLastText().trimmed().toInt(&ok2);
			auto &cfg = AyuSettings::stayOnline(userId);
			if (ok1) cfg.setStartHour(std::clamp(sh, 0, 23));
			if (ok2) cfg.setEndHour(std::clamp(eh, 0, 23));
			box->closeBox();
		});
		box->addButton(tr::lng_cancel(), [=] {
			box->closeBox();
		});
	}));
}

} // namespace Ayu::PowerTools

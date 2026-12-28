// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/unified_hub/unified_dialogs_widget.h"

#include "ayu/ayu_settings.h"
#include "ayu/features/avatar_recency_ring/avatar_recency_ring.h"
#include "ayu/features/chat_preview_ghost/preview_ghost_voice_core.h"
#include "ayu/features/unified_account_switcher/unified_account_switcher.h"
#include "ayu/features/unified_hub/unified_hub_manager.h"
#include "ayu/features/unified_hub/unified_hub_preview_core.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "ayu/features/unified_suite_bento/hamburger_long_press_helper.h"
#include "ayu/ui/unified_hub/unified_hub_box.h"
#include "base/timer.h"
#include "base/unique_qptr.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_histories.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_three_state_icon.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_chat_preview.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mainwidget.h"
#include "mainwindow.h"
#include "menu/menu_mark_as_read.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/scroll_area.h"
#include "ui/painter.h"
#include "ui/ui_utility.h"
#include "ui/unread_badge_paint.h"
#include "ui/userpic_view.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_chat.h"
#include "styles/style_dialogs.h"
#include "styles/style_dialogs_layout.h"
#include "styles/style_info.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"

#include <QtCore/QDateTime>
#include <QtCore/QPointer>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QCursor>
#include <QtGui/QLinearGradient>
#include <QtGui/QMouseEvent>
#include <QtGui/QPen>
#include <QtGui/QWheelEvent>
#include <algorithm>
#include <map>

namespace Ayu::UnifiedHub {
namespace {

constexpr auto kRowHeight = 66;
constexpr auto kPhotoSize = 46;
constexpr auto kRowPaddingX = 10;
constexpr auto kFilterBarHeight = 36;
constexpr auto kRingRepaintInterval = crl::time(60000);
constexpr auto kOnlineDebounceInterval = crl::time(250);

[[nodiscard]] QString FormatShortTime(TimeId date) {
	if (!date) {
		return QString();
	}
	const auto dt = base::unixtime::parse(date);
	const auto today = QDate::currentDate();
	if (dt.date() == today) {
		return dt.toString(u"HH:mm"_q);
	}
	if (dt.date().year() == today.year()) {
		return dt.toString(u"dd MMM"_q);
	}
	return dt.toString(u"dd.MM.yy"_q);
}

enum class RowSendState : uchar {
	None,
	Sending,
	Sent,
	Read,
};

struct ResolvedPreview {
	QString text;
	TimeId date = 0;
	RowSendState sendState = RowSendState::None;
};

[[nodiscard]] RowSendState ComputeRowSendState(
		History *history,
		HistoryItem *last) {
	if (!history || !last || last->isEmpty() || !last->needCheck()) {
		return RowSendState::None;
	}
	if (last->isSending() || last->hasFailed()) {
		return RowSendState::Sending;
	}
	return history->chatListPreviewMessageUnread(last)
		? RowSendState::Sent
		: RowSendState::Read;
}

[[nodiscard]] ResolvedPreview ResolveRowPreview(
		Manager &manager,
		ID activeUid,
		ID originUid,
		bool isSwitched,
		PeerId peerId,
		History *history) {
	QString historyPreview;
	TimeId historyDate = 0;
	MsgId historyMsgId = 0;
	auto historySendState = RowSendState::None;
	if (history) {
		if (const auto last = history->chatListMessage()) {
			historyPreview = manager.formatItemPreview(last);
			historyDate = last->date();
			historyMsgId = last->id;
			historySendState = ComputeRowSendState(history, last);
		}
	}
	auto instant = manager.instantPreviewFor(activeUid, peerId);
	if (!instant && isSwitched) {
		instant = manager.instantPreviewFor(originUid, peerId);
	}
	if (instant) {
		if (historyMsgId && instant->msgId == historyMsgId && !historyPreview.isEmpty()) {
			return { historyPreview, historyDate, historySendState };
		}
		if (ShouldPreferInstantPreview(
				static_cast<int64_t>(instant->date),
				static_cast<int64_t>(historyDate),
				!historyPreview.isEmpty(),
				instant->msgId.bare,
				IsServerMsgId(instant->msgId),
				historyMsgId.bare,
				IsServerMsgId(historyMsgId))) {
			auto state = historySendState;
			const auto showOutChecks = instant->isOut
				&& (!history || (!history->peer->isSelf() && !history->peer->isBroadcast()));
			if (showOutChecks) {
				if (!IsServerMsgId(instant->msgId)) {
					state = RowSendState::Sending;
				} else if (history) {
					state = (instant->msgId <= history->outboxReadTillId())
						? RowSendState::Read
						: RowSendState::Sent;
				} else {
					state = RowSendState::Sent;
				}
			} else {
				state = RowSendState::None;
			}
			return { instant->text, instant->date, state };
		}
	}
	return { historyPreview, historyDate, historySendState };
}

class CircleActionButton final : public Ui::AbstractButton {
public:
	enum class Kind {
		Add,
		Close,
	};

	CircleActionButton(QWidget *parent, Kind kind, const QString &tooltip)
	: AbstractButton(parent)
	, _kind(kind) {
		resize(32, 32);
		setCursor(style::cur_pointer);
		setToolTip(tooltip);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		const auto r = rect().adjusted(2, 2, -2, -2);
		if (isOver()) {
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowBgOver);
			p.drawEllipse(r);
		}
		if (_kind == Kind::Add) {
			const auto accent = st::windowBgActive->c;
			if (!isOver()) {
				p.setPen(Qt::NoPen);
				p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 28));
				p.drawEllipse(r);
			}
			p.setPen(QPen(accent, 1.8, Qt::SolidLine, Qt::RoundCap));
			const auto cx = width() / 2.0;
			const auto cy = height() / 2.0;
			p.drawLine(QPointF(cx - 5.0, cy), QPointF(cx + 5.0, cy));
			p.drawLine(QPointF(cx, cy - 5.0), QPointF(cx, cy + 5.0));
		} else {
			const auto fg = isOver() ? st::windowFg->c : st::windowSubTextFg->c;
			p.setPen(QPen(fg, 1.7, Qt::SolidLine, Qt::RoundCap));
			const auto cx = width() / 2.0;
			const auto cy = height() / 2.0;
			p.drawLine(QPointF(cx - 4.5, cy - 4.5), QPointF(cx + 4.5, cy + 4.5));
			p.drawLine(QPointF(cx + 4.5, cy - 4.5), QPointF(cx - 4.5, cy + 4.5));
		}
	}

private:
	Kind _kind;

};

} // namespace

class SectionWidget::TopBar final : public Ui::RpWidget {
public:
	TopBar(
		QWidget *parent,
		not_null<Window::SessionController*> controller)
	: RpWidget(parent)
	, _controller(controller)
	, _menu(this, st::dialogsMenuToggle)
	, _add(this, CircleActionButton::Kind::Add, u"Add / Manage Unified Chats"_q)
	, _close(this, CircleActionButton::Kind::Close, u"Exit Unified Hub"_q) {
		resize(width(), st::topBarHeight);

		_menu->setClickedCallback([=] {
			_controller->widget()->showMainMenu();
		});
		Ayu::UnifiedSuiteBento::AttachHamburgerLongPress(
			_menu.data(),
			_controller);
		_add->setClickedCallback([=] {
			ShowUnifiedHubBox(_controller);
		});
		_close->setClickedCallback([=] {
			const auto win = &_controller->window();
			crl::on_main(win, [win] {
				win->setUnifiedHubMode(false);
			});
		});
		syncMenuVisibility();
	}

	void setSubtitle(const QString &text) {
		if (_subtitle != text) {
			_subtitle = text;
			update();
		}
	}

	void syncMenuVisibility() {
		const auto showMenu = (_controller->filtersWidth() <= 0);
		if (_showMenu != showMenu) {
			_showMenu = showMenu;
			_menu->setVisible(_showMenu);
			layoutControls();
			update();
		} else {
			_menu->setVisible(_showMenu);
		}
	}

protected:
	void resizeEvent(QResizeEvent *e) override {
		syncMenuVisibility();
		layoutControls();
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::windowBg);

		auto left = 12;
		if (_showMenu) {
			left = 6 + _menu->width() + 6;
		} else {
			// Sleek branded Unified Hub badge (no duplicate hamburger icon!)
			const auto badgeSize = 28;
			const auto badgeY = (height() - badgeSize) / 2;
			const auto badgeRect = QRect(left, badgeY, badgeSize, badgeSize);
			const auto accent = st::windowBgActive->c;
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 38));
			p.drawRoundedRect(badgeRect, 9, 9);
			p.setPen(QPen(QColor(accent.red(), accent.green(), accent.blue(), 110), 1.0));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(badgeRect.adjusted(0, 0, -1, -1), 9, 9);

			p.setFont(st::semiboldFont);
			p.setPen(accent);
			p.drawText(badgeRect, Qt::AlignCenter, u"U"_q);
			left += badgeSize + 10;
		}

		const auto right = 8 + _close->width() + 6 + _add->width() + 8;
		const auto avail = std::max(0, width() - left - right);

		const auto titleH = 19;
		const auto subH = 15;
		const auto topY = std::max(6, (height() - (titleH + subH)) / 2);

		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(left, topY, avail, titleH),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(u"Unified Hub"_q, avail));

		p.setFont(st::dialogsDateFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(left, topY + titleH, avail, subH),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(_subtitle, avail));
	}

private:
	void layoutControls() {
		const auto h = height();
		_menu->moveToLeft(6, (h - _menu->height()) / 2);
		_close->moveToRight(8, (h - _close->height()) / 2);
		_add->moveToRight(
			8 + _close->width() + 6,
			(h - _add->height()) / 2);
	}

	const not_null<Window::SessionController*> _controller;
	object_ptr<Ui::IconButton> _menu;
	object_ptr<CircleActionButton> _add;
	object_ptr<CircleActionButton> _close;
	QString _subtitle;
	bool _showMenu = false;

};

// Single-row horizontally scrollable filter strip (wheel + drag swipe + chevron arrows)
class SectionWidget::AccountFilterBar final : public Ui::RpWidget {
public:
	explicit AccountFilterBar(QWidget *parent)
	: RpWidget(parent) {
		setMouseTracking(true);
	}

	void restoreSelection(ID userId, const QString &category, int scrollX) {
		_selectedUserId = userId;
		_selectedCategory = category;
		_scrollX = std::max(0, scrollX);
	}

	void resetToAll() {
		if (_selectedUserId != 0 || !_selectedCategory.isEmpty()) {
			_selectedUserId = 0;
			_selectedCategory.clear();
			_scrollX = 0;
			_selectionChanged.fire({});
			update();
		}
	}

	void rebuild() {
		_pills.clear();
		auto &manager = Manager::Instance();
		const auto &entries = manager.entries();

		_pills.push_back(Pill{
			.userId = 0,
			.label = u"All"_q,
			.accent = st::windowBgActive->c,
			.unread = manager.totalUnreadCount(),
		});

		if (Ayu::UnifiedSettings::Store::Instance().intelligence().onlineFilterEnabled) {
			const auto onlineCnt = manager.onlineUsersCount();
			_pills.push_back(Pill{
				.userId = 0,
				.category = u"__online__"_q,
				.label = onlineCnt > 0 ? u"Online (%1)"_q.arg(onlineCnt) : u"Online"_q,
				.accent = QColor(0x22, 0xC5, 0x5E),
				.unread = 0,
				.isOnlinePill = true,
			});
		}

		std::vector<ID> seen;
		auto &switcher = Ayu::UnifiedAccountSwitcher::Controller::Instance();
		const auto addAccountPill = [&](ID uid, int customColor) {
			if (uid && std::find(seen.begin(), seen.end(), uid) == seen.end()) {
				seen.push_back(uid);
				_pills.push_back(Pill{
					.userId = uid,
					.label = manager.accountDisplayName(uid),
					.accent = manager.accountAccentColor(uid, customColor),
					.unread = manager.accountUnreadCount(uid),
				});
			}
		};
		for (const auto &entry : entries) {
			const auto peerId = PeerIdFromRaw(entry.peerId);
			const auto effUid = static_cast<ID>(switcher.effectiveAccountForEntry(
				static_cast<uint64_t>(entry.userId),
				peerId));
			addAccountPill(effUid, (effUid == entry.userId) ? entry.customColor : -1);
			if (effUid != entry.userId) {
				addAccountPill(entry.userId, entry.customColor);
			}
		}

		for (const auto &cat : manager.allCategories()) {
			_pills.push_back(Pill{
				.userId = 0,
				.category = cat,
				.label = u"#%1"_q.arg(cat),
				.accent = QColor(0x8B, 0x5C, 0xF6),
				.unread = 0,
			});
		}

		if (_selectedUserId != 0
			&& std::find(seen.begin(), seen.end(), _selectedUserId) == seen.end()) {
			_selectedUserId = 0;
			_selectionChanged.fire({});
		}
		const auto onlineAllowed = Ayu::UnifiedSettings::Store::Instance().intelligence().onlineFilterEnabled;
		if (_selectedCategory == u"__online__"_q && !onlineAllowed) {
			_selectedCategory.clear();
			_selectionChanged.fire({});
		}
		if (!_selectedCategory.isEmpty() && _selectedCategory != u"__online__"_q) {
			const auto cats = manager.allCategories();
			if (std::find(cats.begin(), cats.end(), _selectedCategory) == cats.end()) {
				_selectedCategory.clear();
				_selectionChanged.fire({});
			}
		}

		layoutPills();
		update();
	}

	[[nodiscard]] ID selectedUserId() const {
		return _selectedUserId;
	}
	[[nodiscard]] QString selectedCategory() const {
		return _selectedCategory;
	}
	[[nodiscard]] int scrollX() const {
		return _scrollX;
	}

	[[nodiscard]] rpl::producer<> selectionChanged() const {
		return _selectionChanged.events();
	}

	[[nodiscard]] int desiredHeight() const {
		return _desiredHeight;
	}

protected:
	void resizeEvent(QResizeEvent *e) override {
		layoutPills();
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::windowBg);
		if (_pills.size() <= 1 || height() <= 0) {
			return;
		}

		p.save();
		p.setClipRect(QRect(4, 0, std::max(0, width() - 8), height() - st::lineWidth));
		p.setFont(st::dialogsDateFont);

		for (auto i = 0; i < int(_pills.size()); ++i) {
			const auto &pill = _pills[i];
			const auto r = pill.rect.translated(-_scrollX, 0);
			if (r.right() < 0 || r.left() > width()) {
				continue;
			}
			const auto active = (pill.userId == _selectedUserId)
				&& (pill.category == _selectedCategory);
			const auto hovered = (i == _hovered) && !_dragMoved;

			const QColor bg = active
				? pill.accent
				: hovered
				? st::windowBgOver->c
				: QColor(pill.accent.red(), pill.accent.green(), pill.accent.blue(), 26);

			p.setPen(active
				? Qt::NoPen
				: QPen(QColor(pill.accent.red(), pill.accent.green(), pill.accent.blue(), 68), 1.0));
			p.setBrush(bg);
			p.drawRoundedRect(r, 12, 12);

			auto textLeft = r.left() + 9;
			if (!active && (pill.userId != 0 || pill.isOnlinePill)) {
				p.setPen(Qt::NoPen);
				p.setBrush(pill.accent);
				p.drawEllipse(textLeft, r.center().y() - 3, 6, 6);
				textLeft += 10;
			}

			p.setPen(active ? Qt::white : st::windowFg->c);
			const auto text = pillDisplayText(pill);
			p.drawText(
				QRect(textLeft, r.top(), std::max(0, r.right() - textLeft - 7), r.height()),
				Qt::AlignVCenter | Qt::AlignLeft,
				st::dialogsDateFont->elided(text, std::max(0, r.right() - textLeft - 7)));
		}
		p.restore();

		// Subtle horizontal overflow edge fades + clickable mini chevron hints
		const auto maxS = maxScrollX();
		if (maxS > 0) {
			const auto bg = st::windowBg->c;
			const auto bgTrans = QColor(bg.red(), bg.green(), bg.blue(), 0);
			if (_scrollX > 2) {
				QLinearGradient lg(0, 0, 26, 0);
				lg.setColorAt(0.0, bg);
				lg.setColorAt(0.6, bg);
				lg.setColorAt(1.0, bgTrans);
				p.fillRect(QRect(0, 0, 26, height() - st::lineWidth), lg);

				p.setPen(QPen(_hoverLeftArrow ? st::windowFg->c : st::windowSubTextFg->c, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
				const auto cy = (height() - 1) / 2.0;
				p.drawLine(QPointF(11.0, cy - 4.0), QPointF(7.0, cy));
				p.drawLine(QPointF(7.0, cy), QPointF(11.0, cy + 4.0));
			}
			if (_scrollX < maxS - 2) {
				QLinearGradient rg(width() - 26, 0, width(), 0);
				rg.setColorAt(0.0, bgTrans);
				rg.setColorAt(0.4, bg);
				rg.setColorAt(1.0, bg);
				p.fillRect(QRect(width() - 26, 0, 26, height() - st::lineWidth), rg);

				p.setPen(QPen(_hoverRightArrow ? st::windowFg->c : st::windowSubTextFg->c, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
				const auto cy = (height() - 1) / 2.0;
				const auto rx = width() - 11.0;
				p.drawLine(QPointF(rx, cy - 4.0), QPointF(rx + 4.0, cy));
				p.drawLine(QPointF(rx + 4.0, cy), QPointF(rx, cy + 4.0));
			}
		}

		p.fillRect(0, height() - st::lineWidth, width(), st::lineWidth, st::windowBgOver);
	}

	void wheelEvent(QWheelEvent *e) override {
		const auto maxS = maxScrollX();
		if (maxS <= 0) {
			e->ignore();
			return;
		}
		const auto delta = (e->angleDelta().x() != 0)
			? e->angleDelta().x()
			: e->angleDelta().y();
		if (delta == 0) {
			e->ignore();
			return;
		}
		setScrollX(_scrollX - (delta / 2));
		e->accept();
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		const auto maxS = maxScrollX();
		if (maxS > 0 && _scrollX > 2 && e->pos().x() <= 22) {
			setScrollX(_scrollX - std::max(80, width() / 2));
			return;
		}
		if (maxS > 0 && _scrollX < maxS - 2 && e->pos().x() >= width() - 22) {
			setScrollX(_scrollX + std::max(80, width() / 2));
			return;
		}
		_dragActive = true;
		_dragMoved = false;
		_dragStartX = e->pos().x();
		_dragStartScrollX = _scrollX;
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		if (_dragActive) {
			const auto dx = e->pos().x() - _dragStartX;
			if (std::abs(dx) >= 6) {
				_dragMoved = true;
				setCursor(Qt::ClosedHandCursor);
			}
			if (_dragMoved) {
				setScrollX(_dragStartScrollX - dx);
				return;
			}
		}
		const auto maxS = maxScrollX();
		const auto overL = (maxS > 0 && _scrollX > 2 && e->pos().x() <= 22);
		const auto overR = (maxS > 0 && _scrollX < maxS - 2 && e->pos().x() >= width() - 22);
		auto found = -1;
		if (!overL && !overR) {
			const auto pt = e->pos() + QPoint(_scrollX, 0);
			for (auto i = 0; i < int(_pills.size()); ++i) {
				if (_pills[i].rect.contains(pt)) {
					found = i;
					break;
				}
			}
		}
		if (_hovered != found || _hoverLeftArrow != overL || _hoverRightArrow != overR) {
			_hovered = found;
			_hoverLeftArrow = overL;
			_hoverRightArrow = overR;
			setCursor((found >= 0 || overL || overR) ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void mouseReleaseEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		const auto wasMoved = _dragMoved;
		_dragActive = false;
		_dragMoved = false;
		if (wasMoved) {
			setCursor(style::cur_default);
			update();
			return;
		}
		const auto pt = e->pos() + QPoint(_scrollX, 0);
		for (const auto &pill : _pills) {
			if (pill.rect.contains(pt)) {
				const auto changed = (_selectedUserId != pill.userId
					|| _selectedCategory != pill.category);
				if (changed) {
					_selectedUserId = pill.userId;
					_selectedCategory = pill.category;
					ensureRectVisible(pill.rect);
					if (pill.isOnlinePill) {
						Manager::Instance().refreshOnlineStatuses(true);
					}
					_selectionChanged.fire({});
					update();
				} else if (pill.isOnlinePill) {
					Manager::Instance().refreshOnlineStatuses(true);
				}
				return;
			}
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hovered >= 0 || _hoverLeftArrow || _hoverRightArrow) {
			_hovered = -1;
			_hoverLeftArrow = false;
			_hoverRightArrow = false;
			if (!_dragActive) {
				setCursor(style::cur_default);
			}
			update();
		}
	}

private:
	struct Pill {
		ID userId = 0;
		QString category;
		QString label;
		QColor accent;
		int unread = 0;
		bool isOnlinePill = false;
		QRect rect;
	};

	[[nodiscard]] static QString pillDisplayText(const Pill &pill) {
		if (pill.unread > 0) {
			return u"%1 (%2)"_q.arg(pill.label, Lang::FormatCountToShort(pill.unread).string);
		}
		return pill.label;
	}

	[[nodiscard]] int maxScrollX() const {
		return std::max(0, _contentWidth - width());
	}

	void setScrollX(int next) {
		const auto clamped = std::clamp(next, 0, maxScrollX());
		if (_scrollX != clamped) {
			_scrollX = clamped;
			Manager::Instance().uiState().filterScrollX = _scrollX;
			update();
		}
	}

	void ensureRectVisible(const QRect &r) {
		const auto margin = 24;
		if (r.left() - margin < _scrollX) {
			setScrollX(r.left() - margin);
		} else if (r.right() + margin > _scrollX + width()) {
			setScrollX(r.right() + margin - width());
		}
	}

	void layoutPills() {
		const auto padX = 10;
		const auto gap = 6;
		const auto pillH = 24;
		const auto y = 5;
		auto x = padX;
		for (auto &pill : _pills) {
			const auto text = pillDisplayText(pill);
			const auto extraDot = (pill.userId != 0 || pill.isOnlinePill) ? 10 : 0;
			const auto w = std::min(
				st::dialogsDateFont->width(text) + 18 + extraDot,
				156);
			pill.rect = QRect(x, y, w, pillH);
			x += w + gap;
		}
		_contentWidth = x + padX - gap;
		_scrollX = std::clamp(_scrollX, 0, maxScrollX());
		_desiredHeight = (_pills.size() <= 1) ? 0 : kFilterBarHeight;
		if (height() != _desiredHeight) {
			resize(width(), _desiredHeight);
		}
	}

	std::vector<Pill> _pills;
	ID _selectedUserId = 0;
	QString _selectedCategory;
	int _contentWidth = 0;
	int _scrollX = 0;
	int _hovered = -1;
	int _desiredHeight = 0;
	bool _dragActive = false;
	bool _dragMoved = false;
	int _dragStartX = 0;
	int _dragStartScrollX = 0;
	bool _hoverLeftArrow = false;
	bool _hoverRightArrow = false;
	rpl::event_stream<> _selectionChanged;

};

class SectionWidget::ListWidget final : public Ui::RpWidget {
public:
	ListWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		Fn<void()> onBeforeOpenChat,
		Fn<void()> onResetFilter)
	: RpWidget(parent)
	, _controller(controller)
	, _onBeforeOpenChat(std::move(onBeforeOpenChat))
	, _onResetFilter(std::move(onResetFilter))
	, _emptyAddButton(
		this,
		rpl::single(u"Select Chats to Add"_q),
		st::defaultActiveButton)
	, _emptyResetButton(
		this,
		rpl::single(u"Show All Chats"_q),
		st::defaultActiveButton)
	, _avatarPreviewTimer([=] {
		if (_avatarPressPeerId && _avatarPressActiveUid) {
			_avatarPreviewTriggered = true;
			openPeerPreview(
				_avatarPressActiveUid,
				_avatarPressOriginUid,
				_avatarPressSwitched,
				_avatarPressPeerId,
				_avatarPressGlobalPos);
		}
	}) {
		setMouseTracking(true);
		_emptyAddButton->setClickedCallback([=] {
			ShowUnifiedHubBox(_controller);
		});
		_emptyResetButton->setClickedCallback([=] {
			if (_onResetFilter) {
				_onResetFilter();
			}
		});
		_emptyAddButton->hide();
		_emptyResetButton->hide();
	}

	void setFilter(ID userId, const QString &category, const QString &query) {
		_filterUserId = userId;
		_filterCategory = category;
		_query = query.trimmed().toLower();
		rebuild();
	}

	void rebuild() {
		clearAvatarPressState();
		auto &manager = Manager::Instance();
		const auto &entries = manager.entries();
		const auto nowSec = base::unixtime::now();

		std::map<std::pair<ID, ID>, Ui::PeerUserpicView> oldViews;
		for (auto &row : _rows) {
			oldViews.emplace(
				std::make_pair(row.originUserId, row.rawPeerId),
				std::move(row.userpic));
		}
		_rows.clear();

		auto &switcher = Ayu::UnifiedAccountSwitcher::Controller::Instance();
		for (const auto &entry : entries) {
			const auto peerId = PeerIdFromRaw(entry.peerId);
			const auto originUid = entry.userId;
			const auto activeUid = static_cast<ID>(switcher.effectiveAccountForEntry(
				static_cast<uint64_t>(originUid),
				peerId));
			const auto isSwitched = (activeUid != originUid);

			if (_filterUserId && originUid != _filterUserId && activeUid != _filterUserId) {
				continue;
			}
			const auto meta = manager.chatMeta(originUid, peerId);
			const auto onlineFilter = (_filterCategory == u"__online__"_q);
			if (!_filterCategory.isEmpty() && !onlineFilter && meta.category != _filterCategory) {
				continue;
			}
			auto peer = manager.resolvePeer(activeUid, peerId);
			if (!peer && isSwitched) {
				peer = manager.resolvePeer(originUid, peerId);
			}
			const auto u = peer ? peer->asUser() : nullptr;
			const auto isOnline = u
				&& !u->isBot()
				&& !u->isSelf()
				&& !u->lastseen().isHidden()
				&& u->lastseen().isOnline(nowSec);
			if (onlineFilter && !isOnline) {
				continue;
			}
			auto history = manager.resolveHistory(activeUid, peerId);
			if (!history && isSwitched) {
				history = manager.resolveHistory(originUid, peerId);
			}
			const auto accountName = manager.accountDisplayName(activeUid);
			const auto originAccountName = manager.accountDisplayName(originUid);
			const auto title = peer
				? peer->name()
				: u"Chat #%1"_q.arg(entry.peerId);

			if (!_query.isEmpty()
				&& !title.toLower().contains(_query)
				&& !accountName.toLower().contains(_query)
				&& !originAccountName.toLower().contains(_query)
				&& !meta.crmTag.toLower().contains(_query)
				&& !meta.category.toLower().contains(_query)
				&& !meta.crmNote.toLower().contains(_query)) {
				continue;
			}

			const auto unread = history ? std::max(0, history->unreadCount()) : 0;
			const auto resolved = ResolveRowPreview(
				manager,
				activeUid,
				originUid,
				isSwitched,
				peerId,
				history);
			const auto &preview = resolved.text;
			const auto lastDate = resolved.date;

			Row row;
			row.originUserId = originUid;
			row.activeUserId = activeUid;
			row.isSwitched = isSwitched;
			row.rawPeerId = entry.peerId;
			row.peerId = peerId;
			row.title = title;
			row.accountName = accountName;
			row.originAccountName = originAccountName;
			row.accountColor = manager.accountAccentColor(
				activeUid,
				isSwitched ? -1 : entry.customColor);
			row.crmTag = meta.crmTag;
			row.category = meta.category;
			row.pinned = meta.pinned;
			row.isOnline = isOnline;
			row.pinnedOrder = entry.pinnedOrder;
			row.lastDate = lastDate;
			row.preview = preview;
			row.timeText = FormatShortTime(lastDate);
			row.unreadCount = unread;
			row.sendState = resolved.sendState;

			if (const auto it = oldViews.find({ originUid, entry.peerId });
				it != oldViews.end()) {
				row.userpic = std::move(it->second);
			}
			_rows.push_back(std::move(row));
		}

		// Default: newest activity first (pinned chats at top, then descending lastDate)
		const auto sortNewest = Ayu::UnifiedSettings::Store::Instance().isUnifiedHubSortNewestFirstFast();
		if (sortNewest) {
			std::stable_sort(_rows.begin(), _rows.end(), [](
					const Row &a,
					const Row &b) {
				return CompareHubRows(
					HubRowSortKey{ a.pinned, static_cast<int64_t>(a.lastDate), a.pinnedOrder },
					HubRowSortKey{ b.pinned, static_cast<int64_t>(b.lastDate), b.pinnedOrder },
					true);
			});
		}

		if (_hovered >= int(_rows.size())) {
			_hovered = -1;
		}
		syncActiveRowIndexLocked();
		updateLayoutHeight();
		update();
	}

	void syncActiveChat() {
		const auto oldIdx = _activeRowIndex;
		syncActiveRowIndexLocked();
		if (oldIdx != _activeRowIndex) {
			updateRow(oldIdx);
			updateRow(_activeRowIndex);
		}
	}

	// Instant (<16ms) in-place activity update on message send/receive/edit/delete — zero full rebuild!
	bool onPeerActivity(ID accId, PeerId peerId) {
		auto &manager = Manager::Instance();
		const auto nowSec = base::unixtime::now();
		auto anyChanged = false;
		auto anyDateChanged = false;
		std::vector<int> touchedIndices;

		for (auto i = 0; i < int(_rows.size()); ++i) {
			auto &row = _rows[i];
			if (row.peerId != peerId
				|| (row.activeUserId != accId && row.originUserId != accId)) {
				continue;
			}
			auto history = manager.resolveHistory(row.activeUserId, row.peerId);
			if (!history && row.isSwitched) {
				history = manager.resolveHistory(row.originUserId, row.peerId);
			}
			if (!history
				&& !manager.instantPreviewFor(row.activeUserId, row.peerId)
				&& (!row.isSwitched || !manager.instantPreviewFor(row.originUserId, row.peerId))) {
				continue;
			}

			const auto resolved = ResolveRowPreview(
				manager,
				row.activeUserId,
				row.originUserId,
				row.isSwitched,
				row.peerId,
				history);
			const auto unread = history ? std::max(0, history->unreadCount()) : row.unreadCount;
			auto peer = manager.resolvePeer(row.activeUserId, row.peerId);
			if (!peer && row.isSwitched) {
				peer = manager.resolvePeer(row.originUserId, row.peerId);
			}
			const auto u = peer ? peer->asUser() : nullptr;
			const auto isOnline = u
				&& !u->isBot()
				&& !u->isSelf()
				&& !u->lastseen().isHidden()
				&& u->lastseen().isOnline(nowSec);
			const auto timeText = FormatShortTime(resolved.date);
			const auto changed = (row.lastDate != resolved.date)
				|| (row.unreadCount != unread)
				|| (row.preview != resolved.text)
				|| (row.timeText != timeText)
				|| (row.isOnline != isOnline)
				|| (row.sendState != resolved.sendState);
			if (!changed) {
				continue;
			}
			if (row.lastDate != resolved.date) {
				anyDateChanged = true;
			}
			row.lastDate = resolved.date;
			row.unreadCount = unread;
			row.preview = resolved.text;
			row.timeText = timeText;
			row.isOnline = isOnline;
			row.sendState = resolved.sendState;
			anyChanged = true;
			touchedIndices.push_back(i);
		}
		if (!anyChanged) {
			return false;
		}

		const auto sortNewest = Ayu::UnifiedSettings::Store::Instance().isUnifiedHubSortNewestFirstFast();
		if (sortNewest && anyDateChanged && _rows.size() > 1) {
			std::vector<std::pair<ID, PeerId>> beforeOrder;
			beforeOrder.reserve(_rows.size());
			for (const auto &r : _rows) {
				beforeOrder.emplace_back(r.originUserId, r.peerId);
			}
			std::stable_sort(_rows.begin(), _rows.end(), [](
					const Row &a,
					const Row &b) {
				return CompareHubRows(
					HubRowSortKey{ a.pinned, static_cast<int64_t>(a.lastDate), a.pinnedOrder },
					HubRowSortKey{ b.pinned, static_cast<int64_t>(b.lastDate), b.pinnedOrder },
					true);
			});
			syncActiveRowIndexLocked();
			if (underMouse()) {
				_hovered = rowAt(mapFromGlobal(QCursor::pos()).y());
			}
			auto lo = int(_rows.size());
			auto hi = -1;
			for (auto i = 0; i < int(_rows.size()); ++i) {
				if (beforeOrder[i].first != _rows[i].originUserId
					|| beforeOrder[i].second != _rows[i].peerId) {
					lo = std::min(lo, i);
					hi = std::max(hi, i);
				}
			}
			for (const auto idx : touchedIndices) {
				lo = std::min(lo, idx);
				hi = std::max(hi, idx);
			}
			if (hi >= lo) {
				update(0, lo * kRowHeight, width(), (hi - lo + 1) * kRowHeight);
			}
		} else {
			for (const auto idx : touchedIndices) {
				updateRow(idx);
			}
		}
		return true;
	}

	void onPeerVisualUpdate(ID accId, PeerId peerId) {
		auto &manager = Manager::Instance();
		for (auto i = 0; i < int(_rows.size()); ++i) {
			auto &row = _rows[i];
			if (row.peerId != peerId
				|| (row.activeUserId != accId && row.originUserId != accId)) {
				continue;
			}
			auto peer = manager.resolvePeer(row.activeUserId, row.peerId);
			if (!peer && row.isSwitched) {
				peer = manager.resolvePeer(row.originUserId, row.peerId);
			}
			if (peer) {
				const auto nextTitle = peer->name();
				if (!nextTitle.isEmpty()) {
					row.title = nextTitle;
				}
			}
			updateRow(i);
		}
	}

	void refreshLiveBadgesInPlace() {
		auto &manager = Manager::Instance();
		const auto nowSec = base::unixtime::now();
		for (auto i = 0; i < int(_rows.size()); ++i) {
			auto &row = _rows[i];
			auto peer = manager.resolvePeer(row.activeUserId, row.peerId);
			if (!peer && row.isSwitched) {
				peer = manager.resolvePeer(row.originUserId, row.peerId);
			}
			const auto u = peer ? peer->asUser() : nullptr;
			const auto isOnline = u
				&& !u->isBot()
				&& !u->isSelf()
				&& !u->lastseen().isHidden()
				&& u->lastseen().isOnline(nowSec);
			auto history = manager.resolveHistory(row.activeUserId, row.peerId);
			if (!history && row.isSwitched) {
				history = manager.resolveHistory(row.originUserId, row.peerId);
			}
			const auto unread = history ? std::max(0, history->unreadCount()) : row.unreadCount;
			const auto resolved = ResolveRowPreview(
				manager,
				row.activeUserId,
				row.originUserId,
				row.isSwitched,
				row.peerId,
				history);
			auto changed = (row.isOnline != isOnline
				|| row.unreadCount != unread
				|| row.sendState != resolved.sendState);
			row.isOnline = isOnline;
			row.unreadCount = unread;
			row.sendState = resolved.sendState;
			if (row.lastDate == 0 && (resolved.date > 0 || !resolved.text.isEmpty())) {
				row.lastDate = resolved.date;
				row.preview = resolved.text;
				row.timeText = FormatShortTime(resolved.date);
				changed = true;
			}
			if (changed) {
				updateRow(i);
			}
		}
	}

protected:
	void resizeEvent(QResizeEvent *e) override {
		updateEmptyButtonPosition();
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::windowBg);

		if (_rows.empty()) {
			p.setFont(st::normalFont);
			p.setPen(st::windowSubTextFg);
			const auto noEntriesAtAll = Manager::Instance().entries().empty();
			QString msg;
			if (noEntriesAtAll) {
				msg = u"No chats added to Unified Hub yet.\nRight-click any chat or click below to pick chats."_q;
			} else if (_filterCategory == u"__online__"_q) {
				msg = u"No unified contacts are online right now.\n(Contacts who hide their last seen cannot be detected as online.)"_q;
			} else {
				msg = u"No unified chats match your active filter."_q;
			}
			p.drawText(
				QRect(18, 38, std::max(0, width() - 36), 66),
				Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
				msg);
			return;
		}

		auto &manager = Manager::Instance();

		for (auto i = 0; i < int(_rows.size()); ++i) {
			const auto y = i * kRowHeight;
			const auto rowRect = QRect(0, y, width(), kRowHeight);
			if (!e->rect().intersects(rowRect)) {
				continue;
			}
			auto &row = _rows[i];
			const auto isActive = (i == _activeRowIndex);
			const auto isHovered = (i == _hovered);

			if (isActive) {
				p.fillRect(rowRect, st::dialogsBgActive);
			} else if (isHovered) {
				p.fillRect(rowRect, st::dialogsBgOver);
			}

			// Avatar + optional Avatar Recency Ring (O(1))
			const auto photoX = kRowPaddingX;
			const auto photoY = y + (kRowHeight - kPhotoSize) / 2;
			auto peer = manager.resolvePeer(row.activeUserId, row.peerId);
			if (!peer && row.isSwitched) {
				peer = manager.resolvePeer(row.originUserId, row.peerId);
			}
			const auto ringState = peer
				? Ayu::AvatarRecencyRing::ComputeForPeer(peer)
				: Ayu::AvatarRecencyRing::RingVisualState{};
			if (peer) {
				if (ringState.visible) {
					const auto inset = 3;
					const auto innerSize = kPhotoSize - inset * 2;
					peer->paintUserpicLeft(
						p,
						row.userpic,
						photoX + inset,
						photoY + inset,
						width(),
						innerSize);
					Ayu::AvatarRecencyRing::PaintRingState(
						p,
						QRectF(photoX + inset, photoY + inset, innerSize, innerSize),
						ringState,
						2.0f,
						2.0f,
						true,
						width());
				} else {
					peer->paintUserpicLeft(
						p,
						row.userpic,
						photoX,
						photoY,
						width(),
						kPhotoSize);
				}
			} else {
				p.setPen(Qt::NoPen);
				p.setBrush(row.accountColor);
				p.drawEllipse(photoX, photoY, kPhotoSize, kPhotoSize);
				p.setPen(Qt::white);
				p.setFont(st::semiboldFont);
				p.drawText(
					QRect(photoX, photoY, kPhotoSize, kPhotoSize),
					Qt::AlignCenter,
					row.title.left(1).toUpper());
			}

			// Genuine live green online dot on bottom-right of avatar (account dot removed)
			if (row.isOnline) {
				const auto onSize = 11;
				const auto onX = photoX + kPhotoSize - onSize + 2;
				const auto onY = photoY + kPhotoSize - onSize + 2;
				p.setPen(QPen(
					isActive ? st::dialogsBgActive->c : st::windowBg->c,
					2.0));
				p.setBrush(QColor(0x22, 0xC5, 0x5E));
				p.drawEllipse(onX, onY, onSize, onSize);
			}

			const auto contentLeft = photoX + kPhotoSize + 10;
			const auto contentRight = width() - kRowPaddingX;
			const auto contentWidth = std::max(0, contentRight - contentLeft);

			// ---- ROW 1: [Pin] Chat Title + [Account Pill] + [✓/✓✓] + Timestamp ----
			auto rightEdge1 = contentRight;
			if (!row.timeText.isEmpty()) {
				p.setFont(st::dialogsDateFont);
				const auto timeW = st::dialogsDateFont->width(row.timeText);
				p.setPen(isActive ? st::dialogsDateFgActive : st::dialogsDateFg);
				p.drawText(
					QRect(rightEdge1 - timeW, y + 10, timeW, 20),
					Qt::AlignVCenter | Qt::AlignRight,
					row.timeText);
				rightEdge1 -= timeW + 4;
			}
			if (row.sendState != RowSendState::None) {
				const auto &stateIcon = (row.sendState == RowSendState::Sending)
					? Dialogs::ThreeStateIcon(st::dialogsSendingIcon, isActive, isHovered)
					: (row.sendState == RowSendState::Sent)
					? Dialogs::ThreeStateIcon(st::dialogsSentIcon, isActive, isHovered)
					: Dialogs::ThreeStateIcon(st::dialogsReceivedIcon, isActive, isHovered);
				const auto iconW = stateIcon.width();
				const auto iconH = stateIcon.height();
				stateIcon.paint(
					p,
					rightEdge1 - iconW,
					y + 10 + (20 - iconH) / 2,
					width());
				rightEdge1 -= iconW + 4;
			} else if (!row.timeText.isEmpty()) {
				rightEdge1 -= 2;
			}

			p.setFont(st::dialogsDateFont);
			const auto maxPillW = std::min(96, std::max(0, contentWidth / 3));
			if (maxPillW >= 28) {
				const auto rawPill = row.isSwitched
					? (QString::fromUtf8("⇄ ") + QChar(0x2068) + row.accountName + QChar(0x2069))
					: (QChar(0x2068) + row.accountName + QChar(0x2069));
				const auto pillText = st::dialogsDateFont->elided(
					rawPill,
					std::max(0, maxPillW - 10));
				const auto pillW = std::min(
					st::dialogsDateFont->width(pillText) + 10,
					maxPillW);
				const auto pillRect = QRect(rightEdge1 - pillW, y + 11, pillW, 18);
				p.setPen(Qt::NoPen);
				p.setBrush(isActive
					? QColor(255, 255, 255, 48)
					: QColor(row.accountColor.red(), row.accountColor.green(), row.accountColor.blue(), 34));
				p.drawRoundedRect(pillRect, 6, 6);
				p.setPen(isActive ? Qt::white : row.accountColor);
				p.drawText(pillRect, Qt::AlignCenter, pillText);
				rightEdge1 -= pillW + 6;
			}

			const auto titleAvail = std::max(0, rightEdge1 - contentLeft);
			const auto isolatedTitle = QChar(0x2068) + row.title + QChar(0x2069);
			const auto displayTitle = row.pinned
				? (QString::fromUtf8("📌 ") + isolatedTitle)
				: isolatedTitle;
			p.setFont(st::semiboldFont);
			p.setPen(isActive ? st::dialogsNameFgActive : st::dialogsNameFg);
			p.drawText(
				QRect(contentLeft, y + 10, titleAvail, 20),
				Qt::AlignVCenter | Qt::AlignLeft,
				st::semiboldFont->elided(displayTitle, titleAvail));

			// ---- ROW 2: Last message preview + [CRM Tag] + [Unread Badge] ----
			auto rightEdge2 = contentRight;
			if (row.unreadCount > 0) {
				auto badgeStyle = Ui::UnreadBadgeStyle();
				badgeStyle.font = st::mainMenuBadgeFont;
				badgeStyle.size = st::mainMenuBadgeSize;
				badgeStyle.sizeId = Ui::UnreadBadgeSize::MainMenu;
				badgeStyle.active = isActive;
				const auto countStr = Lang::FormatCountToShort(
					row.unreadCount).string;
				const auto badgeSize = Ui::CountUnreadBadgeSize(
					countStr,
					badgeStyle);
				Ui::PaintUnreadBadge(
					p,
					countStr,
					rightEdge2,
					y + 36,
					badgeStyle);
				rightEdge2 -= badgeSize.width() + 6;
			}

			if (!row.crmTag.isEmpty() && rightEdge2 - contentLeft > 80) {
				p.setFont(st::dialogsDateFont);
				const auto maxTagW = std::min(88, (rightEdge2 - contentLeft) / 3);
				const auto tagText = st::dialogsDateFont->elided(
					row.crmTag,
					std::max(0, maxTagW - 10));
				const auto tagW = std::min(
					st::dialogsDateFont->width(tagText) + 10,
					maxTagW);
				const auto tagRect = QRect(rightEdge2 - tagW, y + 36, tagW, 18);
				const auto tagColor = QColor(0xF5, 0x9E, 0x0B);
				p.setPen(Qt::NoPen);
				p.setBrush(isActive
					? QColor(255, 255, 255, 44)
					: QColor(tagColor.red(), tagColor.green(), tagColor.blue(), 38));
				p.drawRoundedRect(tagRect, 6, 6);
				p.setPen(isActive ? Qt::white : tagColor);
				p.drawText(tagRect, Qt::AlignCenter, tagText);
				rightEdge2 -= tagW + 6;
			}

			const auto previewAvail = std::max(0, rightEdge2 - contentLeft);
			p.setFont(st::dialogsTextFont);
			p.setPen(isActive ? st::dialogsTextFgActive : st::dialogsTextFg);
			p.drawText(
				QRect(contentLeft, y + 36, previewAvail, 20),
				Qt::AlignVCenter | Qt::AlignLeft,
				st::dialogsTextFont->elided(
					row.preview.isEmpty()
						? Ayu::UnifiedI18n::Tr(u"Open chat"_q, u"فتح المحادثة"_q)
						: row.preview,
					previewAvail));

			if (!isActive && i + 1 < int(_rows.size())) {
				p.fillRect(
					contentLeft,
					y + kRowHeight - st::lineWidth,
					std::max(0, width() - contentLeft),
					st::lineWidth,
					st::windowBgOver);
			}
		}
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		if (_avatarPreviewTimer.isActive()
			&& (e->pos() - _avatarPressPos).manhattanLength() > 8) {
			clearAvatarPressState();
		}
		const auto idx = rowAt(e->pos().y());
		if (_hovered != idx) {
			const auto prev = _hovered;
			_hovered = idx;
			setCursor(_hovered >= 0 ? style::cur_pointer : style::cur_default);
			updateRow(prev);
			updateRow(_hovered);
		}
	}

	void leaveEventHook(QEvent *e) override {
		clearAvatarPressState();
		if (_hovered >= 0) {
			const auto prev = _hovered;
			_hovered = -1;
			setCursor(style::cur_default);
			updateRow(prev);
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		const auto idx = rowAt(e->pos().y());
		if (idx < 0 || idx >= int(_rows.size())) {
			return;
		}
		const auto &row = _rows[idx];
		const auto mods = e->modifiers();
		if (Ayu::ChatPreviewGhost::IsChatPreviewAltClick(
				true,
				bool(mods & Qt::AltModifier),
				bool(mods & Qt::ControlModifier),
				bool(mods & Qt::ShiftModifier),
				bool(mods & Qt::MetaModifier))) {
			clearAvatarPressState();
			openPeerPreview(
				row.activeUserId,
				row.originUserId,
				row.isSwitched,
				row.peerId,
				e->globalPos());
			return;
		}
		const auto avatarRect = QRect(
			kRowPaddingX,
			idx * kRowHeight + (kRowHeight - kPhotoSize) / 2,
			kPhotoSize,
			kPhotoSize);
		if (avatarRect.contains(e->pos())) {
			_avatarPressActiveUid = row.activeUserId;
			_avatarPressOriginUid = row.originUserId;
			_avatarPressSwitched = row.isSwitched;
			_avatarPressPeerId = row.peerId;
			_avatarPressPos = e->pos();
			_avatarPressGlobalPos = e->globalPos();
			_avatarPreviewTriggered = false;
			_avatarPreviewTimer.callOnce(450);
			return;
		}
		openRowChat(idx);
	}

	void mouseReleaseEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		_avatarPreviewTimer.cancel();
		const auto activeUid = _avatarPressActiveUid;
		const auto peerId = _avatarPressPeerId;
		const auto triggered = _avatarPreviewTriggered;
		clearAvatarPressState();
		if (peerId && activeUid && !triggered) {
			const auto idx = rowAt(e->pos().y());
			if (idx >= 0
				&& idx < int(_rows.size())
				&& _rows[idx].activeUserId == activeUid
				&& _rows[idx].peerId == peerId) {
				openRowChat(idx);
			}
		}
	}

	void contextMenuEvent(QContextMenuEvent *e) override {
		clearAvatarPressState();
		const auto idx = rowAt(e->pos().y());
		if (idx < 0 || idx >= int(_rows.size())) {
			return;
		}
		const auto originUserId = _rows[idx].originUserId;
		const auto activeUserId = _rows[idx].activeUserId;
		const auto isSwitched = _rows[idx].isSwitched;
		const auto peerId = _rows[idx].peerId;
		const auto accountName = _rows[idx].accountName;
		const auto originAccountName = _rows[idx].originAccountName;
		const auto isPinned = _rows[idx].pinned;
		const auto sortNewest = Ayu::UnifiedSettings::Store::Instance().isUnifiedHubSortNewestFirstFast();
		const auto globalPos = e->globalPos();

		_menu = base::make_unique_q<Ui::PopupMenu>(
			this,
			st::popupMenuExpandedSeparator);
		const auto addAction = Ui::Menu::CreateAddActionCallback(_menu.get());
		addAction(Ayu::UnifiedI18n::Tr(u"Preview Chat (Ghost)"_q, u"معاينة المحادثة (شبحي)"_q), [=] {
			openPeerPreview(activeUserId, originUserId, isSwitched, peerId, globalPos);
		}, &st::menuIconInfo);
		addAction(Ayu::UnifiedI18n::Tr(u"Open Chat"_q, u"فتح المحادثة"_q), [=] {
			if (_onBeforeOpenChat) {
				_onBeforeOpenChat();
			}
			_controller->window().openUnifiedChat(activeUserId, peerId);
		}, &st::menuIconProfile);

		if (Ayu::UnifiedSettings::Store::Instance().isUnifiedInChatAccountSwitcherEnabledFast()) {
			addAction(
				Ayu::UnifiedI18n::Tr(
					u"Switch Messaging Account..."_q,
					u"تبديل حساب المراسلة..."_q),
				[=] {
					auto peer = Manager::Instance().resolvePeer(activeUserId, peerId);
					if (!peer) {
						peer = Manager::Instance().resolvePeer(originUserId, peerId);
					}
					if (peer) {
						Ayu::UnifiedAccountSwitcher::Controller::Instance()
							.showAccountPickerBox(
								_controller,
								peer,
								static_cast<uint64_t>(originUserId));
					}
				},
				&st::menuIconGroups);
			if (isSwitched) {
				addAction(
					Ayu::UnifiedI18n::Tr(
						u"Reset to Original (%1)"_q,
						u"العودة للحساب الأصلي (%1)"_q)
							.arg(QChar(0x2068) + originAccountName + QChar(0x2069)),
					[=] {
						if (_onBeforeOpenChat) {
							_onBeforeOpenChat();
						}
						Ayu::UnifiedAccountSwitcher::Controller::Instance()
							.switchOpenChatToAccount(
								_controller,
								static_cast<uint64_t>(originUserId),
								peerId,
								static_cast<uint64_t>(originUserId));
					},
					&st::menuIconRestore);
			}
		}

		addAction(u"CRM Note & Category..."_q, [=] {
			ShowChatCrmBox(_controller, originUserId, peerId);
		}, &st::menuIconAddToFolder);

		addAction(
			isPinned ? u"Unpin from Top"_q : u"Pin to Top"_q,
			[=] {
				Manager::Instance().toggleChatPinned(originUserId, peerId);
			},
			isPinned ? &st::menuIconUnpin : &st::menuIconPin);

		addAction(
			sortNewest
				? Ayu::UnifiedI18n::Tr(
					u"Sort: Newest First (Switch to Manual)"_q,
					u"الترتيب: الأحدث أولاً (تبديل ليدوي)"_q)
				: Ayu::UnifiedI18n::Tr(
					u"Sort: Manual (Switch to Newest First)"_q,
					u"الترتيب: يدوي (تبديل للأحدث أولاً)"_q),
			[=] {
				auto s = Ayu::UnifiedSettings::Store::Instance().visualAndHub();
				s.unifiedHubSortNewestFirst = !sortNewest;
				Ayu::UnifiedSettings::Store::Instance().setVisualAndHub(s);
			},
			&st::menuIconSchedule);

		if (!sortNewest && idx > 0) {
			addAction(u"Move Up"_q, [=] {
				Manager::Instance().moveChat(originUserId, peerId, -1);
			}, &st::menuIconPin);
		}
		if (!sortNewest && idx + 1 < int(_rows.size())) {
			addAction(u"Move Down"_q, [=] {
				Manager::Instance().moveChat(originUserId, peerId, 1);
			}, &st::menuIconUnpin);
		}
		addAction(u"Switch to %1"_q.arg(accountName), [=] {
			const auto win = &_controller->window();
			crl::on_main(win, [win, activeUserId] {
				win->setUnifiedHubMode(false);
				if (const auto account = Manager::Instance().resolveAccount(activeUserId)) {
					Core::App().domain().maybeActivate(account);
				}
			});
		}, &st::menuIconSettings);
		addAction({
			.text = u"Remove from Unified Hub"_q,
			.handler = [=] {
				Manager::Instance().removeChat(originUserId, peerId);
			},
			.icon = &st::menuIconDelete,
			.isAttention = true,
		});
		_menu->popup(e->globalPos());
	}

private:
	struct Row {
		ID originUserId = 0;
		ID activeUserId = 0;
		bool isSwitched = false;
		ID rawPeerId = 0;
		PeerId peerId = 0;
		QString title;
		QString accountName;
		QString originAccountName;
		QColor accountColor;
		QString crmTag;
		QString category;
		bool pinned = false;
		bool isOnline = false;
		int pinnedOrder = 0;
		TimeId lastDate = 0;
		QString preview;
		QString timeText;
		int unreadCount = 0;
		RowSendState sendState = RowSendState::None;
		mutable Ui::PeerUserpicView userpic;
	};

	[[nodiscard]] int rowAt(int y) const {
		if (y < 0 || _rows.empty()) {
			return -1;
		}
		const auto idx = y / kRowHeight;
		return (idx >= 0 && idx < int(_rows.size())) ? idx : -1;
	}

	void updateRow(int idx) {
		if (idx >= 0 && idx < int(_rows.size())) {
			update(0, idx * kRowHeight, width(), kRowHeight);
		}
	}

	void syncActiveRowIndexLocked() {
		const auto activeUserId = static_cast<ID>(
			_controller->session().userId().bare);
		const auto activePeer = _controller->activeChatCurrent().peer();
		const auto activePeerId = activePeer ? activePeer->id : PeerId(0);
		_activeRowIndex = -1;
		if (!activePeerId) {
			return;
		}
		for (auto i = 0; i < int(_rows.size()); ++i) {
			if (_rows[i].activeUserId == activeUserId
				&& _rows[i].peerId == activePeerId) {
				_activeRowIndex = i;
				return;
			}
		}
	}

	void updateLayoutHeight() {
		const auto noEntriesAtAll = Manager::Instance().entries().empty();
		const auto showAdd = _rows.empty() && noEntriesAtAll;
		const auto showReset = _rows.empty() && !noEntriesAtAll;
		_emptyAddButton->setVisible(showAdd);
		_emptyResetButton->setVisible(showReset);
		const auto targetH = _rows.empty()
			? 196
			: int(_rows.size()) * kRowHeight + 8;
		if (height() != targetH) {
			resize(width(), targetH);
		}
		updateEmptyButtonPosition();
	}

	void updateEmptyButtonPosition() {
		if (_emptyAddButton->isVisible()) {
			_emptyAddButton->moveToLeft(
				(width() - _emptyAddButton->width()) / 2,
				118);
		}
		if (_emptyResetButton->isVisible()) {
			_emptyResetButton->moveToLeft(
				(width() - _emptyResetButton->width()) / 2,
				118);
		}
	}

	void clearAvatarPressState() {
		_avatarPreviewTimer.cancel();
		_avatarPressActiveUid = 0;
		_avatarPressOriginUid = 0;
		_avatarPressSwitched = false;
		_avatarPressPeerId = PeerId(0);
		_avatarPreviewTriggered = false;
	}

	void openRowChat(int idx) {
		if (idx < 0 || idx >= int(_rows.size())) {
			return;
		}
		if (_onBeforeOpenChat) {
			_onBeforeOpenChat();
		}
		const auto prevActive = _activeRowIndex;
		_activeRowIndex = idx;
		if (prevActive != _activeRowIndex) {
			updateRow(prevActive);
			updateRow(_activeRowIndex);
		}
		const auto activeUid = _rows[idx].activeUserId;
		const auto peerId = _rows[idx].peerId;
		_controller->window().openUnifiedChat(activeUid, peerId);
	}

	void openPeerPreview(
			ID activeUid,
			ID originUid,
			bool isSwitched,
			PeerId peerId,
			QPoint globalPos) {
		if (!peerId || !activeUid) {
			return;
		}
		auto &manager = Manager::Instance();
		auto history = manager.resolveHistory(activeUid, peerId);
		auto previewUid = activeUid;
		if (!history && isSwitched) {
			history = manager.resolveHistory(originUid, peerId);
			previewUid = originUid;
		}
		if (!history) {
			return;
		}

		_previewMenu = nullptr;
		auto preview = HistoryView::MakeChatPreview(_controller->content(), history);
		if (!preview.menu) {
			return;
		}
		_previewMenu = std::move(preview.menu);
		const auto weakSelf = QPointer<ListWidget>(this);
		const auto weakMenu = base::make_weak(_previewMenu.get());
		const auto weakThread = base::make_weak(history->asThread());
		const auto weakController = base::make_weak(_controller);
		std::move(
			preview.actions
		) | rpl::on_next([=](HistoryView::ChatPreviewAction action) {
			if (const auto controller = weakController.get()) {
				if (const auto thread = weakThread.get()) {
					const auto sameAccount = (static_cast<ID>(controller->session().userId().bare) == previewUid);
					if (action.cancel) {
					} else if (action.markRead) {
						MarkAsReadMenu::MarkAsReadThread(thread);
					} else if (action.markUnread) {
						if (const auto h = thread->asHistory()) {
							h->owner().histories().changeDialogUnreadMark(h, true);
						}
					} else if (sameAccount) {
						if (action.openInfo) {
							controller->showPeerInfo(thread);
						} else if (const auto item = thread->owner().message(action.openItemId)) {
							controller->showMessage(item);
						} else {
							controller->showThread(thread);
						}
					} else {
						if (weakSelf && weakSelf->_onBeforeOpenChat) {
							weakSelf->_onBeforeOpenChat();
						}
						controller->window().openUnifiedChat(previewUid, peerId);
					}
				}
			}
			if (const auto strong = weakMenu.get()) {
				strong->hideMenu();
			}
		}, _previewMenu->lifetime());
		_previewMenu->popup(globalPos);
	}

	const not_null<Window::SessionController*> _controller;
	Fn<void()> _onBeforeOpenChat;
	Fn<void()> _onResetFilter;
	object_ptr<Ui::RoundButton> _emptyAddButton;
	object_ptr<Ui::RoundButton> _emptyResetButton;
	base::unique_qptr<Ui::PopupMenu> _menu;
	base::unique_qptr<Ui::PopupMenu> _previewMenu;
	base::Timer _avatarPreviewTimer;
	ID _avatarPressActiveUid = 0;
	ID _avatarPressOriginUid = 0;
	bool _avatarPressSwitched = false;
	PeerId _avatarPressPeerId = PeerId(0);
	QPoint _avatarPressPos;
	QPoint _avatarPressGlobalPos;
	bool _avatarPreviewTriggered = false;
	std::vector<Row> _rows;
	ID _filterUserId = 0;
	QString _filterCategory;
	QString _query;
	int _hovered = -1;
	int _activeRowIndex = -1;

};

object_ptr<Window::SectionWidget> SectionMemento::createWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		Window::Column column,
		const QRect &geometry) {
	auto result = object_ptr<SectionWidget>(parent, controller);
	result->setGeometry(geometry);
	return result;
}

SectionWidget::SectionWidget(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Window::SectionWidget(parent, controller)
, _topBar(this, controller)
, _search(
	this,
	st::dialogsFilter,
	rpl::single(u"Search unified chats..."_q))
, _searchClear(this, st::dialogsCancelSearch)
, _accountFilter(this)
, _scroll(this)
, _list(_scroll->setOwnedWidget(
	object_ptr<ListWidget>(
		_scroll.data(),
		controller,
		[=] { saveUiState(); },
		[=] {
			_search->setText(QString());
			_accountFilter->resetToAll();
		})))
, _ringRepaintTimer([=] {
	if (isVisible()
		&& Ayu::UnifiedSettings::Store::Instance().isAvatarRecencyRingEnabledFast()) {
		_list->update();
	}
})
, _onlineDebounceTimer([=] {
	onOnlineStatusDebounced();
}) {
	// Restore UI state seamlessly across account switches (prevents scroll-to-top jump!)
	const auto saved = Manager::Instance().uiState();
	_restoringState = true;
	_accountFilter->restoreSelection(
		saved.filterUserId,
		saved.filterCategory,
		saved.filterScrollX);
	if (!saved.searchQuery.isEmpty()) {
		_search->setText(saved.searchQuery);
	}
	_searchClear->toggle(!_search->getLastText().isEmpty(), anim::type::instant);
	_searchClear->setClickedCallback([=] {
		_search->setText(QString());
		_search->setFocusFast();
	});

	_search->changes(
	) | rpl::on_next([=] {
		const auto txt = _search->getLastText();
		_searchClear->toggle(!txt.isEmpty(), anim::type::normal);
		_list->setFilter(
			_accountFilter->selectedUserId(),
			_accountFilter->selectedCategory(),
			txt);
		saveUiState();
	}, lifetime());

	_accountFilter->selectionChanged(
	) | rpl::on_next([=] {
		_list->setFilter(
			_accountFilter->selectedUserId(),
			_accountFilter->selectedCategory(),
			_search->getLastText());
		updateControlsGeometry();
		saveUiState();
	}, lifetime());

	_scroll->scrolls(
	) | rpl::on_next([=] {
		if (!_restoringState) {
			Manager::Instance().uiState().scrollTop = _scroll->scrollTop();
		}
	}, lifetime());

	Ayu::UnifiedSettings::Store::Instance().changes(
	) | rpl::on_next([=] {
		refreshAll();
		updateControlsGeometry();
	}, lifetime());

	Manager::Instance().changes(
	) | rpl::on_next([=] {
		refreshAll();
	}, lifetime());

	Manager::Instance().activityUpdates(
	) | rpl::on_next([=](std::pair<ID, PeerId> updateInfo) {
		if (_list->onPeerActivity(updateInfo.first, updateInfo.second)) {
			updateSubtitle();
		}
	}, lifetime());

	Manager::Instance().peerVisualUpdates(
	) | rpl::on_next([=](std::pair<ID, PeerId> updateInfo) {
		if (isVisible()) {
			_list->onPeerVisualUpdate(updateInfo.first, updateInfo.second);
		}
	}, lifetime());

	// Filtered & debounced live online status updates across ALL logged-in accounts
	Manager::Instance().onlineStatusUpdates(
	) | rpl::on_next([=](PeerId) {
		if (!isVisible()) {
			return;
		}
		if (!_onlineDebounceTimer.isActive()) {
			_onlineDebounceTimer.callOnce(kOnlineDebounceInterval);
		}
	}, lifetime());

	Manager::Instance().unreadBadgeUpdates(
	) | rpl::on_next([=] {
		if (isVisible()) {
			_list->refreshLiveBadgesInPlace();
			updateSubtitle();
			const auto oldFilterH = _accountFilter->desiredHeight();
			_accountFilter->rebuild();
			if (_accountFilter->desiredHeight() != oldFilterH) {
				updateControlsGeometry();
			}
		}
	}, lifetime());

	Ayu::UnifiedAccountSwitcher::Controller::Instance().changes(
	) | rpl::on_next([=] {
		refreshAll();
	}, lifetime());

	controller->activeChatChanges(
	) | rpl::on_next([=] {
		_list->syncActiveChat();
	}, lifetime());

	refreshAll();
	// Fetch fresh server online statuses for unified contacts across all accounts (30s TTL)
	Manager::Instance().refreshOnlineStatuses(false);
	_ringRepaintTimer.callEach(kRingRepaintInterval);

	// Restore scroll position after initial layout settles
	const auto targetScroll = saved.scrollTop;
	const auto weak = QPointer<SectionWidget>(this);
	crl::on_main([=] {
		if (!weak) {
			return;
		}
		if (targetScroll > 0) {
			weak->_scroll->scrollToY(targetScroll);
		}
		weak->_restoringState = false;
	});
}

SectionWidget::~SectionWidget() {
	saveUiState();
}

void SectionWidget::saveUiState() const {
	auto &st = Manager::Instance().uiState();
	if (!_restoringState) {
		st.scrollTop = _scroll->scrollTop();
	}
	st.filterUserId = _accountFilter->selectedUserId();
	st.filterCategory = _accountFilter->selectedCategory();
	st.filterScrollX = _accountFilter->scrollX();
	st.searchQuery = _search->getLastText();
}

bool SectionWidget::showInternal(
		not_null<Window::SectionMemento*> memento,
		const Window::SectionShow &params) {
	return (dynamic_cast<SectionMemento*>(memento.get()) != nullptr);
}

bool SectionWidget::showBackInternal() {
	controller()->window().setUnifiedHubMode(false);
	return true;
}

QPixmap SectionWidget::grabForShowAnimation(
		const Window::SectionSlideParams &params) {
	return Ui::GrabWidget(this);
}

void SectionWidget::checkActivation() {
	_topBar->syncMenuVisibility();
	refreshAll();
	updateControlsGeometry();
	Manager::Instance().refreshOnlineStatuses(false);
}

bool SectionWidget::floatPlayerHandleWheelEvent(QEvent *e) {
	return _scroll->viewportEvent(e);
}

QRect SectionWidget::floatPlayerAvailableRect() {
	return mapToGlobal(_scroll->geometry());
}

void SectionWidget::resizeEvent(QResizeEvent *e) {
	updateControlsGeometry();
}

void SectionWidget::paintEvent(QPaintEvent *e) {
	auto p = Painter(this);
	p.fillRect(rect(), st::windowBg);
}

void SectionWidget::doSetInnerFocus() {
	_search->setFocusFast();
}

void SectionWidget::updateControlsGeometry() {
	const auto savedScroll = _restoringState
		? Manager::Instance().uiState().scrollTop
		: _scroll->scrollTop();

	const auto w = width();
	_topBar->setGeometryToLeft(0, 0, w, st::topBarHeight);

	auto top = st::topBarHeight + 2;
	const auto searchX = 10;
	const auto searchW = std::max(0, w - 20);
	_search->setGeometryToLeft(searchX, top, searchW, _search->height());
	_searchClear->moveToRight(
		14,
		top + (_search->height() - _searchClear->height()) / 2);
	_searchClear->raise();
	top += _search->height() + 4;

	_accountFilter->resizeToWidth(w);
	const auto filterH = _accountFilter->desiredHeight();
	_accountFilter->setGeometryToLeft(0, top, w, filterH);
	top += filterH;

	const auto scrollH = std::max(0, height() - top);
	_scroll->setGeometryToLeft(0, top, w, scrollH);
	_list->resizeToWidth(w);

	if (savedScroll > 0 && _scroll->scrollTop() != savedScroll) {
		_scroll->scrollToY(savedScroll);
	}
}

void SectionWidget::updateSubtitle() {
	auto &manager = Manager::Instance();
	const auto count = int(manager.entries().size());
	const auto unread = manager.totalUnreadCount();
	const auto online = manager.onlineUsersCount();

	QStringList parts;
	parts.append(u"%1 chats"_q.arg(count));
	if (online > 0) {
		parts.append(u"%1 online"_q.arg(online));
	}
	if (unread > 0) {
		parts.append(u"%1 unread"_q.arg(Lang::FormatCountToShort(unread).string));
	}
	_topBar->setSubtitle(parts.join(u" · "_q));
}

void SectionWidget::onOnlineStatusDebounced() {
	if (!isVisible()) {
		return;
	}
	if (_accountFilter->selectedCategory() == u"__online__"_q) {
		refreshAll();
		return;
	}
	_list->refreshLiveBadgesInPlace();
	updateSubtitle();
	const auto oldFilterH = _accountFilter->desiredHeight();
	_accountFilter->rebuild();
	if (_accountFilter->desiredHeight() != oldFilterH) {
		updateControlsGeometry();
	}
}

void SectionWidget::refreshAll() {
	const auto savedScroll = _restoringState
		? Manager::Instance().uiState().scrollTop
		: _scroll->scrollTop();

	updateSubtitle();

	const auto oldFilterH = _accountFilter->desiredHeight();
	_accountFilter->rebuild();
	if (_accountFilter->desiredHeight() != oldFilterH) {
		updateControlsGeometry();
	}
	_list->setFilter(
		_accountFilter->selectedUserId(),
		_accountFilter->selectedCategory(),
		_search->getLastText());

	if (savedScroll > 0 && _scroll->scrollTop() != savedScroll) {
		_scroll->scrollToY(savedScroll);
	}
}

} // namespace Ayu::UnifiedHub

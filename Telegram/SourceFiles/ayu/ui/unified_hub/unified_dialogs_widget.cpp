// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/unified_hub/unified_dialogs_widget.h"

#include "ayu/ayu_settings.h"
#include "ayu/features/unified_hub/unified_hub_manager.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/ui/unified_hub/unified_hub_box.h"
#include "base/unique_qptr.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mainwindow.h"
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
#include "styles/style_info.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"

#include <QtCore/QDateTime>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QCursor>
#include <QtGui/QMouseEvent>
#include <QtGui/QPen>
#include <algorithm>
#include <map>

namespace Ayu::UnifiedHub {
namespace {

constexpr auto kRowHeight = 66;
constexpr auto kPhotoSize = 46;
constexpr auto kRowPaddingX = 10;
constexpr auto kSearchBarHeight = 42;
constexpr auto kRefreshInterval = crl::time(3500);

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

class AddButton final : public Ui::AbstractButton {
public:
	explicit AddButton(QWidget *parent)
	: AbstractButton(parent) {
		resize(34, 34);
		setCursor(style::cur_pointer);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		if (isOver()) {
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowBgOver);
			p.drawEllipse(rect().adjusted(2, 2, -2, -2));
		}
		st::settingsIconAdd.paintInCenter(p, rect());
	}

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
	, _add(this)
	, _close(this, st::topBarCloseChoose) {
		resize(width(), st::topBarHeight);

		_menu->setClickedCallback([=] {
			_controller->widget()->showMainMenu();
		});
		_add->setClickedCallback([=] {
			ShowUnifiedHubBox(_controller);
		});
		_close->setClickedCallback([=] {
			_controller->window().setUnifiedHubMode(false);
		});
	}

	void setSubtitle(const QString &text) {
		if (_subtitle != text) {
			_subtitle = text;
			update();
		}
	}

protected:
	void resizeEvent(QResizeEvent *e) override {
		const auto h = height();
		_menu->moveToLeft(6, (h - _menu->height()) / 2);
		_close->moveToRight(4, (h - _close->height()) / 2);
		_add->moveToRight(
			4 + _close->width() + 2,
			(h - _add->height()) / 2);
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		p.fillRect(rect(), st::windowBg);

		const auto left = 6 + _menu->width() + 6;
		const auto right = 4 + _close->width() + 2 + _add->width() + 8;
		const auto avail = std::max(0, width() - left - right);

		const auto titleH = 20;
		const auto subH = 16;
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
	const not_null<Window::SessionController*> _controller;
	object_ptr<Ui::IconButton> _menu;
	object_ptr<AddButton> _add;
	object_ptr<Ui::IconButton> _close;
	QString _subtitle;

};

class SectionWidget::AccountFilterBar final : public Ui::RpWidget {
public:
	explicit AccountFilterBar(QWidget *parent)
	: RpWidget(parent) {
		setMouseTracking(true);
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
			_pills.push_back(Pill{
				.userId = 0,
				.category = u"__online__"_q,
				.label = u"Online"_q,
				.accent = QColor(0x22, 0xC5, 0x5E),
				.unread = 0,
			});
		}

		std::vector<ID> seen;
		for (const auto &entry : entries) {
			if (std::find(seen.begin(), seen.end(), entry.userId) == seen.end()) {
				seen.push_back(entry.userId);
				_pills.push_back(Pill{
					.userId = entry.userId,
					.label = manager.accountDisplayName(entry.userId),
					.accent = manager.accountAccentColor(entry.userId, entry.customColor),
					.unread = manager.accountUnreadCount(entry.userId),
				});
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

		p.setFont(st::dialogsDateFont);
		for (auto i = 0; i < int(_pills.size()); ++i) {
			const auto &pill = _pills[i];
			const auto active = (pill.userId == _selectedUserId)
				&& (pill.category == _selectedCategory);
			const auto hovered = (i == _hovered);

			QColor bg = active
				? pill.accent
				: hovered
				? st::windowBgOver->c
				: QColor(pill.accent.red(), pill.accent.green(), pill.accent.blue(), 28);

			p.setPen(active
				? Qt::NoPen
				: QPen(QColor(pill.accent.red(), pill.accent.green(), pill.accent.blue(), 60), 1.0));
			p.setBrush(bg);
			p.drawRoundedRect(pill.rect, 11, 11);

			auto textLeft = pill.rect.left() + 8;
			if (!active && pill.userId != 0) {
				p.setPen(Qt::NoPen);
				p.setBrush(pill.accent);
				p.drawEllipse(textLeft, pill.rect.center().y() - 3, 6, 6);
				textLeft += 10;
			}

			p.setPen(active ? Qt::white : st::windowFg->c);
			const auto text = pill.unread > 0
				? u"%1 (%2)"_q.arg(pill.label, Lang::FormatCountToShort(pill.unread).string)
				: pill.label;
			p.drawText(
				QRect(textLeft, pill.rect.top(), std::max(0, pill.rect.right() - textLeft - 6), pill.rect.height()),
				Qt::AlignVCenter | Qt::AlignLeft,
				text);
		}
		if (height() > 0) {
			p.fillRect(0, height() - st::lineWidth, width(), st::lineWidth, st::windowBgOver);
		}
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		auto found = -1;
		for (auto i = 0; i < int(_pills.size()); ++i) {
			if (_pills[i].rect.contains(e->pos())) {
				found = i;
				break;
			}
		}
		if (_hovered != found) {
			_hovered = found;
			setCursor(_hovered >= 0 ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hovered >= 0) {
			_hovered = -1;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		for (const auto &pill : _pills) {
			if (pill.rect.contains(e->pos())) {
				if (_selectedUserId != pill.userId
					|| _selectedCategory != pill.category) {
					_selectedUserId = pill.userId;
					_selectedCategory = pill.category;
					_selectionChanged.fire({});
					update();
				}
				return;
			}
		}
	}

private:
	struct Pill {
		ID userId = 0;
		QString category;
		QString label;
		QColor accent;
		int unread = 0;
		QRect rect;
	};

	void layoutPills() {
		const auto padX = 10;
		const auto gap = 6;
		const auto pillH = 23;
		const auto maxW = std::max(width() - padX * 2, 120);
		auto x = padX;
		auto y = 4;
		for (auto &pill : _pills) {
			const auto text = pill.unread > 0
				? u"%1 (%2)"_q.arg(pill.label, Lang::FormatCountToShort(pill.unread).string)
				: pill.label;
			const auto extraDot = (pill.userId != 0) ? 10 : 0;
			const auto w = std::min(
				st::dialogsDateFont->width(text) + 18 + extraDot,
				maxW);
			if (x > padX && x + w > width() - padX) {
				x = padX;
				y += pillH + gap;
			}
			pill.rect = QRect(x, y, w, pillH);
			x += w + gap;
		}
		_desiredHeight = (_pills.size() <= 1) ? 0 : (y + pillH + 7);
		if (height() != _desiredHeight) {
			resize(width(), _desiredHeight);
		}
	}

	std::vector<Pill> _pills;
	ID _selectedUserId = 0;
	QString _selectedCategory;
	int _hovered = -1;
	int _desiredHeight = 0;
	rpl::event_stream<> _selectionChanged;

};

class SectionWidget::ListWidget final : public Ui::RpWidget {
public:
	ListWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller)
	: RpWidget(parent)
	, _controller(controller)
	, _emptyAddButton(
		this,
		rpl::single(u"Select Chats to Add"_q),
		st::defaultActiveButton) {
		setMouseTracking(true);
		_emptyAddButton->setClickedCallback([=] {
			ShowUnifiedHubBox(_controller);
		});
		_emptyAddButton->hide();
	}

	void setFilter(ID userId, const QString &category, const QString &query) {
		_filterUserId = userId;
		_filterCategory = category;
		_query = query.trimmed().toLower();
		rebuild();
	}

	void rebuild() {
		auto &manager = Manager::Instance();
		const auto &entries = manager.entries();

		std::map<std::pair<ID, ID>, Ui::PeerUserpicView> oldViews;
		for (auto &row : _rows) {
			oldViews.emplace(
				std::make_pair(row.userId, row.rawPeerId),
				std::move(row.userpic));
		}
		_rows.clear();

		for (const auto &entry : entries) {
			if (_filterUserId && entry.userId != _filterUserId) {
				continue;
			}
			const auto peerId = PeerIdFromRaw(entry.peerId);
			const auto meta = manager.chatMeta(entry.userId, peerId);
			const auto onlineFilter = (_filterCategory == u"__online__"_q);
			if (!_filterCategory.isEmpty() && !onlineFilter && meta.category != _filterCategory) {
				continue;
			}
			const auto peer = manager.resolvePeer(entry.userId, peerId);
			if (onlineFilter) {
				const auto u = peer ? peer->asUser() : nullptr;
				const auto nowSec = base::unixtime::now();
				if (!u
					|| u->isBot()
					|| u->isSelf()
					|| u->lastseen().isHidden()
					|| !u->lastseen().isOnline(nowSec)) {
					continue;
				}
			}
			const auto history = manager.resolveHistory(entry.userId, peerId);
			const auto accountName = manager.accountDisplayName(entry.userId);
			const auto title = peer
				? peer->name()
				: u"Chat #%1"_q.arg(entry.peerId);

			if (!_query.isEmpty()
				&& !title.toLower().contains(_query)
				&& !accountName.toLower().contains(_query)
				&& !meta.crmTag.toLower().contains(_query)
				&& !meta.category.toLower().contains(_query)
				&& !meta.crmNote.toLower().contains(_query)) {
				continue;
			}

			QString preview;
			TimeId lastDate = 0;
			int unread = 0;
			if (history) {
				unread = std::max(0, history->unreadCount());
				if (const auto last = history->chatListMessage()) {
					preview = last->notificationText().text;
					preview.replace('\n', ' ');
					lastDate = last->date();
				}
			}

			Row row;
			row.userId = entry.userId;
			row.rawPeerId = entry.peerId;
			row.peerId = peerId;
			row.title = title;
			row.accountName = accountName;
			row.accountColor = manager.accountAccentColor(
				entry.userId,
				entry.customColor);
			row.crmTag = meta.crmTag;
			row.category = meta.category;
			row.pinned = meta.pinned;
			row.pinnedOrder = entry.pinnedOrder;
			row.lastDate = lastDate;
			row.preview = preview;
			row.timeText = FormatShortTime(lastDate);
			row.unreadCount = unread;

			if (const auto it = oldViews.find({ entry.userId, entry.peerId });
				it != oldViews.end()) {
				row.userpic = std::move(it->second);
			}
			_rows.push_back(std::move(row));
		}

		if (AyuSettings::getInstance().unifiedAutoSortByActivity()) {
			std::stable_sort(_rows.begin(), _rows.end(), [](
					const Row &a,
					const Row &b) {
				if (a.pinned != b.pinned) {
					return a.pinned > b.pinned;
				}
				if (a.lastDate != b.lastDate) {
					return a.lastDate > b.lastDate;
				}
				return a.pinnedOrder < b.pinnedOrder;
			});
		}

		if (_hovered >= int(_rows.size())) {
			_hovered = -1;
		}
		updateLayoutHeight();
		update();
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
			const auto msg = _query.isEmpty()
				? u"No chats added to Unified Hub yet.\nRight-click any chat or click below to pick chats."_q
				: u"No unified chats match your filter."_q;
			p.drawText(
				QRect(16, 42, std::max(0, width() - 32), 60),
				Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
				msg);
			return;
		}

		auto &manager = Manager::Instance();
		const auto activeUserId = static_cast<ID>(
			_controller->session().userId().bare);
		const auto activePeer = _controller->activeChatCurrent().peer();
		const auto activePeerId = activePeer ? activePeer->id : PeerId(0);

		for (auto i = 0; i < int(_rows.size()); ++i) {
			const auto y = i * kRowHeight;
			const auto rowRect = QRect(0, y, width(), kRowHeight);
			if (!e->rect().intersects(rowRect)) {
				continue;
			}
			auto &row = _rows[i];
			const auto isActive = (row.userId == activeUserId
				&& row.peerId == activePeerId);
			const auto isHovered = (i == _hovered);

			if (isActive) {
				p.fillRect(rowRect, st::dialogsBgActive);
			} else if (isHovered) {
				p.fillRect(rowRect, st::dialogsBgOver);
			}

			// Avatar
			const auto photoX = kRowPaddingX;
			const auto photoY = y + (kRowHeight - kPhotoSize) / 2;
			if (const auto peer = manager.resolvePeer(row.userId, row.peerId)) {
				peer->paintUserpicLeft(
					p,
					row.userpic,
					photoX,
					photoY,
					width(),
					kPhotoSize);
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

			// Account color dot on bottom-right of avatar
			const auto dotSize = 11;
			const auto dotX = photoX + kPhotoSize - dotSize + 2;
			const auto dotY = photoY + kPhotoSize - dotSize + 2;
			p.setPen(QPen(
				isActive ? st::dialogsBgActive->c : st::windowBg->c,
				2.0));
			p.setBrush(row.accountColor);
			p.drawEllipse(dotX, dotY, dotSize, dotSize);

			const auto contentLeft = photoX + kPhotoSize + 10;
			const auto contentRight = width() - kRowPaddingX;
			const auto contentWidth = std::max(0, contentRight - contentLeft);

			// ---- ROW 1: [Pin] Chat Title + [Account Pill] + Timestamp ----
			auto rightEdge1 = contentRight;
			if (!row.timeText.isEmpty()) {
				p.setFont(st::dialogsDateFont);
				const auto timeW = st::dialogsDateFont->width(row.timeText);
				p.setPen(isActive ? st::dialogsDateFgActive : st::dialogsDateFg);
				p.drawText(
					QRect(rightEdge1 - timeW, y + 10, timeW, 20),
					Qt::AlignVCenter | Qt::AlignRight,
					row.timeText);
				rightEdge1 -= timeW + 6;
			}

			// Compact account badge neatly aligned on top-right beside timestamp
			p.setFont(st::dialogsDateFont);
			const auto maxPillW = std::min(92, std::max(0, contentWidth / 3));
			if (maxPillW >= 28) {
				const auto pillText = st::dialogsDateFont->elided(
					row.accountName,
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
			const auto displayTitle = row.pinned
				? (QString::fromUtf8("📌 ") + row.title)
				: row.title;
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
					row.preview.isEmpty() ? u"Open chat"_q : row.preview,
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
		const auto idx = rowAt(e->pos().y());
		if (_hovered != idx) {
			_hovered = idx;
			setCursor(_hovered >= 0 ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hovered >= 0) {
			_hovered = -1;
			setCursor(style::cur_default);
			update();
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
		_controller->window().openUnifiedChat(row.userId, row.peerId);
	}

	void contextMenuEvent(QContextMenuEvent *e) override {
		const auto idx = rowAt(e->pos().y());
		if (idx < 0 || idx >= int(_rows.size())) {
			return;
		}
		const auto userId = _rows[idx].userId;
		const auto peerId = _rows[idx].peerId;
		const auto accountName = _rows[idx].accountName;
		const auto isPinned = _rows[idx].pinned;
		const auto autoSort = AyuSettings::getInstance().unifiedAutoSortByActivity();

		_menu = base::make_unique_q<Ui::PopupMenu>(
			this,
			st::popupMenuExpandedSeparator);
		const auto addAction = Ui::Menu::CreateAddActionCallback(_menu.get());
		addAction(u"Open Chat"_q, [=] {
			_controller->window().openUnifiedChat(userId, peerId);
		}, &st::menuIconProfile);

		addAction(u"CRM Note & Category..."_q, [=] {
			ShowChatCrmBox(_controller, userId, peerId);
		}, &st::menuIconAddToFolder);

		addAction(
			isPinned ? u"Unpin from Top"_q : u"Pin to Top"_q,
			[=] {
				Manager::Instance().toggleChatPinned(userId, peerId);
			},
			isPinned ? &st::menuIconUnpin : &st::menuIconPin);

		addAction(
			autoSort
				? u"Sort: By Activity (Switch to Manual)"_q
				: u"Sort: Manual (Switch to Activity)"_q,
			[=] {
				AyuSettings::getInstance().setUnifiedAutoSortByActivity(!autoSort);
				rebuild();
			},
			&st::menuIconSettings);

		if (!autoSort && idx > 0) {
			addAction(u"Move Up"_q, [=] {
				Manager::Instance().moveChat(userId, peerId, -1);
			}, &st::menuIconPin);
		}
		if (!autoSort && idx + 1 < int(_rows.size())) {
			addAction(u"Move Down"_q, [=] {
				Manager::Instance().moveChat(userId, peerId, 1);
			}, &st::menuIconUnpin);
		}
		addAction(u"Switch to %1"_q.arg(accountName), [=] {
			_controller->window().setUnifiedHubMode(false);
			if (const auto account = Manager::Instance().resolveAccount(userId)) {
				Core::App().domain().maybeActivate(account);
			}
		}, &st::menuIconSettings);
		addAction({
			.text = u"Remove from Unified Hub"_q,
			.handler = [=] {
				Manager::Instance().removeChat(userId, peerId);
			},
			.icon = &st::menuIconDelete,
			.isAttention = true,
		});
		_menu->popup(e->globalPos());
	}

private:
	struct Row {
		ID userId = 0;
		ID rawPeerId = 0;
		PeerId peerId = 0;
		QString title;
		QString accountName;
		QColor accountColor;
		QString crmTag;
		QString category;
		bool pinned = false;
		int pinnedOrder = 0;
		TimeId lastDate = 0;
		QString preview;
		QString timeText;
		int unreadCount = 0;
		mutable Ui::PeerUserpicView userpic;
	};

	[[nodiscard]] int rowAt(int y) const {
		if (y < 0 || _rows.empty()) {
			return -1;
		}
		const auto idx = y / kRowHeight;
		return (idx >= 0 && idx < int(_rows.size())) ? idx : -1;
	}

	void updateLayoutHeight() {
		const auto showEmptyBtn = _rows.empty() && _query.isEmpty();
		_emptyAddButton->setVisible(showEmptyBtn);
		const auto targetH = _rows.empty()
			? 190
			: int(_rows.size()) * kRowHeight + 8;
		resize(width(), targetH);
		updateEmptyButtonPosition();
	}

	void updateEmptyButtonPosition() {
		if (_emptyAddButton->isVisible()) {
			_emptyAddButton->moveToLeft(
				(width() - _emptyAddButton->width()) / 2,
				118);
		}
	}

	const not_null<Window::SessionController*> _controller;
	object_ptr<Ui::RoundButton> _emptyAddButton;
	base::unique_qptr<Ui::PopupMenu> _menu;
	std::vector<Row> _rows;
	ID _filterUserId = 0;
	QString _filterCategory;
	QString _query;
	int _hovered = -1;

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
, _accountFilter(this)
, _scroll(this)
, _list(_scroll->setOwnedWidget(
	object_ptr<ListWidget>(_scroll.data(), controller)))
, _refreshTimer([=] {
	if (isVisible()) {
		refreshAll();
	}
}) {
	_search->changes(
	) | rpl::on_next([=] {
		_list->setFilter(
			_accountFilter->selectedUserId(),
			_accountFilter->selectedCategory(),
			_search->getLastText());
	}, lifetime());

	_accountFilter->selectionChanged(
	) | rpl::on_next([=] {
		_list->setFilter(
			_accountFilter->selectedUserId(),
			_accountFilter->selectedCategory(),
			_search->getLastText());
		updateControlsGeometry();
	}, lifetime());

	Ayu::UnifiedSettings::Store::Instance().changes(
	) | rpl::on_next([=] {
		refreshAll();
		updateControlsGeometry();
	}, lifetime());

	Manager::Instance().changes(
	) | rpl::on_next([=] {
		refreshAll();
		updateControlsGeometry();
	}, lifetime());

	controller->activeChatChanges(
	) | rpl::on_next([=] {
		_list->update();
	}, lifetime());

	refreshAll();
	_refreshTimer.callEach(kRefreshInterval);
}

SectionWidget::~SectionWidget() = default;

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
	refreshAll();
	updateControlsGeometry();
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
	auto hq = PainterHighQualityEnabler(p);
	p.fillRect(rect(), st::windowBg);

	// Compact rounded search pill backdrop right under TopBar (zero dead vertical gap)
	const auto pillTop = st::topBarHeight + 4;
	const auto pillRect = QRect(10, pillTop, std::max(0, width() - 20), 34);
	p.setPen(Qt::NoPen);
	p.setBrush(st::windowBgOver);
	p.drawRoundedRect(pillRect, 17, 17);
}

void SectionWidget::doSetInnerFocus() {
	_search->setFocusFast();
}

void SectionWidget::updateControlsGeometry() {
	const auto w = width();
	_topBar->setGeometryToLeft(0, 0, w, st::topBarHeight);

	auto top = st::topBarHeight;
	const auto pillTop = top + 4;
	const auto pillH = 34;
	_search->setGeometryToLeft(
		22,
		pillTop + std::max(0, (pillH - _search->height()) / 2),
		std::max(0, w - 44),
		_search->height());
	top += kSearchBarHeight;

	_accountFilter->resizeToWidth(w);
	const auto filterH = _accountFilter->desiredHeight();
	_accountFilter->setGeometryToLeft(0, top, w, filterH);
	top += filterH;

	const auto scrollH = std::max(0, height() - top);
	_scroll->setGeometryToLeft(0, top, w, scrollH);
	_list->resizeToWidth(w);
}

void SectionWidget::refreshAll() {
	auto &manager = Manager::Instance();
	const auto count = int(manager.entries().size());
	const auto unread = manager.totalUnreadCount();
	_topBar->setSubtitle(unread > 0
		? u"%1 chats · %2 unread"_q.arg(
			QString::number(count),
			Lang::FormatCountToShort(unread).string)
		: u"%1 selected chats"_q.arg(count));
	const auto oldFilterH = _accountFilter->desiredHeight();
	_accountFilter->rebuild();
	if (_accountFilter->desiredHeight() != oldFilterH) {
		updateControlsGeometry();
	}
	_list->setFilter(
		_accountFilter->selectedUserId(),
		_accountFilter->selectedCategory(),
		_search->getLastText());
}

} // namespace Ayu::UnifiedHub

// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/unified_hub/unified_hub_box.h"

#include "ayu/features/unified_hub/unified_hub_manager.h"
#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_chat_filters.h"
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
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/painter.h"
#include "ui/userpic_view.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_dialogs.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"

#include <QtGui/QMouseEvent>
#include <QtGui/QPen>
#include <algorithm>
#include <map>

namespace Ayu::UnifiedHub {
namespace {

constexpr auto kPickerRowHeight = 52;
constexpr auto kPickerPhotoSize = 36;
constexpr auto kMaxRowsPerFolder = 350;

struct ChipItem {
	int64 id = 0;
	QString label;
	QColor accent;
	int badgeCount = 0;
	QRect rect;
};

class ChipBarWidget final : public Ui::RpWidget {
public:
	ChipBarWidget(QWidget *parent, QString sectionTitle)
	: RpWidget(parent)
	, _sectionTitle(std::move(sectionTitle)) {
		setMouseTracking(true);
	}

	void setChips(std::vector<ChipItem> chips, int64 activeId) {
		_chips = std::move(chips);
		_activeId = activeId;
		_hovered = -1;
		layoutChips();
		update();
	}

	void setActiveId(int64 activeId) {
		if (_activeId != activeId) {
			_activeId = activeId;
			update();
		}
	}

	[[nodiscard]] int64 activeId() const {
		return _activeId;
	}

	[[nodiscard]] rpl::producer<int64> selected() const {
		return _selected.events();
	}

	[[nodiscard]] rpl::producer<> heightChanged() const {
		return _heightChanged.events();
	}

protected:
	void resizeEvent(QResizeEvent *e) override {
		layoutChips();
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		if (!_sectionTitle.isEmpty()) {
			p.setFont(st::dialogsDateFont);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				QRect(16, 4, std::max(0, width() - 32), 16),
				Qt::AlignVCenter | Qt::AlignLeft,
				_sectionTitle);
		}

		p.setFont(st::dialogsDateFont);
		for (auto i = 0; i < int(_chips.size()); ++i) {
			const auto &chip = _chips[i];
			const auto active = (chip.id == _activeId);
			const auto hovered = (i == _hovered);

			QColor bg = active
				? chip.accent
				: hovered
				? st::windowBgOver->c
				: QColor(chip.accent.red(), chip.accent.green(), chip.accent.blue(), 26);

			p.setPen(active
				? Qt::NoPen
				: QPen(QColor(chip.accent.red(), chip.accent.green(), chip.accent.blue(), 68), 1.0));
			p.setBrush(bg);
			p.drawRoundedRect(chip.rect, 12, 12);

			auto textLeft = chip.rect.left() + 10;
			if (!active) {
				p.setPen(Qt::NoPen);
				p.setBrush(chip.accent);
				p.drawEllipse(textLeft, chip.rect.center().y() - 3, 6, 6);
				textLeft += 10;
			}

			const auto display = (chip.badgeCount > 0)
				? u"%1 (%2)"_q.arg(chip.label).arg(chip.badgeCount)
				: chip.label;
			p.setPen(active ? Qt::white : st::windowFg->c);
			p.drawText(
				QRect(textLeft, chip.rect.top(), std::max(0, chip.rect.right() - textLeft - 8), chip.rect.height()),
				Qt::AlignVCenter | Qt::AlignLeft,
				st::dialogsDateFont->elided(
					display,
					std::max(0, chip.rect.right() - textLeft - 8)));
		}
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		auto found = -1;
		for (auto i = 0; i < int(_chips.size()); ++i) {
			if (_chips[i].rect.contains(e->pos())) {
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
		for (const auto &chip : _chips) {
			if (chip.rect.contains(e->pos())) {
				if (_activeId != chip.id) {
					_activeId = chip.id;
					_selected.fire_copy(chip.id);
					update();
				}
				return;
			}
		}
	}

private:
	void layoutChips() {
		const auto padX = 16;
		const auto gap = 6;
		const auto chipH = 26;
		const auto topOffset = _sectionTitle.isEmpty() ? 6 : 24;
		const auto maxW = std::max(width() - padX * 2, 140);
		auto x = padX;
		auto y = topOffset;
		for (auto &chip : _chips) {
			const auto display = (chip.badgeCount > 0)
				? u"%1 (%2)"_q.arg(chip.label).arg(chip.badgeCount)
				: chip.label;
			const auto w = std::min(
				st::dialogsDateFont->width(display) + 30,
				maxW);
			if (x > padX && x + w > width() - padX) {
				x = padX;
				y += chipH + gap;
			}
			chip.rect = QRect(x, y, w, chipH);
			x += w + gap;
		}
		const auto targetH = _chips.empty() ? 0 : (y + chipH + 6);
		if (height() != targetH) {
			resize(width(), targetH);
			_heightChanged.fire({});
		}
	}

	QString _sectionTitle;
	std::vector<ChipItem> _chips;
	int64 _activeId = 0;
	int _hovered = -1;
	rpl::event_stream<int64> _selected;
	rpl::event_stream<> _heightChanged;

};

class CompactSearchBar final : public Ui::RpWidget {
public:
	explicit CompactSearchBar(QWidget *parent)
	: RpWidget(parent)
	, _field(
		this,
		st::dialogsFilter,
		rpl::single(u"Search chats in selected folder..."_q)) {
		resize(width(), 44);
	}

	[[nodiscard]] not_null<Ui::InputField*> field() const {
		return _field.data();
	}

protected:
	void resizeEvent(QResizeEvent *e) override {
		const auto pill = pillRect();
		_field->setGeometryToLeft(
			pill.left() + 12,
			pill.top() + (pill.height() - _field->height()) / 2,
			std::max(0, pill.width() - 24),
			_field->height());
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto pill = pillRect();
		p.setPen(Qt::NoPen);
		p.setBrush(st::windowBgOver);
		p.drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);

		p.fillRect(0, height() - st::lineWidth, width(), st::lineWidth, st::windowBgOver);
	}

private:
	[[nodiscard]] QRect pillRect() const {
		return QRect(16, 4, std::max(0, width() - 32), 34);
	}

	object_ptr<Ui::InputField> _field;

};

class PickerChatList final : public Ui::RpWidget {
public:
	struct Entry {
		ID userId = 0;
		PeerId peerId = 0;
		QString title;
		QString typeLabel;
		bool selected = false;
		mutable Ui::PeerUserpicView userpic;
	};

	explicit PickerChatList(QWidget *parent)
	: RpWidget(parent) {
		setMouseTracking(true);
	}

	void setEntries(std::vector<Entry> entries, const QString &emptyMessage) {
		std::map<std::pair<ID, PeerId>, Ui::PeerUserpicView> oldViews;
		for (auto &row : _rows) {
			oldViews.emplace(
				std::make_pair(row.userId, row.peerId),
				std::move(row.userpic));
		}
		_rows = std::move(entries);
		for (auto &row : _rows) {
			if (const auto it = oldViews.find({ row.userId, row.peerId });
				it != oldViews.end()) {
				row.userpic = std::move(it->second);
			}
		}
		_emptyMessage = emptyMessage;
		if (_hovered >= int(_rows.size())) {
			_hovered = -1;
		}
		const auto targetH = _rows.empty()
			? 110
			: int(_rows.size()) * kPickerRowHeight + 6;
		resize(width(), targetH);
		update();
	}

	[[nodiscard]] rpl::producer<> selectionToggled() const {
		return _selectionToggled.events();
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		if (_rows.empty()) {
			p.setFont(st::normalFont);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				QRect(20, 24, std::max(0, width() - 40), 64),
				Qt::AlignCenter | Qt::TextWordWrap,
				_emptyMessage);
			return;
		}

		auto &manager = Manager::Instance();
		for (auto i = 0; i < int(_rows.size()); ++i) {
			const auto y = i * kPickerRowHeight;
			const auto rowRect = QRect(0, y, width(), kPickerRowHeight);
			if (!e->rect().intersects(rowRect)) {
				continue;
			}
			auto &row = _rows[i];
			if (i == _hovered) {
				p.fillRect(rowRect, st::windowBgOver);
			}

			// Avatar
			const auto photoX = 16;
			const auto photoY = y + (kPickerRowHeight - kPickerPhotoSize) / 2;
			if (const auto peer = manager.resolvePeer(row.userId, row.peerId)) {
				peer->paintUserpicLeft(
					p,
					row.userpic,
					photoX,
					photoY,
					width(),
					kPickerPhotoSize);
			} else {
				p.setPen(Qt::NoPen);
				p.setBrush(manager.accountAccentColor(row.userId));
				p.drawEllipse(photoX, photoY, kPickerPhotoSize, kPickerPhotoSize);
				p.setPen(Qt::white);
				p.setFont(st::semiboldFont);
				p.drawText(
					QRect(photoX, photoY, kPickerPhotoSize, kPickerPhotoSize),
					Qt::AlignCenter,
					row.title.left(1).toUpper());
			}

			// Right check circle
			const auto checkSize = 20;
			const auto checkX = width() - 16 - checkSize;
			const auto checkY = y + (kPickerRowHeight - checkSize) / 2;
			const auto checkRect = QRectF(checkX, checkY, checkSize, checkSize);
			if (row.selected) {
				p.setPen(Qt::NoPen);
				p.setBrush(st::windowBgActive);
				p.drawEllipse(checkRect);
				p.setPen(QPen(Qt::white, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
				p.drawLine(
					QPointF(checkX + 5.5, checkY + 10.2),
					QPointF(checkX + 8.6, checkY + 13.4));
				p.drawLine(
					QPointF(checkX + 8.6, checkY + 13.4),
					QPointF(checkX + 14.5, checkY + 7.0));
			} else {
				auto ring = st::windowSubTextFg->c;
				ring.setAlpha(120);
				p.setPen(QPen(ring, 1.5));
				p.setBrush(Qt::NoBrush);
				p.drawEllipse(checkRect.adjusted(0.75, 0.75, -0.75, -0.75));
			}

			// Type pill to the left of check circle
			auto typeW = 0;
			if (!row.typeLabel.isEmpty()) {
				p.setFont(st::dialogsDateFont);
				typeW = st::dialogsDateFont->width(row.typeLabel) + 12;
				const auto typeRect = QRect(
					checkX - 10 - typeW,
					y + (kPickerRowHeight - 18) / 2,
					typeW,
					18);
				p.setPen(Qt::NoPen);
				p.setBrush(st::windowBgOver);
				p.drawRoundedRect(typeRect, 6, 6);
				p.setPen(st::windowSubTextFg);
				p.drawText(typeRect, Qt::AlignCenter, row.typeLabel);
				typeW += 16;
			}

			// Title
			const auto textLeft = photoX + kPickerPhotoSize + 12;
			const auto textAvail = std::max(0, checkX - typeW - 10 - textLeft);
			p.setFont(st::semiboldFont);
			p.setPen(st::windowFg);
			p.drawText(
				QRect(textLeft, y, textAvail, kPickerRowHeight),
				Qt::AlignVCenter | Qt::AlignLeft,
				st::semiboldFont->elided(row.title, textAvail));

			if (i + 1 < int(_rows.size())) {
				p.fillRect(
					textLeft,
					y + kPickerRowHeight - st::lineWidth,
					std::max(0, width() - textLeft - 16),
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
		auto &row = _rows[idx];
		row.selected = !row.selected;
		if (row.selected) {
			Manager::Instance().addChat(row.userId, row.peerId);
		} else {
			Manager::Instance().removeChat(row.userId, row.peerId);
		}
		update();
		_selectionToggled.fire({});
	}

private:
	[[nodiscard]] int rowAt(int y) const {
		if (y < 0 || _rows.empty()) {
			return -1;
		}
		const auto idx = y / kPickerRowHeight;
		return (idx >= 0 && idx < int(_rows.size())) ? idx : -1;
	}

	std::vector<Entry> _rows;
	QString _emptyMessage;
	int _hovered = -1;
	rpl::event_stream<> _selectionToggled;

};

[[nodiscard]] QString PeerTypeLabel(not_null<PeerData*> peer) {
	if (const auto user = peer->asUser()) {
		return user->isBot() ? u"Bot"_q : u"Private"_q;
	}
	if (const auto channel = peer->asChannel()) {
		return channel->isMegagroup() ? u"Group"_q : u"Channel"_q;
	}
	if (peer->isChat()) {
		return u"Group"_q;
	}
	return QString();
}

} // namespace

void ShowUnifiedHubBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Unified Hub — Select Chats"_q));
		box->setWidth(st::boxWideWidth);

		struct State {
			ID selectedAccountId = 0;
			FilterId selectedFolderId = 0;
		};
		const auto state = box->lifetime().make_state<State>();
		state->selectedAccountId = static_cast<ID>(
			controller->session().userId().bare);

		const auto topWrap = box->setPinnedToTopContent(
			object_ptr<Ui::VerticalLayout>(box));
		const auto accountBar = topWrap->add(
			object_ptr<ChipBarWidget>(topWrap, u"Accounts"_q));
		const auto folderBar = topWrap->add(
			object_ptr<ChipBarWidget>(topWrap, u"Folders"_q));
		const auto searchBar = topWrap->add(
			object_ptr<CompactSearchBar>(topWrap));
		const auto searchField = searchBar->field();

		const auto chatList = box->verticalLayout()->add(
			object_ptr<PickerChatList>(box));

		const auto rebuildAccountChips = [=] {
			auto &manager = Manager::Instance();
			const auto accounts = Core::App().domain().orderedAccounts();
			std::vector<ChipItem> chips;
			auto firstValid = ID(0);
			auto activeStillValid = false;

			for (const auto &account : accounts) {
				const auto session = account->maybeSession();
				if (!session) {
					continue;
				}
				const auto uid = static_cast<ID>(session->userId().bare);
				if (!firstValid) {
					firstValid = uid;
				}
				if (uid == state->selectedAccountId) {
					activeStillValid = true;
				}
				auto selectedCount = 0;
				for (const auto &e : manager.entries()) {
					if (e.userId == uid) {
						++selectedCount;
					}
				}
				chips.push_back(ChipItem{
					.id = uid,
					.label = manager.accountDisplayName(uid),
					.accent = manager.accountAccentColor(uid),
					.badgeCount = selectedCount,
				});
			}
			if (!activeStillValid) {
				state->selectedAccountId = firstValid;
			}
			accountBar->setChips(std::move(chips), state->selectedAccountId);
		};

		const auto rebuildFolderChips = [=] {
			auto &manager = Manager::Instance();
			const auto session = manager.resolveSession(state->selectedAccountId);
			std::vector<ChipItem> chips;
			chips.push_back(ChipItem{
				.id = 0,
				.label = u"All Chats"_q,
				.accent = st::windowBgActive->c,
				.badgeCount = 0,
			});

			auto folderValid = (state->selectedFolderId == 0);
			if (session) {
				auto &filters = session->data().chatsFilters();
				if (!filters.loaded()) {
					filters.load();
				}
				for (const auto &filter : filters.list()) {
					if (!filter.id()) {
						continue;
					}
					const auto title = filter.titleText().text.trimmed();
					if (title.isEmpty()) {
						continue;
					}
					if (filter.id() == state->selectedFolderId) {
						folderValid = true;
					}
					chips.push_back(ChipItem{
						.id = filter.id(),
						.label = title,
						.accent = QColor(0x63, 0x66, 0xF1),
						.badgeCount = 0,
					});
				}
			}
			if (!folderValid) {
				state->selectedFolderId = 0;
			}
			folderBar->setChips(std::move(chips), state->selectedFolderId);
		};

		const auto rebuildChatRows = [=] {
			auto &manager = Manager::Instance();
			const auto session = manager.resolveSession(state->selectedAccountId);
			if (!session) {
				chatList->setEntries(
					{},
					u"Account session not loaded yet. Switch to this account once to load its chats."_q);
				return;
			}

			const auto query = searchField->getLastText().trimmed().toLower();
			const auto uid = state->selectedAccountId;
			const auto folderId = state->selectedFolderId;

			const Dialogs::MainList *sourceList = session->data().chatsList();
			const Data::ChatFilter *activeFilter = nullptr;
			if (folderId != 0) {
				auto &filters = session->data().chatsFilters();
				for (const auto &f : filters.list()) {
					if (f.id() == folderId) {
						activeFilter = &f;
						break;
					}
				}
				if (activeFilter) {
					sourceList = filters.chatsList(folderId);
				}
			}

			std::vector<PickerChatList::Entry> entries;
			const auto collectFrom = [&](const Dialogs::MainList *list, bool filterCheck) {
				if (!list) {
					return;
				}
				const auto &allRows = list->indexed()->all();
				for (const auto &row : allRows) {
					const auto history = row->history();
					if (!history || !history->peer) {
						continue;
					}
					if (filterCheck && activeFilter && !activeFilter->contains(history)) {
						continue;
					}
					const auto peer = history->peer;
					const auto title = peer->name();
					if (title.isEmpty()) {
						continue;
					}
					if (!query.isEmpty() && !title.toLower().contains(query)) {
						continue;
					}
					entries.push_back(PickerChatList::Entry{
						.userId = uid,
						.peerId = peer->id,
						.title = title,
						.typeLabel = PeerTypeLabel(peer),
						.selected = manager.contains(uid, peer->id),
					});
					if (int(entries.size()) >= kMaxRowsPerFolder) {
						break;
					}
				}
			};

			collectFrom(sourceList, false);
			if (entries.empty() && activeFilter) {
				collectFrom(session->data().chatsList(), true);
			}

			// Show selected chats first when not searching so user sees current choices cleanly.
			if (query.isEmpty()) {
				std::stable_sort(entries.begin(), entries.end(), [](
						const PickerChatList::Entry &a,
						const PickerChatList::Entry &b) {
					return a.selected > b.selected;
				});
			}

			const auto emptyMsg = query.isEmpty()
				? u"No chats loaded in this folder yet."_q
				: u"No matching chats found in this folder."_q;
			chatList->setEntries(std::move(entries), emptyMsg);
			chatList->resizeToWidth(box->width());
		};

		accountBar->selected(
		) | rpl::on_next([=](int64 id) {
			state->selectedAccountId = static_cast<ID>(id);
			state->selectedFolderId = 0;
			rebuildFolderChips();
			rebuildChatRows();
			topWrap->resizeToWidth(box->width());
		}, box->lifetime());

		folderBar->selected(
		) | rpl::on_next([=](int64 id) {
			state->selectedFolderId = static_cast<FilterId>(id);
			rebuildChatRows();
		}, box->lifetime());

		searchField->changes(
		) | rpl::on_next([=] {
			rebuildChatRows();
		}, searchField->lifetime());

		chatList->selectionToggled(
		) | rpl::on_next([=] {
			rebuildAccountChips();
		}, box->lifetime());

		rebuildAccountChips();
		rebuildFolderChips();
		rebuildChatRows();

		box->addButton(tr::lng_close(), [=] {
			box->closeBox();
		});
	}));
}

void ShowChatCrmBox(
		not_null<Window::SessionController*> controller,
		ID userId,
		PeerId peerId) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		auto &manager = Manager::Instance();
		const auto peer = manager.resolvePeer(userId, peerId);
		const auto title = peer ? peer->name() : u"Chat"_q;
		const auto current = manager.chatMeta(userId, peerId);

		box->setTitle(rpl::single(u"CRM & Sub-Hub — %1"_q.arg(title)));
		box->setWidth(st::boxWidth);

		const auto container = box->verticalLayout();

		container->add(
			object_ptr<Ui::FlatLabel>(
				container,
				u"Sub-Hub Folder (e.g. VIP, Work, Follow-up):"_q,
				st::boxLabel),
			QMargins(16, 8, 16, 4));
		const auto categoryField = container->add(
			object_ptr<Ui::InputField>(
				container,
				st::defaultInputField,
				rpl::single(u"VIP / Work / Follow-up"_q),
				current.category),
			QMargins(16, 0, 16, 10));

		container->add(
			object_ptr<Ui::FlatLabel>(
				container,
				u"CRM Tag (shown in chat list & top bar):"_q,
				st::boxLabel),
			QMargins(16, 4, 16, 4));
		const auto tagField = container->add(
			object_ptr<Ui::InputField>(
				container,
				st::defaultInputField,
				rpl::single(u"Interested / Paid / Pending..."_q),
				current.crmTag),
			QMargins(16, 0, 16, 10));

		container->add(
			object_ptr<Ui::FlatLabel>(
				container,
				u"Private Local Note:"_q,
				st::boxLabel),
			QMargins(16, 4, 16, 4));
		const auto noteField = container->add(
			object_ptr<Ui::InputField>(
				container,
				st::defaultInputField,
				Ui::InputField::Mode::MultiLine,
				rpl::single(u"Write private local note..."_q),
				current.crmNote),
			QMargins(16, 0, 16, 10));

		const auto pinnedCheck = container->add(
			object_ptr<Ui::Checkbox>(
				container,
				u"Pin chat to top of Unified Hub"_q,
				current.pinned,
				st::defaultCheckbox),
			QMargins(16, 6, 16, 12));

		box->addButton(tr::lng_settings_save(), [=] {
			ChatMeta updated;
			updated.category = categoryField->getLastText();
			updated.crmTag = tagField->getLastText();
			updated.crmNote = noteField->getLastText();
			updated.crmColor = current.crmColor;
			updated.pinned = pinnedCheck->checked();
			Manager::Instance().setChatMeta(userId, peerId, updated);
			box->closeBox();
		});
		box->addButton(tr::lng_cancel(), [=] {
			box->closeBox();
		});
	}));
}

} // namespace Ayu::UnifiedHub

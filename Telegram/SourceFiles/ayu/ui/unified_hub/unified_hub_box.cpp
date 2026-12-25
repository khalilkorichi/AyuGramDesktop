// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/unified_hub/unified_hub_box.h"

#include "ayu/features/unified_hub/unified_hub_manager.h"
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
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/painter.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"

namespace Ayu::UnifiedHub {
namespace {

constexpr auto kMaxChatsPerAccountWhenEmptyQuery = 80;

class AccountHeaderWidget final : public Ui::RpWidget {
public:
	AccountHeaderWidget(
		QWidget *parent,
		const QString &name,
		QColor accent,
		int selectedCount)
	: RpWidget(parent)
	, _name(name)
	, _accent(accent)
	, _selectedCount(selectedCount) {
		resize(width(), 34);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);

		p.fillRect(rect(), st::windowBgOver);

		const auto dotSize = 10;
		const auto dotX = 16;
		const auto dotY = (height() - dotSize) / 2;
		p.setPen(Qt::NoPen);
		p.setBrush(_accent);
		p.drawEllipse(dotX, dotY, dotSize, dotSize);

		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		const auto textX = dotX + dotSize + 10;
		const auto badgeText = (_selectedCount > 0)
			? u"%1 selected"_q.arg(_selectedCount)
			: QString();
		const auto badgeWidth = badgeText.isEmpty()
			? 0
			: st::normalFont->width(badgeText) + 16;
		p.drawText(
			QRect(textX, 0, std::max(0, width() - textX - badgeWidth - 12), height()),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(_name, std::max(0, width() - textX - badgeWidth - 12)));

		if (!badgeText.isEmpty()) {
			p.setFont(st::normalFont);
			p.setPen(_accent);
			p.drawText(
				QRect(width() - badgeWidth - 12, 0, badgeWidth, height()),
				Qt::AlignVCenter | Qt::AlignRight,
				badgeText);
		}
	}

private:
	QString _name;
	QColor _accent;
	int _selectedCount = 0;

};

} // namespace

void ShowUnifiedHubBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Unified Hub — Select Chats"_q));
		box->setWidth(st::boxWideWidth);

		const auto searchWrap = box->setPinnedToTopContent(
			object_ptr<Ui::PaddingWrap<Ui::InputField>>(
				box,
				object_ptr<Ui::InputField>(
					box,
					st::defaultInputField,
					rpl::single(u"Search chats or accounts..."_q)),
				QMargins(16, 8, 16, 8)));
		const auto searchField = searchWrap->entity();

		const auto listContainer = box->verticalLayout()->add(
			object_ptr<Ui::VerticalLayout>(box));

		const auto rebuildList = [=] {
			listContainer->clear();

			const auto query = searchField->getLastText().trimmed().toLower();
			auto &manager = Manager::Instance();
			const auto accounts = Core::App().domain().orderedAccounts();
			auto totalRowsShown = 0;

			for (const auto &account : accounts) {
				const auto session = account->maybeSession();
				if (!session) {
					continue;
				}
				const auto userId = static_cast<ID>(session->userId().bare);
				const auto accountName = manager.accountDisplayName(userId);
				const auto accountMatches = query.isEmpty()
					|| accountName.toLower().contains(query);
				const auto accent = manager.accountAccentColor(userId);

				struct Candidate {
					PeerId peerId;
					QString title;
					bool selected = false;
				};
				std::vector<Candidate> candidates;
				auto selectedInAccount = 0;

				const auto &allRows = session->data().chatsList()->indexed()->all();
				for (const auto &row : allRows) {
					const auto history = row->history();
					if (!history || !history->peer) {
						continue;
					}
					const auto peer = history->peer;
					const auto title = peer->name();
					if (title.isEmpty()) {
						continue;
					}
					const auto selected = manager.contains(userId, peer->id);
					if (selected) {
						++selectedInAccount;
					}
					if (!query.isEmpty()
						&& !accountMatches
						&& !title.toLower().contains(query)) {
						continue;
					}
					candidates.push_back(Candidate{
						.peerId = peer->id,
						.title = title,
						.selected = selected,
					});
					if (query.isEmpty()
						&& int(candidates.size()) >= kMaxChatsPerAccountWhenEmptyQuery) {
						break;
					}
				}

				if (candidates.empty()) {
					continue;
				}

				listContainer->add(
					object_ptr<AccountHeaderWidget>(
						listContainer,
						accountName,
						accent,
						selectedInAccount));

				for (const auto &item : candidates) {
					const auto peerId = item.peerId;
					const auto checkbox = listContainer->add(
						object_ptr<Ui::Checkbox>(
							listContainer,
							item.title,
							item.selected,
							st::defaultCheckbox),
						QMargins(16, 6, 16, 6));
					checkbox->checkedChanges(
					) | rpl::on_next([=](bool checked) {
						if (checked) {
							Manager::Instance().addChat(userId, peerId);
						} else {
							Manager::Instance().removeChat(userId, peerId);
						}
					}, checkbox->lifetime());
					++totalRowsShown;
				}
			}

			if (!totalRowsShown) {
				listContainer->add(
					object_ptr<Ui::FlatLabel>(
						listContainer,
						query.isEmpty()
							? u"No chats loaded yet. Open an account first to load its chat list."_q
							: u"No matching chats found."_q,
						st::boxLabel),
					QMargins(16, 20, 16, 20));
			}
			listContainer->resizeToWidth(box->width());
		};

		searchField->changes(
		) | rpl::on_next([=] {
			rebuildList();
		}, searchField->lifetime());

		rebuildList();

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

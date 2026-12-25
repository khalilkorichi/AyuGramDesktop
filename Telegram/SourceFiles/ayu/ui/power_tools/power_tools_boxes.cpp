// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/power_tools/power_tools_boxes.h"

#include "ayu/ayu_settings.h"
#include "ayu/data/ayu_database.h"
#include "ayu/features/bulk_send/bulk_send_manager.h"
#include "ayu/features/unified_hub/unified_hub_manager.h"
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
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_dialogs.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <algorithm>

namespace Ayu::PowerTools {
namespace {

class AccountHealthRow final : public Ui::RpWidget {
public:
	struct Info {
		QString name;
		QColor accent;
		QString modeLabel;
		QColor modeColor;
		int privateUnread = 0;
		int totalUnread = 0;
		int bulkSentToday = 0;
		bool peerFlood = false;
	};

	AccountHealthRow(QWidget *parent, Info info)
	: RpWidget(parent)
	, _info(std::move(info)) {
		resize(width(), 64);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::windowBg);

		const auto dotSize = 12;
		p.setPen(Qt::NoPen);
		p.setBrush(_info.accent);
		p.drawEllipse(16, 14, dotSize, dotSize);

		const auto left = 36;
		const auto right = width() - 16;

		// Mode badge on top-right
		p.setFont(st::dialogsDateFont);
		const auto badgeW = st::dialogsDateFont->width(_info.modeLabel) + 14;
		const auto badgeRect = QRect(right - badgeW, 10, badgeW, 20);
		p.setBrush(QColor(
			_info.modeColor.red(),
			_info.modeColor.green(),
			_info.modeColor.blue(),
			40));
		p.drawRoundedRect(badgeRect, 6, 6);
		p.setPen(_info.modeColor);
		p.drawText(badgeRect, Qt::AlignCenter, _info.modeLabel);

		// Name on top-left
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		const auto nameAvail = std::max(0, badgeRect.left() - left - 8);
		p.drawText(
			QRect(left, 10, nameAvail, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(_info.name, nameAvail));

		// Details on bottom line
		p.setFont(st::dialogsDateFont);
		p.setPen(_info.peerFlood ? QColor(0xEF, 0x44, 0x44) : st::windowSubTextFg->c);
		auto line2 = u"Private unread: %1  ·  Total unread: %2  ·  Bulk DM 24h: %3"_q
			.arg(Lang::FormatCountToShort(_info.privateUnread).string)
			.arg(Lang::FormatCountToShort(_info.totalUnread).string)
			.arg(_info.bulkSentToday);
		if (_info.peerFlood) {
			line2 += u"  ·  PEER_FLOOD!"_q;
		}
		p.drawText(
			QRect(left, 34, std::max(0, right - left), 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(line2, std::max(0, right - left)));

		p.fillRect(16, height() - st::lineWidth, std::max(0, width() - 32), st::lineWidth, st::windowBgOver);
	}

private:
	Info _info;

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

void ShowAccountHealthBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Account Health Dashboard"_q));
		box->setWidth(st::boxWideWidth);

		const auto container = box->verticalLayout();
		const auto since24h = base::unixtime::now() - 86400;
		const auto accounts = Core::App().domain().orderedAccounts();
		auto &hub = Ayu::UnifiedHub::Manager::Instance();
		auto &bulk = Ayu::BulkSend::Manager::Instance();

		for (const auto &account : accounts) {
			const auto session = account->maybeSession();
			if (!session) {
				continue;
			}
			const auto uid = session->userId().bare;
			const auto id = static_cast<ID>(uid);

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

			AccountHealthRow::Info info;
			info.name = hub.accountDisplayName(id);
			info.accent = hub.accountAccentColor(id);
			if (stayActive) {
				info.modeLabel = u"Stay Online"_q;
				info.modeColor = QColor(0x22, 0xC5, 0x5E);
			} else if (ghostActive) {
				info.modeLabel = u"Ghost Mode"_q;
				info.modeColor = QColor(0x8B, 0x5C, 0xF6);
			} else {
				info.modeLabel = u"Normal"_q;
				info.modeColor = QColor(0x64, 0x74, 0x8B);
			}
			info.privateUnread = privateUnread;
			info.totalUnread = totalUnread;
			info.bulkSentToday = AyuDatabase::countBulkSentSince(id, since24h);
			info.peerFlood = bulk.hadPeerFlood(uid);

			container->add(
				object_ptr<AccountHealthRow>(container, std::move(info)));
		}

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

// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/bulk_send/bulk_send_box.h"

#include "ayu/data/ayu_database.h"
#include "ayu/features/bulk_send/bulk_send_manager.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <unordered_set>

namespace Ayu::BulkSend {
namespace {

[[nodiscard]] QString StateLabel(JobState state) {
	switch (state) {
	case JobState::Idle: return u"Idle"_q;
	case JobState::Running: return u"Running (Background Active)"_q;
	case JobState::Paused: return u"Paused"_q;
	case JobState::FloodWait: return u"Waiting for Telegram FLOOD_WAIT"_q;
	case JobState::Completed: return u"Completed"_q;
	case JobState::Cancelled: return u"Cancelled"_q;
	}
	return u"Unknown"_q;
}

} // namespace

void OpenFromSelection(
		not_null<Window::SessionController*> controller,
		const MessageIdsList &ids,
		Fn<void()> clearSelected) {
	auto &session = controller->session();
	const auto accountUserId = session.userId().bare;

	std::vector<Recipient> recipients;
	std::unordered_set<uint64> seen;

	for (const auto &fullId : ids) {
		const auto item = session.data().message(fullId);
		if (!item) {
			continue;
		}
		const auto from = item->from();
		const auto user = from ? from->asUser() : nullptr;
		if (!user
			|| user->isSelf()
			|| user->isBot()
			|| user->isInaccessible()
			|| user->isServiceUser()) {
			continue;
		}
		const auto uid = peerToUser(user->id).bare;
		if (!seen.insert(uid).second) {
			continue;
		}
		Recipient r;
		r.userId = uid;
		r.displayName = user->name();
		r.firstName = user->firstName;
		r.username = user->username();
		r.alreadyMessaged = AyuDatabase::hasBulkSentTo(
			static_cast<ID>(accountUserId),
			static_cast<ID>(uid));
		recipients.push_back(std::move(r));
	}

	if (recipients.empty()) {
		controller->showToast(
			u"No valid user accounts found in selected messages."_q);
		return;
	}

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(
			u"Group Bulk DM (%1 recipients)"_q.arg(int(recipients.size()))));
		box->setWidth(st::boxWideWidth);

		const auto container = box->verticalLayout();

		container->add(
			object_ptr<Ui::FlatLabel>(
				container,
				u"Message text (supports {name}, {first_name}, and Spintax {Hi|Hello|Salam}):"_q,
				st::boxLabel),
			QMargins(16, 8, 16, 4));

		const auto msgField = container->add(
			object_ptr<Ui::InputField>(
				container,
				st::defaultInputField,
				Ui::InputField::Mode::MultiLine,
				rpl::single(u"{Hello|Hi} {first_name}, ..."_q)),
			QMargins(16, 0, 16, 10));

		// Quick Reply picker if snippets exist
		const auto snippets = AyuDatabase::getAllQuickReplies();
		if (!snippets.empty()) {
			const auto quickBtn = container->add(
				object_ptr<Ui::SettingsButton>(
					container,
					rpl::single(u"Insert from Global Quick Replies (%1)"_q
						.arg(int(snippets.size()))),
					st::settingsButtonNoIcon));
			quickBtn->setClickedCallback([=] {
				controller->show(Box([=](not_null<Ui::GenericBox*> pickBox) {
					pickBox->setTitle(rpl::single(u"Pick Quick Reply"_q));
					const auto list = pickBox->verticalLayout();
					for (const auto &sn : AyuDatabase::getAllQuickReplies()) {
						const auto label = u"%1 — %2"_q.arg(
							QString::fromStdString(sn.shortcut),
							QString::fromStdString(sn.title));
						const auto body = QString::fromStdString(sn.text);
						const auto b = list->add(
							object_ptr<Ui::SettingsButton>(
								list,
								rpl::single(label),
								st::settingsButtonNoIcon));
						b->setClickedCallback([=] {
							msgField->setText(body);
							pickBox->closeBox();
						});
					}
					pickBox->addButton(tr::lng_close(), [=] {
						pickBox->closeBox();
					});
				}));
			});
		}

		container->add(
			object_ptr<Ui::FlatLabel>(
				container,
				u"Anti-ban delay between messages (random jitter between Min & Max seconds):"_q,
				st::boxLabel),
			QMargins(16, 8, 16, 4));

		const auto minDelayField = container->add(
			object_ptr<Ui::InputField>(
				container,
				st::defaultInputField,
				rpl::single(u"Min delay in seconds (e.g. 15)"_q),
				u"15"_q),
			QMargins(16, 0, 16, 6));

		const auto maxDelayField = container->add(
			object_ptr<Ui::InputField>(
				container,
				st::defaultInputField,
				rpl::single(u"Max delay in seconds (e.g. 30)"_q),
				u"30"_q),
			QMargins(16, 0, 16, 8));

		const auto skipPrevCheck = container->add(
			object_ptr<Ui::Checkbox>(
				container,
				u"Skip users already messaged before (deduplication)"_q,
				true,
				st::defaultCheckbox),
			QMargins(16, 4, 16, 8));

		container->add(
			object_ptr<Ui::FlatLabel>(
				container,
				u"Selected recipients (uncheck anyone to exclude):"_q,
				st::boxLabel),
			QMargins(16, 6, 16, 4));

		const auto selectedFlags = std::make_shared<std::vector<bool>>(
			recipients.size(),
			true);

		for (auto i = 0; i < int(recipients.size()); ++i) {
			const auto &r = recipients[i];
			auto label = r.displayName;
			if (!r.username.isEmpty()) {
				label += u" (@%1)"_q.arg(r.username);
			}
			if (r.alreadyMessaged) {
				label += u" [sent before]"_q;
			}
			const auto cb = container->add(
				object_ptr<Ui::Checkbox>(
					container,
					label,
					true,
					st::defaultCheckbox),
				QMargins(16, 4, 16, 4));
			cb->checkedChanges(
			) | rpl::on_next([=](bool checked) {
				(*selectedFlags)[i] = checked;
			}, cb->lifetime());
		}

		box->addButton(rpl::single(u"Start Sending"_q), [=] {
			const auto text = msgField->getLastText().trimmed();
			if (text.isEmpty()) {
				controller->showToast(u"Please write a message first."_q);
				return;
			}
			std::vector<Recipient> chosen;
			for (auto i = 0; i < int(recipients.size()); ++i) {
				if ((*selectedFlags)[i]) {
					chosen.push_back(recipients[i]);
				}
			}
			if (chosen.empty()) {
				controller->showToast(u"Select at least one recipient."_q);
				return;
			}
			auto okMin = false;
			auto okMax = false;
			const auto minSec = std::max(3, minDelayField->getLastText().trimmed().toInt(&okMin));
			const auto maxSec = std::max(minSec, maxDelayField->getLastText().trimmed().toInt(&okMax));

			Manager::Instance().start(
				accountUserId,
				std::move(chosen),
				text,
				okMin ? minSec : 15,
				okMax ? maxSec : 30,
				skipPrevCheck->checked());

			if (clearSelected) {
				clearSelected();
			}
			box->closeBox();
			ShowBulkSendProgressBox(controller);
		});

		box->addButton(tr::lng_cancel(), [=] {
			box->closeBox();
		});
	}));
}

void ShowBulkSendProgressBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Bulk DM — Background Tracker"_q));
		box->setWidth(st::boxWidth);

		const auto container = box->verticalLayout();

		const auto statusLabel = container->add(
			object_ptr<Ui::FlatLabel>(container, QString(), st::boxLabel),
			QMargins(16, 12, 16, 6));
		const auto countsLabel = container->add(
			object_ptr<Ui::FlatLabel>(container, QString(), st::boxLabel),
			QMargins(16, 4, 16, 6));
		const auto detailLabel = container->add(
			object_ptr<Ui::FlatLabel>(container, QString(), st::boxLabel),
			QMargins(16, 4, 16, 12));

		const auto pauseBtn = container->add(
			object_ptr<Ui::SettingsButton>(
				container,
				rpl::single(u"Pause / Resume"_q),
				st::settingsButtonNoIcon));
		pauseBtn->setClickedCallback([] {
			auto &m = Manager::Instance();
			if (m.snapshot().state == JobState::Paused) {
				m.resume();
			} else {
				m.pause();
			}
		});

		const auto cancelBtn = container->add(
			object_ptr<Ui::SettingsButton>(
				container,
				rpl::single(u"Stop & Cancel Campaign"_q),
				st::settingsButtonNoIcon));
		cancelBtn->setClickedCallback([] {
			Manager::Instance().cancel();
		});

		Manager::Instance().statusValue(
		) | rpl::on_next([=](const StatusSnapshot &s) {
			statusLabel->setText(u"Status: %1"_q.arg(StateLabel(s.state)));
			const auto remaining = std::max(0, s.total - s.currentIndex);
			countsLabel->setText(
				u"Sent: %1  |  Failed: %2  |  Skipped: %3  |  Remaining: %4 (of %5)"_q
					.arg(s.sent)
					.arg(s.failed)
					.arg(s.skipped)
					.arg(remaining)
					.arg(s.total));
			auto detail = s.lastStatus;
			if (s.nextDelaySec > 0
				&& (s.state == JobState::Running || s.state == JobState::FloodWait)) {
				detail += u"\nNext send in ~%1s."_q.arg(s.nextDelaySec);
			}
			detail += u"\n\nYou can hide this window — sending continues in background."_q;
			detailLabel->setText(detail);
		}, box->lifetime());

		box->addButton(rpl::single(u"Hide to Background"_q), [=] {
			box->closeBox();
		});
	}));
}

} // namespace Ayu::BulkSend

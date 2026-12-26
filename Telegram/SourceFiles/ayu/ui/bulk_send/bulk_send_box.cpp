// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/bulk_send/bulk_send_box.h"

#include "ayu/data/ayu_database.h"
#include "ayu/features/account_health/protection_manager.h"
#include "ayu/features/bulk_send/bulk_send_manager.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "ayu/features/unified_ui/preserve_scroll_helper.h"
#include "base/unixtime.h"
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
#include "ui/painter.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_dialogs.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtCore/QDateTime>
#include <QtGui/QMouseEvent>
#include <QtGui/QPen>
#include <algorithm>
#include <unordered_set>

namespace Ayu::BulkSend {
namespace {

constexpr auto kTrackerRowHeight = 58;

[[nodiscard]] QString StateLabel(JobState state) {
	switch (state) {
	case JobState::Idle: return u"Idle"_q;
	case JobState::Running: return u"Running (Background Active)"_q;
	case JobState::Paused: return u"Paused"_q;
	case JobState::FloodWait: return u"Waiting (FLOOD_WAIT)"_q;
	case JobState::Completed: return u"Completed"_q;
	case JobState::Cancelled: return u"Cancelled"_q;
	}
	return u"Unknown"_q;
}

[[nodiscard]] QColor StateColor(JobState state) {
	switch (state) {
	case JobState::Running: return QColor(0x22, 0xC5, 0x5E);
	case JobState::Paused: return QColor(0xF5, 0x9E, 0x0B);
	case JobState::FloodWait: return QColor(0xF5, 0x9E, 0x0B);
	case JobState::Completed: return QColor(0x3B, 0x82, 0xF6);
	case JobState::Cancelled: return QColor(0xEF, 0x44, 0x44);
	case JobState::Idle:
	default: return QColor(0x64, 0x74, 0x8B);
	}
}

[[nodiscard]] QString FormatTimestamp(int ts) {
	if (!ts) {
		return QString();
	}
	const auto dt = base::unixtime::parse(ts);
	if (dt.date() == QDate::currentDate()) {
		return dt.toString(u"HH:mm"_q);
	}
	return dt.toString(u"dd MMM HH:mm"_q);
}

class TrackerHeaderWidget final : public Ui::RpWidget {
public:
	TrackerHeaderWidget(
		QWidget *parent,
		Fn<void()> onPauseResume,
		Fn<void()> onStop,
		Fn<void()> onClearReset)
	: RpWidget(parent)
	, _onPauseResume(std::move(onPauseResume))
	, _onStop(std::move(onStop))
	, _onClearReset(std::move(onClearReset)) {
		setMouseTracking(true);
		resize(width(), 118);
	}

	void setSnapshot(const StatusSnapshot &s, int totalHistoryCount) {
		_snap = s;
		_totalHistory = totalHistoryCount;
		update();
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto stColor = StateColor(_snap.state);
		const auto stText = StateLabel(_snap.state);

		// Status pill top-left
		p.setFont(st::dialogsDateFont);
		const auto pillW = st::dialogsDateFont->width(stText) + 18;
		const auto pillRect = QRect(16, 10, pillW, 24);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(stColor.red(), stColor.green(), stColor.blue(), 36));
		p.drawRoundedRect(pillRect, 8, 8);
		p.setPen(stColor);
		p.drawText(pillRect, Qt::AlignCenter, stText);

		// Counts summary top-right
		const auto remaining = std::max(0, _snap.total - _snap.currentIndex);
		const auto countsText = (_snap.total > 0)
			? u"Sent: %1  ·  Failed: %2  ·  Skipped: %3  ·  Left: %4"_q
				.arg(_snap.sent)
				.arg(_snap.failed)
				.arg(_snap.skipped)
				.arg(remaining)
			: u"Saved log entries: %1"_q.arg(_totalHistory);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(pillRect.right() + 10, 10, std::max(0, width() - pillRect.right() - 26), 24),
			Qt::AlignVCenter | Qt::AlignRight,
			st::dialogsDateFont->elided(
				countsText,
				std::max(0, width() - pillRect.right() - 26)));

		// Detail line
		auto detail = _snap.lastStatus.isEmpty()
			? u"Chats sent via Bulk DM are automatically placed in All Chats & Personal folder."_q
			: _snap.lastStatus;
		if (_snap.nextDelaySec > 0
			&& (_snap.state == JobState::Running || _snap.state == JobState::FloodWait)) {
			detail += u" (next in ~%1s)"_q.arg(_snap.nextDelaySec);
		}
		p.setPen(st::windowFg);
		p.drawText(
			QRect(16, 40, std::max(0, width() - 32), 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(detail, std::max(0, width() - 32)));

		// Action buttons strip
		const auto btnY = 72;
		const auto btnH = 30;
		const auto pauseLabel = (_snap.state == JobState::Paused)
			? u"Resume"_q
			: u"Pause"_q;
		const auto isActive = (_snap.state == JobState::Running
			|| _snap.state == JobState::Paused
			|| _snap.state == JobState::FloodWait);

		const auto pauseW = st::semiboldFont->width(pauseLabel) + 24;
		const auto stopW = st::semiboldFont->width(u"Stop"_q) + 24;
		const auto resetLabel = u"Clear & Reset List"_q;
		const auto resetW = st::semiboldFont->width(resetLabel) + 24;

		_pauseRect = QRect(16, btnY, pauseW, btnH);
		_stopRect = QRect(_pauseRect.right() + 8, btnY, stopW, btnH);
		_resetRect = QRect(width() - 16 - resetW, btnY, resetW, btnH);

		auto drawBtn = [&](const QRect &r, const QString &label, QColor col, bool enabled, bool hovered) {
			p.setFont(st::semiboldFont);
			const auto alpha = !enabled ? 18 : hovered ? 220 : 38;
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(col.red(), col.green(), col.blue(), alpha));
			p.drawRoundedRect(r, 8, 8);
			p.setPen(!enabled
				? st::windowSubTextFg->c
				: hovered
				? QColor(Qt::white)
				: col);
			p.drawText(r, Qt::AlignCenter, label);
		};

		drawBtn(_pauseRect, pauseLabel, st::windowBgActive->c, isActive, _hoverBtn == 1);
		drawBtn(_stopRect, u"Stop"_q, QColor(0xF5, 0x9E, 0x0B), isActive, _hoverBtn == 2);
		drawBtn(_resetRect, resetLabel, QColor(0xEF, 0x44, 0x44), true, _hoverBtn == 3);

		p.fillRect(0, height() - st::lineWidth, width(), st::lineWidth, st::windowBgOver);
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto pos = e->pos();
		const auto isActive = (_snap.state == JobState::Running
			|| _snap.state == JobState::Paused
			|| _snap.state == JobState::FloodWait);
		auto next = 0;
		if (isActive && _pauseRect.contains(pos)) next = 1;
		else if (isActive && _stopRect.contains(pos)) next = 2;
		else if (_resetRect.contains(pos)) next = 3;
		if (_hoverBtn != next) {
			_hoverBtn = next;
			setCursor(next ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hoverBtn) {
			_hoverBtn = 0;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		const auto isActive = (_snap.state == JobState::Running
			|| _snap.state == JobState::Paused
			|| _snap.state == JobState::FloodWait);
		if (isActive && _pauseRect.contains(e->pos())) {
			if (_onPauseResume) _onPauseResume();
		} else if (isActive && _stopRect.contains(e->pos())) {
			if (_onStop) _onStop();
		} else if (_resetRect.contains(e->pos())) {
			if (_onClearReset) _onClearReset();
		}
	}

private:
	Fn<void()> _onPauseResume;
	Fn<void()> _onStop;
	Fn<void()> _onClearReset;
	StatusSnapshot _snap;
	int _totalHistory = 0;
	QRect _pauseRect;
	QRect _stopRect;
	QRect _resetRect;
	int _hoverBtn = 0;

};

class TrackerListWidget final : public Ui::RpWidget {
public:
	TrackerListWidget(
		QWidget *parent,
		Fn<void(uint64, uint64)> onVisitUser,
		Fn<void(uint64, uint64)> onRemoveItem)
	: RpWidget(parent)
	, _onVisitUser(std::move(onVisitUser))
	, _onRemoveItem(std::move(onRemoveItem)) {
		setMouseTracking(true);
	}

	void setItems(std::vector<TrackerItem> items) {
		_items = std::move(items);
		_hoveredRow = -1;
		_hoveredPart = 0;
		const auto targetH = _items.empty()
			? 110
			: int(_items.size()) * kTrackerRowHeight + 8;
		resize(width(), targetH);
		update();
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		if (_items.empty()) {
			p.setFont(st::normalFont);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				QRect(20, 24, std::max(0, width() - 40), 64),
				Qt::AlignCenter | Qt::TextWordWrap,
				u"No Bulk DM recipients sent yet.\nSelect messages in any group and click BULK DM to start."_q);
			return;
		}

		for (auto i = 0; i < int(_items.size()); ++i) {
			const auto y = i * kTrackerRowHeight;
			const auto rowRect = QRect(0, y, width(), kTrackerRowHeight);
			if (!e->rect().intersects(rowRect)) {
				continue;
			}
			const auto &item = _items[i];
			const auto isHover = (i == _hoveredRow);
			if (isHover) {
				p.fillRect(rowRect, st::windowBgOver);
			}

			QColor stCol = QColor(0x64, 0x74, 0x8B);
			QString stLabel = u"Queued"_q;
			if (item.status == u"sent"_q) {
				stCol = QColor(0x22, 0xC5, 0x5E);
				stLabel = u"Sent"_q;
			} else if (item.status == u"sending"_q) {
				stCol = QColor(0x3B, 0x82, 0xF6);
				stLabel = u"Sending..."_q;
			} else if (item.status == u"skipped"_q) {
				stCol = QColor(0xF5, 0x9E, 0x0B);
				stLabel = u"Skipped"_q;
			} else if (item.status == u"failed"_q) {
				stCol = QColor(0xEF, 0x44, 0x44);
				stLabel = u"Failed"_q;
			}

			// Status dot on left
			p.setPen(Qt::NoPen);
			p.setBrush(stCol);
			p.drawEllipse(16, y + (kTrackerRowHeight - 10) / 2, 10, 10);

			// Right buttons: [Open Chat] [x]
			const auto delRect = removeRectForRow(i);
			const auto visitRect = visitRectForRow(i);

			p.setFont(st::dialogsDateFont);
			p.setBrush((isHover && _hoveredPart == 2)
				? QColor(0xEF, 0x44, 0x44, 210)
				: QColor(0xEF, 0x44, 0x44, 28));
			p.drawRoundedRect(delRect, 7, 7);
			p.setPen((isHover && _hoveredPart == 2) ? QColor(Qt::white) : QColor(0xEF, 0x44, 0x44));
			p.drawText(delRect, Qt::AlignCenter, u"×"_q);

			p.setPen(Qt::NoPen);
			p.setBrush((isHover && _hoveredPart == 1)
				? st::windowBgActive->c
				: QColor(st::windowBgActive->c.red(), st::windowBgActive->c.green(), st::windowBgActive->c.blue(), 34));
			p.drawRoundedRect(visitRect, 7, 7);
			p.setPen((isHover && _hoveredPart == 1) ? QColor(Qt::white) : st::windowBgActive->c);
			p.drawText(visitRect, Qt::AlignCenter, u"Open Chat"_q);

			// Status pill left of Open Chat
			const auto stPillW = st::dialogsDateFont->width(stLabel) + 12;
			const auto stPillRect = QRect(visitRect.left() - 8 - stPillW, y + 10, stPillW, 18);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(stCol.red(), stCol.green(), stCol.blue(), 34));
			p.drawRoundedRect(stPillRect, 6, 6);
			p.setPen(stCol);
			p.drawText(stPillRect, Qt::AlignCenter, stLabel);

			// Name & username
			const auto textLeft = 36;
			const auto nameAvail = std::max(0, stPillRect.left() - textLeft - 8);
			auto title = item.name.isEmpty()
				? u"User #%1"_q.arg(item.targetUserId)
				: item.name;
			if (!item.username.isEmpty()) {
				title += u" (@%1)"_q.arg(item.username);
			}
			p.setFont(st::semiboldFont);
			p.setPen(st::windowFg);
			p.drawText(
				QRect(textLeft, y + 8, nameAvail, 20),
				Qt::AlignVCenter | Qt::AlignLeft,
				st::semiboldFont->elided(title, nameAvail));

			// Subline: timestamp + detail
			auto sub = FormatTimestamp(item.timestamp);
			if (!item.detail.isEmpty()) {
				sub = sub.isEmpty() ? item.detail : (sub + u"  ·  "_q + item.detail);
			} else if (sub.isEmpty()) {
				sub = u"Waiting in queue..."_q;
			}
			const auto subAvail = std::max(0, visitRect.left() - textLeft - 8);
			p.setFont(st::dialogsDateFont);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				QRect(textLeft, y + 31, subAvail, 18),
				Qt::AlignVCenter | Qt::AlignLeft,
				st::dialogsDateFont->elided(sub, subAvail));

			if (i + 1 < int(_items.size())) {
				p.fillRect(
					textLeft,
					y + kTrackerRowHeight - st::lineWidth,
					std::max(0, width() - textLeft - 16),
					st::lineWidth,
					st::windowBgOver);
			}
		}
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto idx = rowAt(e->pos().y());
		auto part = 0;
		if (idx >= 0) {
			if (removeRectForRow(idx).contains(e->pos())) {
				part = 2;
			} else if (visitRectForRow(idx).contains(e->pos())) {
				part = 1;
			}
		}
		if (_hoveredRow != idx || _hoveredPart != part) {
			_hoveredRow = idx;
			_hoveredPart = part;
			setCursor(idx >= 0 ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hoveredRow >= 0) {
			_hoveredRow = -1;
			_hoveredPart = 0;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		const auto idx = rowAt(e->pos().y());
		if (idx < 0 || idx >= int(_items.size())) {
			return;
		}
		const auto &item = _items[idx];
		if (removeRectForRow(idx).contains(e->pos())) {
			if (_onRemoveItem) {
				_onRemoveItem(item.accountUserId, item.targetUserId);
			}
			return;
		}
		if (_onVisitUser) {
			_onVisitUser(item.accountUserId, item.targetUserId);
		}
	}

private:
	[[nodiscard]] int rowAt(int y) const {
		if (y < 0 || _items.empty()) {
			return -1;
		}
		const auto idx = y / kTrackerRowHeight;
		return (idx >= 0 && idx < int(_items.size())) ? idx : -1;
	}

	[[nodiscard]] QRect removeRectForRow(int row) const {
		const auto y = row * kTrackerRowHeight;
		return QRect(width() - 16 - 24, y + (kTrackerRowHeight - 24) / 2, 24, 24);
	}

	[[nodiscard]] QRect visitRectForRow(int row) const {
		const auto del = removeRectForRow(row);
		const auto w = 74;
		return QRect(del.left() - 6 - w, del.top(), w, 24);
	}

	std::vector<TrackerItem> _items;
	Fn<void(uint64, uint64)> _onVisitUser;
	Fn<void(uint64, uint64)> _onRemoveItem;
	int _hoveredRow = -1;
	int _hoveredPart = 0;

};

} // namespace

void OpenWithRecipients(
		not_null<Window::SessionController*> controller,
		std::vector<Recipient> recipients,
		const QString &sourceTitle,
		Fn<void()> onStarted) {
	auto &session = controller->session();
	const auto accountUserId = session.userId().bare;

	// Single batch query instead of N per-message SQLite queries.
	std::unordered_set<uint64> alreadySent;
	for (const auto tid : AyuDatabase::getBulkSentTargets(
			static_cast<ID>(accountUserId))) {
		alreadySent.insert(static_cast<uint64>(tid));
	}

	std::vector<Recipient> deduped;
	deduped.reserve(recipients.size());
	std::unordered_set<uint64> seen;
	for (auto &r : recipients) {
		if (!r.userId || !seen.insert(r.userId).second) {
			continue;
		}
		r.alreadyMessaged = r.alreadyMessaged || alreadySent.contains(r.userId);
		deduped.push_back(std::move(r));
	}

	if (deduped.empty()) {
		controller->showToast(Ayu::UnifiedI18n::Tr(
			u"No valid user accounts found to message."_q,
			u"لم يتم العثور على مستخدمين صالحين للمراسلة."_q));
		return;
	}

	const auto protCfg = Ayu::UnifiedSettings::Store::Instance().protectionFor(accountUserId);
	const auto protMode = Ayu::AccountHealth::ProtectionManager::Instance().modeFor(accountUserId);
	const auto freezeRem = Ayu::AccountHealth::ProtectionManager::Instance().freezeRemainingSec(accountUserId);
	const auto sent24h = Ayu::AccountHealth::ProtectionManager::Instance().coldDmsLast24h(accountUserId);
	const auto defaultMinDelay = protCfg.coldDmGuardEnabled
		? std::max(15, protCfg.coldDmCooldownSec)
		: 15;
	const auto defaultMaxDelay = defaultMinDelay + 20;
	const auto weakCtrl = base::make_weak(controller);

	controller->show(Box([=, recipients = std::move(deduped)](not_null<Ui::GenericBox*> box) {
		const auto titleText = sourceTitle.isEmpty()
			? Ayu::UnifiedI18n::Tr(
				u"Group Bulk DM (%1 recipients)"_q,
				u"إرسال جماعي (%1 مستلم)"_q).arg(int(recipients.size()))
			: Ayu::UnifiedI18n::Tr(
				u"Online Bulk DM · %1 (%2)"_q,
				u"إرسال جماعي للمتصلين · %1 (%2)"_q)
					.arg(QChar(0x2068) + sourceTitle + QChar(0x2069))
					.arg(int(recipients.size()));
		box->setTitle(rpl::single(titleText));
		box->setWidth(st::boxWideWidth);

		const auto container = box->verticalLayout();

		if (protMode == Ayu::AccountHealth::ProtectionMode::Frozen) {
			container->add(
				object_ptr<Ui::FlatLabel>(
					container,
					Ayu::UnifiedI18n::Tr(
						u"⚠ PEER_FLOOD Auto-Freeze active (%1s left). Sending is blocked until unfrozen in Account Health."_q,
						u"⚠ التجميد التلقائي PEER_FLOOD نشط (متبقي %1ث). سيتم إيقاف الإرسال حتى إلغاء التجميد من لوحة صحة الحساب."_q)
							.arg(std::max<int64>(1, freezeRem)),
					st::boxLabel),
				QMargins(16, 8, 16, 4));
		} else if (protCfg.coldDmGuardEnabled) {
			container->add(
				object_ptr<Ui::FlatLabel>(
					container,
					Ayu::UnifiedI18n::Tr(
						u"🛡 Cold DM Guard active · Today: %1/%2 · Safe min delay: %3s"_q,
						u"🛡 حارس رسائل الغرباء نشط · اليوم: %1/%2 · أقل فاصل آمن: %3ث"_q)
							.arg(sent24h)
							.arg(protCfg.coldDmDailyWarnThreshold)
							.arg(defaultMinDelay),
					st::boxLabel),
				QMargins(16, 8, 16, 2));
		}

		container->add(
			object_ptr<Ui::FlatLabel>(
				container,
				u"Message text (supports {name}, {first_name}, and Spintax {Hi|Hello|Salam}):"_q,
				st::boxLabel),
			QMargins(16, 6, 16, 4));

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
				rpl::single(u"Min delay in seconds (e.g. %1)"_q.arg(defaultMinDelay)),
				QString::number(defaultMinDelay)),
			QMargins(16, 0, 16, 6));

		const auto maxDelayField = container->add(
			object_ptr<Ui::InputField>(
				container,
				st::defaultInputField,
				rpl::single(u"Max delay in seconds (e.g. %1)"_q.arg(defaultMaxDelay)),
				QString::number(defaultMaxDelay)),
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
			auto label = QChar(0x2068) + r.displayName + QChar(0x2069);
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
			const auto c = weakCtrl.get();
			if (!c) return;
			if (Ayu::AccountHealth::ProtectionManager::Instance().modeFor(accountUserId)
				== Ayu::AccountHealth::ProtectionMode::Frozen) {
				c->showToast(Ayu::UnifiedI18n::Tr(
					u"Blocked by PEER_FLOOD Auto-Freeze. Unfreeze in Account Health first."_q,
					u"تم الإيقاف بسبب التجميد التلقائي PEER_FLOOD. ألغِ التجميد من صحة الحساب أولاً."_q));
				return;
			}
			const auto text = msgField->getLastText().trimmed();
			if (text.isEmpty()) {
				c->showToast(u"Please write a message first."_q);
				return;
			}
			std::vector<Recipient> chosen;
			for (auto i = 0; i < int(recipients.size()); ++i) {
				if ((*selectedFlags)[i]) {
					chosen.push_back(recipients[i]);
				}
			}
			if (chosen.empty()) {
				c->showToast(u"Select at least one recipient."_q);
				return;
			}
			auto okMin = false;
			auto okMax = false;
			const auto curProt = Ayu::UnifiedSettings::Store::Instance().protectionFor(accountUserId);
			const auto guardMin = (curProt.coldDmGuardEnabled
				&& Ayu::AccountHealth::ProtectionManager::Instance().modeFor(accountUserId)
					== Ayu::AccountHealth::ProtectionMode::Protected)
				? std::max(3, curProt.coldDmCooldownSec)
				: 3;
			const auto parsedMin = minDelayField->getLastText().trimmed().toInt(&okMin);
			const auto parsedMax = maxDelayField->getLastText().trimmed().toInt(&okMax);
			const auto minSec = std::max(guardMin, okMin ? parsedMin : defaultMinDelay);
			const auto maxSec = std::max(minSec, okMax ? parsedMax : defaultMaxDelay);

			Manager::Instance().start(
				accountUserId,
				std::move(chosen),
				text,
				minSec,
				maxSec,
				skipPrevCheck->checked());

			if (onStarted) {
				onStarted();
			}
			box->closeBox();
			ShowBulkSendProgressBox(c);
		});

		box->addButton(tr::lng_cancel(), [=] {
			box->closeBox();
		});
	}));
}

void OpenFromSelection(
		not_null<Window::SessionController*> controller,
		const MessageIdsList &ids,
		Fn<void()> clearSelected) {
	auto &session = controller->session();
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
		recipients.push_back(std::move(r));
	}

	OpenWithRecipients(
		controller,
		std::move(recipients),
		QString(),
		std::move(clearSelected));
}

void ShowBulkSendProgressBox(not_null<Window::SessionController*> controller) {
	const auto accountUserId = controller->session().userId().bare;
	const auto window = &controller->window();

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Bulk DM — Background Tracker & Log"_q));
		box->setWidth(st::boxWideWidth);

		const auto header = box->setPinnedToTopContent(
			object_ptr<TrackerHeaderWidget>(
				box,
				[] {
					auto &m = Manager::Instance();
					if (m.snapshot().state == JobState::Paused) {
						m.resume();
					} else {
						m.pause();
					}
				},
				[] {
					Manager::Instance().cancel();
				},
				[=] {
					Manager::Instance().clearAndReset(accountUserId);
					controller->showToast(u"Bulk DM tracker & sent history reset."_q);
				}));

		const auto listWidget = box->verticalLayout()->add(
			object_ptr<TrackerListWidget>(
				box,
				[=](uint64 accId, uint64 targetUid) {
					const auto peerId = peerFromUser(UserId(targetUid));
					box->closeBox();
					crl::on_main(window, [=] {
						if (accId && accId != accountUserId) {
							window->openUnifiedChat(static_cast<ID>(accId), peerId);
						} else if (const auto active = window->sessionController()) {
							active->showPeerHistory(peerId);
						}
					});
				},
				[=](uint64 accId, uint64 targetUid) {
					Manager::Instance().removeHistoryEntry(
						accId ? accId : accountUserId,
						targetUid);
					controller->showToast(u"Removed from Bulk DM log."_q);
				}));

		const auto weakBox = QPointer<Ui::GenericBox>(box.get());
		const auto refresh = [=] {
			if (!weakBox) return;
			const auto snap = Manager::Instance().snapshot();
			const auto effectiveAcc = snap.accountUserId
				? snap.accountUserId
				: accountUserId;
			auto items = Manager::Instance().trackerItemsFor(effectiveAcc);
			header->setSnapshot(snap, int(items.size()));
			listWidget->setItems(std::move(items));
			listWidget->resizeToWidth(weakBox->width());
		};

		Manager::Instance().statusValue(
		) | rpl::on_next([=](const StatusSnapshot &) {
			refresh();
		}, box->lifetime());

		Manager::Instance().historyChanged(
		) | rpl::on_next([=] {
			refresh();
		}, box->lifetime());

		refresh();

		box->addButton(rpl::single(u"Hide to Background"_q), [=] {
			box->closeBox();
		});
	}));
}

} // namespace Ayu::BulkSend

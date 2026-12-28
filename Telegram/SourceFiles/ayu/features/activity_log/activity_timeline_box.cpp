// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/activity_log/activity_timeline_box.h"

#include "ayu/features/activity_log/activity_log_store.h"
#include "ayu/features/activity_log/contact_insights_core.h"
#include "ayu/features/activity_log/contacts_activity_tracker.h"
#include "ayu/features/activity_log/timeline_live_buffer_core.h"
#include "ayu/features/avatar_recency_ring/avatar_recency_ring_core.h"
#include "ayu/features/intelligence/advanced_search_box.h"
#include "ayu/features/privacy_automation/auto_blur_guard_core.h"
#include "ayu/features/privacy_automation/global_boss_key_core.h"
#include "ayu/features/privacy_automation/privacy_automation_controller.h"
#include "ayu/features/unified_hub/unified_hub_manager.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "ayu/features/unified_ui/preserve_scroll_helper.h"
#include "ayu/ui/power_tools/power_tools_boxes.h"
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
#include "ui/text/text_utilities.h"
#include "ui/toast/toast.h"
#include "ui/userpic_view.h"
#include "ui/widgets/box_content_divider.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/slide_wrap.h"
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
#include <QtGui/QLinearGradient>
#include <QtGui/QMouseEvent>
#include <QtGui/QPen>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QFileDialog>
#include <algorithm>
#include <array>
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

[[nodiscard]] QString FormatThresholdMinutes(int mins) {
	if (mins < 60) {
		return Tr(u"%1m"_q, u"%1د"_q).arg(mins);
	}
	if (mins % 60 == 0) {
		return Tr(u"%1h"_q, u"%1س"_q).arg(mins / 60);
	}
	return Tr(u"%1h %2m"_q, u"%1س %2د"_q).arg(mins / 60).arg(mins % 60);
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
			.arg(sub.isEmpty() ? u"typing"_q : sub, chat.isEmpty() ? u"shared group"_q : IsolateBidi(chat));
	case EventType::NameChange:
		return Tr(u"👤 Name changed: %1 → %2"_q, u"👤 غيّر اسمه: %1 ← %2"_q)
			.arg(IsolateBidi(oldV), IsolateBidi(newV));
	case EventType::UsernameChange:
		return Tr(u"@ Username changed: @%1 → @%2"_q, u"@ غيّر معرّفه: @%1 ← @%2"_q).arg(oldV, newV);
	case EventType::PhotoChange:
		return Tr(u"🖼 Changed profile photo"_q, u"🖼 غيّر صورته الشخصية"_q);
	case EventType::GroupMessage:
		return Tr(u"💬 Sent message in %1"_q, u"💬 أرسل رسالة في %1"_q)
			.arg(chat.isEmpty() ? u"shared group"_q : IsolateBidi(chat));
	case EventType::GroupJoinLeave:
		return Tr(u"👥 Join/Leave in %1"_q, u"👥 انضمام/مغادرة في %1"_q)
			.arg(chat.isEmpty() ? u"shared group"_q : IsolateBidi(chat));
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
		not_null<Window::Controller*> window,
		ContactActivityRecord r) {
	crl::on_main(window, [window, r = std::move(r)] {
		auto &hub = Ayu::UnifiedHub::Manager::Instance();
		const auto accId = static_cast<ID>(r.accountId);
		const auto targetAccount = hub.resolveAccount(accId);
		const auto currentCtrl = window->sessionController();
		if (!targetAccount) {
			if (currentCtrl) {
				currentCtrl->showToast(Tr(
					u"Observer account is not currently logged in."_q,
					u"الحساب الراصد غير مسجل الدخول حالياً."_q));
			}
			return;
		}

		if (window->unifiedHubMode()) {
			window->setUnifiedHubMode(false);
		}

		const auto openInSession = [r](not_null<Window::SessionController*> activeCtrl) {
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

		const auto expectedAccId = r.accountId;
		window->invokeForSessionController(
			targetAccount,
			nullptr,
			[expectedAccId, openInSession](not_null<Window::SessionController*> nextCtrl) {
				if (nextCtrl->session().userId().bare != expectedAccId) {
					return;
				}
				openInSession(nextCtrl);
			});
	});
}

// Reusable Segmented Tab Bar (pinned top chrome)
class SegmentedTabBar final : public Ui::RpWidget {
public:
	SegmentedTabBar(
		QWidget *parent,
		std::vector<QString> labels,
		Fn<void(int)> onChange,
		int initialActive = 0)
	: RpWidget(parent)
	, _labels(std::move(labels))
	, _onChange(std::move(onChange))
	, _active(std::clamp(initialActive, 0, std::max(0, int(_labels.size()) - 1))) {
		setMouseTracking(true);
		resize(width(), 38);
	}

	void setActive(int idx) {
		if (idx >= 0 && idx < int(_labels.size()) && _active != idx) {
			_active = idx;
			update();
		}
	}

	void setLabel(int idx, const QString &lbl) {
		if (idx >= 0 && idx < int(_labels.size()) && _labels[idx] != lbl) {
			_labels[idx] = lbl;
			update();
		}
	}

protected:
	int resizeGetHeight(int newWidth) override {
		return 38;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		if (_labels.empty()) return;
		const auto padX = 16;
		const auto inner = QRect(padX, 4, std::max(0, width() - padX * 2), 28);
		p.setPen(Qt::NoPen);
		p.setBrush(st::windowBg);
		p.drawRoundedRect(inner, 9, 9);

		const auto n = int(_labels.size());
		const auto segW = inner.width() / n;
		_rects.resize(n);
		p.setFont(st::dialogsDateFont);
		for (auto i = 0; i < n; ++i) {
			const auto x = inner.left() + i * segW;
			const auto w = (i == n - 1) ? (inner.right() - x + 1) : segW;
			const auto r = QRect(x + 2, inner.top() + 2, std::max(0, w - 4), inner.height() - 4);
			_rects[i] = r;
			const auto act = (i == _active);
			const auto hov = (i == _hovered);
			if (act) {
				p.setPen(Qt::NoPen);
				p.setBrush(st::windowBgActive);
				p.drawRoundedRect(r, 7, 7);
			} else if (hov) {
				p.setPen(Qt::NoPen);
				p.setBrush(st::windowBgOver);
				p.drawRoundedRect(r, 7, 7);
			}
			p.setPen(act ? Qt::white : st::windowFg->c);
			p.drawText(
				r,
				Qt::AlignCenter,
				st::dialogsDateFont->elided(_labels[i], std::max(0, r.width() - 6)));
		}
		p.fillRect(0, height() - st::lineWidth, width(), st::lineWidth, st::windowBgOver);
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		auto found = -1;
		for (auto i = 0; i < int(_rects.size()); ++i) {
			if (_rects[i].contains(e->pos())) {
				found = i;
				break;
			}
		}
		if (_hovered != found) {
			_hovered = found;
			setCursor(found >= 0 ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *) override {
		if (_hovered >= 0) {
			_hovered = -1;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) return;
		for (auto i = 0; i < int(_rects.size()); ++i) {
			if (_rects[i].contains(e->pos())) {
				if (_active != i) {
					_active = i;
					update();
					if (_onChange) _onChange(i);
				}
				return;
			}
		}
	}

private:
	std::vector<QString> _labels;
	std::vector<QRect> _rects;
	Fn<void(int)> _onChange;
	int _active = 0;
	int _hovered = -1;
};

// Single-row horizontally scrollable Account Chip Strip (~36px, wheel + drag + ‹/› arrows + fade)
class AccountChipStrip final : public Ui::RpWidget {
public:
	struct Item {
		uint64_t accountId = 0;
		QString label;
		QColor accent;
	};

	AccountChipStrip(
		QWidget *parent,
		std::vector<Item> items,
		Fn<void(uint64_t)> onSelect)
	: RpWidget(parent)
	, _items(std::move(items))
	, _onSelect(std::move(onSelect)) {
		setMouseTracking(true);
		resize(width(), _items.size() > 1 ? 36 : 0);
	}

	void setSelectedAccount(uint64_t accId) {
		if (_selectedAccountId != accId) {
			_selectedAccountId = accId;
			update();
		}
	}

protected:
	int resizeGetHeight(int newWidth) override {
		layoutPills(newWidth);
		return (_items.size() <= 1) ? 0 : 36;
	}

	void resizeEvent(QResizeEvent *) override {
		layoutPills(width());
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);
		if (_items.size() <= 1 || height() <= 0) {
			return;
		}

		p.save();
		p.setClipRect(QRect(4, 0, std::max(0, width() - 8), height() - st::lineWidth));
		p.setFont(st::dialogsDateFont);
		for (auto i = 0; i < int(_items.size()); ++i) {
			const auto &item = _items[i];
			const auto r = _rects[i].translated(-_scrollX, 0);
			if (r.right() < 0 || r.left() > width()) continue;
			const auto active = (item.accountId == _selectedAccountId);
			const auto hovered = (i == _hovered) && !_dragMoved;
			const QColor bg = active
				? item.accent
				: hovered
				? st::windowBgOver->c
				: QColor(item.accent.red(), item.accent.green(), item.accent.blue(), 26);
			p.setPen(active
				? Qt::NoPen
				: QPen(QColor(item.accent.red(), item.accent.green(), item.accent.blue(), 68), 1.0));
			p.setBrush(bg);
			p.drawRoundedRect(r, 12, 12);

			auto tx = r.left() + 9;
			if (!active && item.accountId != 0) {
				p.setPen(Qt::NoPen);
				p.setBrush(item.accent);
				p.drawEllipse(tx, r.center().y() - 3, 6, 6);
				tx += 10;
			}
			p.setPen(active ? Qt::white : st::windowFg->c);
			const auto avail = std::max(0, r.right() - tx - 7);
			p.drawText(
				QRect(tx, r.top(), avail, r.height()),
				Qt::AlignVCenter | Qt::AlignLeft,
				st::dialogsDateFont->elided(IsolateBidi(item.label), avail));
		}
		p.restore();

		const auto maxS = maxScrollX();
		if (maxS > 0) {
			const auto bg = st::boxBg->c;
			const auto bgTrans = QColor(bg.red(), bg.green(), bg.blue(), 0);
			if (_scrollX > 2) {
				QLinearGradient lg(0, 0, 26, 0);
				lg.setColorAt(0.0, bg);
				lg.setColorAt(0.6, bg);
				lg.setColorAt(1.0, bgTrans);
				p.fillRect(QRect(0, 0, 26, height() - st::lineWidth), lg);
				p.setPen(QPen(_hoverLeft ? st::windowFg->c : st::windowSubTextFg->c, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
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
				p.setPen(QPen(_hoverRight ? st::windowFg->c : st::windowSubTextFg->c, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
				const auto cy = (height() - 1) / 2.0;
				const auto rx = width() - 11.0;
				p.drawLine(QPointF(rx, cy - 4.0), QPointF(rx + 4.0, cy));
				p.drawLine(QPointF(rx + 4.0, cy), QPointF(rx, cy + 4.0));
			}
		}
		p.fillRect(0, height() - st::lineWidth, width(), st::lineWidth, st::windowBgOver);
	}

	void wheelEvent(QWheelEvent *e) override {
		if (maxScrollX() <= 0) {
			e->ignore();
			return;
		}
		const auto delta = (e->angleDelta().x() != 0) ? e->angleDelta().x() : e->angleDelta().y();
		if (delta == 0) {
			e->ignore();
			return;
		}
		setScrollX(_scrollX - (delta / 2));
		e->accept();
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) return;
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
			for (auto i = 0; i < int(_rects.size()); ++i) {
				if (_rects[i].contains(pt)) {
					found = i;
					break;
				}
			}
		}
		if (_hovered != found || _hoverLeft != overL || _hoverRight != overR) {
			_hovered = found;
			_hoverLeft = overL;
			_hoverRight = overR;
			setCursor((found >= 0 || overL || overR) ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void mouseReleaseEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton || !_dragActive) return;
		const auto moved = _dragMoved;
		_dragActive = false;
		_dragMoved = false;
		if (moved) {
			setCursor(style::cur_default);
			update();
			return;
		}
		const auto pt = e->pos() + QPoint(_scrollX, 0);
		for (auto i = 0; i < int(_rects.size()); ++i) {
			if (_rects[i].contains(pt)) {
				const auto id = _items[i].accountId;
				if (_selectedAccountId != id) {
					_selectedAccountId = id;
					update();
					if (_onSelect) _onSelect(id);
				}
				return;
			}
		}
	}

	void leaveEventHook(QEvent *) override {
		if (_hovered >= 0 || _hoverLeft || _hoverRight) {
			_hovered = -1;
			_hoverLeft = _hoverRight = false;
			if (!_dragActive) setCursor(style::cur_default);
			update();
		}
	}

private:
	[[nodiscard]] int maxScrollX() const {
		return std::max(0, _contentWidth - width());
	}

	void setScrollX(int next) {
		const auto clamped = std::clamp(next, 0, maxScrollX());
		if (_scrollX != clamped) {
			_scrollX = clamped;
			update();
		}
	}

	void layoutPills(int w) {
		_rects.resize(_items.size());
		auto x = 16;
		const auto gap = 6;
		const auto pillH = 24;
		const auto y = 5;
		for (auto i = 0; i < int(_items.size()); ++i) {
			const auto extraDot = (_items[i].accountId != 0) ? 10 : 0;
			const auto pw = std::min(st::dialogsDateFont->width(_items[i].label) + 18 + extraDot, 156);
			_rects[i] = QRect(x, y, pw, pillH);
			x += pw + gap;
		}
		_contentWidth = x + 16 - gap;
		_scrollX = std::clamp(_scrollX, 0, std::max(0, _contentWidth - w));
	}

	std::vector<Item> _items;
	std::vector<QRect> _rects;
	Fn<void(uint64_t)> _onSelect;
	uint64_t _selectedAccountId = 0;
	int _contentWidth = 0;
	int _scrollX = 0;
	int _hovered = -1;
	bool _dragActive = false;
	bool _dragMoved = false;
	int _dragStartX = 0;
	int _dragStartScrollX = 0;
	bool _hoverLeft = false;
	bool _hoverRight = false;
};

// Floating "↑ New Event" / "↑ N New Events" pill pinned below filters when scrolled down
class NewEventsPillBar final : public Ui::RpWidget {
public:
	NewEventsPillBar(QWidget *parent, Fn<void()> onJumpTop)
	: RpWidget(parent)
	, _onJumpTop(std::move(onJumpTop)) {
		setMouseTracking(true);
		resize(width(), 34);
	}

	void setCount(int count) {
		if (_count != count) {
			_count = std::max(0, count);
			update();
		}
	}

protected:
	int resizeGetHeight(int) override {
		return 34;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		if (_count <= 0) {
			_pillRect = QRect();
			return;
		}
		const auto label = (_count == 1)
			? Tr(u"↑ New Event"_q, u"↑ حدث جديد"_q)
			: Tr(u"↑ %1 New Events"_q, u"↑ %1 أحداث جديدة"_q).arg(_count);
		p.setFont(st::semiboldFont);
		const auto w = std::min(std::max(110, st::semiboldFont->width(label) + 26), std::max(110, width() - 32));
		const auto h = 24;
		_pillRect = QRect((width() - w) / 2, (height() - h) / 2, w, h);

		const auto accent = QColor(0x3B, 0x82, 0xF6);
		p.setPen(Qt::NoPen);
		p.setBrush(_hovered ? accent.lighter(112) : accent);
		p.drawRoundedRect(_pillRect, 12, 12);

		p.setPen(Qt::white);
		p.drawText(
			_pillRect,
			Qt::AlignCenter,
			st::semiboldFont->elided(label, std::max(0, _pillRect.width() - 12)));

		p.fillRect(0, height() - st::lineWidth, width(), st::lineWidth, st::windowBgOver);
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto over = !_pillRect.isEmpty() && _pillRect.contains(e->pos());
		if (_hovered != over) {
			_hovered = over;
			setCursor(over ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *) override {
		if (_hovered) {
			_hovered = false;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton && !_pillRect.isEmpty() && _pillRect.contains(e->pos())) {
			auto cb = _onJumpTop;
			if (cb) cb();
		}
	}

private:
	Fn<void()> _onJumpTop;
	QRect _pillRect;
	int _count = 0;
	bool _hovered = false;
};

// Compact horizontal toolbar for quick action pills (Ignored, Watchlist, Export CSV/JSON)
class ActionPillRow final : public Ui::RpWidget {
public:
	struct Pill {
		QString label;
		QColor accent;
		bool filled = false;
		Fn<void()> onClick;
	};

	ActionPillRow(QWidget *parent, std::vector<Pill> pills)
	: RpWidget(parent)
	, _pills(std::move(pills)) {
		setMouseTracking(true);
		resize(width(), 34);
	}

	void setPills(std::vector<Pill> pills) {
		_pills = std::move(pills);
		_hovered = -1;
		update();
	}

protected:
	int resizeGetHeight(int) override {
		return 34;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		_rects.resize(_pills.size());
		p.setFont(st::dialogsDateFont);
		auto x = 16;
		const auto y = 5;
		const auto h = 23;
		const auto maxRight = width() - 16;
		for (auto i = 0; i < int(_pills.size()); ++i) {
			const auto &pill = _pills[i];
			const auto w = st::dialogsDateFont->width(pill.label) + 16;
			if (x + w > maxRight && i > 0) {
				_rects[i] = QRect();
				continue;
			}
			const auto r = QRect(x, y, std::min(w, std::max(0, maxRight - x)), h);
			_rects[i] = r;
			const auto hov = (i == _hovered);
			p.setPen(pill.filled
				? Qt::NoPen
				: QPen(QColor(pill.accent.red(), pill.accent.green(), pill.accent.blue(), 80), 1.0));
			p.setBrush((pill.filled || hov)
				? pill.accent
				: QColor(pill.accent.red(), pill.accent.green(), pill.accent.blue(), 26));
			p.drawRoundedRect(r, 8, 8);
			p.setPen((pill.filled || hov) ? Qt::white : pill.accent);
			p.drawText(r, Qt::AlignCenter, st::dialogsDateFont->elided(pill.label, std::max(0, r.width() - 8)));
			x += r.width() + 6;
		}
		p.fillRect(0, height() - st::lineWidth, width(), st::lineWidth, st::windowBgOver);
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		auto found = -1;
		for (auto i = 0; i < int(_rects.size()); ++i) {
			if (_rects[i].contains(e->pos())) {
				found = i;
				break;
			}
		}
		if (_hovered != found) {
			_hovered = found;
			setCursor(found >= 0 ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *) override {
		if (_hovered >= 0) {
			_hovered = -1;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) return;
		for (auto i = 0; i < int(_rects.size()); ++i) {
			if (_rects[i].contains(e->pos())) {
				// Copy callback before invocation so setPills()/box close cannot UAF closure!
				auto cb = _pills[i].onClick;
				if (cb) cb();
				return;
			}
		}
	}

private:
	std::vector<Pill> _pills;
	std::vector<QRect> _rects;
	int _hovered = -1;
};

// Contact Insights Card: 3 KPI tiles + 24-hour Activity Bar Chart (O(1) paint)
class ContactInsightsCard final : public Ui::RpWidget {
public:
	explicit ContactInsightsCard(QWidget *parent)
	: RpWidget(parent) {
		resize(width(), 156);
	}

	void setSummary(ContactInsightsSummary summary) {
		_summary = summary;
		_loaded = true;
		update();
	}

protected:
	int resizeGetHeight(int) override {
		return 156;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto card = rect().adjusted(16, 6, -16, -6);
		p.setPen(QPen(st::windowBgOver->c, 1.0));
		p.setBrush(st::windowBg);
		p.drawRoundedRect(card, 12, 12);

		// Header row
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(card.left() + 12, card.top() + 8, card.width() - 24, 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			Tr(u"Contact Insights (24h Pattern)"_q, u"إحصاءات جهة الاتصال (نمط 24 ساعة)"_q));

		// 3 KPI tiles
		const auto kpiY = card.top() + 30;
		const auto kpiGap = 6;
		const auto kpiW = std::max(60, (card.width() - 24 - kpiGap * 2) / 3);
		const auto kpiH = 38;

		struct KpiTile {
			QString label;
			QString value;
			QColor dot;
		};
		const auto avgStr = _summary.avgSessionSec > 0
			? FormatDurationReadable(_summary.avgSessionSec)
			: u"—"_q;
		const auto peakStr = (_summary.peakHour >= 0)
			? u"%1:00"_q.arg(_summary.peakHour, 2, 10, QChar('0'))
			: u"—"_q;
		const std::array<KpiTile, 3> tiles = {{
			{
				Tr(u"Online Today"_q, u"دخول اليوم"_q),
				_loaded ? QString::number(_summary.onlineCountToday) : u"..."_q,
				QColor(0x22, 0xC5, 0x5E),
			},
			{
				Tr(u"Avg Session"_q, u"متوسط الجلسة"_q),
				_loaded ? avgStr : u"..."_q,
				QColor(0x3B, 0x82, 0xF6),
			},
			{
				Tr(u"Peak Hour"_q, u"ساعة الذروة"_q),
				_loaded ? peakStr : u"..."_q,
				QColor(0x8B, 0x5C, 0xF6),
			},
		}};

		for (auto i = 0; i < 3; ++i) {
			const auto tx = card.left() + 12 + i * (kpiW + kpiGap);
			const auto r = QRect(tx, kpiY, kpiW, kpiH);
			p.setPen(QPen(st::windowBgOver->c, 1.0));
			p.setBrush(st::boxBg);
			p.drawRoundedRect(r, 8, 8);

			p.setPen(Qt::NoPen);
			p.setBrush(tiles[i].dot);
			p.drawEllipse(tx + 8, kpiY + 8, 6, 6);

			p.setFont(st::dialogsDateFont);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				QRect(tx + 18, kpiY + 3, std::max(0, kpiW - 22), 14),
				Qt::AlignVCenter | Qt::AlignLeft,
				st::dialogsDateFont->elided(tiles[i].label, std::max(0, kpiW - 22)));

			p.setFont(st::semiboldFont);
			p.setPen(st::windowFg);
			p.drawText(
				QRect(tx + 8, kpiY + 18, std::max(0, kpiW - 14), 16),
				Qt::AlignVCenter | Qt::AlignLeft,
				st::semiboldFont->elided(tiles[i].value, std::max(0, kpiW - 14)));
		}

		// 24-hour Activity Bar Chart
		const auto chartLeft = card.left() + 12;
		const auto chartRight = card.right() - 12;
		const auto chartTop = kpiY + kpiH + 10;
		const auto chartBottom = card.bottom() - 18;
		const auto chartW = std::max(24, chartRight - chartLeft);
		const auto chartH = std::max(14, chartBottom - chartTop);

		p.fillRect(chartLeft, chartBottom, chartW, 1, st::windowBgOver);

		auto maxCnt = 1;
		for (const auto c : _summary.hourlyCounts) {
			maxCnt = std::max(maxCnt, c);
		}
		const auto slotW = static_cast<double>(chartW) / 24.0;
		const auto barW = std::max(3.0, slotW - 3.0);
		for (auto h = 0; h < 24; ++h) {
			const auto cnt = _summary.hourlyCounts[static_cast<std::size_t>(h)];
			const auto bx = chartLeft + h * slotW + (slotW - barW) * 0.5;
			const auto bh = (cnt > 0)
				? std::max(4.0, (static_cast<double>(cnt) / static_cast<double>(maxCnt)) * chartH)
				: 2.0;
			const auto barRect = QRectF(bx, chartBottom - bh, barW, bh);
			const auto isPeak = (cnt > 0 && h == _summary.peakHour);
			const QColor col = (cnt <= 0)
				? QColor(st::windowSubTextFg->c.red(), st::windowSubTextFg->c.green(), st::windowSubTextFg->c.blue(), 42)
				: isPeak
				? QColor(0x22, 0xC5, 0x5E)
				: QColor(0x3B, 0x82, 0xF6, 200);
			p.setPen(Qt::NoPen);
			p.setBrush(col);
			p.drawRoundedRect(barRect, 2.0, 2.0);
		}

		// Hour tick markers
		p.setFont(st::dialogsDateFont);
		p.setPen(st::windowSubTextFg);
		const std::array<int, 5> ticks = { 0, 6, 12, 18, 23 };
		for (const auto h : ticks) {
			const auto tx = chartLeft + int(h * slotW);
			const auto lbl = u"%1h"_q.arg(h, 2, 10, QChar('0'));
			const auto w = st::dialogsDateFont->width(lbl);
			const auto drawX = std::clamp(tx - w / 2, chartLeft, std::max(chartLeft, chartRight - w));
			p.drawText(QRect(drawX, chartBottom + 2, w + 2, 14), Qt::AlignCenter, lbl);
		}
	}

private:
	ContactInsightsSummary _summary;
	bool _loaded = false;
};

// Live Ring Preview Bar inside Unified Tools Settings (5 mini avatars colored dynamically)
class LiveRingPreviewBar final : public Ui::RpWidget {
public:
	explicit LiveRingPreviewBar(QWidget *parent)
	: RpWidget(parent) {
		resize(width(), 96);
	}

	void setSettings(const UnifiedSettings::VisualAndHubSettings &vh) {
		_vh = vh;
		update();
	}

protected:
	int resizeGetHeight(int) override {
		return 96;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto card = rect().adjusted(16, 6, -16, -6);
		p.setPen(QPen(st::windowBgOver->c, 1.0));
		p.setBrush(st::windowBg);
		p.drawRoundedRect(card, 12, 12);

		Ayu::AvatarRecencyRing::RingConfig cfg;
		cfg.enabled = _vh.avatarRecencyRingEnabled;
		cfg.showForHiddenStatus = _vh.avatarRecencyRingShowHidden;
		cfg.smoothGradient = _vh.avatarRecencyRingSmoothGradient;
		cfg.veryRecentMaxSec = static_cast<int64_t>(_vh.ringVeryRecentMin) * 60;
		cfg.shortOfflineMaxSec = static_cast<int64_t>(_vh.ringShortOfflineMin) * 60;
		cfg.mediumOfflineMaxSec = static_cast<int64_t>(_vh.ringMediumOfflineHours) * 3600;
		cfg.veryLongOfflineSec = static_cast<int64_t>(_vh.ringVeryLongDays) * 86400;

		const int64_t nowSec = 10'000'000;
		struct Sample {
			QString initial;
			QString label;
			bool online = false;
			int64_t elapsedSec = 0;
		};
		const std::array<Sample, 5> samples = {{
			{ u"O"_q, Tr(u"Online"_q, u"متصل"_q), true, 0 },
			{
				u"R"_q,
				u"<%1"_q.arg(FormatThresholdMinutes(_vh.ringVeryRecentMin)),
				false,
				std::max<int64_t>(30, cfg.veryRecentMaxSec / 2),
			},
			{
				u"S"_q,
				u"<%1"_q.arg(FormatThresholdMinutes(_vh.ringShortOfflineMin)),
				false,
				cfg.veryRecentMaxSec + std::max<int64_t>(60, (cfg.shortOfflineMaxSec - cfg.veryRecentMaxSec) / 2),
			},
			{
				u"M"_q,
				u"<%1h"_q.arg(_vh.ringMediumOfflineHours),
				false,
				cfg.shortOfflineMaxSec + std::max<int64_t>(60, (cfg.mediumOfflineMaxSec - cfg.shortOfflineMaxSec) / 2),
			},
			{
				u"L"_q,
				u">%1d"_q.arg(_vh.ringVeryLongDays),
				false,
				cfg.veryLongOfflineSec + 86400,
			},
		}};

		const auto slotW = card.width() / 5;
		const auto avSize = 34;
		for (auto i = 0; i < 5; ++i) {
			const auto cx = card.left() + i * slotW + slotW / 2;
			const auto avRect = QRectF(cx - avSize / 2.0, card.top() + 14.0, avSize, avSize);

			Ayu::AvatarRecencyRing::RingInput in;
			in.isUser = true;
			in.isOnline = samples[i].online;
			in.nowSec = nowSec;
			in.wasOnlineSec = nowSec - samples[i].elapsedSec;
			const auto state = Ayu::AvatarRecencyRing::ComputeRingState(in, cfg);

			// Mini avatar circle
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowBgOver);
			p.drawEllipse(avRect);
			p.setFont(st::semiboldFont);
			p.setPen(st::windowFg);
			p.drawText(avRect, Qt::AlignCenter, samples[i].initial);

			if (state.visible) {
				const auto col = QColor::fromRgba(static_cast<QRgb>(state.argbColor));
				p.setPen(QPen(col, 2.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
				p.setBrush(Qt::NoBrush);
				p.drawEllipse(avRect.adjusted(-2.5, -2.5, 2.5, 2.5));
			}

			p.setFont(st::dialogsDateFont);
			p.setPen(state.visible ? st::windowFg->c : st::windowSubTextFg->c);
			const auto lblRect = QRect(card.left() + i * slotW + 2, card.top() + 56, std::max(0, slotW - 4), 18);
			p.drawText(
				lblRect,
				Qt::AlignCenter,
				st::dialogsDateFont->elided(samples[i].label, std::max(0, slotW - 4)));
		}
	}

private:
	UnifiedSettings::VisualAndHubSettings _vh;
};

class TimelineEventRow final : public Ui::RpWidget {
public:
	TimelineEventRow(
		QWidget *parent,
		const ContactActivityRecord &rec,
		const QString &displayName,
		const QString &accountName,
		QColor accountColor,
		bool isOnlineNow,
		bool isWatchlisted,
		bool multiAccount,
		Fn<void()> onClick,
		Fn<void()> onToggleWatchlist = nullptr,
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
	, _isWatchlisted(isWatchlisted)
	, _multiAccount(multiAccount)
	, _onClick(std::move(onClick))
	, _onToggleWatchlist(std::move(onToggleWatchlist))
	, _onIgnore(std::move(onIgnore)) {
		setCursor(style::cur_pointer);
		setMouseTracking(true);
		resize(width(), 62);
	}

protected:
	int resizeGetHeight(int) override {
		return 62;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), _hovered ? st::windowBgOver : st::windowBg);

		p.fillRect(0, 6, 3, height() - 12, _eventColor);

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
			_ignoreRect = QRect(descRight - igW, 33, igW, 18);
			const auto red = QColor(0xEF, 0x44, 0x44);
			p.setPen(Qt::NoPen);
			p.setBrush(_hoverIgnore
				? red
				: QColor(red.red(), red.green(), red.blue(), _hovered ? 38 : 22));
			p.drawRoundedRect(_ignoreRect, 5, 5);
			p.setPen(_hoverIgnore ? Qt::white : red);
			p.drawText(_ignoreRect, Qt::AlignCenter, igLbl);
			descRight = _ignoreRect.left() - 5;
		} else {
			_ignoreRect = QRect();
		}

		if (_onToggleWatchlist) {
			const auto starLbl = _isWatchlisted ? u"★"_q : u"☆"_q;
			const auto starW = 22;
			_watchRect = QRect(descRight - starW, 33, starW, 18);
			const auto gold = QColor(0xF5, 0x9E, 0x0B);
			p.setPen(Qt::NoPen);
			p.setBrush((_isWatchlisted || _hoverWatch)
				? QColor(gold.red(), gold.green(), gold.blue(), _hoverWatch ? 210 : 42)
				: QColor(gold.red(), gold.green(), gold.blue(), _hovered ? 26 : 14));
			p.drawRoundedRect(_watchRect, 5, 5);
			p.setPen(_hoverWatch ? Qt::white : (_isWatchlisted ? gold : st::windowSubTextFg->c));
			p.drawText(_watchRect, Qt::AlignCenter, starLbl);
			descRight = _watchRect.left() - 6;
		} else {
			_watchRect = QRect();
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
		const auto overWatch = _onToggleWatchlist && _watchRect.contains(e->pos());
		if (_hoverIgnore != overIg || _hoverWatch != overWatch) {
			_hoverIgnore = overIg;
			_hoverWatch = overWatch;
			if (overIg) {
				setToolTip(Tr(
					u"Ignore this contact (stop tracking & hide from timeline)"_q,
					u"تجاهل جهة الاتصال هذه (إيقاف التتبع وإخفاء نشاطها)"_q));
			} else if (overWatch) {
				setToolTip(_isWatchlisted
					? Tr(u"In Watchlist (Live online/typing alerts ON) — click to remove"_q,
						 u"في قائمة المراقبة (إشعارات الدخول والكتابة مفعّلة) — انقر للإزالة"_q)
					: Tr(u"Add to Watchlist for instant live alerts"_q,
						 u"إضافة إلى قائمة المراقبة لتلقي إشعار دخول فوري"_q));
			} else {
				setToolTip(QString());
			}
			update();
		}
	}

	void leaveEventHook(QEvent *) override {
		_hovered = false;
		_hoverIgnore = false;
		_hoverWatch = false;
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
		if (_onToggleWatchlist && _watchRect.contains(e->pos())) {
			_onToggleWatchlist();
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
	bool _isWatchlisted = false;
	bool _multiAccount = false;
	bool _hovered = false;
	bool _hoverIgnore = false;
	bool _hoverWatch = false;
	QRect _ignoreRect;
	QRect _watchRect;
	Fn<void()> _onClick;
	Fn<void()> _onToggleWatchlist;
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
	int resizeGetHeight(int) override {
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
		const auto resetScrollPending = std::make_shared<bool>(false);
		const auto rebuildFn = std::make_shared<Fn<void(bool)>>();
		const auto weakRebuild = std::weak_ptr<Fn<void(bool)>>(rebuildFn);
		box->lifetime().add([rebuildFn] { *rebuildFn = nullptr; });

		const auto scheduleRebuild = [=](bool resetScroll = false) {
			if (!weakBox) return;
			if (resetScroll) {
				*resetScrollPending = true;
			}
			if (*rebuildPending) return;
			*rebuildPending = true;
			crl::on_main(weakBox.data(), [=] {
				if (!weakBox) return;
				*rebuildPending = false;
				const auto doReset = *resetScrollPending;
				*resetScrollPending = false;
				if (const auto fn = weakRebuild.lock(); fn && *fn) {
					(*fn)(doReset);
				}
			});
		};

		*rebuildFn = [=](bool resetScroll) {
			if (!weakBox || !weakList || !weakSearch) return;
			const auto savedY = resetScroll ? 0 : std::max(0, weakBox->scrollTop());
			const auto wrap = weakList.data();
			wrap->clear();

			const auto qRaw = weakSearch->getLastText().trimmed();
			const auto q = qRaw.toLower();
			const auto actCfg = UnifiedSettings::Store::Instance().activityLog();
			const auto &excluded = actCfg.excludedUsers;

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
							ContactsActivityTracker::Instance().flushNow();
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

			wrap->add(
				object_ptr<Ui::FlatLabel>(
					wrap,
					Tr(u"Select Contacts to Ignore (All Accounts)"_q,
					   u"اختر جهات اتصال لتجاهل نشاطها (جميع الحسابات)"_q),
					st::defaultSubsectionTitle),
				QMargins(16, 10, 16, 6));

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
			if (resetScroll) {
				weakBox->scrollToY(0);
			} else {
				Ayu::UnifiedUi::RestoreBoxScroll(weakBox, savedY);
			}
		};

		searchField->changes(
		) | rpl::on_next([=] {
			scheduleRebuild(true);
		}, box->lifetime());

		UnifiedSettings::Store::Instance().changes(
		) | rpl::on_next([=] {
			scheduleRebuild(false);
		}, box->lifetime());

		(*rebuildFn)(true);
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
		box->setWidth(520);

		struct State {
			ActivityQueryFilter filter;
			std::vector<ContactActivityRecord> loaded;
			int lastLoadedCount = 0;
			bool hasMore = false;
			uint64 queryGen = 0;
			bool controlsPending = false;
			bool multiAccount = false;
			bool exportInProgress = false;
			int pendingRestoreScrollY = -1;
			crl::time lastManualRefreshMs = 0;
			TimelineLiveBufferCore liveBuffer;
			IgnoreUndoCore undoCore;
			base::weak_ptr<Ui::Toast::Instance> activeUndoToast;
			QPointer<Ui::SlideWrap<NewEventsPillBar>> newPillWrap;
			QPointer<NewEventsPillBar> newPillBar;
		};
		const auto st = std::make_shared<State>();
		st->filter.targetUserId = filterTargetUserId;

		const auto matchesActiveFilter = [=](const ContactActivityRecord &r) -> bool {
			const auto &f = st->filter;
			if (f.accountId > 0 && r.accountId != f.accountId) {
				return false;
			}
			if (f.targetUserId > 0 && r.targetUserId != f.targetUserId) {
				return false;
			}
			if (f.targetUserId == 0) {
				const auto &ex = UnifiedSettings::Store::Instance().activityLog().excludedUsers;
				if (ex.find(r.targetUserId) != ex.end()) {
					return false;
				}
			}
			const auto et = static_cast<int>(r.type);
			switch (f.category) {
			case FilterCategory::OnlineOffline:
				if (et != 0 && et != 1) return false;
				break;
			case FilterCategory::Typing:
				if (et != 2 && et != 3) return false;
				break;
			case FilterCategory::Profile:
				if (et != 4 && et != 5 && et != 6) return false;
				break;
			case FilterCategory::Groups:
				if (et != 3 && et != 7 && et != 8) return false;
				break;
			case FilterCategory::All:
			default:
				break;
			}
			const auto needle = f.searchText.trimmed().toLower();
			if (!needle.isEmpty()) {
				const auto matchStr = [&](const std::string &s) {
					return QString::fromStdString(s).toLower().contains(needle);
				};
				if (!matchStr(r.chatTitle)
					&& !matchStr(r.oldValue)
					&& !matchStr(r.newValue)
					&& !QString::number(r.targetUserId).contains(needle)) {
					return false;
				}
			}
			return true;
		};

		std::vector<AccountChipStrip::Item> accItems;
		accItems.push_back(AccountChipStrip::Item{
			.accountId = 0,
			.label = Tr(u"All Accounts"_q, u"كل الحسابات"_q),
			.accent = st::windowBgActive->c,
		});
		if (Core::IsAppLaunched() && Core::App().domain().started()) {
			auto &hub = Ayu::UnifiedHub::Manager::Instance();
			for (const auto &acc : Core::App().domain().orderedAccounts()) {
				if (const auto s = acc->maybeSession()) {
					const auto aid = s->userId().bare;
					accItems.push_back(AccountChipStrip::Item{
						.accountId = aid,
						.label = hub.accountDisplayName(static_cast<ID>(aid)),
						.accent = hub.accountAccentColor(static_cast<ID>(aid)),
					});
				}
			}
		}
		st->multiAccount = (accItems.size() > 2);

		const auto weakBox = QPointer<Ui::GenericBox>(box.get());
		const auto loadPageFn = std::make_shared<Fn<void(bool, bool)>>();
		const auto renderTimelineFn = std::make_shared<Fn<void()>>();
		const auto updateActionsFn = std::make_shared<Fn<void()>>();
		const auto weakLoadPage = std::weak_ptr<Fn<void(bool, bool)>>(loadPageFn);
		const auto weakRenderTimeline = std::weak_ptr<Fn<void()>>(renderTimelineFn);
		const auto weakUpdateActions = std::weak_ptr<Fn<void()>>(updateActionsFn);
		box->lifetime().add([loadPageFn, renderTimelineFn, updateActionsFn] {
			*loadPageFn = nullptr;
			*renderTimelineFn = nullptr;
			*updateActionsFn = nullptr;
		});

		const auto runExport = [=](bool asJson) {
			if (st->exportInProgress) return;
			st->exportInProgress = true;
			const auto filterSnapshot = st->filter;
			crl::on_main([st, weakCtrl, filterTargetUserId, filterSnapshot, asJson] {
				if (!Core::IsAppLaunched()) {
					st->exportInProgress = false;
					return;
				}
				const auto parent = Core::App().getFileDialogParent();
				const auto dateStamp = QDate::currentDate().toString(u"yyyyMMdd"_q);
				const auto defName = asJson
					? u"ayu_activity_%1.json"_q.arg(dateStamp)
					: u"ayu_activity_%1.csv"_q.arg(dateStamp);
				const auto filterSpec = asJson
					? u"JSON (*.json)"_q
					: u"CSV (*.csv)"_q;
				const auto filePath = QFileDialog::getSaveFileName(
					parent,
					asJson
						? Tr(u"Export Activity Log as JSON"_q, u"تصدير سجل النشاط كملف JSON"_q)
						: Tr(u"Export Activity Log as CSV"_q, u"تصدير سجل النشاط كملف CSV"_q),
					defName,
					filterSpec);
				st->exportInProgress = false;
				if (!Core::IsAppLaunched() || filePath.trimmed().isEmpty()) {
					return;
				}
				ContactsActivityTracker::Instance().flushNow();
				auto exportFilter = filterSnapshot;
				if (filterTargetUserId == 0) {
					exportFilter.excludedUsers = UnifiedSettings::Store::Instance().activityLog().excludedUsers;
				} else {
					exportFilter.excludedUsers.clear();
				}
				ActivityLogStore::Instance().exportFilteredEvents(
					std::move(exportFilter),
					filePath,
					asJson,
					[weakCtrl, filePath](ExportResult res) {
						if (const auto c = weakCtrl.get()) {
							if (res.ok) {
								c->showToast(Tr(
									u"Exported %1 event(s) to %2"_q,
									u"تم تصدير %1 حدثاً بنجاح إلى %2"_q)
										.arg(res.exportedRows)
										.arg(filePath));
							} else {
								c->showToast(Tr(
									u"Export failed: %1"_q,
									u"فشل التصدير: %1"_q).arg(res.error));
							}
						}
					});
			});
		};

		// Pinned Top Chrome: Search + Segmented Category Tabs + Scrollable Account Strip + Action Strip + Floating "↑ New Event" Pill
		auto pinnedTop = object_ptr<Ui::VerticalLayout>(box);
		const auto searchField = pinnedTop->add(
			object_ptr<Ui::InputField>(
				pinnedTop,
				st::defaultInputField,
				rpl::single(Tr(
					u"Search by group, @username, or ID..."_q,
					u"بحث باسم المجموعة أو المعرّف أو ID..."_q)),
				QString()),
			QMargins(16, 6, 16, 4));
		const auto weakSearch = QPointer<Ui::InputField>(searchField);

		pinnedTop->add(object_ptr<SegmentedTabBar>(
			pinnedTop,
			std::vector<QString>{
				Tr(u"All"_q, u"الكل"_q),
				Tr(u"Online"_q, u"أونلاين"_q),
				Tr(u"Typing"_q, u"كتابة"_q),
				Tr(u"Profile"_q, u"بروفايل"_q),
				Tr(u"Groups"_q, u"مجموعات"_q),
			},
			[=](int idx) {
				st->filter.category = static_cast<FilterCategory>(std::clamp(idx, 0, 4));
				st->liveBuffer.reset();
				if (st->newPillBar) st->newPillBar->setCount(0);
				if (st->newPillWrap) st->newPillWrap->toggle(false, anim::type::instant);
				if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true, false);
			}));

		if (st->multiAccount) {
			pinnedTop->add(object_ptr<AccountChipStrip>(
				pinnedTop,
				std::move(accItems),
				[=](uint64_t accId) {
					st->filter.accountId = accId;
					st->liveBuffer.reset();
					if (st->newPillBar) st->newPillBar->setCount(0);
					if (st->newPillWrap) st->newPillWrap->toggle(false, anim::type::instant);
					if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true, false);
				}));
		}

		const auto actionRow = pinnedTop->add(object_ptr<ActionPillRow>(
			pinnedTop,
			std::vector<ActionPillRow::Pill>{}));
		const auto weakActionRow = QPointer<ActionPillRow>(actionRow);

		const auto newPillWrapRaw = pinnedTop->add(
			object_ptr<Ui::SlideWrap<NewEventsPillBar>>(
				pinnedTop,
				object_ptr<NewEventsPillBar>(pinnedTop, [=] {
					(void)st->liveBuffer.consumePending();
					if (st->newPillBar) st->newPillBar->setCount(0);
					if (st->newPillWrap) st->newPillWrap->toggle(false, anim::type::normal);
					if (weakBox) weakBox->scrollToY(0);
					if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true, false);
				})));
		newPillWrapRaw->toggle(false, anim::type::instant);
		st->newPillWrap = QPointer<Ui::SlideWrap<NewEventsPillBar>>(newPillWrapRaw);
		st->newPillBar = QPointer<NewEventsPillBar>(newPillWrapRaw->entity());

		box->setPinnedToTopContent(std::move(pinnedTop));

		// Shared Ignore-with-4s-Undo-Toast helper (keeps exact scrollTop, zero jump!)
		const auto ignoreContactWithUndo = [=](uint64_t uidToIgnore, QString nameDisplay) {
			if (!uidToIgnore) return;
			if (const auto prevToast = st->activeUndoToast.get()) {
				prevToast->hideAnimated();
			}
			const auto nowMs = QDateTime::currentMSecsSinceEpoch();
			const auto token = st->undoCore.beginIgnore(
				uidToIgnore,
				nameDisplay.toStdString(),
				nowMs);
			auto s = UnifiedSettings::Store::Instance().activityLog();
			s.excludedUsers.insert(uidToIgnore);
			UnifiedSettings::Store::Instance().setActivityLog(s);

			TextWithEntities toastText;
			toastText.append(Tr(
				u"Ignored %1 — "_q,
				u"تم تجاهل %1 — "_q).arg(IsolateBidi(nameDisplay)));
			toastText.append(Ui::Text::Link(
				Tr(u"Undo"_q, u"تراجع"_q),
				u"internal:undo_ignore"_q));

			Ui::Toast::Config toastCfg;
			toastCfg.text = std::move(toastText);
			toastCfg.duration = IgnoreUndoCore::kUndoDurationMs;
			toastCfg.acceptinput = true;
			toastCfg.filter = [st, weakBox, weakCtrl, token, nameDisplay](
					const ClickHandlerPtr &,
					Qt::MouseButton button) {
				if (button != Qt::LeftButton) {
					return true;
				}
				if (const auto activeToast = st->activeUndoToast.get()) {
					activeToast->hideAnimated();
				}
				const auto restoredUid = st->undoCore.tryUndo(
					token,
					QDateTime::currentMSecsSinceEpoch());
				if (restoredUid.has_value()) {
					auto next = UnifiedSettings::Store::Instance().activityLog();
					next.excludedUsers.erase(*restoredUid);
					UnifiedSettings::Store::Instance().setActivityLog(next);
					const auto doneMsg = Tr(
						u"Restored %1 to Activity Timeline"_q,
						u"تم التراجع وإعادة %1 إلى سجل النشاط"_q).arg(IsolateBidi(nameDisplay));
					if (weakBox) {
						weakBox->showToast(doneMsg);
					} else if (const auto c = weakCtrl.get()) {
						c->showToast(doneMsg);
					}
				}
				return false;
			};
			if (weakBox) {
				st->activeUndoToast = weakBox->showToast(std::move(toastCfg));
			} else if (const auto c = weakCtrl.get()) {
				st->activeUndoToast = c->showToast(std::move(toastCfg));
			}
		};

		// Contact Insights Card at top of scroll area when viewing a specific contact
		QPointer<ContactInsightsCard> weakInsights;
		const auto refreshInsights = [=] {
			if (!filterTargetUserId || !weakInsights) return;
			ActivityLogStore::Instance().queryContactInsights(
				filterTargetUserId,
				[weakBox, weakInsights](ContactInsightsSummary summary) {
					if (!weakBox || !weakInsights) return;
					weakInsights->setSummary(summary);
				});
		};
		if (filterTargetUserId > 0) {
			const auto card = box->verticalLayout()->add(
				object_ptr<ContactInsightsCard>(box));
			weakInsights = QPointer<ContactInsightsCard>(card);
			refreshInsights();
		}

		const auto timelineWrap = box->verticalLayout()->add(
			object_ptr<Ui::VerticalLayout>(box));

		*updateActionsFn = [=] {
			if (!weakBox || !weakActionRow) return;
			const auto actCfg = UnifiedSettings::Store::Instance().activityLog();
			std::vector<ActionPillRow::Pill> pills;
			if (filterTargetUserId > 0) {
				const auto isWatched = (actCfg.watchlistUsers.find(filterTargetUserId) != actCfg.watchlistUsers.end());
				pills.push_back(ActionPillRow::Pill{
					.label = isWatched
						? Tr(u"★ Watchlisted"_q, u"★ مُراقب"_q)
						: Tr(u"☆ Watchlist"_q, u"☆ مراقبة فورية"_q),
					.accent = QColor(0xF5, 0x9E, 0x0B),
					.filled = isWatched,
					.onClick = [=] {
						auto s = UnifiedSettings::Store::Instance().activityLog();
						if (isWatched) {
							s.watchlistUsers.erase(filterTargetUserId);
						} else {
							s.watchlistUsers.insert(filterTargetUserId);
						}
						UnifiedSettings::Store::Instance().setActivityLog(s);
						if (const auto c = weakCtrl.get()) {
							c->showToast(isWatched
								? Tr(u"Removed from Watchlist"_q, u"تمت الإزالة من قائمة المراقبة"_q)
								: Tr(u"Added to Watchlist — Live alerts enabled"_q, u"تمت الإضافة للمراقبة — إشعارات الدخول مفعّلة"_q));
						}
					},
				});

				const auto isIgnored = (actCfg.excludedUsers.find(filterTargetUserId) != actCfg.excludedUsers.end());
				pills.push_back(ActionPillRow::Pill{
					.label = isIgnored
						? Tr(u"Unignore"_q, u"إلغاء التجاهل"_q)
						: Tr(u"Ignore"_q, u"تجاهل"_q),
					.accent = isIgnored ? QColor(0x22, 0xC5, 0x5E) : QColor(0xEF, 0x44, 0x44),
					.filled = isIgnored,
					.onClick = [=] {
						if (isIgnored) {
							auto s = UnifiedSettings::Store::Instance().activityLog();
							s.excludedUsers.erase(filterTargetUserId);
							UnifiedSettings::Store::Instance().setActivityLog(s);
							if (weakBox) {
								weakBox->showToast(Tr(
									u"Resumed tracking this contact"_q,
									u"تم استئناف تتبع جهة الاتصال"_q));
							} else if (const auto c = weakCtrl.get()) {
								c->showToast(Tr(
									u"Resumed tracking this contact"_q,
									u"تم استئناف تتبع جهة الاتصال"_q));
							}
						} else {
							const auto u = FindUserAcrossAccounts(filterTargetUserId);
							const auto nm = u ? u->name() : u"User #%1"_q.arg(filterTargetUserId);
							ignoreContactWithUndo(filterTargetUserId, nm);
						}
					},
				});
			} else {
				const auto ignoredCnt = int(actCfg.excludedUsers.size());
				pills.push_back(ActionPillRow::Pill{
					.label = Tr(u"Ignored (%1)"_q, u"المُتجاهلون (%1)"_q).arg(ignoredCnt),
					.accent = QColor(0xEF, 0x44, 0x44),
					.filled = false,
					.onClick = [=] {
						if (const auto c = weakCtrl.get()) {
							ShowIgnoredContactsBox(c);
						}
					},
				});
			}

			pills.push_back(ActionPillRow::Pill{
				.label = Tr(u"Export CSV"_q, u"تصدير CSV"_q),
				.accent = QColor(0x3B, 0x82, 0xF6),
				.filled = false,
				.onClick = [=] { runExport(false); },
			});
			pills.push_back(ActionPillRow::Pill{
				.label = Tr(u"Export JSON"_q, u"تصدير JSON"_q),
				.accent = QColor(0x8B, 0x5C, 0xF6),
				.filled = false,
				.onClick = [=] { runExport(true); },
			});
			weakActionRow->setPills(std::move(pills));
		};

		*renderTimelineFn = [=] {
			if (!weakBox) return;
			const auto restoreY = (st->pendingRestoreScrollY >= 0)
				? st->pendingRestoreScrollY
				: std::max(0, weakBox->scrollTop());
			const auto shouldScrollToZero = (st->pendingRestoreScrollY == 0);
			st->pendingRestoreScrollY = -1;

			timelineWrap->clear();
			const auto nowSec = base::unixtime::now();
			auto &hub = Ayu::UnifiedHub::Manager::Instance();
			const auto actCfg = UnifiedSettings::Store::Instance().activityLog();

			if (st->loaded.empty()) {
				timelineWrap->add(
					object_ptr<Ui::FlatLabel>(
						timelineWrap,
						Tr(
							u"No activity events recorded for this filter yet. Events (Online/Offline, Typing, Name/Photo changes, Shared Group messages) are logged passively in real time across all accounts."_q,
							u"لا توجد أحداث مسجّلة لهذا الفلتر بعد. يتم رصد الأحداث (أونلاين/أوفلاين، الكتابة، تغييرات الاسم/الصورة، ورسائل المجموعات المشتركة) لحظياً وبشكل سلبي عبر جميع الحسابات."_q),
						st::boxLabel),
					QMargins(16, 14, 16, 14));
				timelineWrap->resizeToWidth(weakBox->width());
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
				const auto isWatched = (actCfg.watchlistUsers.find(targetUidCopy) != actCfg.watchlistUsers.end());

				Fn<void()> onWatchCb;
				if (targetUidCopy > 0) {
					onWatchCb = [=] {
						auto s = UnifiedSettings::Store::Instance().activityLog();
						const auto nowIn = (s.watchlistUsers.find(targetUidCopy) == s.watchlistUsers.end());
						if (nowIn) {
							s.watchlistUsers.insert(targetUidCopy);
						} else {
							s.watchlistUsers.erase(targetUidCopy);
						}
						UnifiedSettings::Store::Instance().setActivityLog(s);
						if (const auto c = weakCtrl.get()) {
							c->showToast(nowIn
								? Tr(u"★ Added %1 to Watchlist (Live alerts ON)"_q,
									 u"★ تمت إضافة %1 للمراقبة الفورية"_q).arg(IsolateBidi(dispNameShort))
								: Tr(u"Removed %1 from Watchlist"_q,
									 u"تمت إزالة %1 من المراقبة الفورية"_q).arg(IsolateBidi(dispNameShort)));
						}
					};
				}

				Fn<void()> onIgnoreCb;
				if (filterTargetUserId == 0 && targetUidCopy > 0) {
					onIgnoreCb = [=] {
						ignoreContactWithUndo(targetUidCopy, dispNameShort);
					};
				}

				const auto recCopy = rec;
				timelineWrap->add(object_ptr<TimelineEventRow>(
					timelineWrap,
					rec,
					dispName,
					accName,
					accColor,
					onlineNow,
					isWatched,
					st->multiAccount,
					[=] {
						const auto c = weakCtrl.get();
						const auto win = c ? &c->window() : nullptr;
						if (weakBox) weakBox->closeBox();
						if (win) {
							NavigateToEvent(win, recCopy);
						}
					},
					std::move(onWatchCb),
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
							if (const auto f = weakLoadPage.lock(); f && *f) (*f)(false, true);
						}
					});
				});
			}

			timelineWrap->resizeToWidth(weakBox->width());
			if (shouldScrollToZero) {
				weakBox->scrollToY(0);
			} else if (restoreY > 0) {
				Ayu::UnifiedUi::RestoreBoxScroll(weakBox, restoreY);
			}
		};

		*loadPageFn = [=](bool reset, bool preserveScroll) {
			if (!weakBox) return;
			auto fetchLimit = kPageSize;
			if (reset) {
				if (preserveScroll) {
					if (!st->loaded.empty()) {
						st->lastLoadedCount = int(st->loaded.size());
					}
					st->pendingRestoreScrollY = std::max(0, weakBox->scrollTop());
					fetchLimit = std::clamp(
						std::max({ kPageSize, int(st->loaded.size()), st->lastLoadedCount }),
						kPageSize,
						200);
				} else {
					st->pendingRestoreScrollY = 0;
					st->lastLoadedCount = 0;
				}
				st->loaded.clear();
			} else {
				st->pendingRestoreScrollY = std::max(0, weakBox->scrollTop());
			}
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
				fetchLimit,
				[=](std::vector<ContactActivityRecord> page) {
					if (!weakBox || st->queryGen != gen) {
						return;
					}
					st->hasMore = (int(page.size()) == fetchLimit);
					for (auto &r : page) {
						st->loaded.push_back(std::move(r));
					}
					st->lastLoadedCount = int(st->loaded.size());
					if (const auto f = weakRenderTimeline.lock(); f && *f) (*f)();
				});
		};

		// Automatically dismiss the floating "↑ New Events" pill and load buffered events
		// if the user manually scrolls back to the top of the timeline.
		box->setInitScrollCallback([=] {
			if (!weakBox) return;
			weakBox->scrolls(
			) | rpl::on_next([=] {
				if (!weakBox) return;
				if (!TimelineLiveBufferCore::IsScrolledDown(weakBox->scrollTop())
					&& st->liveBuffer.shouldShowPill()) {
					(void)st->liveBuffer.consumePending();
					if (st->newPillBar) st->newPillBar->setCount(0);
					if (st->newPillWrap) st->newPillWrap->toggle(false, anim::type::normal);
					if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true, true);
				}
			}, weakBox->lifetime());
		});

		UnifiedSettings::Store::Instance().changes(
		) | rpl::on_next([=] {
			if (!st->controlsPending) {
				st->controlsPending = true;
				crl::on_main(weakBox.data(), [=] {
					if (!weakBox) return;
					st->controlsPending = false;
					if (const auto u = weakUpdateActions.lock(); u && *u) (*u)();
					// Always preserve exact scrollTop on settings/ignore/undo updates!
					if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true, true);
				});
			}
		}, box->lifetime());

		searchField->submits(
		) | rpl::on_next([=] {
			if (!weakSearch) return;
			st->filter.searchText = weakSearch->getLastText().trimmed();
			st->liveBuffer.reset();
			if (st->newPillBar) st->newPillBar->setCount(0);
			if (st->newPillWrap) st->newPillWrap->toggle(false, anim::type::instant);
			if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true, false);
		}, box->lifetime());

		// Smart filtered live arrival handling: never jump scroll when user is scrolled down!
		ContactsActivityTracker::Instance().eventsFlushedBatch(
		) | rpl::on_next([=](const std::vector<ContactActivityRecord> &batch) {
			if (!weakBox) return;
			if (st->lastManualRefreshMs > 0
				&& (crl::now() - st->lastManualRefreshMs) < 150) {
				return;
			}
			auto matchedCount = 0;
			auto targetInsightsTouched = false;
			for (const auto &ev : batch) {
				if (filterTargetUserId > 0 && ev.targetUserId == filterTargetUserId) {
					targetInsightsTouched = true;
				}
				if (matchesActiveFilter(ev)) {
					++matchedCount;
				}
			}
			if (targetInsightsTouched) {
				refreshInsights();
			}
			if (matchedCount <= 0) {
				return;
			}
			const auto decision = st->liveBuffer.onNewEventsArrived(
				weakBox->scrollTop(),
				matchedCount);
			if (decision == LiveArrivalDecision::RefreshQuietlyAtTop) {
				if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true, true);
			} else if (decision == LiveArrivalDecision::BufferAndShowPill) {
				if (st->newPillBar) st->newPillBar->setCount(st->liveBuffer.pendingCount());
				if (st->newPillWrap) st->newPillWrap->toggle(true, anim::type::normal);
			}
		}, box->lifetime());

		(*updateActionsFn)();
		(*loadPageFn)(true, false);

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
				st->lastManualRefreshMs = crl::now();
				ContactsActivityTracker::Instance().flushNow();
				st->liveBuffer.reset();
				if (st->newPillBar) st->newPillBar->setCount(0);
				if (st->newPillWrap) st->newPillWrap->toggle(false, anim::type::instant);
				if (const auto f = weakLoadPage.lock(); f && *f) (*f)(true, true);
				refreshInsights();
			});
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

class PrivacyAutomationBannerCard final : public Ui::RpWidget {
public:
	explicit PrivacyAutomationBannerCard(QWidget *parent)
	: RpWidget(parent) {
		resize(width(), 68);
		refresh();
		rpl::merge(
			Ayu::PrivacyAutomation::Controller::Instance().changes(),
			UnifiedSettings::Store::Instance().changes()
		) | rpl::on_next([=] {
			refresh();
		}, lifetime());
	}

protected:
	int resizeGetHeight(int) override {
		return 68;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto card = rect().adjusted(16, 4, -16, -4);
		p.setPen(QPen(QColor(_accent.red(), _accent.green(), _accent.blue(), 90), 1.0));
		p.setBrush(st::windowBg);
		p.drawRoundedRect(card, 10, 10);

		// Left vertical semantic bar
		p.setPen(Qt::NoPen);
		p.setBrush(_accent);
		p.drawRoundedRect(QRect(card.left() + 1, card.top() + 8, 3, card.height() - 16), 2, 2);

		const auto left = card.left() + 14;
		const auto right = card.right() - 12;
		const auto avail = std::max(0, right - left);

		// Line 1: Live Auto-Blur / Blur status (O(1) cached snapshot, zero mutex in paintEvent!)
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(left, card.top() + 8, avail, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(_statusText, avail));

		// Line 2: Global Boss Key status pill
		p.setFont(st::dialogsDateFont);
		p.setPen(_hkColor);
		p.drawText(
			QRect(left, card.top() + 32, avail, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(_hkText, avail));
	}

private:
	void refresh() {
		auto &ctrl = Ayu::PrivacyAutomation::Controller::Instance();
		const auto snap = ctrl.blurSnapshot();
		const auto hk = ctrl.hotkeyStatus();
		const auto paCfg = UnifiedSettings::Store::Instance().privacyAutomation();
		_statusText = ctrl.liveAutoBlurStatusText();

		_accent = QColor(0x64, 0x74, 0x8B);
		if (snap.bossKeyBlurLock) {
			_accent = QColor(0xEF, 0x44, 0x44);
		} else if (snap.autoBlurScreenShare || snap.autoBlurIdle) {
			_accent = QColor(0x3B, 0x82, 0xF6);
		} else if (snap.manualBlur || paCfg.autoBlurOnScreenShare || paCfg.autoBlurOnIdle) {
			_accent = QColor(0x22, 0xC5, 0x5E);
		}

		_hkColor = QColor(0x64, 0x74, 0x8B);
		if (!hk.enabled) {
			_hkText = Tr(u"Boss Key: Disabled"_q, u"زر الطوارئ: معطّل"_q);
		} else if (hk.conflict) {
			_hkColor = QColor(0xEF, 0x44, 0x44);
			_hkText = Tr(
				u"⚠ Hotkey Conflict (%1) — Choose another shortcut below"_q,
				u"⚠ تعارض اختصار (%1) — اختر اختصاراً بديلاً أدناه"_q).arg(hk.shortcut);
		} else if (hk.registered) {
			_hkColor = QColor(0x22, 0xC5, 0x5E);
			_hkText = Tr(
				u"Global Boss Key Active: %1 ✓"_q,
				u"زر الطوارئ العالمي نشط: %1 ✓"_q).arg(hk.shortcut);
		} else {
			_hkText = Tr(u"Boss Key: %1"_q, u"زر الطوارئ: %1"_q).arg(hk.shortcut);
		}
		update();
	}

	QColor _accent{ 0x64, 0x74, 0x8B };
	QColor _hkColor{ 0x64, 0x74, 0x8B };
	QString _statusText;
	QString _hkText;
};

void ShowEditWatchedProcessesBox(not_null<Window::SessionController*> controller) {
	const auto weakCtrl = base::make_weak(controller);
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Tr(
			u"Watched Screen-Share & Recording Apps"_q,
			u"برامج مشاركة الشاشة والتسجيل المراقَبة"_q)));
		box->setWidth(st::boxWideWidth);

		const auto v = box->verticalLayout();
		v->add(
			object_ptr<Ui::FlatLabel>(
				v,
				Tr(
					u"Comma-separated .exe names monitored in background when Auto-Blur on Screen Share is ON:"_q,
					u"أسماء ملفات .exe مفصولة بفواصل تُراقب بالخلفية عند تفعيل التعتيم التلقائي أثناء مشاركة الشاشة:"_q),
				st::boxLabel),
			QMargins(16, 8, 16, 6));

		const auto curCfg = UnifiedSettings::Store::Instance().privacyAutomation();
		const auto field = v->add(
			object_ptr<Ui::InputField>(
				v,
				st::defaultInputField,
				Ui::InputField::Mode::MultiLine,
				rpl::single(u"obs64.exe, discord.exe, zoom.exe, ..."_q),
				curCfg.autoBlurWatchProcesses),
			QMargins(16, 4, 16, 12));

		box->addLeftButton(
			rpl::single(Tr(u"Reset Defaults"_q, u"استعادة الافتراضي"_q)),
			[=] {
				QStringList defs;
				for (const auto &p : Ayu::PrivacyAutomation::DefaultWatchedScreenShareProcesses()) {
					defs.append(QString::fromStdString(p));
				}
				field->setText(defs.join(u", "_q));
			});

		box->addButton(
			rpl::single(Tr(u"Save"_q, u"حفظ"_q)),
			[=] {
				auto next = UnifiedSettings::Store::Instance().privacyAutomation();
				next.autoBlurWatchProcesses = field->getLastText().trimmed();
				UnifiedSettings::Store::Instance().setPrivacyAutomation(next);
				if (const auto c = weakCtrl.get()) {
					c->showToast(Tr(
						u"Updated Auto-Blur watched apps list"_q,
						u"تم تحديث قائمة البرامج المراقَبة للتعتيم التلقائي"_q));
				}
				box->closeBox();
			});
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	}));
}

void ShowUnifiedToolsSettingsBox(not_null<Window::SessionController*> controller) {
	const auto weakCtrl = base::make_weak(controller);
	const auto activeAccountId = controller->session().userId().bare;

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Tr(
			u"Unified Suite Control Center"_q,
			u"مركز تحكم حزمة Unified Suite"_q)));
		box->setWidth(500);

		const auto weakBox = QPointer<Ui::GenericBox>(box.get());
		const auto activeTab = std::make_shared<int>(0);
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
				if (const auto fn = weakRebuild.lock(); fn && *fn) (*fn)();
			});
		};

		// Live reactive ignored contacts counter (Quick Win #1)
		const auto ignoredCountVar = box->lifetime().make_state<rpl::variable<int>>(
			int(UnifiedSettings::Store::Instance().activityLog().excludedUsers.size()));
		UnifiedSettings::Store::Instance().changes(
		) | rpl::on_next([=] {
			*ignoredCountVar = int(UnifiedSettings::Store::Instance().activityLog().excludedUsers.size());
		}, box->lifetime());

		// Pinned 4-Tab Bar: Unified Hub & Ring | Protection | Search | Activity Log
		auto pinnedTop = object_ptr<Ui::VerticalLayout>(box);
		pinnedTop->add(object_ptr<SegmentedTabBar>(
			pinnedTop,
			std::vector<QString>{
				Tr(u"Hub & Ring"_q, u"الـ Hub والحلقة"_q),
				Tr(u"Protection"_q, u"الحماية"_q),
				Tr(u"Search"_q, u"البحث"_q),
				Tr(u"Activity Log"_q, u"سجل النشاط"_q),
			},
			[=](int idx) {
				*activeTab = idx;
				if (weakBox) weakBox->scrollToY(0);
				scheduleRebuild();
			}));
		box->setPinnedToTopContent(std::move(pinnedTop));

		const auto body = box->verticalLayout()->add(
			object_ptr<Ui::VerticalLayout>(box));
		const auto weakBody = QPointer<Ui::VerticalLayout>(body);

		*rebuildFn = [=] {
			if (!weakBox || !weakBody) return;
			const auto savedY = std::max(0, weakBox->scrollTop());
			const auto v = weakBody.data();
			v->clear();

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

			// =================================================================
			// TAB 0: UNIFIED HUB & AVATAR ACTIVITY RING (with Live Preview!)
			// =================================================================
			if (*activeTab == 0) {
				const auto vh = UnifiedSettings::Store::Instance().visualAndHub();

				v->add(
					object_ptr<Ui::FlatLabel>(
						v,
						Tr(u"Live Avatar Activity Ring Preview"_q, u"معاينة حية لألوان حلقة النشاط"_q),
						st::defaultSubsectionTitle),
					QMargins(16, 10, 16, 2));

				const auto previewBar = v->add(object_ptr<LiveRingPreviewBar>(v));
				previewBar->setSettings(vh);
				const auto weakPreview = QPointer<LiveRingPreviewBar>(previewBar);
				UnifiedSettings::Store::Instance().changes(
				) | rpl::on_next([weakPreview] {
					if (weakPreview) {
						weakPreview->setSettings(UnifiedSettings::Store::Instance().visualAndHub());
					}
				}, previewBar->lifetime());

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

				v->add(object_ptr<Ui::BoxContentDivider>(v, 6));
				v->add(
					object_ptr<Ui::FlatLabel>(
						v,
						Tr(u"Ring Time Thresholds (Click to Cycle)"_q, u"عتبات الحلقة الزمنية (انقر للتبديل)"_q),
						st::defaultSubsectionTitle),
					QMargins(16, 10, 16, 2));

				const auto t1Lbl = std::make_shared<rpl::variable<QString>>(
					Tr(u"Very Recent (Lime): < %1"_q, u"حديث جداً (أخضر فاتح): < %1"_q)
						.arg(FormatThresholdMinutes(vh.ringVeryRecentMin)));
				const auto t2Lbl = std::make_shared<rpl::variable<QString>>(
					Tr(u"Short Offline (Amber): < %1"_q, u"أوفلاين قصير (كهرماني): < %1"_q)
						.arg(FormatThresholdMinutes(vh.ringShortOfflineMin)));
				const auto t3Lbl = std::make_shared<rpl::variable<QString>>(
					Tr(u"Medium Offline (Orange): < %1h"_q, u"أوفلاين متوسط (برتقالي): < %1س"_q)
						.arg(vh.ringMediumOfflineHours));
				const auto t4Lbl = std::make_shared<rpl::variable<QString>>(
					Tr(u"Long Offline (Deep Red): > %1d"_q, u"أوفلاين طويل (أحمر داكن): > %1ي"_q)
						.arg(vh.ringVeryLongDays));

				const auto syncThresholdLabels = [t1Lbl, t2Lbl, t3Lbl, t4Lbl] {
					const auto s = UnifiedSettings::Store::Instance().visualAndHub();
					*t1Lbl = Tr(u"Very Recent (Lime): < %1"_q, u"حديث جداً (أخضر فاتح): < %1"_q)
						.arg(FormatThresholdMinutes(s.ringVeryRecentMin));
					*t2Lbl = Tr(u"Short Offline (Amber): < %1"_q, u"أوفلاين قصير (كهرماني): < %1"_q)
						.arg(FormatThresholdMinutes(s.ringShortOfflineMin));
					*t3Lbl = Tr(u"Medium Offline (Orange): < %1h"_q, u"أوفلاين متوسط (برتقالي): < %1س"_q)
						.arg(s.ringMediumOfflineHours);
					*t4Lbl = Tr(u"Long Offline (Deep Red): > %1d"_q, u"أوفلاين طويل (أحمر داكن): > %1ي"_q)
						.arg(s.ringVeryLongDays);
				};

				Settings::AddButtonWithIcon(
					v,
					t1Lbl->value(),
					st::settingsButton,
					{ &st::menuIconSchedule }
				)->setClickedCallback([=] {
					auto s = UnifiedSettings::Store::Instance().visualAndHub();
					static constexpr std::array<int, 5> kVals = { 5, 10, 15, 30, 60 };
					auto next = kVals[0];
					for (std::size_t i = 0; i < kVals.size(); ++i) {
						if (s.ringVeryRecentMin == kVals[i]) {
							next = kVals[(i + 1) % kVals.size()];
							break;
						}
					}
					s.ringVeryRecentMin = next;
					if (s.ringShortOfflineMin <= s.ringVeryRecentMin) {
						s.ringShortOfflineMin = s.ringVeryRecentMin + 30;
					}
					UnifiedSettings::Store::Instance().setVisualAndHub(s);
					syncThresholdLabels();
				});

				Settings::AddButtonWithIcon(
					v,
					t2Lbl->value(),
					st::settingsButton,
					{ &st::menuIconSchedule }
				)->setClickedCallback([=] {
					auto s = UnifiedSettings::Store::Instance().visualAndHub();
					static constexpr std::array<int, 5> kVals = { 60, 120, 240, 360, 480 };
					auto next = kVals[0];
					for (std::size_t i = 0; i < kVals.size(); ++i) {
						if (s.ringShortOfflineMin == kVals[i]) {
							next = kVals[(i + 1) % kVals.size()];
							break;
						}
					}
					s.ringShortOfflineMin = std::max(next, s.ringVeryRecentMin + 15);
					if (s.ringMediumOfflineHours * 60 <= s.ringShortOfflineMin) {
						s.ringMediumOfflineHours = (s.ringShortOfflineMin / 60) + 2;
					}
					UnifiedSettings::Store::Instance().setVisualAndHub(s);
					syncThresholdLabels();
				});

				Settings::AddButtonWithIcon(
					v,
					t3Lbl->value(),
					st::settingsButton,
					{ &st::menuIconSchedule }
				)->setClickedCallback([=] {
					auto s = UnifiedSettings::Store::Instance().visualAndHub();
					static constexpr std::array<int, 4> kVals = { 12, 24, 48, 72 };
					auto next = kVals[0];
					for (std::size_t i = 0; i < kVals.size(); ++i) {
						if (s.ringMediumOfflineHours == kVals[i]) {
							next = kVals[(i + 1) % kVals.size()];
							break;
						}
					}
					s.ringMediumOfflineHours = std::max(next, (s.ringShortOfflineMin / 60) + 1);
					if (s.ringVeryLongDays * 24 <= s.ringMediumOfflineHours) {
						s.ringVeryLongDays = (s.ringMediumOfflineHours / 24) + 1;
					}
					UnifiedSettings::Store::Instance().setVisualAndHub(s);
					syncThresholdLabels();
				});

				Settings::AddButtonWithIcon(
					v,
					t4Lbl->value(),
					st::settingsButton,
					{ &st::menuIconSchedule }
				)->setClickedCallback([=] {
					auto s = UnifiedSettings::Store::Instance().visualAndHub();
					static constexpr std::array<int, 4> kVals = { 3, 7, 14, 30 };
					auto next = kVals[0];
					for (std::size_t i = 0; i < kVals.size(); ++i) {
						if (s.ringVeryLongDays == kVals[i]) {
							next = kVals[(i + 1) % kVals.size()];
							break;
						}
					}
					s.ringVeryLongDays = std::max(next, (s.ringMediumOfflineHours / 24) + 1);
					UnifiedSettings::Store::Instance().setVisualAndHub(s);
					syncThresholdLabels();
				});

				v->add(object_ptr<Ui::BoxContentDivider>(v, 6));
				v->add(
					object_ptr<Ui::FlatLabel>(
						v,
						Tr(u"Unified Hub Behavior"_q, u"سلوك Unified Hub"_q),
						st::defaultSubsectionTitle),
					QMargins(16, 10, 16, 2));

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
			}

			// =================================================================
			// TAB 1: PROTECTION (Windows Privacy Automation + Cold DM Guard & Auto-Freeze)
			// =================================================================
			else if (*activeTab == 1) {
				const auto paCfg = UnifiedSettings::Store::Instance().privacyAutomation();
				const auto pCfg = UnifiedSettings::Store::Instance().protectionFor(activeAccountId);

				v->add(
					object_ptr<Ui::FlatLabel>(
						v,
						Tr(u"Windows Privacy & Auto-Blur"_q, u"الخصوصية الذكية والتعتيم التلقائي (ويندوز)"_q),
						st::defaultSubsectionTitle),
					QMargins(16, 10, 16, 2));

				v->add(object_ptr<PrivacyAutomationBannerCard>(v));

				// Global Blur Notifications toggle (synced across all accounts + Tray + MainMenu)
				{
					const auto blurBtn = Settings::AddButtonWithIcon(
						v,
						rpl::single(Tr(
							u"Global Blur Notifications (All Accounts)"_q,
							u"تضبيب الإشعارات العام (جميع الحسابات)"_q)),
						st::settingsButton,
						{ &st::menuIconNotifications });
					blurBtn->toggleOn(
						rpl::single(Ayu::PrivacyAutomation::Controller::Instance().blurSnapshot().manualBlur)
						| rpl::then(
							Ayu::PrivacyAutomation::Controller::Instance().changes()
							| rpl::map([] {
								return Ayu::PrivacyAutomation::Controller::Instance().blurSnapshot().manualBlur;
							})));
					blurBtn->toggledChanges(
					) | rpl::on_next([=](bool on) {
						if (on != Ayu::PrivacyAutomation::Controller::Instance().blurSnapshot().manualBlur) {
							Ayu::PrivacyAutomation::Controller::Instance().setManualBlur(on);
						}
					}, blurBtn->lifetime());
				}

				addToggle(
					Tr(u"Auto-Blur on Screen Share / Recording"_q, u"تعتيم تلقائي عند مشاركة الشاشة أو التسجيل"_q),
					paCfg.autoBlurOnScreenShare,
					&st::menuIconStealth,
					[=](bool on) {
						auto s = UnifiedSettings::Store::Instance().privacyAutomation();
						s.autoBlurOnScreenShare = on;
						UnifiedSettings::Store::Instance().setPrivacyAutomation(s);
					});

				Settings::AddButtonWithIcon(
					v,
					rpl::single(Tr(
						u"Watched Screen-Share Apps (OBS, Zoom, Meet...)"_q,
						u"تخصيص برامج مشاركة الشاشة المراقَبة (OBS, Zoom...)"_q)),
					st::settingsButton,
					{ &st::menuIconEdit }
				)->setClickedCallback([=] {
					if (const auto c = weakCtrl.get()) {
						ShowEditWatchedProcessesBox(c);
					}
				});

				addToggle(
					Tr(u"Auto-Blur on User Idle"_q, u"تعتيم تلقائي عند خمول المستخدم عن الجهاز"_q),
					paCfg.autoBlurOnIdle,
					&st::menuIconSchedule,
					[=](bool on) {
						auto s = UnifiedSettings::Store::Instance().privacyAutomation();
						s.autoBlurOnIdle = on;
						UnifiedSettings::Store::Instance().setPrivacyAutomation(s);
					});

				const auto idleLbl = std::make_shared<rpl::variable<QString>>(
					Tr(u"Auto-Blur Idle Threshold: %1m"_q, u"مدة الخمول للتعتيم التلقائي: %1 دقيقة"_q)
						.arg(paCfg.autoBlurIdleMinutes));
				Settings::AddButtonWithIcon(
					v,
					idleLbl->value(),
					st::settingsButton,
					{ &st::menuIconSchedule }
				)->setClickedCallback([=] {
					auto s = UnifiedSettings::Store::Instance().privacyAutomation();
					static constexpr std::array<int, 4> kVals = { 2, 5, 10, 15 };
					auto next = kVals[0];
					for (std::size_t i = 0; i < kVals.size(); ++i) {
						if (s.autoBlurIdleMinutes == kVals[i]) {
							next = kVals[(i + 1) % kVals.size()];
							break;
						}
					}
					s.autoBlurIdleMinutes = next;
					UnifiedSettings::Store::Instance().setPrivacyAutomation(s);
					*idleLbl = Tr(
						u"Auto-Blur Idle Threshold: %1m"_q,
						u"مدة الخمول للتعتيم التلقائي: %1 دقيقة"_q).arg(next);
				});

				v->add(object_ptr<Ui::BoxContentDivider>(v, 6));
				v->add(
					object_ptr<Ui::FlatLabel>(
						v,
						Tr(u"Global Boss Key (Windows Emergency Shortcut)"_q, u"زر الطوارئ العالمي (اختصار ويندوز السريع)"_q),
						st::defaultSubsectionTitle),
					QMargins(16, 10, 16, 2));

				addToggle(
					Tr(u"Enable Global Boss Key"_q, u"تفعيل زر الطوارئ العالمي"_q),
					paCfg.bossKeyEnabled,
					&st::menuIconLock,
					[=](bool on) {
						auto s = UnifiedSettings::Store::Instance().privacyAutomation();
						s.bossKeyEnabled = on;
						UnifiedSettings::Store::Instance().setPrivacyAutomation(s);
					});

				const auto formatBossKeyBtnLabel = [] {
					const auto hk = Ayu::PrivacyAutomation::Controller::Instance().hotkeyStatus();
					const auto sc = hk.shortcut.isEmpty()
						? UnifiedSettings::Store::Instance().privacyAutomation().bossKeyShortcut
						: hk.shortcut;
					if (hk.enabled && hk.conflict) {
						return Tr(
							u"Boss Key Shortcut: %1 (⚠ Conflict)"_q,
							u"اختصار الطوارئ: %1 (⚠ تعارض)"_q).arg(sc);
					}
					if (hk.enabled && hk.registered) {
						return Tr(
							u"Boss Key Shortcut: %1 (✓)"_q,
							u"اختصار الطوارئ: %1 (✓)"_q).arg(sc);
					}
					return Tr(
						u"Boss Key Shortcut: %1"_q,
						u"اختصار الطوارئ: %1"_q).arg(sc);
				};
				const auto hkBtnLbl = std::make_shared<rpl::variable<QString>>(formatBossKeyBtnLabel());
				const auto hkBtn = Settings::AddButtonWithIcon(
					v,
					hkBtnLbl->value(),
					st::settingsButton,
					{ &st::menuIconCustomize });
				Ayu::PrivacyAutomation::Controller::Instance().changes(
				) | rpl::on_next([hkBtnLbl, formatBossKeyBtnLabel] {
					*hkBtnLbl = formatBossKeyBtnLabel();
				}, hkBtn->lifetime());
				hkBtn->setClickedCallback([=] {
					auto s = UnifiedSettings::Store::Instance().privacyAutomation();
					const auto presets = Ayu::PrivacyAutomation::PresetBossKeyShortcuts();
					auto next = QString::fromStdString(presets.front());
					for (std::size_t i = 0; i < presets.size(); ++i) {
						if (s.bossKeyShortcut.compare(
								QString::fromStdString(presets[i]),
								Qt::CaseInsensitive) == 0) {
							next = QString::fromStdString(presets[(i + 1) % presets.size()]);
							break;
						}
					}
					s.bossKeyShortcut = next;
					UnifiedSettings::Store::Instance().setPrivacyAutomation(s);
					const auto stHk = Ayu::PrivacyAutomation::Controller::Instance().hotkeyStatus();
					if (const auto c = weakCtrl.get()) {
						if (stHk.enabled && stHk.conflict) {
							c->showToast(Tr(
								u"Shortcut %1 is already in use by another app — click again to try next."_q,
								u"الاختصار %1 محجوز لتطبيق آخر — انقر مجدداً لتجربة اختصار بديل."_q).arg(next));
						} else if (stHk.enabled && stHk.registered) {
							c->showToast(Tr(
								u"Global Boss Key registered: %1"_q,
								u"تم تسجيل زر الطوارئ العالمي: %1"_q).arg(stHk.shortcut));
						}
					}
				});

				const auto formatBossModeLabel = [](int mode) {
					return (mode == 1)
						? Tr(
							u"Boss Key Action: Privacy Only (Blur + Ghost)"_q,
							u"إجراء الطوارئ: خصوصية فقط (تضبيب + شبح)"_q)
						: Tr(
							u"Boss Key Action: Privacy + Hide to Tray"_q,
							u"إجراء الطوارئ: خصوصية + إخفاء لشريط المهام"_q);
				};
				const auto modeLbl = std::make_shared<rpl::variable<QString>>(
					formatBossModeLabel(paCfg.bossKeyActionMode));
				Settings::AddButtonWithIcon(
					v,
					modeLbl->value(),
					st::settingsButton,
					{ &st::menuIconSettings }
				)->setClickedCallback([=] {
					auto s = UnifiedSettings::Store::Instance().privacyAutomation();
					s.bossKeyActionMode = (s.bossKeyActionMode == 0) ? 1 : 0;
					UnifiedSettings::Store::Instance().setPrivacyAutomation(s);
					*modeLbl = formatBossModeLabel(s.bossKeyActionMode);
				});

				Settings::AddButtonWithIcon(
					v,
					rpl::single(Tr(
						u"Trigger Boss Key Now (Test)"_q,
						u"تجربة زر الطوارئ الآن"_q)),
					st::settingsButton,
					{ &st::menuIconBlock }
				)->setClickedCallback([] {
					Ayu::PrivacyAutomation::Controller::Instance().triggerBossKey();
				});

				v->add(object_ptr<Ui::BoxContentDivider>(v, 6));
				v->add(
					object_ptr<Ui::FlatLabel>(
						v,
						Tr(u"Current Account Protection"_q, u"حماية الحساب النشط حالياً"_q),
						st::defaultSubsectionTitle),
					QMargins(16, 10, 16, 2));

				addToggle(
					Tr(u"Cold DM Guard (Stranger Cooldown)"_q, u"حارس رسائل الغرباء (Cold DM Guard)"_q),
					pCfg.coldDmGuardEnabled,
					&st::menuIconLock,
					[=](bool on) {
						auto s = UnifiedSettings::Store::Instance().protectionFor(activeAccountId);
						s.coldDmGuardEnabled = on;
						UnifiedSettings::Store::Instance().setProtectionFor(activeAccountId, s);
					});

				const auto cdLbl = std::make_shared<rpl::variable<QString>>(
					Tr(u"Cold DM Cooldown: %1s"_q, u"الفاصل بين رسائل الغرباء: %1ث"_q)
						.arg(pCfg.coldDmCooldownSec));
				Settings::AddButtonWithIcon(
					v,
					cdLbl->value(),
					st::settingsButton,
					{ &st::menuIconSchedule }
				)->setClickedCallback([=] {
					auto s = UnifiedSettings::Store::Instance().protectionFor(activeAccountId);
					static constexpr std::array<int, 5> kVals = { 20, 30, 45, 60, 90 };
					auto next = kVals[0];
					for (std::size_t i = 0; i < kVals.size(); ++i) {
						if (s.coldDmCooldownSec == kVals[i]) {
							next = kVals[(i + 1) % kVals.size()];
							break;
						}
					}
					s.coldDmCooldownSec = next;
					UnifiedSettings::Store::Instance().setProtectionFor(activeAccountId, s);
					*cdLbl = Tr(u"Cold DM Cooldown: %1s"_q, u"الفاصل بين رسائل الغرباء: %1ث"_q).arg(next);
				});

				const auto limLbl = std::make_shared<rpl::variable<QString>>(
					Tr(u"Daily Cold DM Warning Limit: %1"_q, u"حد التحذير اليومي لرسائل الغرباء: %1"_q)
						.arg(pCfg.coldDmDailyWarnThreshold));
				Settings::AddButtonWithIcon(
					v,
					limLbl->value(),
					st::settingsButton,
					{ &st::menuIconStats }
				)->setClickedCallback([=] {
					auto s = UnifiedSettings::Store::Instance().protectionFor(activeAccountId);
					static constexpr std::array<int, 4> kVals = { 10, 20, 30, 50 };
					auto next = kVals[0];
					for (std::size_t i = 0; i < kVals.size(); ++i) {
						if (s.coldDmDailyWarnThreshold == kVals[i]) {
							next = kVals[(i + 1) % kVals.size()];
							break;
						}
					}
					s.coldDmDailyWarnThreshold = next;
					UnifiedSettings::Store::Instance().setProtectionFor(activeAccountId, s);
					*limLbl = Tr(u"Daily Cold DM Warning Limit: %1"_q, u"حد التحذير اليومي لرسائل الغرباء: %1"_q).arg(next);
				});

				addToggle(
					Tr(u"Auto-Freeze on PEER_FLOOD"_q, u"تجميد تلقائي عند خطأ PEER_FLOOD"_q),
					pCfg.autoFreezeOnPeerFlood,
					&st::menuIconBlock,
					[=](bool on) {
						auto s = UnifiedSettings::Store::Instance().protectionFor(activeAccountId);
						s.autoFreezeOnPeerFlood = on;
						UnifiedSettings::Store::Instance().setProtectionFor(activeAccountId, s);
					});

				const auto frLbl = std::make_shared<rpl::variable<QString>>(
					Tr(u"Auto-Freeze Duration: %1m"_q, u"مدة التجميد التلقائي: %1د"_q)
						.arg(pCfg.autoFreezeMinutes));
				Settings::AddButtonWithIcon(
					v,
					frLbl->value(),
					st::settingsButton,
					{ &st::menuIconSchedule }
				)->setClickedCallback([=] {
					auto s = UnifiedSettings::Store::Instance().protectionFor(activeAccountId);
					static constexpr std::array<int, 4> kVals = { 15, 20, 30, 60 };
					auto next = kVals[0];
					for (std::size_t i = 0; i < kVals.size(); ++i) {
						if (s.autoFreezeMinutes == kVals[i]) {
							next = kVals[(i + 1) % kVals.size()];
							break;
						}
					}
					s.autoFreezeMinutes = next;
					UnifiedSettings::Store::Instance().setProtectionFor(activeAccountId, s);
					*frLbl = Tr(u"Auto-Freeze Duration: %1m"_q, u"مدة التجميد التلقائي: %1د"_q).arg(next);
				});

				v->add(object_ptr<Ui::BoxContentDivider>(v, 6));
				Settings::AddButtonWithIcon(
					v,
					rpl::single(Tr(u"Open Account Health & Batch @SpamBot Audit"_q, u"فتح لوحة صحة الحسابات والفحص الجماعي"_q)),
					st::settingsButton,
					{ &st::menuIconSettings }
				)->setClickedCallback([=] {
					if (const auto c = weakCtrl.get()) {
						Ayu::PowerTools::ShowAccountHealthBox(c);
					}
				});
			}

			// =================================================================
			// TAB 2: SEARCH+ & INTELLIGENCE TOOLS
			// =================================================================
			else if (*activeTab == 2) {
				const auto intel = UnifiedSettings::Store::Instance().intelligence();

				v->add(
					object_ptr<Ui::FlatLabel>(
						v,
						Tr(u"Search+ & Group Intelligence"_q, u"البحث المتقدم واستخبارات المجموعات"_q),
						st::defaultSubsectionTitle),
					QMargins(16, 10, 16, 2));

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
				const auto delimLbl = std::make_shared<rpl::variable<QString>>(
					Tr(u"Multi-Query Delimiter: %1"_q, u"فاصل البحث المتعدد: %1"_q).arg(intel.multiQueryDelimiter));
				Settings::AddButtonWithIcon(
					v,
					delimLbl->value(),
					st::settingsButton,
					{ &st::menuIconEdit }
				)->setClickedCallback([=] {
					auto s = UnifiedSettings::Store::Instance().intelligence();
					const auto cur = s.multiQueryDelimiter;
					s.multiQueryDelimiter = (cur == u"|"_q) ? u","_q : (cur == u","_q) ? u";"_q : u"|"_q;
					UnifiedSettings::Store::Instance().setIntelligence(s);
					*delimLbl = Tr(u"Multi-Query Delimiter: %1"_q, u"فاصل البحث المتعدد: %1"_q).arg(s.multiQueryDelimiter);
				});

				Settings::AddButtonWithIcon(
					v,
					rpl::single(Tr(u"Open Search+ (%1 Saved Presets)"_q, u"فتح Search+ (%1 استعلام محفوظ)"_q)
						.arg(int(intel.savedPresets.size()))),
					st::settingsButton,
					{ &st::menuIconSearch }
				)->setClickedCallback([=] {
					if (const auto c = weakCtrl.get()) {
						Ayu::Intelligence::ShowSearchPlusBox(c, nullptr);
					}
				});
			}

			// =================================================================
			// TAB 3: ACTIVITY LOG, WATCHLIST LIVE TOAST & IGNORED CONTACTS
			// =================================================================
			else {
				const auto act = UnifiedSettings::Store::Instance().activityLog();

				v->add(
					object_ptr<Ui::FlatLabel>(
						v,
						Tr(u"Unified Contacts Activity Log"_q, u"سجل نشاط جهات الاتصال الموحّد"_q),
						st::defaultSubsectionTitle),
					QMargins(16, 10, 16, 2));

				addToggle(Tr(u"Passive Multi-Account Activity Log"_q, u"سجل النشاط السلبي متعدد الحسابات"_q),
					act.enabled, &st::menuIconSchedule, [=](bool on) {
						auto s = UnifiedSettings::Store::Instance().activityLog();
						s.enabled = on;
						UnifiedSettings::Store::Instance().setActivityLog(s);
					});
				addToggle(Tr(u"Watchlist Live Toast Alerts"_q, u"إشعار دخول وكتابة فوري لقائمة المراقبة"_q),
					act.watchlistLiveToastEnabled, &st::menuIconNotifications, [=](bool on) {
						auto s = UnifiedSettings::Store::Instance().activityLog();
						s.watchlistLiveToastEnabled = on;
						UnifiedSettings::Store::Instance().setActivityLog(s);
					});
				const auto wtCdLbl = std::make_shared<rpl::variable<QString>>(
					Tr(u"Watchlist Toast Cooldown: %1s"_q, u"فاصل إشعارات المراقبة: %1ث"_q)
						.arg(act.watchlistToastCooldownSec));
				Settings::AddButtonWithIcon(
					v,
					wtCdLbl->value(),
					st::settingsButton,
					{ &st::menuIconSchedule }
				)->setClickedCallback([=] {
					auto s = UnifiedSettings::Store::Instance().activityLog();
					static constexpr std::array<int, 5> kVals = { 15, 30, 45, 60, 120 };
					auto next = kVals[0];
					for (std::size_t i = 0; i < kVals.size(); ++i) {
						if (s.watchlistToastCooldownSec == kVals[i]) {
							next = kVals[(i + 1) % kVals.size()];
							break;
						}
					}
					s.watchlistToastCooldownSec = next;
					UnifiedSettings::Store::Instance().setActivityLog(s);
					*wtCdLbl = Tr(u"Watchlist Toast Cooldown: %1s"_q, u"فاصل إشعارات المراقبة: %1ث"_q).arg(next);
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

				// Quick Win #1: Live rpl::variable counter for Manage Ignored Contacts (N)
				auto ignoredText = ignoredCountVar->value(
				) | rpl::map([](int n) {
					return Tr(
						u"Manage Ignored Contacts (%1)"_q,
						u"إدارة جهات الاتصال المُتجاهلة (%1)"_q).arg(n);
				});
				Settings::AddButtonWithIcon(
					v,
					std::move(ignoredText),
					st::settingsButton,
					{ &st::menuIconBlock }
				)->setClickedCallback([=] {
					if (const auto c = weakCtrl.get()) {
						ShowIgnoredContactsBox(c);
					}
				});

				const auto retLabel = std::make_shared<rpl::variable<QString>>(
					Tr(u"Retention: %1 days (7 / 14 / 30)"_q, u"مدة الاحتفاظ: %1 يوماً (7 / 14 / 30)"_q)
						.arg(act.retentionDays));
				Settings::AddButtonWithIcon(
					v,
					retLabel->value(),
					st::settingsButton,
					{ &st::menuIconSchedule }
				)->setClickedCallback([=] {
					auto s = UnifiedSettings::Store::Instance().activityLog();
					s.retentionDays = (s.retentionDays == 7) ? 14 : (s.retentionDays == 14) ? 30 : 7;
					UnifiedSettings::Store::Instance().setActivityLog(s);
					ActivityLogStore::Instance().pruneRetention(s.retentionDays, s.maxRows);
					*retLabel = Tr(u"Retention: %1 days (7 / 14 / 30)"_q, u"مدة الاحتفاظ: %1 يوماً (7 / 14 / 30)"_q)
						.arg(s.retentionDays);
					if (const auto c = weakCtrl.get()) {
						c->showToast(Tr(u"Retention updated to %1 days"_q, u"تم ضبط الاحتفاظ على %1 يوماً"_q).arg(s.retentionDays));
					}
				});

				Settings::AddButtonWithIcon(
					v,
					rpl::single(Tr(u"Clear Entire Activity Log"_q, u"مسح سجل النشاط بالكامل"_q)),
					st::settingsButton,
					{ &st::menuIconDelete }
				)->setClickedCallback([=] {
					ContactsActivityTracker::Instance().flushNow();
					ActivityLogStore::Instance().clearAll([=] {
						ContactsActivityTracker::Instance().resetTodayCount();
						if (const auto c = weakCtrl.get()) {
							c->showToast(Tr(u"Activity Log cleared"_q, u"تم مسح سجل النشاط بالكامل"_q));
						}
					});
				});
			}

			v->resizeToWidth(weakBox->width());
			Ayu::UnifiedUi::RestoreBoxScroll(weakBox, savedY);
		};

		(*rebuildFn)();
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

} // namespace Ayu::ActivityLog

// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/intelligence/advanced_search_box.h"

#include "apiwrap.h"
#include "ayu/features/account_health/protection_manager.h"
#include "ayu/features/intelligence/channel_inspector.h"
#include "ayu/features/intelligence/group_bulk_select_core.h"
#include "ayu/features/intelligence/multi_query_search_core.h"
#include "ayu/features/intelligence/online_members_core.h"
#include "ayu/features/intelligence/search_presets_core.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "ayu/features/unified_ui/preserve_scroll_helper.h"
#include "ayu/ui/bulk_send/bulk_send_box.h"
#include "base/timer.h"
#include "base/unixtime.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/text/text_entity.h"
#include "ui/userpic_view.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_dialogs.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"

#include <QtCore/QDateTime>
#include <QtCore/QPointer>
#include <QtGui/QLinearGradient>
#include <QtGui/QMouseEvent>
#include <QtGui/QPen>
#include <QtGui/QWheelEvent>
#include <algorithm>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace Ayu::Intelligence {
namespace {

using Ayu::UnifiedI18n::Tr;

[[nodiscard]] QString IsolateBidi(const QString &s) {
	return QChar(0x2068) + s + QChar(0x2069);
}

[[nodiscard]] bool HasIncomingPrivateMessageFast(
		not_null<Main::Session*> session,
		not_null<UserData*> user) {
	const auto h = session->data().historyLoaded(user->id);
	if (!h) {
		return false;
	}
	if (h->unreadCount() > 0) {
		return true;
	}
	if (h->inboxReadTillKnown() && h->inboxReadTillId() > 0) {
		return true;
	}
	if (const auto last = h->chatListMessage()) {
		if (!last->out() && last->isRegular()) {
			return true;
		}
	}
	auto checked = 0;
	for (auto it = h->blocks.rbegin(); it != h->blocks.rend() && checked < 24; ++it) {
		const auto &block = *it;
		for (auto mit = block->messages.rbegin(); mit != block->messages.rend() && checked < 24; ++mit) {
			++checked;
			const auto item = (*mit)->data();
			if (!item->out() && item->isRegular()) {
				return true;
			}
		}
	}
	return false;
}

[[nodiscard]] GroupMemberSelectCandidate MakeSelectCandidate(
		not_null<Main::Session*> session,
		not_null<UserData*> u,
		int nowSec) {
	const auto ls = u->lastseen();
	return GroupMemberSelectCandidate{
		.userId = peerToUser(u->id).bare,
		.displayName = u->name().toStdString(),
		.firstName = u->firstName.toStdString(),
		.username = u->username().toStdString(),
		.isBot = u->isBot(),
		.isSelf = u->isSelf(),
		.isDeleted = u->isInaccessible()
			|| ((u->flags() & UserDataFlag::Deleted) != UserDataFlag(0)),
		.isSupport = u->isSupport() || u->isServiceUser(),
		.isContact = u->isContact(),
		.hasIncomingMessage = HasIncomingPrivateMessageFast(session, u),
		.isHidden = ls.isHidden(),
		.isOnline = !ls.isHidden() && ls.isOnline(nowSec),
	};
}

// Pinned bottom multi-select Bulk DM action bar (slides in smoothly when >= 1 member selected)
class BulkSelectionBottomBar final : public Ui::RpWidget {
public:
	BulkSelectionBottomBar(
		QWidget *parent,
		Fn<void()> onClear,
		Fn<void()> onSend)
	: RpWidget(parent)
	, _onClear(std::move(onClear))
	, _onSend(std::move(onSend)) {
		setMouseTracking(true);
		resize(width(), 52);
	}

	void setCounts(int selectedCount, int coldDmCount, bool isFrozen) {
		if (_selectedCount == selectedCount
			&& _coldDmCount == coldDmCount
			&& _isFrozen == isFrozen) {
			return;
		}
		_selectedCount = selectedCount;
		_coldDmCount = coldDmCount;
		_isFrozen = isFrozen;
		update();
	}

protected:
	int resizeGetHeight(int) override {
		return 52;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);
		p.fillRect(0, 0, width(), st::lineWidth, st::windowBgOver);

		const auto cy = height() / 2;
		const auto right = width() - 16;

		// Right-side CTA: [Send to Bulk DM] (reflects exact 200-recipient batch cap)
		const auto effectiveSendCount = std::min(_selectedCount, 200);
		const auto sendLabel = (_selectedCount > 200)
			? Tr(u"Send to Bulk DM (200/%1)"_q, u"إرسال عبر Bulk DM (200/%1)"_q).arg(_selectedCount)
			: Tr(u"Send to Bulk DM (%1)"_q, u"إرسال عبر Bulk DM (%1)"_q).arg(effectiveSendCount);
		p.setFont(st::semiboldFont);
		const auto sendW = std::min(210, st::semiboldFont->width(sendLabel) + 22);
		_sendRect = QRect(right - sendW, cy - 15, sendW, 30);
		const auto sendColor = _isFrozen ? QColor(0xEF, 0x44, 0x44) : QColor(0x22, 0xC5, 0x5E);
		p.setPen(Qt::NoPen);
		p.setBrush(_hoverSend ? sendColor.darker(108) : sendColor);
		p.drawRoundedRect(_sendRect, 8, 8);
		p.setPen(Qt::white);
		p.drawText(_sendRect, Qt::AlignCenter, st::semiboldFont->elided(sendLabel, sendW - 10));

		// Clear pill next to CTA
		const auto clearLabel = Tr(u"Clear"_q, u"مسح"_q);
		p.setFont(st::dialogsDateFont);
		const auto clearW = st::dialogsDateFont->width(clearLabel) + 16;
		_clearRect = QRect(_sendRect.left() - 8 - clearW, cy - 13, clearW, 26);
		p.setPen(QPen(st::windowBgOver->c, 1.0));
		p.setBrush(_hoverClear ? st::windowBgOver : st::windowBg);
		p.drawRoundedRect(_clearRect, 7, 7);
		p.setPen(st::windowSubTextFg);
		p.drawText(_clearRect, Qt::AlignCenter, clearLabel);

		// Left side: Selected count + Cold DM / Frozen badge
		auto left = 16;
		const auto leftLimit = std::max(left, _clearRect.left() - 8);
		const auto selTxt = Tr(
			u"Selected: %1"_q,
			u"المحدّدون: %1"_q).arg(_selectedCount);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		const auto selW = std::max(0, std::min(leftLimit - left, st::semiboldFont->width(selTxt) + 4));
		p.drawText(
			QRect(left, cy - 10, selW, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(selTxt, selW));
		left += selW + 8;

		if (left + 36 < leftLimit) {
			const auto badgeColor = _isFrozen
				? QColor(0xEF, 0x44, 0x44)
				: (_coldDmCount > 0 ? QColor(0xF5, 0x9E, 0x0B) : QColor(0x22, 0xC5, 0x5E));
			const auto badgeTxt = _isFrozen
				? Tr(u"PEER_FLOOD Frozen"_q, u"مجمّد (PEER_FLOOD)"_q)
				: (_coldDmCount > 0
					? Tr(u"Cold DMs: %1"_q, u"غرباء: %1"_q).arg(_coldDmCount)
					: Tr(u"All Contacts"_q, u"جهات اتصال"_q));
			p.setFont(st::dialogsDateFont);
			const auto bw = std::min(leftLimit - left, st::dialogsDateFont->width(badgeTxt) + 14);
			const auto br = QRect(left, cy - 10, bw, 20);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(badgeColor.red(), badgeColor.green(), badgeColor.blue(), 34));
			p.drawRoundedRect(br, 6, 6);
			p.setPen(badgeColor);
			p.drawText(br, Qt::AlignCenter, st::dialogsDateFont->elided(badgeTxt, bw - 8));
		}
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto hs = _sendRect.contains(e->pos());
		const auto hc = _clearRect.contains(e->pos());
		if (hs != _hoverSend || hc != _hoverClear) {
			_hoverSend = hs;
			_hoverClear = hc;
			setCursor((hs || hc) ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *) override {
		if (_hoverSend || _hoverClear) {
			_hoverSend = _hoverClear = false;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) return;
		if (_sendRect.contains(e->pos())) {
			if (_onSend) _onSend();
			return;
		}
		if (_clearRect.contains(e->pos())) {
			if (_onClear) _onClear();
		}
	}

private:
	Fn<void()> _onClear;
	Fn<void()> _onSend;
	int _selectedCount = 0;
	int _coldDmCount = 0;
	bool _isFrozen = false;
	QRect _sendRect;
	QRect _clearRect;
	bool _hoverSend = false;
	bool _hoverClear = false;
};

enum class MemberStatusTier {
	OnlineNow,      // Strictly server-emitted UserStatusOnline
	ActiveRecent15m,// Verified offline timestamp <= 15 minutes ago
	OfflineOrHidden,// Offline > 15m or hidden last-seen
	Bot,
};

struct MemberIntel {
	UserId userId = 0;
	QString name;
	QString username;
	QString statusText;
	QColor statusColor;
	MemberStatusTier tier = MemberStatusTier::OfflineOrHidden;
	int64_t onlineSortTs = 0;
	int messageCount = 0;
	int64_t lastMsgDate = 0;
	bool isCurrentMember = true;
	bool isPremium = false;
	bool isBot = false;
};

struct SearchResultEntry {
	PeerId peerId = 0;
	MsgId msgId = 0;
	int dateSec = 0;
	QString meta;
	QString text;
};

[[nodiscard]] MemberStatusTier ClassifyUserTier(not_null<UserData*> u, int nowSec) {
	if (u->isBot()) {
		return MemberStatusTier::Bot;
	}
	const auto ls = u->lastseen();
	if (!ls.isHidden() && ls.isOnline(nowSec)) {
		return MemberStatusTier::OnlineNow;
	}
	if (!ls.isHidden() && ls.onlineTill() > 0 && (nowSec - int(ls.onlineTill())) <= 900) {
		return MemberStatusTier::ActiveRecent15m;
	}
	return MemberStatusTier::OfflineOrHidden;
}

[[nodiscard]] QString DescribeUserStatus(not_null<UserData*> u, int nowSec) {
	if (u->isBot()) {
		return u"Bot"_q;
	}
	const auto ls = u->lastseen();
	if (!ls.isHidden() && ls.isOnline(nowSec)) {
		return Tr(u"Online"_q, u"متصل الآن"_q);
	}
	if (!ls.isHidden() && ls.onlineTill() > 0) {
		const auto ago = std::max(0, nowSec - int(ls.onlineTill()));
		if (ago < 60) {
			return u"Just now"_q;
		}
		if (ago < 3600) {
			return u"Seen %1m ago"_q.arg(ago / 60);
		}
		if (ago < 86400) {
			return u"Seen %1h ago"_q.arg(ago / 3600);
		}
		return u"Seen %1d ago"_q.arg(ago / 86400);
	}
	if (ls.isRecently()) {
		return Tr(u"Recently"_q, u"قريباً"_q);
	}
	if (ls.isWithinWeek()) {
		return Tr(u"Within week"_q, u"خلال أسبوع"_q);
	}
	if (ls.isWithinMonth()) {
		return Tr(u"Within month"_q, u"خلال شهر"_q);
	}
	return Tr(u"Hidden"_q, u"مخفي"_q);
}

[[nodiscard]] QColor ColorForTier(MemberStatusTier tier) {
	switch (tier) {
	case MemberStatusTier::OnlineNow: return QColor(0x22, 0xC5, 0x5E);
	case MemberStatusTier::ActiveRecent15m: return QColor(0xF5, 0x9E, 0x0B);
	case MemberStatusTier::Bot: return QColor(0x8B, 0x5C, 0xF6);
	case MemberStatusTier::OfflineOrHidden:
	default: return QColor(0x64, 0x74, 0x8B);
	}
}

[[nodiscard]] TextWithEntities BuildHighlightedSnippet(
		const QString &raw,
		const std::vector<std::string> &terms) {
	const auto compact = raw.simplified().left(160);
	const auto utf8 = compact.toStdString();
	const auto spans = MultiQueryParser::FindHighlightSpans(utf8, terms);
	TextWithEntities out;
	out.text = compact;
	if (spans.empty()) {
		return out;
	}
	for (const auto &sp : spans) {
		const auto prefixU16 = QString::fromUtf8(utf8.data(), int(sp.start)).size();
		const auto lenU16 = QString::fromUtf8(utf8.data() + sp.start, int(sp.length)).size();
		if (lenU16 > 0 && prefixU16 + lenU16 <= compact.size()) {
			out.entities.push_back(EntityInText(EntityType::Bold, prefixU16, lenU16));
		}
	}
	return out;
}

// Live KPI Header Banner inside Search+ & Online Filter
class SearchHeroBanner final : public Ui::RpWidget {
public:
	SearchHeroBanner(QWidget *parent, QString subtitle, bool isGroup, Fn<void()> onRefresh)
	: RpWidget(parent)
	, _subtitle(std::move(subtitle))
	, _isGroup(isGroup)
	, _onRefresh(std::move(onRefresh)) {
		setMouseTracking(true);
		resize(width(), isGroup ? 58 : 34);
	}

	void setStats(int onlineNow, int active15m, int scannedMembers, int loadedMsgs, bool syncing) {
		_onlineNow = onlineNow;
		_active15m = active15m;
		_scannedMembers = scannedMembers;
		_loadedMsgs = loadedMsgs;
		_syncing = syncing;
		update();
	}

protected:
	int resizeGetHeight(int newWidth) override {
		return _isGroup ? 58 : 34;
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto padX = 16;
		if (!_isGroup) {
			p.setFont(st::dialogsDateFont);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				QRect(padX, 4, std::max(0, width() - padX * 2), 24),
				Qt::AlignVCenter | Qt::AlignLeft,
				_subtitle);
			return;
		}

		// Top subtitle + Refresh button
		p.setFont(st::dialogsDateFont);
		const auto refText = _syncing ? u"Syncing..."_q : u"Refresh Live"_q;
		const auto refW = st::dialogsDateFont->width(refText) + 18;
		_refreshRect = QRect(width() - padX - refW, 4, refW, 22);
		p.setPen(Qt::NoPen);
		p.setBrush(_hoverRef && !_syncing
			? st::windowBgActive->c
			: QColor(0x3B, 0x82, 0xF6, 32));
		p.drawRoundedRect(_refreshRect, 7, 7);
		p.setPen(_hoverRef && !_syncing ? Qt::white : QColor(0x3B, 0x82, 0xF6));
		p.drawText(_refreshRect, Qt::AlignCenter, refText);

		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		const auto titleAvail = std::max(0, _refreshRect.left() - padX - 8);
		p.drawText(
			QRect(padX, 4, titleAvail, 22),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(_subtitle, titleAvail));

		// KPI Pill Row
		struct Kpi {
			QString text;
			QColor color;
			bool hasDot = false;
		};
		const std::vector<Kpi> kpis = {
			{ u"Online: %1"_q.arg(_onlineNow), QColor(0x22, 0xC5, 0x5E), true },
			{ u"Active <15m: %1"_q.arg(_active15m), QColor(0xF5, 0x9E, 0x0B), true },
			{ u"Scanned: %1"_q.arg(_scannedMembers), QColor(0x3B, 0x82, 0xF6), false },
			{ u"Msgs: %1"_q.arg(_loadedMsgs), QColor(0x8B, 0x5C, 0xF6), false },
		};
		p.setFont(st::dialogsDateFont);
		auto x = padX;
		const auto y = 31;
		for (const auto &k : kpis) {
			const auto dotW = k.hasDot ? 10 : 0;
			const auto w = st::dialogsDateFont->width(k.text) + 14 + dotW;
			if (x + w > width() - padX) break;
			const auto r = QRect(x, y, w, 21);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(k.color.red(), k.color.green(), k.color.blue(), 30));
			p.drawRoundedRect(r, 7, 7);
			auto tx = r.left() + 7;
			if (k.hasDot) {
				p.setBrush(k.color);
				p.drawEllipse(tx, r.center().y() - 3, 6, 6);
				tx += 10;
			}
			p.setPen(k.color);
			p.drawText(QRect(tx, r.top(), r.right() - tx - 5, r.height()), Qt::AlignVCenter | Qt::AlignLeft, k.text);
			x += w + 6;
		}
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto over = _isGroup && !_syncing && _refreshRect.contains(e->pos());
		if (_hoverRef != over) {
			_hoverRef = over;
			setCursor(over ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hoverRef) {
			_hoverRef = false;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton && _isGroup && !_syncing && _refreshRect.contains(e->pos())) {
			if (_onRefresh) _onRefresh();
		}
	}

private:
	QString _subtitle;
	bool _isGroup = false;
	Fn<void()> _onRefresh;
	QRect _refreshRect;
	int _onlineNow = 0;
	int _active15m = 0;
	int _scannedMembers = 0;
	int _loadedMsgs = 0;
	bool _syncing = false;
	bool _hoverRef = false;

};

// Segmented Tab Strip
class SearchTabBar final : public Ui::RpWidget {
public:
	SearchTabBar(QWidget *parent, std::vector<QString> labels, Fn<void(int)> onChange)
	: RpWidget(parent)
	, _labels(std::move(labels))
	, _onChange(std::move(onChange)) {
		setMouseTracking(true);
		resize(width(), 38);
	}

	void setActive(int idx) {
		if (idx >= 0 && idx < int(_labels.size()) && _active != idx) {
			_active = idx;
			update();
		}
	}

	void setLabel(int idx, const QString &label) {
		if (idx >= 0 && idx < int(_labels.size()) && _labels[idx] != label) {
			_labels[idx] = label;
			update();
		}
	}

protected:
	int resizeGetHeight(int newWidth) override {
		return 38;
	}

	void paintEvent(QPaintEvent *e) override {		auto p = Painter(this);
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
				p.setBrush(i == 0 ? QColor(0x22, 0xC5, 0x5E) : st::windowBgActive->c);
				p.drawRoundedRect(r, 7, 7);
			} else if (hov) {
				p.setPen(Qt::NoPen);
				p.setBrush(st::windowBgOver);
				p.drawRoundedRect(r, 7, 7);
			}
			p.setPen(act ? Qt::white : st::windowFg->c);
			p.drawText(r, Qt::AlignCenter, st::dialogsDateFont->elided(_labels[i], std::max(0, r.width() - 6)));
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

	void leaveEventHook(QEvent *e) override {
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

// Sub-filter chip strip inside tabs
class ChipStrip final : public Ui::RpWidget {
public:
	struct Chip {
		QString label;
		QColor accent;
		bool active = false;
		Fn<void()> onClick;
	};

	ChipStrip(QWidget *parent, std::vector<Chip> chips)
	: RpWidget(parent)
	, _chips(std::move(chips)) {
		setMouseTracking(true);
		const auto h = computeLayout(480);
		resize(480, h);
	}

protected:
	int resizeGetHeight(int newWidth) override {
		return computeLayout(newWidth);
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		p.setFont(st::dialogsDateFont);
		for (auto i = 0; i < int(_chips.size()); ++i) {
			const auto &c = _chips[i];
			const auto &r = _rects[i];
			const auto hov = (i == _hovered);
			p.setPen(c.active
				? Qt::NoPen
				: QPen(QColor(c.accent.red(), c.accent.green(), c.accent.blue(), 80), 1.0));
			p.setBrush(c.active
				? c.accent
				: hov
				? st::windowBgOver->c
				: QColor(c.accent.red(), c.accent.green(), c.accent.blue(), 24));
			p.drawRoundedRect(r, 11, 11);
			p.setPen(c.active ? Qt::white : st::windowFg->c);
			p.drawText(r, Qt::AlignCenter, c.label);
		}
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

	void leaveEventHook(QEvent *e) override {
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
				if (_chips[i].onClick) _chips[i].onClick();
				return;
			}
		}
	}

private:
	int computeLayout(int availWidth) {
		_rects.resize(_chips.size());
		if (_chips.empty()) {
			return 0;
		}
		const auto padX = 16;
		const auto gap = 6;
		const auto h = 23;
		const auto maxRight = std::max(availWidth - padX, 240);
		auto x = padX;
		auto y = 6;
		for (auto i = 0; i < int(_chips.size()); ++i) {
			const auto w = st::dialogsDateFont->width(_chips[i].label) + 18;
			if (x > padX && x + w > maxRight) {
				x = padX;
				y += h + gap;
			}
			_rects[i] = QRect(x, y, w, h);
			x += w + gap;
		}
		return y + h + 6;
	}

	std::vector<Chip> _chips;
	std::vector<QRect> _rects;
	int _hovered = -1;

};

// Single-row horizontally scrollable Saved Search+ Presets bar (+ Save + clickable pills with ×)
class SavedPresetsBar final : public Ui::RpWidget {
public:
	SavedPresetsBar(
		QWidget *parent,
		Fn<void()> onSaveCurrent,
		Fn<void(QString)> onApplyPreset,
		Fn<void(QString)> onDeletePreset)
	: RpWidget(parent)
	, _onSaveCurrent(std::move(onSaveCurrent))
	, _onApplyPreset(std::move(onApplyPreset))
	, _onDeletePreset(std::move(onDeletePreset)) {
		setMouseTracking(true);
		resize(width(), 34);
	}

	void setPresets(std::vector<UnifiedSettings::SavedSearchPreset> presets) {
		_presets = std::move(presets);
		_hovered = -1;
		_hoverDelete = false;
		layoutPills(width());
		update();
	}

protected:
	int resizeGetHeight(int newWidth) override {
		layoutPills(newWidth);
		return 34;
	}

	void resizeEvent(QResizeEvent *) override {
		layoutPills(width());
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		p.save();
		p.setClipRect(QRect(4, 0, std::max(0, width() - 8), height() - st::lineWidth));
		p.setFont(st::dialogsDateFont);

		// Pill 0: "+ Save" button
		const auto saveRect = _saveRect.translated(-_scrollX, 0);
		if (saveRect.right() >= 0 && saveRect.left() <= width()) {
			const auto blue = st::windowBgActive->c;
			p.setPen(QPen(QColor(blue.red(), blue.green(), blue.blue(), 110), 1.0));
			p.setBrush(_hoverSave ? blue : QColor(blue.red(), blue.green(), blue.blue(), 28));
			p.drawRoundedRect(saveRect, 11, 11);
			p.setPen(_hoverSave ? Qt::white : blue);
			p.drawText(saveRect, Qt::AlignCenter, Tr(u"+ Save"_q, u"+ حفظ"_q));
		}

		// Saved preset pills
		const auto violet = QColor(0x8B, 0x5C, 0xF6);
		for (auto i = 0; i < int(_presets.size()); ++i) {
			const auto r = _pillRects[i].translated(-_scrollX, 0);
			if (r.right() < 0 || r.left() > width()) continue;
			const auto hov = (i == _hovered) && !_dragMoved;
			p.setPen(QPen(QColor(violet.red(), violet.green(), violet.blue(), 80), 1.0));
			p.setBrush(hov
				? QColor(violet.red(), violet.green(), violet.blue(), 46)
				: QColor(violet.red(), violet.green(), violet.blue(), 22));
			p.drawRoundedRect(r, 11, 11);

			const auto delR = _delRects[i].translated(-_scrollX, 0);
			const auto textW = std::max(0, delR.left() - (r.left() + 9) - 2);
			p.setPen(st::windowFg);
			p.drawText(
				QRect(r.left() + 9, r.top(), textW, r.height()),
				Qt::AlignVCenter | Qt::AlignLeft,
				st::dialogsDateFont->elided(IsolateBidi(_presets[i].label), textW));

			const auto delHov = hov && _hoverDelete;
			if (delHov) {
				p.setPen(Qt::NoPen);
				p.setBrush(QColor(0xEF, 0x44, 0x44, 200));
				p.drawEllipse(delR);
			}
			p.setPen(delHov ? Qt::white : st::windowSubTextFg->c);
			p.drawText(delR, Qt::AlignCenter, u"×"_q);
		}
		p.restore();

		const auto maxS = maxScrollX();
		if (maxS > 0) {
			const auto bg = st::boxBg->c;
			const auto bgTrans = QColor(bg.red(), bg.green(), bg.blue(), 0);
			if (_scrollX > 2) {
				QLinearGradient lg(0, 0, 24, 0);
				lg.setColorAt(0.0, bg);
				lg.setColorAt(1.0, bgTrans);
				p.fillRect(QRect(0, 0, 24, height() - st::lineWidth), lg);
				p.setPen(QPen(_hoverLeft ? st::windowFg->c : st::windowSubTextFg->c, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
				const auto cy = height() / 2.0;
				p.drawLine(QPointF(10.0, cy - 3.5), QPointF(6.5, cy));
				p.drawLine(QPointF(6.5, cy), QPointF(10.0, cy + 3.5));
			}
			if (_scrollX < maxS - 2) {
				QLinearGradient rg(width() - 24, 0, width(), 0);
				rg.setColorAt(0.0, bgTrans);
				rg.setColorAt(1.0, bg);
				p.fillRect(QRect(width() - 24, 0, 24, height() - st::lineWidth), rg);
				p.setPen(QPen(_hoverRight ? st::windowFg->c : st::windowSubTextFg->c, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
				const auto cy = height() / 2.0;
				const auto rx = width() - 10.0;
				p.drawLine(QPointF(rx, cy - 3.5), QPointF(rx + 3.5, cy));
				p.drawLine(QPointF(rx + 3.5, cy), QPointF(rx, cy + 3.5));
			}
		}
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
		if (maxS > 0 && _scrollX > 2 && e->pos().x() <= 20) {
			setScrollX(_scrollX - std::max(80, width() / 2));
			return;
		}
		if (maxS > 0 && _scrollX < maxS - 2 && e->pos().x() >= width() - 20) {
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
		const auto overL = (maxS > 0 && _scrollX > 2 && e->pos().x() <= 20);
		const auto overR = (maxS > 0 && _scrollX < maxS - 2 && e->pos().x() >= width() - 20);
		const auto pt = e->pos() + QPoint(_scrollX, 0);
		const auto overSave = !overL && !overR && _saveRect.contains(pt);
		auto found = -1;
		auto overDel = false;
		if (!overL && !overR && !overSave) {
			for (auto i = 0; i < int(_pillRects.size()); ++i) {
				if (_pillRects[i].contains(pt)) {
					found = i;
					overDel = _delRects[i].contains(pt);
					break;
				}
			}
		}
		if (_hovered != found || _hoverSave != overSave || _hoverDelete != overDel
			|| _hoverLeft != overL || _hoverRight != overR) {
			_hovered = found;
			_hoverSave = overSave;
			_hoverDelete = overDel;
			_hoverLeft = overL;
			_hoverRight = overR;
			setCursor((found >= 0 || overSave || overL || overR) ? style::cur_pointer : style::cur_default);
			if (found >= 0 && !overDel) {
				setToolTip(_presets[found].query);
			} else {
				setToolTip(QString());
			}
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
		if (_saveRect.contains(pt)) {
			if (_onSaveCurrent) _onSaveCurrent();
			return;
		}
		for (auto i = 0; i < int(_pillRects.size()); ++i) {
			if (_pillRects[i].contains(pt)) {
				if (_delRects[i].contains(pt)) {
					if (_onDeletePreset) _onDeletePreset(_presets[i].id);
				} else {
					if (_onApplyPreset) _onApplyPreset(_presets[i].query);
				}
				return;
			}
		}
	}

	void leaveEventHook(QEvent *) override {
		if (_hovered >= 0 || _hoverSave || _hoverDelete || _hoverLeft || _hoverRight) {
			_hovered = -1;
			_hoverSave = _hoverDelete = _hoverLeft = _hoverRight = false;
			setToolTip(QString());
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
		const auto y = 5;
		const auto h = 23;
		const auto gap = 6;
		auto x = 16;

		const auto saveLbl = Tr(u"+ Save"_q, u"+ حفظ"_q);
		const auto saveW = st::dialogsDateFont->width(saveLbl) + 16;
		_saveRect = QRect(x, y, saveW, h);
		x += saveW + gap;

		_pillRects.resize(_presets.size());
		_delRects.resize(_presets.size());
		for (auto i = 0; i < int(_presets.size()); ++i) {
			const auto labelW = std::min(st::dialogsDateFont->width(_presets[i].label), 130);
			const auto pw = 9 + labelW + 4 + 16 + 4;
			_pillRects[i] = QRect(x, y, pw, h);
			_delRects[i] = QRect(x + pw - 20, y + (h - 16) / 2, 16, 16);
			x += pw + gap;
		}
		_contentWidth = x + 16 - gap;
		_scrollX = std::clamp(_scrollX, 0, std::max(0, _contentWidth - w));
	}

	std::vector<UnifiedSettings::SavedSearchPreset> _presets;
	QRect _saveRect;
	std::vector<QRect> _pillRects;
	std::vector<QRect> _delRects;
	Fn<void()> _onSaveCurrent;
	Fn<void(QString)> _onApplyPreset;
	Fn<void(QString)> _onDeletePreset;
	int _contentWidth = 0;
	int _scrollX = 0;
	int _hovered = -1;
	bool _hoverSave = false;
	bool _hoverDelete = false;
	bool _hoverLeft = false;
	bool _hoverRight = false;
	bool _dragActive = false;
	bool _dragMoved = false;
	int _dragStartX = 0;
	int _dragStartScrollX = 0;
};

// Rich Member Intelligence Card with optional Bulk DM checkbox, Avatar, live Online dot, Status Pill, and Msgs/Profile/DM buttons
class MemberIntelCard final : public Ui::RpWidget {
public:
	MemberIntelCard(
		QWidget *parent,
		base::weak_ptr<Main::Session> session,
		MemberIntel info,
		bool selected,
		Fn<void()> onShowMsgs,
		Fn<void()> onOpenProfile,
		Fn<void()> onOpenDm,
		bool showBulkCheck = false,
		bool bulkChecked = false,
		Fn<void()> onToggleBulk = nullptr)
	: RpWidget(parent)
	, _session(std::move(session))
	, _info(std::move(info))
	, _selected(selected)
	, _showBulkCheck(showBulkCheck)
	, _bulkChecked(bulkChecked)
	, _onShowMsgs(std::move(onShowMsgs))
	, _onOpenProfile(std::move(onOpenProfile))
	, _onOpenDm(std::move(onOpenDm))
	, _onToggleBulk(std::move(onToggleBulk)) {
		setMouseTracking(true);
		resize(width(), 62);
	}

	void setBulkChecked(bool checked) {
		if (_bulkChecked != checked) {
			_bulkChecked = checked;
			update();
		}
	}

	[[nodiscard]] UserId userId() const noexcept {
		return _info.userId;
	}

protected:
	int resizeGetHeight(int newWidth) override {
		return 62;
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto card = rect().adjusted(16, 3, -16, -3);
		p.setPen(QPen(
			(_selected || _bulkChecked)
				? (_bulkChecked ? QColor(0x22, 0xC5, 0x5E) : st::windowBgActive->c)
				: (_hoverCard ? _info.statusColor : st::windowBgOver->c),
			(_selected || _bulkChecked) ? 1.4 : 1.0));
		p.setBrush(_hoverCard ? st::windowBgOver : st::windowBg);
		p.drawRoundedRect(card, 10, 10);

		auto photoX = card.left() + 10;
		if (_showBulkCheck) {
			const auto cbSize = 18;
			const auto cbY = card.top() + (card.height() - cbSize) / 2;
			_checkRect = QRect(photoX, cbY, cbSize, cbSize);
			const auto green = QColor(0x22, 0xC5, 0x5E);
			p.setPen(_bulkChecked
				? Qt::NoPen
				: QPen(_hoverCheck ? green : st::windowSubTextFg->c, 1.4));
			p.setBrush(_bulkChecked ? green : QColor(0, 0, 0, 0));
			p.drawRoundedRect(_checkRect, 5, 5);
			if (_bulkChecked) {
				p.setPen(QPen(Qt::white, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
				p.drawLine(QPointF(_checkRect.left() + 4.5, _checkRect.center().y()),
					QPointF(_checkRect.left() + 7.5, _checkRect.bottom() - 4.5));
				p.drawLine(QPointF(_checkRect.left() + 7.5, _checkRect.bottom() - 4.5),
					QPointF(_checkRect.right() - 4.0, _checkRect.top() + 5.0));
			}
			photoX += cbSize + 8;
		} else {
			_checkRect = QRect();
		}

		// Avatar
		const auto photoSize = 38;
		const auto photoY = card.top() + (card.height() - photoSize) / 2;
		const auto s = _session.get();
		const auto u = (s && _info.userId) ? s->data().userLoaded(_info.userId) : nullptr;
		if (u) {
			u->paintUserpicLeft(p, _userpic, photoX, photoY, width(), photoSize);
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(_info.statusColor);
			p.drawEllipse(photoX, photoY, photoSize, photoSize);
			p.setPen(Qt::white);
			p.setFont(st::semiboldFont);
			p.drawText(QRect(photoX, photoY, photoSize, photoSize), Qt::AlignCenter, _info.name.left(1).toUpper());
		}

		// Live status dot on avatar corner
		if (_info.tier == MemberStatusTier::OnlineNow || _info.tier == MemberStatusTier::ActiveRecent15m) {
			p.setPen(QPen(st::windowBg->c, 2.0));
			p.setBrush(_info.statusColor);
			p.drawEllipse(photoX + photoSize - 10, photoY + photoSize - 10, 11, 11);
		}

		const auto left = photoX + photoSize + 10;
		const auto right = card.right() - 10;

		// Right-side compact action buttons (Row 2) + Status Pill (Row 1)
		p.setFont(st::dialogsDateFont);

		// Top-right: Status Pill + Msg count
		const auto statusW = std::min(108, st::dialogsDateFont->width(_info.statusText) + 14);
		const auto statusRect = QRect(right - statusW, card.top() + 7, statusW, 19);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(_info.statusColor.red(), _info.statusColor.green(), _info.statusColor.blue(), 34));
		p.drawRoundedRect(statusRect, 6, 6);
		p.setPen(_info.statusColor);
		p.drawText(statusRect, Qt::AlignCenter, st::dialogsDateFont->elided(_info.statusText, statusW - 8));

		auto nameRight = statusRect.left() - 6;
		if (_info.messageCount > 0) {
			const auto mcStr = u"%1 msgs"_q.arg(_info.messageCount);
			const auto mcW = st::dialogsDateFont->width(mcStr) + 12;
			const auto mcRect = QRect(nameRight - mcW, card.top() + 7, mcW, 19);
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowBgOver);
			p.drawRoundedRect(mcRect, 6, 6);
			p.setPen(st::windowSubTextFg);
			p.drawText(mcRect, Qt::AlignCenter, mcStr);
			nameRight = mcRect.left() - 6;
		}

		// Name (BiDi-isolated)
		const auto nameAvail = std::max(0, nameRight - left);
		const auto nameDisplay = _info.isPremium
			? (IsolateBidi(_info.name) + u" ★"_q)
			: IsolateBidi(_info.name);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(left, card.top() + 6, nameAvail, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(nameDisplay, nameAvail));

		// Bottom-right quick action pills: [Msgs] [Profile] [DM]
		p.setFont(st::dialogsDateFont);
		const auto drawMiniBtn = [&](int rightX, const QString &lbl, bool hovered, QColor accent) -> QRect {
			const auto w = st::dialogsDateFont->width(lbl) + 14;
			const auto r = QRect(rightX - w, card.bottom() - 25, w, 19);
			p.setPen(Qt::NoPen);
			p.setBrush(hovered ? accent : QColor(accent.red(), accent.green(), accent.blue(), 30));
			p.drawRoundedRect(r, 6, 6);
			p.setPen(hovered ? Qt::white : accent);
			p.drawText(r, Qt::AlignCenter, lbl);
			return r;
		};

		_dmRect = drawMiniBtn(right, u"DM"_q, _hoverDm, QColor(0x10, 0xB9, 0x81));
		_profileRect = drawMiniBtn(_dmRect.left() - 5, u"Profile"_q, _hoverProfile, QColor(0x8B, 0x5C, 0xF6));
		_msgsRect = drawMiniBtn(_profileRect.left() - 5, u"Msgs"_q, _hoverMsgs, st::windowBgActive->c);

		// Bottom-left handle / left-member badge
		auto metaStr = _info.username;
		if (!_info.isCurrentMember) {
			metaStr = u"Left member · "_q + metaStr;
		}
		const auto metaAvail = std::max(0, _msgsRect.left() - left - 6);
		p.setPen(!_info.isCurrentMember ? QColor(0xEF, 0x44, 0x44) : st::windowSubTextFg->c);
		p.drawText(
			QRect(left, card.bottom() - 25, metaAvail, 19),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(metaStr, metaAvail));
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto pos = e->pos();
		const auto hc = rect().adjusted(16, 3, -16, -3).contains(pos);
		const auto hcb = _showBulkCheck && _checkRect.adjusted(-4, -4, 4, 4).contains(pos);
		const auto hm = _msgsRect.contains(pos);
		const auto hp = _profileRect.contains(pos);
		const auto hd = _dmRect.contains(pos);
		if (hc != _hoverCard || hcb != _hoverCheck || hm != _hoverMsgs || hp != _hoverProfile || hd != _hoverDm) {
			_hoverCard = hc;
			_hoverCheck = hcb;
			_hoverMsgs = hm;
			_hoverProfile = hp;
			_hoverDm = hd;
			setCursor(hc ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hoverCard || _hoverCheck || _hoverMsgs || _hoverProfile || _hoverDm) {
			_hoverCard = _hoverCheck = _hoverMsgs = _hoverProfile = _hoverDm = false;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) return;
		const auto pos = e->pos();
		if (_showBulkCheck && _checkRect.adjusted(-4, -4, 4, 4).contains(pos)) {
			if (_onToggleBulk) _onToggleBulk();
			return;
		}
		if (_dmRect.contains(pos)) {
			if (_onOpenDm) _onOpenDm();
			return;
		}
		if (_profileRect.contains(pos)) {
			if (_onOpenProfile) _onOpenProfile();
			return;
		}
		if (_msgsRect.contains(pos) || rect().adjusted(16, 3, -16, -3).contains(pos)) {
			if (_onShowMsgs) _onShowMsgs();
		}
	}

private:
	base::weak_ptr<Main::Session> _session;
	MemberIntel _info;
	bool _selected = false;
	bool _showBulkCheck = false;
	bool _bulkChecked = false;
	Fn<void()> _onShowMsgs;
	Fn<void()> _onOpenProfile;
	Fn<void()> _onOpenDm;
	Fn<void()> _onToggleBulk;
	mutable Ui::PeerUserpicView _userpic;
	QRect _checkRect;
	QRect _msgsRect;
	QRect _profileRect;
	QRect _dmRect;
	bool _hoverCard = false;
	bool _hoverCheck = false;
	bool _hoverMsgs = false;
	bool _hoverProfile = false;
	bool _hoverDm = false;

};

// Rich Clickable Message Feed Card
class MessageFeedCard final : public Ui::RpWidget {
public:
	MessageFeedCard(
		QWidget *parent,
		base::weak_ptr<Main::Session> session,
		UserId senderId,
		QString senderName,
		QString timeStr,
		QString snippet,
		bool isOnline,
		Fn<void()> onJump)
	: RpWidget(parent)
	, _session(std::move(session))
	, _senderId(senderId)
	, _senderName(std::move(senderName))
	, _timeStr(std::move(timeStr))
	, _snippet(std::move(snippet))
	, _isOnline(isOnline)
	, _onJump(std::move(onJump)) {
		setMouseTracking(true);
		setCursor(style::cur_pointer);
		resize(width(), 56);
	}

protected:
	int resizeGetHeight(int newWidth) override {
		return 56;
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto card = rect().adjusted(16, 3, -16, -3);
		p.setPen(Qt::NoPen);
		p.setBrush(_hovered ? st::windowBgOver : st::windowBg);
		p.drawRoundedRect(card, 9, 9);

		const auto photoSize = 34;
		const auto px = card.left() + 10;
		const auto py = card.top() + (card.height() - photoSize) / 2;
		const auto s = _session.get();
		const auto u = (s && _senderId) ? s->data().userLoaded(_senderId) : nullptr;
		if (u) {
			u->paintUserpicLeft(p, _userpic, px, py, width(), photoSize);
		} else {
			p.setBrush(st::windowBgActive);
			p.drawEllipse(px, py, photoSize, photoSize);
			p.setPen(Qt::white);
			p.setFont(st::semiboldFont);
			p.drawText(QRect(px, py, photoSize, photoSize), Qt::AlignCenter, _senderName.left(1).toUpper());
		}

		if (_isOnline) {
			p.setPen(QPen(st::windowBg->c, 1.8));
			p.setBrush(QColor(0x22, 0xC5, 0x5E));
			p.drawEllipse(px + photoSize - 9, py + photoSize - 9, 10, 10);
		}

		const auto left = px + photoSize + 10;
		const auto right = card.right() - 10;

		p.setFont(st::dialogsDateFont);
		const auto timeW = st::dialogsDateFont->width(_timeStr);
		p.setPen(st::windowSubTextFg);
		p.drawText(QRect(right - timeW, card.top() + 6, timeW, 18), Qt::AlignVCenter | Qt::AlignRight, _timeStr);

		const auto nameAvail = std::max(0, right - timeW - 8 - left);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(left, card.top() + 6, nameAvail, 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(IsolateBidi(_senderName), nameAvail));

		p.setFont(st::dialogsTextFont);
		p.setPen(st::windowSubTextFg);
		const auto snipAvail = std::max(0, right - left);
		p.drawText(
			QRect(left, card.top() + 26, snipAvail, 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsTextFont->elided(_snippet, snipAvail));
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		if (!_hovered) {
			_hovered = true;
			update();
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hovered) {
			_hovered = false;
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton && _onJump) {
			_onJump();
		}
	}

private:
	base::weak_ptr<Main::Session> _session;
	UserId _senderId = 0;
	QString _senderName;
	QString _timeStr;
	QString _snippet;
	bool _isOnline = false;
	Fn<void()> _onJump;
	mutable Ui::PeerUserpicView _userpic;
	bool _hovered = false;

};

} // namespace

void ShowSearchPlusBox(
		not_null<Window::SessionController*> controller,
		History *targetHistory) {
	const auto intel = UnifiedSettings::Store::Instance().intelligence();
	if (!intel.searchPlusEnabled) {
		controller->showToast(Tr(
			u"Search+ is disabled in Unified Tools settings."_q,
			u"البحث المتقدم معطّل في الإعدادات."_q));
		return;
	}

	const auto session = &controller->session();
	const auto weakCtrl = base::make_weak(controller);
	const auto weakSession = base::make_weak(session);
	const auto targetPeerId = targetHistory ? targetHistory->peer->id : PeerId(0);
	const auto isGroup = targetHistory
		&& (targetHistory->peer->isChat() || targetHistory->peer->isMegagroup());
	const auto targetTitle = targetHistory ? targetHistory->peer->name() : QString();

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(isGroup
			? Tr(u"Search+ & Online Group Intelligence"_q, u"البحث المتقدم واستخبارات الأونلاين"_q)
			: Tr(u"Search+ (Multi-Query & Entity Lookup)"_q, u"البحث المتقدم والبحث بالمعرّف/الرقم"_q)));
		box->setWidth(520);

		enum class OnlineSubMode {
			OnlineNow,
			Active15m,
			OnlineSpoke,
		};
		enum class MemberSortMode {
			OnlineFirst,
			MostActive,
			RecentlySeen,
			LeftOnly,
			BotsOnly,
		};
		enum class FeedFilterMode {
			OnlineOnly,
			AllLoaded,
			Active15m,
			LeftMembers,
			SelectedMember,
		};

		struct State {
			int activeTab = 0; // Group: 0=Online, 1=Messages, 2=Members, 3=Search+
			OnlineSubMode onlineSub = OnlineSubMode::OnlineNow;
			MemberSortMode memberSort = MemberSortMode::OnlineFirst;
			FeedFilterMode feedFilter = FeedFilterMode::OnlineOnly;
			bool hideBots = true;
			bool syncingLive = false;
			uint64 selectedSenderId = 0;
			QString selectedSenderName;
			GroupBulkSelectCore bulkSelect;
			std::vector<QPointer<MemberIntelCard>> visibleCards;
			QPointer<Ui::SlideWrap<BulkSelectionBottomBar>> bottomBulkWrap;
			QPointer<BulkSelectionBottomBar> bottomBulkBar;

			// Live participants fetched from server + loaded messages
			std::unordered_set<uint64> serverParticipantIds;
			bool serverParticipantsLoaded = false;
			std::vector<GroupMessageRef> serverFetchedMsgs;
			std::unordered_map<int64_t, QString> serverFetchedSnippets;
			std::unordered_map<int64_t, QString> serverFetchedSenderNames;
			std::vector<GroupMessageRef> loadedGroupMsgs;
			std::unordered_map<int64_t, QString> msgSnippets;
			std::unordered_map<int64_t, QString> msgSenderNames;
			std::unordered_map<uint64, int> msgCountByUser;
			std::unordered_map<uint64, int64_t> lastMsgDateByUser;

			// Search+ multi-query / entity lookup state
			std::map<std::pair<uint64, int64_t>, SearchResultEntry> mergedMap;
			std::vector<SearchResultEntry> sortedResults;
			std::vector<std::string> activeTerms;
			std::vector<UserId> leftUserCandidateIds;

			// Request lifecycle
			std::vector<mtpRequestId> activeRequests;
			std::vector<mtpRequestId> syncRequests;
			std::unique_ptr<base::Timer> staggerTimer;
			std::unique_ptr<base::Timer> expirySweepTimer;
			std::unique_ptr<base::Timer> onlineDebounceTimer;
			std::shared_ptr<Fn<void()>> activeDispatch;
			int pendingRequests = 0;
			uint64 searchGen = 0;
			uint64 syncGen = 0;
			bool rebuildPending = false;
		};
		const auto st = std::make_shared<State>();
		st->activeTab = isGroup ? 0 : 3;
		st->bulkSelect.resetScope(session->userId().bare, targetPeerId.value);
		st->staggerTimer = std::make_unique<base::Timer>();

		const auto cancelSearchRequests = [=] {
			if (st->staggerTimer) st->staggerTimer->cancel();
			if (st->activeDispatch) {
				*st->activeDispatch = nullptr;
				st->activeDispatch.reset();
			}
			if (const auto s = weakSession.get()) {
				for (const auto reqId : st->activeRequests) {
					if (reqId) s->api().request(reqId).cancel();
				}
			}
			st->activeRequests.clear();
		};
		const auto cancelSyncRequests = [=] {
			if (const auto s = weakSession.get()) {
				for (const auto reqId : st->syncRequests) {
					if (reqId) s->api().request(reqId).cancel();
				}
			}
			st->syncRequests.clear();
		};
		const auto triggerLiveSyncFn = std::make_shared<Fn<void()>>();
		const auto weakTriggerSync = std::weak_ptr<Fn<void()>>(triggerLiveSyncFn);
		box->lifetime().add([=] {
			++st->searchGen;
			++st->syncGen;
			if (st->expirySweepTimer) {
				st->expirySweepTimer->cancel();
				st->expirySweepTimer.reset();
			}
			if (st->onlineDebounceTimer) {
				st->onlineDebounceTimer->cancel();
				st->onlineDebounceTimer.reset();
			}
			*triggerLiveSyncFn = nullptr;
			cancelSearchRequests();
			if (st->staggerTimer) {
				st->staggerTimer.reset();
			}
			cancelSyncRequests();
		});

		const auto weakBox = QPointer<Ui::GenericBox>(box.get());
		const auto rebuildFn = std::make_shared<Fn<void()>>();
		const auto runSearchFn = std::make_shared<Fn<void()>>();
		const auto weakRebuild = std::weak_ptr<Fn<void()>>(rebuildFn);
		const auto weakRunSearch = std::weak_ptr<Fn<void()>>(runSearchFn);
		box->lifetime().add([rebuildFn, runSearchFn] {
			*rebuildFn = nullptr;
			*runSearchFn = nullptr;
		});

		const auto scheduleRebuild = [=] {
			if (!weakBox || st->rebuildPending) return;
			st->rebuildPending = true;
			crl::on_main([=] {
				if (!weakBox) return;
				st->rebuildPending = false;
				if (const auto fn = weakRebuild.lock(); fn && *fn) {
					(*fn)();
				}
			});
		};

		// Pinned Top Section: Hero Banner + Search Input + Tab Strip
		auto pinnedTop = object_ptr<Ui::VerticalLayout>(box);

		const auto hero = pinnedTop->add(object_ptr<SearchHeroBanner>(
			pinnedTop,
			isGroup
				? targetTitle
				: Tr(u"Multi-query (word1|word2) · @user · Numeric ID · +phone · t.me/+invite"_q,
					 u"بحث متعدد (كلمة1|كلمة2) · @معرّف · ID رقمي · رقم هاتف · رابط دعوة"_q),
			isGroup,
			[weakTriggerSync] {
				if (const auto fn = weakTriggerSync.lock(); fn && *fn) {
					(*fn)();
				}
			}));
		const auto weakHero = QPointer<SearchHeroBanner>(hero);

		const auto delim = intel.multiQueryDelimiter.isEmpty() ? u"|"_q : intel.multiQueryDelimiter;
		const auto queryField = pinnedTop->add(
			object_ptr<Ui::InputField>(
				pinnedTop,
				st::defaultInputField,
				rpl::single(Tr(
					u"word1%1word2  ·  @user / ID / +phone / t.me/+invite"_q,
					u"كلمة1%1كلمة2  ·  @معرّف / ID / رقم هاتف / رابط دعوة"_q).arg(delim)),
				QString()),
			QMargins(16, 4, 16, 4));
		const auto weakQuery = QPointer<Ui::InputField>(queryField);

		const auto presetsBar = pinnedTop->add(object_ptr<SavedPresetsBar>(
			pinnedTop,
			[=] {
				if (!weakQuery) return;
				const auto qText = weakQuery->getLastText().trimmed();
				if (qText.isEmpty()) {
					if (const auto c = weakCtrl.get()) {
						c->showToast(Tr(
							u"Enter a search query first to save as a preset."_q,
							u"اكتب عبارة البحث أولاً لحفظها كاستعلام جاهز."_q));
					}
					return;
				}
				auto curIntel = UnifiedSettings::Store::Instance().intelligence();
				std::vector<SearchPresetCore> coreList;
				coreList.reserve(curIntel.savedPresets.size());
				for (const auto &p : curIntel.savedPresets) {
					coreList.push_back(SearchPresetCore{
						p.id.toStdString(),
						p.label.toStdString(),
						p.query.toStdString(),
					});
				}
				if (!AddOrUpdateSearchPreset(coreList, "", qText.toStdString())) {
					if (const auto c = weakCtrl.get()) {
						c->showToast(Tr(
							u"Preset limit reached (max 30). Delete an old preset first."_q,
							u"تم بلوغ الحد الأقصى (30 استعلاماً). احذف استعلاماً قديماً أولاً."_q));
					}
					return;
				}
				curIntel.savedPresets.clear();
				curIntel.savedPresets.reserve(coreList.size());
				for (const auto &cp : coreList) {
					curIntel.savedPresets.push_back(UnifiedSettings::SavedSearchPreset{
						QString::fromStdString(cp.id),
						QString::fromStdString(cp.label),
						QString::fromStdString(cp.query),
					});
				}
				UnifiedSettings::Store::Instance().setIntelligence(curIntel);
				if (const auto c = weakCtrl.get()) {
					c->showToast(Tr(u"Saved Search+ preset!"_q, u"تم حفظ استعلام Search+!"_q));
				}
			},
			[weakQuery, weakRunSearch](QString presetQuery) {
				if (!weakQuery) return;
				weakQuery->setText(presetQuery);
				if (const auto fn = weakRunSearch.lock(); fn && *fn) {
					(*fn)();
				}
			},
			[weakCtrl](QString presetId) {
				auto curIntel = UnifiedSettings::Store::Instance().intelligence();
				std::vector<SearchPresetCore> coreList;
				coreList.reserve(curIntel.savedPresets.size());
				for (const auto &p : curIntel.savedPresets) {
					coreList.push_back(SearchPresetCore{
						p.id.toStdString(),
						p.label.toStdString(),
						p.query.toStdString(),
					});
				}
				if (RemoveSearchPresetById(coreList, presetId.toStdString())) {
					curIntel.savedPresets.clear();
					for (const auto &cp : coreList) {
						curIntel.savedPresets.push_back(UnifiedSettings::SavedSearchPreset{
							QString::fromStdString(cp.id),
							QString::fromStdString(cp.label),
							QString::fromStdString(cp.query),
						});
					}
					UnifiedSettings::Store::Instance().setIntelligence(curIntel);
					if (const auto c = weakCtrl.get()) {
						c->showToast(Tr(u"Removed saved preset"_q, u"تم حذف الاستعلام المحفوظ"_q));
					}
				}
			}));
		presetsBar->setPresets(intel.savedPresets);
		const auto weakPresetsBar = QPointer<SavedPresetsBar>(presetsBar);
		UnifiedSettings::Store::Instance().changes(
		) | rpl::on_next([weakPresetsBar] {
			if (weakPresetsBar) {
				weakPresetsBar->setPresets(UnifiedSettings::Store::Instance().intelligence().savedPresets);
			}
		}, box->lifetime());

		SearchTabBar *tabBarRaw = nullptr;
		if (isGroup) {
			tabBarRaw = pinnedTop->add(object_ptr<SearchTabBar>(
				pinnedTop,
				std::vector<QString>{
					Tr(u"Online (0)"_q, u"أونلاين (0)"_q),
					Tr(u"Messages"_q, u"الرسائل"_q),
					Tr(u"Members"_q, u"الأعضاء"_q),
					Tr(u"Search+"_q, u"بحث متقدم"_q),
				},
				[=](int idx) {
					st->activeTab = idx;
					if (weakBox) weakBox->scrollToY(0);
					scheduleRebuild();
				}));
		}
		const auto weakTabBar = QPointer<SearchTabBar>(tabBarRaw);
		box->setPinnedToTopContent(std::move(pinnedTop));

		// In-place sync for multi-select checkboxes + pinned bottom Bulk DM bar (Zero layout clear, Zero scroll jump!)
		const auto refreshBulkUiInPlace = [=] {
			if (!weakBox) return;
			for (const auto &card : st->visibleCards) {
				if (card) {
					card->setBulkChecked(st->bulkSelect.isSelected(card->userId().bare));
				}
			}
			const auto ss = weakSession.get();
			const auto nowS = base::unixtime::now();
			auto validCount = 0;
			auto coldCount = 0;
			if (ss) {
				for (const auto uidRaw : st->bulkSelect.selectedIds()) {
					const auto u = ss->data().userLoaded(UserId(uidRaw));
					if (!u) continue;
					const auto cand = MakeSelectCandidate(ss, u, nowS);
					if (!IsEligibleForManualBulkSelect(cand)) continue;
					++validCount;
					if (IsColdDmCandidate(cand)) {
						++coldCount;
					}
				}
			}
			const auto isFrozen = ss
				&& (Ayu::AccountHealth::ProtectionManager::Instance().modeFor(ss->userId().bare)
					== Ayu::AccountHealth::ProtectionMode::Frozen);
			if (st->bottomBulkBar) {
				st->bottomBulkBar->setCounts(validCount, coldCount, isFrozen);
			}
			if (st->bottomBulkWrap) {
				st->bottomBulkWrap->toggle(validCount > 0, anim::type::normal);
			}
		};

		const auto launchBulkDmFromSelection = [=] {
			const auto ss = weakSession.get();
			const auto cc = weakCtrl.get();
			if (!ss || !cc) return;
			const auto accId = ss->userId().bare;
			if (Ayu::AccountHealth::ProtectionManager::Instance().modeFor(accId)
				== Ayu::AccountHealth::ProtectionMode::Frozen) {
				cc->showToast(Tr(
					u"Blocked by PEER_FLOOD Auto-Freeze. Unfreeze this account in Account Health first."_q,
					u"تم الإيقاف بسبب التجميد التلقائي PEER_FLOOD. ألغِ التجميد من لوحة صحة الحساب أولاً."_q));
				return;
			}
			const auto nowS = base::unixtime::now();
			std::vector<GroupMemberSelectCandidate> rawCands;
			const auto &orderedUids = st->bulkSelect.orderedSelectedIds();
			rawCands.reserve(orderedUids.size());
			for (const auto uidRaw : orderedUids) {
				const auto u = ss->data().userLoaded(UserId(uidRaw));
				if (!u) continue;
				rawCands.push_back(MakeSelectCandidate(ss, u, nowS));
			}
			const auto summary = st->bulkSelect.buildFilteredSummary(rawCands, 200);
			if (summary.recipients.empty()) {
				cc->showToast(Tr(
					u"No eligible users selected for Bulk DM."_q,
					u"لا يوجد أعضاء مؤهلون محددون للإرسال الجماعي."_q));
				return;
			}
			if (int(rawCands.size()) > 200 && int(summary.recipients.size()) == 200) {
				cc->showToast(Tr(
					u"Capped Bulk DM batch to first 200 selected recipients."_q,
					u"تم تحديد دفعة الإرسال الجماعي بأول 200 مستلم محدد."_q));
			}
			std::vector<Ayu::BulkSend::Recipient> recs;
			recs.reserve(summary.recipients.size());
			for (const auto &fc : summary.recipients) {
				Ayu::BulkSend::Recipient r;
				r.userId = fc.userId;
				r.displayName = QString::fromStdString(fc.displayName);
				r.firstName = QString::fromStdString(fc.firstName);
				r.username = QString::fromStdString(fc.username);
				recs.push_back(std::move(r));
			}
			Ayu::BulkSend::OpenWithRecipients(
				cc,
				std::move(recs),
				targetTitle,
				[st, refreshBulkUiInPlace] {
					st->bulkSelect.clear();
					refreshBulkUiInPlace();
				});
		};

		if (isGroup) {
			auto bottomWrap = object_ptr<Ui::SlideWrap<BulkSelectionBottomBar>>(
				box,
				object_ptr<BulkSelectionBottomBar>(
					box,
					[=] {
						st->bulkSelect.clear();
						refreshBulkUiInPlace();
					},
					launchBulkDmFromSelection));
			bottomWrap->toggle(false, anim::type::instant);
			st->bottomBulkBar = QPointer<BulkSelectionBottomBar>(bottomWrap->entity());
			st->bottomBulkWrap = QPointer<Ui::SlideWrap<BulkSelectionBottomBar>>(bottomWrap.data());
			box->setPinnedToBottomContent(std::move(bottomWrap));
		}

		const auto resultsWrap = box->verticalLayout()->add(
			object_ptr<Ui::VerticalLayout>(box));
		const auto weakResults = QPointer<Ui::VerticalLayout>(resultsWrap);

		const auto seedLoadedHistory = [=] {
			const auto s = weakSession.get();
			if (!isGroup || !s || !targetPeerId) return;
			const auto history = s->data().historyLoaded(targetPeerId);
			if (!history || !history->peer) return;

			st->loadedGroupMsgs.clear();
			st->msgSnippets.clear();
			st->msgSenderNames.clear();
			st->msgCountByUser.clear();
			st->lastMsgDateByUser.clear();

			// Also seed known participants from local cache before server response arrives (bounded)
			constexpr std::size_t kMaxParticipantSeed = 2000;
			if (!st->serverParticipantsLoaded) {
				if (const auto chat = history->peer->asChat()) {
					for (const auto &u : chat->participants) {
						if (!u) continue;
						st->serverParticipantIds.insert(peerToUser(u->id).bare);
						if (st->serverParticipantIds.size() >= kMaxParticipantSeed) break;
					}
				} else if (const auto ch = history->peer->asChannel()) {
					if (ch->mgInfo) {
						for (const auto &u : ch->mgInfo->lastParticipants) {
							if (!u) continue;
							st->serverParticipantIds.insert(peerToUser(u->id).bare);
							if (st->serverParticipantIds.size() >= kMaxParticipantSeed) break;
						}
					}
				}
			}

			std::vector<GroupMessageRef> localMsgs;
			localMsgs.reserve(500);
			std::size_t inspected = 0;
			constexpr std::size_t kMaxInspect = 2000;
			for (auto bIt = history->blocks.rbegin();
				bIt != history->blocks.rend() && localMsgs.size() < 500 && inspected < kMaxInspect;
				++bIt) {
				if (!*bIt) continue;
				for (auto mIt = (*bIt)->messages.rbegin();
					mIt != (*bIt)->messages.rend() && localMsgs.size() < 500 && inspected < kMaxInspect;
					++mIt) {
					++inspected;
					if (!*mIt) continue;
					const auto item = (*mIt)->data();
					if (!item->isRegular()) continue;
					const auto from = item->from();
					const auto user = from ? from->asUser() : nullptr;
					if (!user) continue;
					const auto uid = peerToUser(user->id).bare;
					const auto isMember = st->serverParticipantIds.empty()
						? !user->isInaccessible()
						: (st->serverParticipantIds.find(uid) != st->serverParticipantIds.end());
					localMsgs.push_back(GroupMessageRef{
						.msgId = item->id.bare,
						.senderUserId = uid,
						.dateSec = item->date(),
						.senderIsCurrentMember = isMember,
					});
					const auto txt = item->originalText().text.simplified().left(120);
					st->msgSnippets[item->id.bare] = txt.isEmpty() ? u"[Media]"_q : txt;
					st->msgSenderNames[item->id.bare] = user->name();
				}
			}

			// Merge local history messages + safely fetched server messages (without mutating History!)
			std::vector<GroupMessageRef> serverCopies;
			serverCopies.reserve(st->serverFetchedMsgs.size());
			for (auto ref : st->serverFetchedMsgs) {
				ref.senderIsCurrentMember = st->serverParticipantIds.empty()
					? true
					: (st->serverParticipantIds.find(ref.senderUserId) != st->serverParticipantIds.end());
				serverCopies.push_back(ref);
				if (st->msgSnippets.find(ref.msgId) == st->msgSnippets.end()) {
					if (const auto itS = st->serverFetchedSnippets.find(ref.msgId);
						itS != st->serverFetchedSnippets.end()) {
						st->msgSnippets[ref.msgId] = itS->second;
					}
				}
				if (st->msgSenderNames.find(ref.msgId) == st->msgSenderNames.end()) {
					if (const auto itN = st->serverFetchedSenderNames.find(ref.msgId);
						itN != st->serverFetchedSenderNames.end()) {
						st->msgSenderNames[ref.msgId] = itN->second;
					}
				}
			}

			st->loadedGroupMsgs = OnlineMembersTrackerCore::MergeAndBoundGroupMessages(
				localMsgs,
				serverCopies,
				500);
			for (const auto &ref : st->loadedGroupMsgs) {
				++st->msgCountByUser[ref.senderUserId];
				st->lastMsgDateByUser[ref.senderUserId] = std::max<int64_t>(
					st->lastMsgDateByUser[ref.senderUserId],
					ref.dateSec);
			}
		};

		// Fetch live participants (up to 200 recent active members with fresh server UserStatusOnline!)
		// + fetch recent history slice into local state (never mutates live History blocks!).
		*triggerLiveSyncFn = [weakSession, weakBox, isGroup, targetPeerId, st, cancelSyncRequests, seedLoadedHistory, scheduleRebuild] {
			const auto s = weakSession.get();
			if (!isGroup || !s || !targetPeerId || !weakBox) return;
			const auto peer = s->data().peerLoaded(targetPeerId);
			if (!peer) return;

			const auto gen = ++st->syncGen;
			cancelSyncRequests();
			st->syncingLive = true;
			scheduleRebuild();

			auto pendingSync = std::make_shared<int>(0);
			const auto doneOne = [=] {
				if (!weakBox || st->syncGen != gen) return;
				if (*pendingSync > 0) --(*pendingSync);
				if (*pendingSync == 0) {
					st->syncingLive = false;
				}
				seedLoadedHistory();
				scheduleRebuild();
			};

			if (const auto ch = peer->asChannel()) {
				++(*pendingSync);
				const auto reqP = s->api().request(MTPchannels_GetParticipants(
					ch->inputChannel(),
					MTP_channelParticipantsRecent(),
					MTP_int(0),
					MTP_int(200),
					MTP_long(0)
				)).done([=](const MTPchannels_ChannelParticipants &res) {
					const auto ss = weakSession.get();
					if (!weakBox || !ss || st->syncGen != gen) return;
					res.match([&](const MTPDchannels_channelParticipants &d) {
						ss->data().processUsers(d.vusers());
						st->serverParticipantIds.clear();
						for (const auto &mu : d.vusers().v) {
							if (mu.type() == mtpc_user) {
								st->serverParticipantIds.insert(mu.c_user().vid().v);
							}
						}
						st->serverParticipantsLoaded = true;
					}, [&](const MTPDchannels_channelParticipantsNotModified &) {
					});
					doneOne();
				}).fail([=](const MTP::Error &) {
					doneOne();
				}).handleFloodErrors().send();
				st->syncRequests.push_back(reqP);
			} else if (const auto cg = peer->asChat()) {
				++(*pendingSync);
				const auto reqF = s->api().request(MTPmessages_GetFullChat(
					MTP_long(peerToChat(cg->id).bare)
				)).done([=](const MTPmessages_ChatFull &res) {
					const auto ss = weakSession.get();
					if (!weakBox || !ss || st->syncGen != gen) return;
					const auto &d = res.c_messages_chatFull();
					ss->data().processUsers(d.vusers());
					st->serverParticipantIds.clear();
					for (const auto &mu : d.vusers().v) {
						if (mu.type() == mtpc_user) {
							st->serverParticipantIds.insert(mu.c_user().vid().v);
						}
					}
					st->serverParticipantsLoaded = true;
					doneOne();
				}).fail([=](const MTP::Error &) {
					doneOne();
				}).handleFloodErrors().send();
				st->syncRequests.push_back(reqF);
			}

			// Pull recent 100 messages into isolated box state if local history has < 80 messages
			if (st->loadedGroupMsgs.size() < 80) {
				++(*pendingSync);
				const auto reqH = s->api().request(MTPmessages_GetHistory(
					peer->input(),
					MTP_int(0),
					MTP_int(0),
					MTP_int(0),
					MTP_int(100),
					MTP_int(0),
					MTP_int(0),
					MTP_long(0)
				)).done([=](const MTPmessages_Messages &res) {
					const auto ss = weakSession.get();
					if (!weakBox || !ss || st->syncGen != gen) return;
					const auto ingest = [&](
							const MTPVector<MTPUser> &users,
							const MTPVector<MTPChat> &chats,
							const QVector<MTPMessage> &msgs) {
						ss->data().processUsers(users);
						ss->data().processChats(chats);
						st->serverFetchedMsgs.clear();
						st->serverFetchedSnippets.clear();
						st->serverFetchedSenderNames.clear();
						for (const auto &m : msgs) {
							if (m.type() != mtpc_message) continue;
							const auto &d = m.c_message();
							const auto fi = d.vfrom_id();
							if (!fi) continue;
							const auto fromPid = peerFromMTP(*fi);
							if (!peerIsUser(fromPid)) continue;
							const auto uid = peerToUser(fromPid);
							const auto u = ss->data().userLoaded(uid);
							if (!u) continue;
							const auto mid = int64_t(d.vid().v);
							st->serverFetchedMsgs.push_back(GroupMessageRef{
								.msgId = mid,
								.senderUserId = uid.bare,
								.dateSec = d.vdate().v,
								.senderIsCurrentMember = true,
							});
							const auto txt = qs(d.vmessage()).simplified().left(120);
							st->serverFetchedSnippets[mid] = txt.isEmpty() ? u"[Media]"_q : txt;
							st->serverFetchedSenderNames[mid] = u->name();
						}
					};
					res.match(
						[&](const MTPDmessages_messages &d) { ingest(d.vusers(), d.vchats(), d.vmessages().v); },
						[&](const MTPDmessages_messagesSlice &d) { ingest(d.vusers(), d.vchats(), d.vmessages().v); },
						[&](const MTPDmessages_channelMessages &d) { ingest(d.vusers(), d.vchats(), d.vmessages().v); },
						[&](const MTPDmessages_messagesNotModified &) {});
					doneOne();
				}).fail([=](const MTP::Error &) {
					doneOne();
				}).handleFloodErrors().send();
				st->syncRequests.push_back(reqH);
			}

			if (*pendingSync == 0) {
				st->syncingLive = false;
				scheduleRebuild();
			}
		};

		// Build unified MemberIntel list from both server participants AND message senders
		const auto buildAllMembers = [=](int nowSec) -> std::vector<MemberIntel> {
			const auto s = weakSession.get();
			if (!s) return {};

			std::unordered_set<uint64> allUids;
			for (const auto uid : st->serverParticipantIds) {
				allUids.insert(uid);
			}
			for (const auto &[uid, cnt] : st->msgCountByUser) {
				allUids.insert(uid);
			}

			std::vector<MemberIntel> list;
			list.reserve(allUids.size());
			for (const auto uid : allUids) {
				const auto u = s->data().userLoaded(UserId(uid));
				if (!u || u->isSelf()) continue;
				const auto tier = ClassifyUserTier(u, nowSec);
				const auto ls = u->lastseen();
				const auto isMember = st->serverParticipantIds.empty()
					? !u->isInaccessible()
					: (st->serverParticipantIds.find(uid) != st->serverParticipantIds.end());
				const auto msgCntIt = st->msgCountByUser.find(uid);
				const auto lastMsgIt = st->lastMsgDateByUser.find(uid);
				list.push_back(MemberIntel{
					.userId = UserId(uid),
					.name = u->name(),
					.username = u->username().isEmpty() ? u"ID %1"_q.arg(uid) : (u"@"_q + u->username()),
					.statusText = DescribeUserStatus(u, nowSec),
					.statusColor = ColorForTier(tier),
					.tier = tier,
					.onlineSortTs = (!ls.isHidden() && ls.onlineTill() > 0) ? int64_t(ls.onlineTill()) : 0,
					.messageCount = (msgCntIt != st->msgCountByUser.end()) ? msgCntIt->second : 0,
					.lastMsgDate = (lastMsgIt != st->lastMsgDateByUser.end()) ? lastMsgIt->second : 0,
					.isCurrentMember = isMember,
					.isPremium = u->isPremium(),
					.isBot = u->isBot(),
				});
			}
			return list;
		};

		const auto rebuildSortedResults = [=] {
			st->sortedResults.clear();
			st->sortedResults.reserve(st->mergedMap.size());
			for (const auto &[k, entry] : st->mergedMap) {
				st->sortedResults.push_back(entry);
			}
			std::sort(st->sortedResults.begin(), st->sortedResults.end(), [](
					const SearchResultEntry &a,
					const SearchResultEntry &b) {
				if (a.dateSec != b.dateSec) return a.dateSec > b.dateSec;
				return a.msgId > b.msgId;
			});
		};

		// Fetch all historical messages by a specific user inside this group (works for Left members too!)
		const auto fetchMessagesByUserInGroup = [=](UserId uid, const QString &displayName) {
			const auto ss = weakSession.get();
			if (!ss || !targetPeerId) return;
			const auto gp = ss->data().peerLoaded(targetPeerId);
			const auto usr = ss->data().userLoaded(uid);
			if (!gp || !usr) return;
			const auto gen = ++st->searchGen;
			cancelSearchRequests();
			st->activeTerms = { displayName.toStdString() };
			st->mergedMap.clear();
			st->sortedResults.clear();
			st->pendingRequests = 1;
			st->activeTab = 3;
			if (weakTabBar) weakTabBar->setActive(3);
			if (weakBox) weakBox->scrollToY(0);
			scheduleRebuild();

			const auto reqId = ss->api().request(MTPmessages_Search(
				MTP_flags(MTPmessages_Search::Flag::f_from_id),
				gp->input(),
				MTP_string(""),
				usr->input(),
				MTPInputPeer(),
				MTPVector<MTPReaction>(),
				MTP_int(0),
				MTP_inputMessagesFilterEmpty(),
				MTP_int(0),
				MTP_int(0),
				MTP_int(0),
				MTP_int(0),
				MTP_int(40),
				MTP_int(0),
				MTP_int(0),
				MTP_long(0)
			)).done([=](const MTPmessages_Messages &res) {
				if (!weakBox || st->searchGen != gen) return;
				const auto collect = [&](const QVector<MTPMessage> &msgs) {
					for (const auto &m : msgs) {
						if (m.type() != mtpc_message) continue;
						const auto &d = m.c_message();
						const auto mid = MsgId(d.vid().v);
						st->mergedMap[{ targetPeerId.value, mid.bare }] = SearchResultEntry{
							.peerId = targetPeerId,
							.msgId = mid,
							.dateSec = d.vdate().v,
							.meta = u"%1 · %2"_q.arg(
								displayName,
								base::unixtime::parse(d.vdate().v).toString(u"yyyy-MM-dd HH:mm"_q)),
							.text = qs(d.vmessage()).isEmpty() ? u"[Media]"_q : qs(d.vmessage()),
						};
					}
				};
				res.match(
					[&](const MTPDmessages_messages &d) { collect(d.vmessages().v); },
					[&](const MTPDmessages_messagesSlice &d) { collect(d.vmessages().v); },
					[&](const MTPDmessages_channelMessages &d) { collect(d.vmessages().v); },
					[&](const MTPDmessages_messagesNotModified &) {});
				st->pendingRequests = 0;
				rebuildSortedResults();
				scheduleRebuild();
			}).fail([=](const MTP::Error &err) {
				if (!weakBox || st->searchGen != gen) return;
				st->pendingRequests = 0;
				if (const auto c = weakCtrl.get()) {
					c->showToast(Tr(u"Sender search failed: %1"_q, u"فشل البحث: %1"_q).arg(err.type()));
				}
				scheduleRebuild();
			}).handleFloodErrors().send();
			st->activeRequests.push_back(reqId);
		};

		// IMPORTANT: capture by value [=] (NEVER [&]!) because addMemberCard is captured
		// inside *rebuildFn and invoked asynchronously after the box init stack frame returns.
		const auto addMemberCard = [=](const MemberIntel &m, bool allowBulkCheck) {
			if (!weakResults) return;
			const auto uid = m.userId;
			const auto mName = m.name;
			const auto hasLocalMsgs = (m.messageCount > 0);
			const auto ss = weakSession.get();
			const auto u = ss ? ss->data().userLoaded(uid) : nullptr;
			const auto isBulkEligible = allowBulkCheck
				&& u
				&& !u->isSelf()
				&& !u->isBot()
				&& !u->isSupport()
				&& !u->isServiceUser()
				&& !u->isInaccessible()
				&& ((u->flags() & UserDataFlag::Deleted) == UserDataFlag(0));
			const auto isBulkChecked = isBulkEligible && st->bulkSelect.isSelected(uid.bare);
			const auto card = weakResults->add(object_ptr<MemberIntelCard>(
				weakResults.data(),
				weakSession,
				m,
				st->selectedSenderId == uid.bare,
				[=] {
					if (hasLocalMsgs) {
						st->selectedSenderId = uid.bare;
						st->selectedSenderName = mName;
						st->feedFilter = FeedFilterMode::SelectedMember;
						st->activeTab = 1;
						if (weakTabBar) weakTabBar->setActive(1);
						if (weakBox) weakBox->scrollToY(0);
						scheduleRebuild();
					} else {
						fetchMessagesByUserInGroup(uid, mName);
					}
				},
				[=] {
					if (weakBox) weakBox->closeBox();
					const auto c = weakCtrl.get();
					const auto ss2 = weakSession.get();
					if (c && ss2) {
						if (const auto u2 = ss2->data().userLoaded(uid)) {
							c->showPeerInfo(u2);
						}
					}
				},
				[=] {
					if (weakBox) weakBox->closeBox();
					const auto c = weakCtrl.get();
					const auto ss2 = weakSession.get();
					if (c && ss2) {
						if (const auto u2 = ss2->data().userLoaded(uid)) {
							c->showPeerHistory(u2, Window::SectionShow::Way::Forward);
						}
					}
				},
				isBulkEligible,
				isBulkChecked,
				isBulkEligible ? Fn<void()>([=] {
					st->bulkSelect.toggle(uid.bare);
					refreshBulkUiInPlace();
				}) : Fn<void()>()));
			if (isBulkEligible) {
				st->visibleCards.push_back(QPointer<MemberIntelCard>(card));
			}
		};

		*rebuildFn = [=] {
			if (!weakBox || !weakResults || !weakQuery) return;
			const auto s = weakSession.get();
			if (!s) return;

			const auto savedScrollY = std::max(0, weakBox->scrollTop());
			const auto resultsWrap = weakResults.data();
			st->visibleCards.clear();
			resultsWrap->clear();
			const auto nowSec = base::unixtime::now();
			const auto filterText = weakQuery->getLastText().trimmed().toLower();

			std::vector<MemberIntel> allMembers;
			auto onlineNowCount = 0;
			auto active15mCount = 0;
			auto onlineSpokeCount = 0;
			auto leftMembersCount = 0;
			auto botsCount = 0;
			std::unordered_map<uint64, MemberStatusTier> tierByUid;

			if (isGroup && targetPeerId) {
				allMembers = buildAllMembers(nowSec);
				for (const auto &m : allMembers) {
					tierByUid[m.userId.bare] = m.tier;
					if (m.isBot) {
						++botsCount;
					} else {
						if (m.tier == MemberStatusTier::OnlineNow) {
							++onlineNowCount;
							if (m.messageCount > 0) ++onlineSpokeCount;
						} else if (m.tier == MemberStatusTier::ActiveRecent15m) {
							++active15mCount;
						}
					}
					if (!m.isCurrentMember) ++leftMembersCount;
				}
				if (weakHero) {
					weakHero->setStats(
						onlineNowCount,
						active15mCount,
						int(allMembers.size()),
						int(st->loadedGroupMsgs.size()),
						st->syncingLive);
				}
				if (weakTabBar) {
					weakTabBar->setLabel(0, Tr(u"Online (%1)"_q, u"أونلاين (%1)"_q).arg(onlineNowCount));
					weakTabBar->setLabel(1, Tr(u"Messages (%1)"_q, u"الرسائل (%1)"_q).arg(int(st->loadedGroupMsgs.size())));
					weakTabBar->setLabel(2, Tr(u"Members (%1)"_q, u"الأعضاء (%1)"_q).arg(int(allMembers.size())));
					weakTabBar->setLabel(3, st->sortedResults.empty()
						? Tr(u"Search+"_q, u"بحث متقدم"_q)
						: Tr(u"Search+ (%1)"_q, u"بحث (%1)"_q).arg(int(st->sortedResults.size())));
				}
			}

			// =========================================================================
			// TAB 0: ONLINE NOW (Real-time Server-Verified Online Members Intelligence)
			// =========================================================================
			if (isGroup && st->activeTab == 0) {
				resultsWrap->add(object_ptr<ChipStrip>(
					resultsWrap,
					std::vector<ChipStrip::Chip>{
						{
							Tr(u"Online Now (%1)"_q, u"متصل الآن (%1)"_q).arg(onlineNowCount),
							QColor(0x22, 0xC5, 0x5E),
							st->onlineSub == OnlineSubMode::OnlineNow,
							[=] { st->onlineSub = OnlineSubMode::OnlineNow; scheduleRebuild(); },
						},
						{
							Tr(u"Active <15m (%1)"_q, u"نشط <15د (%1)"_q).arg(active15mCount),
							QColor(0xF5, 0x9E, 0x0B),
							st->onlineSub == OnlineSubMode::Active15m,
							[=] { st->onlineSub = OnlineSubMode::Active15m; scheduleRebuild(); },
						},
						{
							Tr(u"Online + Spoke (%1)"_q, u"أونلاين وتحدث (%1)"_q).arg(onlineSpokeCount),
							QColor(0x3B, 0x82, 0xF6),
							st->onlineSub == OnlineSubMode::OnlineSpoke,
							[=] { st->onlineSub = OnlineSubMode::OnlineSpoke; scheduleRebuild(); },
						},
						{
							st->hideBots ? Tr(u"Bots: Hidden"_q, u"البوتات: مخفية"_q) : Tr(u"Bots: Shown"_q, u"البوتات: ظاهرة"_q),
							QColor(0x8B, 0x5C, 0xF6),
							!st->hideBots,
							[=] { st->hideBots = !st->hideBots; scheduleRebuild(); },
						},
					}));

				std::vector<MemberIntel> visible;
				for (const auto &m : allMembers) {
					if (st->hideBots && m.isBot) continue;
					if (st->onlineSub == OnlineSubMode::OnlineNow && m.tier != MemberStatusTier::OnlineNow) continue;
					if (st->onlineSub == OnlineSubMode::Active15m && m.tier != MemberStatusTier::ActiveRecent15m) continue;
					if (st->onlineSub == OnlineSubMode::OnlineSpoke
						&& (m.tier != MemberStatusTier::OnlineNow || m.messageCount <= 0)) continue;
					if (!filterText.isEmpty()
						&& !filterText.contains(delim)
						&& !m.name.toLower().contains(filterText)
						&& !m.username.toLower().contains(filterText)) {
						continue;
					}
					visible.push_back(m);
				}

				std::sort(visible.begin(), visible.end(), [](const MemberIntel &a, const MemberIntel &b) {
					if (a.messageCount != b.messageCount) return a.messageCount > b.messageCount;
					if (a.onlineSortTs != b.onlineSortTs) return a.onlineSortTs > b.onlineSortTs;
					return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
				});

				// Lightweight in-place selection toolbar for Online tab across full filtered list (up to 200)
				std::vector<uint64_t> visibleOnlineUids;
				std::vector<uint64_t> visibleEligibleUids;
				const auto maxCards = std::min<std::size_t>(45, visible.size());
				for (const auto &m : visible) {
					const auto u = s->data().userLoaded(m.userId);
					if (!u) continue;
					const auto cand = MakeSelectCandidate(s, u, nowSec);
					if (IsEligibleForManualBulkSelect(cand)) {
						if (visibleEligibleUids.size() < 200) {
							visibleEligibleUids.push_back(cand.userId);
						}
						if (IsStrictlyOnlineCandidate(cand) && visibleOnlineUids.size() < 200) {
							visibleOnlineUids.push_back(cand.userId);
						}
					}
					if (visibleEligibleUids.size() >= 200 && visibleOnlineUids.size() >= 200) {
						break;
					}
				}
				if (!visibleEligibleUids.empty()) {
					std::vector<ChipStrip::Chip> selChips;
					if (!visibleOnlineUids.empty()) {
						selChips.push_back({
							Tr(u"Select Online (%1)"_q, u"تحديد الأونلاين (%1)"_q)
								.arg(int(visibleOnlineUids.size())),
							QColor(0x22, 0xC5, 0x5E),
							false,
							[=] {
								st->bulkSelect.selectMany(visibleOnlineUids);
								refreshBulkUiInPlace();
							},
						});
					}
					selChips.push_back({
						Tr(u"Select All (%1)"_q, u"تحديد الكل (%1)"_q)
							.arg(int(visibleEligibleUids.size())),
						QColor(0x3B, 0x82, 0xF6),
						false,
						[=] {
							st->bulkSelect.selectMany(visibleEligibleUids);
							refreshBulkUiInPlace();
						},
					});
					selChips.push_back({
						Tr(u"Clear"_q, u"مسح التحديد"_q),
						QColor(0x64, 0x74, 0x8B),
						false,
						[=] {
							st->bulkSelect.clear();
							refreshBulkUiInPlace();
						},
					});
					resultsWrap->add(object_ptr<ChipStrip>(resultsWrap, std::move(selChips)));
				}

				if (visible.empty()) {
					const auto emptyMsg = st->syncingLive
						? Tr(u"Fetching live participant statuses from Telegram..."_q, u"جارٍ جلب حالات الاتصال المباشرة من Telegram..."_q)
						: Tr(u"No members match this live status filter right now.\n(Note: Telegram hides status for users with 'Last Seen: Nobody / Recently'.)"_q,
							 u"لا يوجد أعضاء مطابقون لهذا الفلتر حالياً.\n(ملاحظة: تيليجرام يُخفي حالة من فعّل إخفاء آخر ظهور.)"_q);
					resultsWrap->add(
						object_ptr<Ui::FlatLabel>(resultsWrap, emptyMsg, st::boxLabel),
						QMargins(16, 12, 16, 12));
				} else {
					for (std::size_t i = 0; i < maxCards; ++i) {
						addMemberCard(visible[i], true);
					}
				}
			}

			// =========================================================================
			// TAB 1: MESSAGES FEED (Filtered Chronological Group Messages)
			// =========================================================================
			else if (isGroup && st->activeTab == 1) {
				std::vector<ChipStrip::Chip> chips = {
					{
						Tr(u"Online Only"_q, u"الأونلاين فقط"_q),
						QColor(0x22, 0xC5, 0x5E),
						st->feedFilter == FeedFilterMode::OnlineOnly,
						[=] { st->feedFilter = FeedFilterMode::OnlineOnly; scheduleRebuild(); },
					},
					{
						Tr(u"Active <15m"_q, u"نشط <15د"_q),
						QColor(0xF5, 0x9E, 0x0B),
						st->feedFilter == FeedFilterMode::Active15m,
						[=] { st->feedFilter = FeedFilterMode::Active15m; scheduleRebuild(); },
					},
					{
						Tr(u"All Loaded"_q, u"الكل"_q),
						st::windowBgActive->c,
						st->feedFilter == FeedFilterMode::AllLoaded,
						[=] { st->feedFilter = FeedFilterMode::AllLoaded; scheduleRebuild(); },
					},
					{
						Tr(u"Left Members"_q, u"المغادرون"_q),
						QColor(0xEF, 0x44, 0x44),
						st->feedFilter == FeedFilterMode::LeftMembers,
						[=] { st->feedFilter = FeedFilterMode::LeftMembers; scheduleRebuild(); },
					},
				};
				if (st->selectedSenderId) {
					chips.push_back({
						u"User: %1 ×"_q.arg(st->selectedSenderName.left(14)),
						QColor(0x8B, 0x5C, 0xF6),
						st->feedFilter == FeedFilterMode::SelectedMember,
						[=] {
							if (st->feedFilter == FeedFilterMode::SelectedMember) {
								st->selectedSenderId = 0;
								st->selectedSenderName.clear();
								st->feedFilter = FeedFilterMode::AllLoaded;
							} else {
								st->feedFilter = FeedFilterMode::SelectedMember;
							}
							scheduleRebuild();
						},
					});
				}
				resultsWrap->add(object_ptr<ChipStrip>(resultsWrap, std::move(chips)));

				std::vector<GroupMessageRef> filtered;
				for (const auto &m : st->loadedGroupMsgs) {
					const auto itTier = tierByUid.find(m.senderUserId);
					const auto tier = (itTier != tierByUid.end()) ? itTier->second : MemberStatusTier::OfflineOrHidden;
					if (st->hideBots && tier == MemberStatusTier::Bot) continue;

					if (st->feedFilter == FeedFilterMode::OnlineOnly && tier != MemberStatusTier::OnlineNow) continue;
					if (st->feedFilter == FeedFilterMode::Active15m
						&& tier != MemberStatusTier::OnlineNow
						&& tier != MemberStatusTier::ActiveRecent15m) continue;
					if (st->feedFilter == FeedFilterMode::LeftMembers && m.senderIsCurrentMember) continue;
					if (st->feedFilter == FeedFilterMode::SelectedMember && m.senderUserId != st->selectedSenderId) continue;
					filtered.push_back(m);
				}

				if (filtered.empty()) {
					resultsWrap->add(
						object_ptr<Ui::FlatLabel>(
							resultsWrap,
							Tr(u"No loaded messages match this filter."_q, u"لا توجد رسائل محمّلة تطابق هذا الفلتر."_q),
							st::boxLabel),
						QMargins(16, 12, 16, 12));
				} else {
					const auto maxShow = std::min<std::size_t>(40, filtered.size());
					for (std::size_t i = 0; i < maxShow; ++i) {
						const auto &m = filtered[i];
						const auto itTier = tierByUid.find(m.senderUserId);
						const auto isOn = (itTier != tierByUid.end() && itTier->second == MemberStatusTier::OnlineNow);
						const auto ts = base::unixtime::parse(int(m.dateSec)).toString(u"HH:mm"_q);
						const auto jumpId = MsgId(m.msgId);
						resultsWrap->add(object_ptr<MessageFeedCard>(
							resultsWrap,
							weakSession,
							UserId(m.senderUserId),
							st->msgSenderNames[m.msgId],
							ts,
							st->msgSnippets[m.msgId],
							isOn,
							[=] {
								if (weakBox) weakBox->closeBox();
								const auto c = weakCtrl.get();
								const auto ss = weakSession.get();
								if (c && ss) {
									if (const auto p = ss->data().peerLoaded(targetPeerId)) {
										c->showPeerHistory(p, Window::SectionShow::Way::Forward, jumpId);
									}
								}
							}));
					}
				}
			}

			// =========================================================================
			// TAB 2: MEMBERS DIRECTORY (Categorized & Sorted)
			// =========================================================================
			else if (isGroup && st->activeTab == 2) {
				resultsWrap->add(object_ptr<ChipStrip>(
					resultsWrap,
					std::vector<ChipStrip::Chip>{
						{
							Tr(u"Online First"_q, u"المتصلون أولاً"_q),
							QColor(0x22, 0xC5, 0x5E),
							st->memberSort == MemberSortMode::OnlineFirst,
							[=] { st->memberSort = MemberSortMode::OnlineFirst; scheduleRebuild(); },
						},
						{
							Tr(u"Most Active"_q, u"الأكثر تفاعلاً"_q),
							QColor(0x3B, 0x82, 0xF6),
							st->memberSort == MemberSortMode::MostActive,
							[=] { st->memberSort = MemberSortMode::MostActive; scheduleRebuild(); },
						},
						{
							Tr(u"Recently Seen"_q, u"آخر ظهور"_q),
							QColor(0xF5, 0x9E, 0x0B),
							st->memberSort == MemberSortMode::RecentlySeen,
							[=] { st->memberSort = MemberSortMode::RecentlySeen; scheduleRebuild(); },
						},
						{
							Tr(u"Left (%1)"_q, u"مغادرون (%1)"_q).arg(leftMembersCount),
							QColor(0xEF, 0x44, 0x44),
							st->memberSort == MemberSortMode::LeftOnly,
							[=] { st->memberSort = MemberSortMode::LeftOnly; scheduleRebuild(); },
						},
						{
							Tr(u"Bots (%1)"_q, u"بوتات (%1)"_q).arg(botsCount),
							QColor(0x8B, 0x5C, 0xF6),
							st->memberSort == MemberSortMode::BotsOnly,
							[=] { st->memberSort = MemberSortMode::BotsOnly; scheduleRebuild(); },
						},
					}));

				std::vector<MemberIntel> filtered;
				for (const auto &m : allMembers) {
					if (st->memberSort == MemberSortMode::LeftOnly && m.isCurrentMember) continue;
					if (st->memberSort == MemberSortMode::BotsOnly && !m.isBot) continue;
					if (st->memberSort != MemberSortMode::BotsOnly && m.isBot) continue;
					if (!filterText.isEmpty()
						&& !filterText.contains(delim)
						&& !m.name.toLower().contains(filterText)
						&& !m.username.toLower().contains(filterText)) {
						continue;
					}
					filtered.push_back(m);
				}

				const auto tierRank = [](MemberStatusTier t) {
					switch (t) {
					case MemberStatusTier::OnlineNow: return 0;
					case MemberStatusTier::ActiveRecent15m: return 1;
					case MemberStatusTier::OfflineOrHidden: return 2;
					case MemberStatusTier::Bot: return 3;
					}
					return 4;
				};

				std::sort(filtered.begin(), filtered.end(), [&](const MemberIntel &a, const MemberIntel &b) {
					if (st->memberSort == MemberSortMode::MostActive) {
						if (a.messageCount != b.messageCount) return a.messageCount > b.messageCount;
						return tierRank(a.tier) < tierRank(b.tier);
					}
					if (st->memberSort == MemberSortMode::RecentlySeen) {
						if (a.onlineSortTs != b.onlineSortTs) return a.onlineSortTs > b.onlineSortTs;
						return tierRank(a.tier) < tierRank(b.tier);
					}
					if (tierRank(a.tier) != tierRank(b.tier)) return tierRank(a.tier) < tierRank(b.tier);
					if (a.messageCount != b.messageCount) return a.messageCount > b.messageCount;
					return a.onlineSortTs > b.onlineSortTs;
				});

				if (filtered.empty()) {
					resultsWrap->add(
						object_ptr<Ui::FlatLabel>(
							resultsWrap,
							Tr(u"No members found for this category."_q, u"لا يوجد أعضاء في هذا التصنيف."_q),
							st::boxLabel),
						QMargins(16, 12, 16, 12));
				} else {
					const auto maxShow = std::min<std::size_t>(50, filtered.size());
					std::vector<uint64_t> memOnlineUids;
					std::vector<uint64_t> memEligibleUids;
					for (const auto &m : filtered) {
						const auto u = s->data().userLoaded(m.userId);
						if (!u) continue;
						const auto cand = MakeSelectCandidate(s, u, nowSec);
						if (IsEligibleForManualBulkSelect(cand)) {
							if (memEligibleUids.size() < 200) {
								memEligibleUids.push_back(cand.userId);
							}
							if (IsStrictlyOnlineCandidate(cand) && memOnlineUids.size() < 200) {
								memOnlineUids.push_back(cand.userId);
							}
						}
						if (memEligibleUids.size() >= 200 && memOnlineUids.size() >= 200) {
							break;
						}
					}
					if (!memEligibleUids.empty()) {
						std::vector<ChipStrip::Chip> memSelChips;
						if (!memOnlineUids.empty()) {
							memSelChips.push_back({
								Tr(u"Select Online (%1)"_q, u"تحديد الأونلاين (%1)"_q)
									.arg(int(memOnlineUids.size())),
								QColor(0x22, 0xC5, 0x5E),
								false,
								[=] {
									st->bulkSelect.selectMany(memOnlineUids);
									refreshBulkUiInPlace();
								},
							});
						}
						memSelChips.push_back({
							Tr(u"Select All (%1)"_q, u"تحديد الكل (%1)"_q)
								.arg(int(memEligibleUids.size())),
							QColor(0x3B, 0x82, 0xF6),
							false,
							[=] {
								st->bulkSelect.selectMany(memEligibleUids);
								refreshBulkUiInPlace();
							},
						});
						memSelChips.push_back({
							Tr(u"Clear"_q, u"مسح التحديد"_q),
							QColor(0x64, 0x74, 0x8B),
							false,
							[=] {
								st->bulkSelect.clear();
								refreshBulkUiInPlace();
							},
						});
						resultsWrap->add(object_ptr<ChipStrip>(resultsWrap, std::move(memSelChips)));
					}
					for (std::size_t i = 0; i < maxShow; ++i) {
						addMemberCard(filtered[i], true);
					}
				}
			}

			// =========================================================================
			// TAB 3: SEARCH+ (Multi-Query | Highlighting + Entity/Left-Member Lookup)
			// =========================================================================
			else {
				if (!st->leftUserCandidateIds.empty() && isGroup && targetPeerId) {
					resultsWrap->add(
						object_ptr<Ui::FlatLabel>(
							resultsWrap,
							Tr(u"Users Found (Click 'Msgs' to Search Even if Left Group)"_q,
							   u"مستخدمون مطابقون (انقر Msgs لجلب رسائلهم حتى لو غادروا المجموعة)"_q),
							st::defaultSubsectionTitle),
						QMargins(16, 8, 16, 4));
					for (const auto candUid : st->leftUserCandidateIds) {
						const auto u = s->data().userLoaded(candUid);
						if (!u) continue;
						const auto tier = ClassifyUserTier(u, nowSec);
						MemberIntel mi;
						mi.userId = candUid;
						mi.name = u->name();
						mi.username = u->username().isEmpty() ? u"ID %1"_q.arg(candUid.bare) : (u"@"_q + u->username());
						mi.statusText = DescribeUserStatus(u, nowSec);
						mi.statusColor = ColorForTier(tier);
						mi.tier = tier;
						mi.isCurrentMember = st->serverParticipantIds.empty()
							? true
							: (st->serverParticipantIds.find(candUid.bare) != st->serverParticipantIds.end());
						mi.isPremium = u->isPremium();
						mi.isBot = u->isBot();

						const auto unameCopy = u->name();
						resultsWrap->add(object_ptr<MemberIntelCard>(
							resultsWrap,
							weakSession,
							mi,
							false,
							[=] { fetchMessagesByUserInGroup(candUid, unameCopy); },
							[=] {
								if (weakBox) weakBox->closeBox();
								const auto c = weakCtrl.get();
								const auto ss = weakSession.get();
								if (c && ss) {
									if (const auto u2 = ss->data().userLoaded(candUid)) {
										c->showPeerInfo(u2);
									}
								}
							},
							[=] {
								if (weakBox) weakBox->closeBox();
								const auto c = weakCtrl.get();
								const auto ss = weakSession.get();
								if (c && ss) {
									if (const auto u2 = ss->data().userLoaded(candUid)) {
										c->showPeerHistory(u2, Window::SectionShow::Way::Forward);
									}
								}
							}));
					}
				}

				if (st->activeTerms.empty() && st->leftUserCandidateIds.empty()) {
					resultsWrap->add(
						object_ptr<Ui::FlatLabel>(
							resultsWrap,
							Tr(
								u"Tips:\n• Multi-word search: enter word1%1word2%1word3 and click Search\n• Direct lookup: enter @username, numeric ID, +phone, or t.me/+invite\n• Departed members: search any user's name/@username/ID to pull their group messages"_q,
								u"إرشادات سريعة:\n• بحث متعدد الكلمات: اكتب كلمة1%1كلمة2 ثم اضغط Search\n• بحث مباشر: أدخل @username أو ID رقمي أو رقم هاتف + أو رابط دعوة t.me/+\n• رسائل الأعضاء المغادرين: ابحث عن اسم أو معرّف العضو لجلب رسائله في المجموعة"_q).arg(delim),
							st::boxLabel),
						QMargins(16, 12, 16, 12));
				} else if (!st->activeTerms.empty()) {
					const auto headerText = (st->pendingRequests > 0)
						? Tr(u"Searching... (%1 found so far)"_q, u"جارٍ البحث... (%1 نتيجة حتى الآن)"_q)
							.arg(int(st->sortedResults.size()))
						: Tr(u"Search Results · %1 matches across %2 term(s)"_q, u"نتائج البحث · %1 مطابقة عبر %2 كلمة"_q)
							.arg(int(st->sortedResults.size()))
							.arg(int(st->activeTerms.size()));
					resultsWrap->add(
						object_ptr<Ui::FlatLabel>(resultsWrap, headerText, st::defaultSubsectionTitle),
						QMargins(16, 8, 16, 4));

					if (st->sortedResults.empty() && st->pendingRequests == 0) {
						resultsWrap->add(
							object_ptr<Ui::FlatLabel>(
								resultsWrap,
								Tr(u"No matching messages found."_q, u"لم يتم العثور على رسائل مطابقة."_q),
								st::boxLabel),
							QMargins(16, 4, 16, 10));
					} else {
						const auto limit = std::min<std::size_t>(40, st->sortedResults.size());
						for (std::size_t i = 0; i < limit; ++i) {
							const auto &entry = st->sortedResults[i];
							const auto snippet = BuildHighlightedSnippet(entry.text, st->activeTerms);
							const auto rowLbl = resultsWrap->add(
								object_ptr<Ui::FlatLabel>(
									resultsWrap,
									rpl::single(TextWithEntities{ entry.meta + u"\n"_q }.append(snippet)),
									st::boxLabel),
								QMargins(16, 6, 16, 2));
							rowLbl->setSelectable(true);
							if (entry.peerId && entry.msgId) {
								const auto jumpPeerId = entry.peerId;
								const auto jumpMsgId = entry.msgId;
								const auto jumpBtn = resultsWrap->add(
									object_ptr<Ui::SettingsButton>(
										resultsWrap,
										rpl::single(Tr(u"↗ Jump to Message #%1"_q, u"↗ الانتقال للرسالة #%1"_q).arg(jumpMsgId.bare)),
										st::settingsButtonNoIcon));
								jumpBtn->setClickedCallback([=] {
									if (weakBox) weakBox->closeBox();
									const auto c = weakCtrl.get();
									const auto ss = weakSession.get();
									if (c && ss) {
										if (const auto p = ss->data().peerLoaded(jumpPeerId)) {
											c->showPeerHistory(p, Window::SectionShow::Way::Forward, jumpMsgId);
										}
									}
								});
							}
						}
					}
				}
			}

			if (weakResults && weakBox) {
				weakResults->resizeToWidth(weakBox->width());
				Ayu::UnifiedUi::RestoreBoxScroll(weakBox, savedScrollY);
			}
			if (isGroup) {
				refreshBulkUiInPlace();
			}
		};

		*runSearchFn = [=] {
			const auto s = weakSession.get();
			const auto c = weakCtrl.get();
			if (!s || !c || !weakQuery) return;

			const auto raw = weakQuery->getLastText().trimmed();
			if (raw.isEmpty()) {
				return;
			}
			const auto direct = MultiQueryParser::ParseDirectLookup(raw.toStdString());
			if (direct.kind == DirectLookupKind::InviteHash) {
				ChannelInspector::Instance().showInviteInspectorBox(
					c,
					QString::fromStdString(direct.value));
				return;
			}
			if (direct.kind == DirectLookupKind::NumericId) {
				const auto uid = UserId(direct.numericId);
				if (const auto user = s->data().userLoaded(uid)) {
					if (isGroup && targetPeerId) {
						st->leftUserCandidateIds = { uid };
						st->activeTab = 3;
						if (weakTabBar) weakTabBar->setActive(3);
						if (weakBox) weakBox->scrollToY(0);
						scheduleRebuild();
					} else {
						if (weakBox) weakBox->closeBox();
						c->showPeerInfo(user);
					}
				} else if (const auto ch = s->data().channelLoaded(ChannelId(direct.numericId))) {
					if (weakBox) weakBox->closeBox();
					c->showPeerInfo(ch);
				} else if (const auto cg = s->data().chatLoaded(ChatId(direct.numericId))) {
					if (weakBox) weakBox->closeBox();
					c->showPeerInfo(cg);
				} else {
					c->showToast(Tr(
						u"ID %1 is not in local cache/contacts/common groups (Telegram API restriction)."_q,
						u"المعرّف %1 غير موجود في الكاش أو جهات الاتصال أو المجموعات المشتركة."_q).arg(direct.numericId));
				}
				return;
			}
			if (direct.kind == DirectLookupKind::PhoneNumber) {
				const auto phone = QString::fromStdString(direct.value);
				const auto reqId = s->api().request(MTPcontacts_ResolvePhone(
					MTP_string(phone)
				)).done([=](const MTPcontacts_ResolvedPeer &res) {
					const auto ss = weakSession.get();
					const auto cc = weakCtrl.get();
					if (!ss || !cc) return;
					const auto &d = res.c_contacts_resolvedPeer();
					ss->data().processUsers(d.vusers());
					ss->data().processChats(d.vchats());
					if (const auto p = ss->data().peerLoaded(peerFromMTP(d.vpeer()))) {
						if (weakBox) weakBox->closeBox();
						cc->showPeerInfo(p);
					}
				}).fail([=](const MTP::Error &e) {
					if (const auto cc = weakCtrl.get()) {
						cc->showToast(Tr(u"Phone lookup failed: %1"_q, u"تعذّر البحث بالرقم: %1"_q).arg(e.type()));
					}
				}).handleFloodErrors().send();
				st->activeRequests.push_back(reqId);
				return;
			}
			if (direct.kind == DirectLookupKind::Username) {
				const auto uname = QString::fromStdString(direct.value);
				const auto reqId = s->api().request(MTPcontacts_ResolveUsername(
					MTP_flags(0),
					MTP_string(uname),
					MTPstring()
				)).done([=](const MTPcontacts_ResolvedPeer &res) {
					const auto ss = weakSession.get();
					const auto cc = weakCtrl.get();
					if (!ss || !cc) return;
					const auto &d = res.c_contacts_resolvedPeer();
					ss->data().processUsers(d.vusers());
					ss->data().processChats(d.vchats());
					if (const auto p = ss->data().peerLoaded(peerFromMTP(d.vpeer()))) {
						if (isGroup && targetPeerId && p->isUser()) {
							st->leftUserCandidateIds = { peerToUser(p->id) };
							st->activeTab = 3;
							if (weakTabBar) weakTabBar->setActive(3);
							if (weakBox) weakBox->scrollToY(0);
							scheduleRebuild();
						} else {
							if (weakBox) weakBox->closeBox();
							cc->showPeerInfo(p);
						}
					}
				}).fail([=](const MTP::Error &e) {
					if (const auto cc = weakCtrl.get()) {
						cc->showToast(Tr(u"Username not found: %1"_q, u"لم يُعثر على المعرّف: %1"_q).arg(e.type()));
					}
				}).handleFloodErrors().send();
				st->activeRequests.push_back(reqId);
				return;
			}

			// Multi-Query search (word1|word2|word3) — staggered 180ms to protect against FloodWait
			const auto terms = MultiQueryParser::ParseTerms(raw.toStdString(), delim.toStdString());
			if (terms.empty()) return;

			const auto gen = ++st->searchGen;
			cancelSearchRequests();
			st->activeTerms = terms;
			st->mergedMap.clear();
			st->sortedResults.clear();
			st->pendingRequests = int(terms.size());
			st->activeTab = 3;
			if (weakTabBar) weakTabBar->setActive(3);
			if (weakBox) weakBox->scrollToY(0);
			scheduleRebuild();

			// Global contact lookup in group mode for departed members
			if (isGroup && targetPeerId && terms.size() == 1) {
				const auto reqId = s->api().request(MTPcontacts_Search(
					MTP_flags(0),
					MTP_string(QString::fromStdString(terms[0])),
					MTP_int(10)
				)).done([=](const MTPcontacts_Found &found) {
					const auto ss = weakSession.get();
					if (!weakBox || !ss || st->searchGen != gen) return;
					const auto &d = found.c_contacts_found();
					ss->data().processUsers(d.vusers());
					st->leftUserCandidateIds.clear();
					std::unordered_set<uint64> seen;
					const auto addPeers = [&](const QVector<MTPPeer> &peers) {
						for (const auto &mp : peers) {
							const auto pid = peerFromMTP(mp);
							if (peerIsUser(pid)) {
								const auto uid = peerToUser(pid);
								if (const auto u = ss->data().userLoaded(uid)) {
									if (!u->isInaccessible() && seen.insert(uid.bare).second) {
										st->leftUserCandidateIds.push_back(uid);
									}
								}
							}
						}
					};
					addPeers(d.vmy_results().v);
					addPeers(d.vresults().v);
					scheduleRebuild();
				}).handleFloodErrors().send();
				st->activeRequests.push_back(reqId);
			}

			const auto nextIdx = std::make_shared<std::size_t>(0);
			const auto dispatchOne = std::make_shared<Fn<void()>>();
			st->activeDispatch = dispatchOne;
			const auto weakDispatch = std::weak_ptr<Fn<void()>>(dispatchOne);
			*dispatchOne = [=] {
				const auto ss = weakSession.get();
				if (!weakBox || !ss || st->searchGen != gen || *nextIdx >= terms.size()) {
					const auto selfSt = st;
					selfSt->activeDispatch.reset();
					return;
				}
				const auto idx = (*nextIdx)++;
				const auto q = QString::fromStdString(terms[idx]);
				if (targetPeerId) {
					const auto tp = ss->data().peerLoaded(targetPeerId);
					if (!tp) {
						st->pendingRequests = std::max(0, st->pendingRequests - 1);
						scheduleRebuild();
						return;
					}
					const auto reqId = ss->api().request(MTPmessages_Search(
						MTP_flags(0),
						tp->input(),
						MTP_string(q),
						MTP_inputPeerEmpty(),
						MTPInputPeer(),
						MTPVector<MTPReaction>(),
						MTP_int(0),
						MTP_inputMessagesFilterEmpty(),
						MTP_int(0),
						MTP_int(0),
						MTP_int(0),
						MTP_int(0),
						MTP_int(30),
						MTP_int(0),
						MTP_int(0),
						MTP_long(0)
					)).done([=](const MTPmessages_Messages &res) {
						const auto s2 = weakSession.get();
						if (!weakBox || !s2 || st->searchGen != gen) return;
						const auto collect = [&](const QVector<MTPMessage> &msgs, const MTPVector<MTPUser> &users) {
							s2->data().processUsers(users);
							for (const auto &m : msgs) {
								if (m.type() != mtpc_message) continue;
								const auto &d = m.c_message();
								const auto mid = MsgId(d.vid().v);
								QString who;
								if (const auto fi = d.vfrom_id()) {
									if (const auto p = s2->data().peerLoaded(peerFromMTP(*fi))) {
										who = p->name();
									}
								}
								st->mergedMap[{ targetPeerId.value, mid.bare }] = SearchResultEntry{
									.peerId = targetPeerId,
									.msgId = mid,
									.dateSec = d.vdate().v,
									.meta = u"%1 · %2"_q.arg(
										who.isEmpty() ? targetTitle : who,
										base::unixtime::parse(d.vdate().v).toString(u"yyyy-MM-dd HH:mm"_q)),
									.text = qs(d.vmessage()),
								};
							}
						};
						res.match(
							[&](const MTPDmessages_messages &d) { collect(d.vmessages().v, d.vusers()); },
							[&](const MTPDmessages_messagesSlice &d) { collect(d.vmessages().v, d.vusers()); },
							[&](const MTPDmessages_channelMessages &d) { collect(d.vmessages().v, d.vusers()); },
							[&](const MTPDmessages_messagesNotModified &) {});
						st->pendingRequests = std::max(0, st->pendingRequests - 1);
						rebuildSortedResults();
						scheduleRebuild();
					}).fail([=](const MTP::Error &err) {
						if (!weakBox || st->searchGen != gen) return;
						st->pendingRequests = std::max(0, st->pendingRequests - 1);
						if (err.type().startsWith(u"FLOOD_WAIT_"_q)) {
							if (const auto cc = weakCtrl.get()) {
								cc->showToast(Tr(u"Search rate-limited (%1)."_q, u"تقييد مؤقت للبحث (%1)."_q).arg(err.type()));
							}
						}
						scheduleRebuild();
					}).handleFloodErrors().send();
					st->activeRequests.push_back(reqId);
				} else {
					const auto reqId = ss->api().request(MTPmessages_SearchGlobal(
						MTP_flags(0),
						MTP_int(0),
						MTP_inputChannelEmpty(),
						MTP_string(q),
						MTP_inputMessagesFilterEmpty(),
						MTP_int(0),
						MTP_int(0),
						MTP_int(0),
						MTP_inputPeerEmpty(),
						MTP_int(0),
						MTP_int(25)
					)).done([=](const MTPmessages_Messages &res) {
						const auto s2 = weakSession.get();
						if (!weakBox || !s2 || st->searchGen != gen) return;
						const auto collect = [&](const QVector<MTPMessage> &msgs, const MTPVector<MTPUser> &users, const MTPVector<MTPChat> &chats) {
							s2->data().processUsers(users);
							s2->data().processChats(chats);
							for (const auto &m : msgs) {
								if (m.type() != mtpc_message) continue;
								const auto &d = m.c_message();
								const auto pid = peerFromMTP(d.vpeer_id());
								const auto mid = MsgId(d.vid().v);
								const auto p = s2->data().peerLoaded(pid);
								st->mergedMap[{ pid.value, mid.bare }] = SearchResultEntry{
									.peerId = pid,
									.msgId = mid,
									.dateSec = d.vdate().v,
									.meta = u"%1 · %2"_q.arg(
										p ? p->name() : u"Chat"_q,
										base::unixtime::parse(d.vdate().v).toString(u"yyyy-MM-dd HH:mm"_q)),
									.text = qs(d.vmessage()),
								};
							}
						};
						res.match(
							[&](const MTPDmessages_messages &d) { collect(d.vmessages().v, d.vusers(), d.vchats()); },
							[&](const MTPDmessages_messagesSlice &d) { collect(d.vmessages().v, d.vusers(), d.vchats()); },
							[&](const MTPDmessages_channelMessages &d) { collect(d.vmessages().v, d.vusers(), d.vchats()); },
							[&](const MTPDmessages_messagesNotModified &) {});
						st->pendingRequests = std::max(0, st->pendingRequests - 1);
						rebuildSortedResults();
						scheduleRebuild();
					}).fail([=](const MTP::Error &) {
						if (!weakBox || st->searchGen != gen) return;
						st->pendingRequests = std::max(0, st->pendingRequests - 1);
						scheduleRebuild();
					}).handleFloodErrors().send();
					st->activeRequests.push_back(reqId);
				}

				if (*nextIdx < terms.size() && st->staggerTimer) {
					st->staggerTimer->setCallback([weakDispatch] {
						if (const auto fn = weakDispatch.lock(); fn && *fn) {
							(*fn)();
						}
					});
					st->staggerTimer->callOnce(180);
				} else {
					const auto selfSt = st;
					selfSt->activeDispatch.reset();
				}
			};
			(*dispatchOne)();
		};

		// Instant live member filtering while typing in Online/Members tabs
		queryField->changes(
		) | rpl::on_next([=] {
			if (isGroup && (st->activeTab == 0 || st->activeTab == 2)) {
				scheduleRebuild();
			}
		}, box->lifetime());

		queryField->submits(
		) | rpl::on_next([weakRunSearch] {
			if (const auto fn = weakRunSearch.lock(); fn && *fn) {
				(*fn)();
			}
		}, box->lifetime());

		if (isGroup) {
			seedLoadedHistory();
			st->onlineDebounceTimer = std::make_unique<base::Timer>([=] {
				if (weakBox) {
					scheduleRebuild();
				}
			});
			// Live event-driven Online status updates (filtered to group members + 300ms debounced)
			session->changes().peerUpdates(
				Data::PeerUpdate::Flag::OnlineStatus
			) | rpl::on_next([=](const Data::PeerUpdate &upd) {
				if (!weakBox || !upd.peer->isUser()) return;
				const auto uid = peerToUser(upd.peer->id).bare;
				const auto tracked = (st->serverParticipantIds.find(uid) != st->serverParticipantIds.end())
					|| (st->msgCountByUser.find(uid) != st->msgCountByUser.end());
				if (!tracked) return;
				if (st->onlineDebounceTimer && !st->onlineDebounceTimer->isActive()) {
					st->onlineDebounceTimer->callOnce(300);
				}
			}, box->lifetime());

			st->expirySweepTimer = std::make_unique<base::Timer>([=] {
				if (weakBox) {
					scheduleRebuild();
				}
			});
			st->expirySweepTimer->callEach(15000);

			// Immediately fetch fresh server participants + recent history window
			if (const auto fn = weakTriggerSync.lock(); fn && *fn) {
				(*fn)();
			}
		}

		(*rebuildFn)();
		if (isGroup) {
			refreshBulkUiInPlace();
			Ayu::AccountHealth::ProtectionManager::Instance().changes(
			) | rpl::on_next([=] {
				refreshBulkUiInPlace();
			}, box->lifetime());
		}

		box->addButton(
			rpl::single(Tr(u"Search"_q, u"بحث"_q)),
			[weakRunSearch] {
				if (const auto fn = weakRunSearch.lock(); fn && *fn) {
					(*fn)();
				}
			});
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

} // namespace Ayu::Intelligence

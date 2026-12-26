// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/intelligence/channel_inspector.h"

#include "apiwrap.h"
#include "ayu/features/intelligence/advanced_search_box.h"
#include "ayu/features/intelligence/multi_query_search_core.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "base/unixtime.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_peer.h"
#include "data/data_photo.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/image/image_location.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/userpic_view.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_dialogs.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"

#include <QtCore/QDateTime>
#include <QtCore/QPointer>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtGui/QMouseEvent>
#include <QtGui/QPen>
#include <algorithm>
#include <array>
#include <variant>

namespace Ayu::Intelligence {
namespace {

using Ayu::UnifiedI18n::Tr;

[[nodiscard]] bool IsStrictlyServerOnline(not_null<UserData*> user, int nowSec) {
	const auto ls = user->lastseen();
	return !ls.isHidden() && ls.isOnline(nowSec);
}

[[nodiscard]] QString IsolateBidi(const QString &s) {
	return QChar(0x2068) + s + QChar(0x2069);
}

[[nodiscard]] QString FormatUnixDate(int ts) {
	if (ts <= 0) {
		return u"-"_q;
	}
	return base::unixtime::parse(ts).toString(u"yyyy-MM-dd HH:mm"_q);
}

[[nodiscard]] QString FormatAgeShort(int createdTs) {
	if (createdTs <= 0) {
		return u"—"_q;
	}
	const auto diff = std::max(0, base::unixtime::now() - createdTs);
	const auto days = diff / 86400;
	if (days < 1) {
		return u"%1h"_q.arg(std::max(1, diff / 3600));
	}
	if (days < 60) {
		return u"%1d"_q.arg(days);
	}
	if (days < 365) {
		return u"%1mo"_q.arg(days / 30);
	}
	const auto yrs = days / 365.0;
	return u"%1y"_q.arg(QString::number(yrs, 'f', 1));
}

[[nodiscard]] int ExtractPeerDcId(not_null<PeerData*> peer) {
	const auto loc = peer->userpicLocation();
	if (const auto sfl = std::get_if<StorageFileLocation>(&loc.file().data)) {
		return sfl->dcId();
	}
	return 0;
}

[[nodiscard]] QString FormatUserStatus(not_null<UserData*> user, int nowSec) {
	if (user->isBot()) {
		return u"Bot"_q;
	}
	const auto ls = user->lastseen();
	if (!ls.isHidden() && ls.isOnline(nowSec)) {
		return Tr(u"Online"_q, u"متصل الآن"_q);
	}
	if (!ls.isHidden() && ls.onlineTill() > 0) {
		const auto ago = std::max(0, nowSec - int(ls.onlineTill()));
		if (ago < 3600) {
			return u"Seen %1m ago"_q.arg(std::max(1, ago / 60));
		}
		if (ago < 86400) {
			return u"Seen %1h ago"_q.arg(ago / 3600);
		}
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

[[nodiscard]] QColor ColorForUserStatus(not_null<UserData*> user, int nowSec) {
	if (user->isBot()) {
		return QColor(0x8B, 0x5C, 0xF6);
	}
	const auto ls = user->lastseen();
	if (!ls.isHidden() && ls.isOnline(nowSec)) {
		return QColor(0x22, 0xC5, 0x5E);
	}
	if (!ls.isHidden() && ls.onlineTill() > 0 && (nowSec - int(ls.onlineTill())) <= 900) {
		return QColor(0xF5, 0x9E, 0x0B);
	}
	if (ls.isRecently()) {
		return QColor(0x3B, 0x82, 0xF6);
	}
	return QColor(0x64, 0x74, 0x8B);
}

[[nodiscard]] int ParseFloodSec(const QString &type) {
	if (!type.startsWith(u"FLOOD_WAIT_"_q)
		&& !type.startsWith(u"FLOOD_PREMIUM_WAIT_"_q)) {
		return 0;
	}
	const auto idx = type.lastIndexOf('_');
	auto ok = false;
	const auto s = (idx >= 0) ? type.mid(idx + 1).toInt(&ok) : 30;
	return (ok && s > 0) ? s : 30;
}

struct MediaCounterItem {
	QString label;
	int count = 0;
	QColor color;
};

struct AdminRowData {
	UserId userId = 0;
	QString name;
	QString username;
	QString rank;
	bool isOwner = false;
	bool isOnline = false;
};

struct JoinRowData {
	UserId userId = 0;
	QString name;
	QString joinDate;
	QString statusText;
	QColor statusColor;
	bool isOnline = false;
};

class InspectorHeaderCard final : public Ui::RpWidget {
public:
	InspectorHeaderCard(
		QWidget *parent,
		base::weak_ptr<Main::Session> session,
		PeerId peerId,
		QString title,
		QString handleText,
		QString idCopyText,
		QString typeBadge,
		QColor typeColor,
		QStringList extraBadges,
		Fn<void(QString)> onCopyId)
	: RpWidget(parent)
	, _session(std::move(session))
	, _peerId(peerId)
	, _title(std::move(title))
	, _handleText(std::move(handleText))
	, _idCopyText(std::move(idCopyText))
	, _typeBadge(std::move(typeBadge))
	, _typeColor(typeColor)
	, _extraBadges(std::move(extraBadges))
	, _onCopyId(std::move(onCopyId)) {
		setMouseTracking(true);
		resize(width(), 84);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto card = rect().adjusted(16, 4, -16, -4);
		p.setPen(QPen(st::windowBgOver->c, 1.0));
		p.setBrush(st::windowBg);
		p.drawRoundedRect(card, 12, 12);

		// Avatar
		const auto photoSize = 48;
		const auto photoX = card.left() + 14;
		const auto photoY = card.top() + (card.height() - photoSize) / 2;
		const auto s = _session.get();
		const auto peer = (s && _peerId) ? s->data().peerLoaded(_peerId) : nullptr;
		if (peer) {
			peer->paintUserpicLeft(p, _userpic, photoX, photoY, width(), photoSize);
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(_typeColor);
			p.drawEllipse(photoX, photoY, photoSize, photoSize);
			p.setPen(Qt::white);
			p.setFont(st::semiboldFont);
			p.drawText(QRect(photoX, photoY, photoSize, photoSize), Qt::AlignCenter, _title.left(1).toUpper());
		}

		const auto left = photoX + photoSize + 12;
		const auto right = card.right() - 12;

		// Top-right type pill
		p.setFont(st::dialogsDateFont);
		const auto badgeW = st::dialogsDateFont->width(_typeBadge) + 16;
		const auto badgeRect = QRect(right - badgeW, card.top() + 10, badgeW, 20);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(_typeColor.red(), _typeColor.green(), _typeColor.blue(), 36));
		p.drawRoundedRect(badgeRect, 7, 7);
		p.setPen(_typeColor);
		p.drawText(badgeRect, Qt::AlignCenter, _typeBadge);

		// Title
		const auto titleAvail = std::max(0, badgeRect.left() - left - 8);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(left, card.top() + 10, titleAvail, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(_title, titleAvail));

		// Line 2: Handle + clickable ID chip
		p.setFont(st::dialogsDateFont);
		const auto idLabel = u"ID %1"_q.arg(_idCopyText);
		const auto idW = st::dialogsDateFont->width(idLabel) + 14;
		_idRect = QRect(right - idW, card.top() + 34, idW, 19);
		p.setPen(Qt::NoPen);
		p.setBrush(_hoverId ? st::windowBgActive->c : st::windowBgOver->c);
		p.drawRoundedRect(_idRect, 6, 6);
		p.setPen(_hoverId ? Qt::white : st::windowSubTextFg->c);
		p.drawText(_idRect, Qt::AlignCenter, idLabel);

		const auto handleAvail = std::max(0, _idRect.left() - left - 8);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(left, card.top() + 34, handleAvail, 19),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(_handleText, handleAvail));

		// Line 3: Extra security/status badges
		auto bx = left;
		for (const auto &b : _extraBadges) {
			const auto bw = st::dialogsDateFont->width(b) + 12;
			if (bx + bw > right) break;
			const auto isDanger = (b == u"SCAM"_q || b == u"FAKE"_q || b == u"No Forward"_q);
			const auto isGood = (b == u"Verified"_q || b == u"Anti-Spam"_q || b == u"Public"_q);
			const auto col = isDanger
				? QColor(0xEF, 0x44, 0x44)
				: isGood
				? QColor(0x22, 0xC5, 0x5E)
				: QColor(0x3B, 0x82, 0xF6);
			const auto br = QRect(bx, card.top() + 55, bw, 16);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(col.red(), col.green(), col.blue(), 30));
			p.drawRoundedRect(br, 5, 5);
			p.setPen(col);
			p.drawText(br, Qt::AlignCenter, b);
			bx += bw + 5;
		}
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto over = _idRect.contains(e->pos());
		if (_hoverId != over) {
			_hoverId = over;
			setCursor(over ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hoverId) {
			_hoverId = false;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton && _idRect.contains(e->pos()) && _onCopyId) {
			_onCopyId(_idCopyText);
		}
	}

private:
	base::weak_ptr<Main::Session> _session;
	PeerId _peerId = 0;
	QString _title;
	QString _handleText;
	QString _idCopyText;
	QString _typeBadge;
	QColor _typeColor;
	QStringList _extraBadges;
	Fn<void(QString)> _onCopyId;
	mutable Ui::PeerUserpicView _userpic;
	QRect _idRect;
	bool _hoverId = false;

};

class SegmentedTabBar final : public Ui::RpWidget {
public:
	SegmentedTabBar(
		QWidget *parent,
		std::vector<QString> labels,
		Fn<void(int)> onSelect)
	: RpWidget(parent)
	, _labels(std::move(labels))
	, _onSelect(std::move(onSelect)) {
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
	void paintEvent(QPaintEvent *e) override {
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
			const auto isAct = (i == _active);
			const auto isHov = (i == _hovered);
			if (isAct) {
				p.setPen(Qt::NoPen);
				p.setBrush(st::windowBgActive);
				p.drawRoundedRect(r, 7, 7);
			} else if (isHov) {
				p.setPen(Qt::NoPen);
				p.setBrush(st::windowBgOver);
				p.drawRoundedRect(r, 7, 7);
			}
			p.setPen(isAct ? Qt::white : st::windowFg->c);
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
					if (_onSelect) _onSelect(i);
				}
				return;
			}
		}
	}

private:
	std::vector<QString> _labels;
	std::vector<QRect> _rects;
	Fn<void(int)> _onSelect;
	int _active = 0;
	int _hovered = -1;

};

class InspectorMetricsGrid final : public Ui::RpWidget {
public:
	struct Tile {
		QString label;
		QString value;
		QColor accent;
	};

	InspectorMetricsGrid(QWidget *parent, std::array<Tile, 6> tiles)
	: RpWidget(parent)
	, _tiles(std::move(tiles)) {
		resize(width(), 112);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto padX = 16;
		const auto gap = 8;
		const auto cols = 3;
		const auto tileW = std::max(60, (width() - padX * 2 - gap * (cols - 1)) / cols);
		const auto tileH = 46;

		for (auto i = 0; i < 6; ++i) {
			const auto c = i % cols;
			const auto r = i / cols;
			const auto x = padX + c * (tileW + gap);
			const auto y = 8 + r * (tileH + gap);
			const auto box = QRect(x, y, tileW, tileH);
			const auto &t = _tiles[i];

			p.setPen(QPen(st::windowBgOver->c, 1.0));
			p.setBrush(st::windowBg);
			p.drawRoundedRect(box, 10, 10);

			p.setPen(Qt::NoPen);
			p.setBrush(t.accent);
			p.drawEllipse(x + 9, y + 10, 6, 6);

			p.setFont(st::dialogsDateFont);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				QRect(x + 20, y + 5, tileW - 24, 16),
				Qt::AlignVCenter | Qt::AlignLeft,
				st::dialogsDateFont->elided(t.label, tileW - 24));

			p.setFont(st::semiboldFont);
			p.setPen(st::windowFg);
			p.drawText(
				QRect(x + 9, y + 22, tileW - 16, 18),
				Qt::AlignVCenter | Qt::AlignLeft,
				st::semiboldFont->elided(t.value, tileW - 16));
		}
	}

private:
	std::array<Tile, 6> _tiles;

};

class MediaBarsWidget final : public Ui::RpWidget {
public:
	MediaBarsWidget(QWidget *parent, std::vector<MediaCounterItem> items)
	: RpWidget(parent)
	, _items(std::move(items)) {
		resize(width(), std::max(60, int(_items.size()) * 30 + 36));
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		auto total = 0;
		auto maxVal = 1;
		for (const auto &it : _items) {
			total += std::max(0, it.count);
			maxVal = std::max(maxVal, it.count);
		}

		const auto padX = 16;
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(padX, 6, width() - padX * 2, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			Tr(u"Total Indexed Media: %1"_q, u"إجمالي الوسائط المفهرسة: %1"_q).arg(total));

		auto y = 32;
		const auto labelW = 98;
		const auto countW = 76;
		const auto barLeft = padX + labelW;
		const auto barMaxW = std::max(40, width() - barLeft - padX - countW - 8);

		p.setFont(st::dialogsDateFont);
		for (const auto &it : _items) {
			p.setPen(st::windowSubTextFg);
			p.drawText(QRect(padX, y, labelW - 6, 22), Qt::AlignVCenter | Qt::AlignLeft, it.label);

			// Track background
			const auto track = QRect(barLeft, y + 6, barMaxW, 10);
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowBgOver);
			p.drawRoundedRect(track, 5, 5);

			// Fill bar
			if (it.count > 0) {
				const auto fillW = std::max(8, int((double(it.count) / double(maxVal)) * barMaxW));
				p.setBrush(it.color);
				p.drawRoundedRect(QRect(barLeft, y + 6, fillW, 10), 5, 5);
			}

			// Count + %
			const auto pct = (total > 0) ? int((double(it.count) * 100.0) / double(total) + 0.5) : 0;
			p.setPen(st::windowFg);
			p.drawText(
				QRect(barLeft + barMaxW + 8, y, countW, 22),
				Qt::AlignVCenter | Qt::AlignRight,
				u"%1 (%2%)"_q.arg(it.count).arg(pct));
			y += 30;
		}
	}

private:
	std::vector<MediaCounterItem> _items;

};

class InspectorMemberRow final : public Ui::RpWidget {
public:
	InspectorMemberRow(
		QWidget *parent,
		base::weak_ptr<Main::Session> session,
		UserId userId,
		QString title,
		QString subtitle,
		QString badgeText,
		QColor badgeColor,
		bool isOnline,
		Fn<void()> onClick)
	: RpWidget(parent)
	, _session(std::move(session))
	, _userId(userId)
	, _title(std::move(title))
	, _subtitle(std::move(subtitle))
	, _badgeText(std::move(badgeText))
	, _badgeColor(badgeColor)
	, _isOnline(isOnline)
	, _onClick(std::move(onClick)) {
		setMouseTracking(true);
		setCursor(style::cur_pointer);
		resize(width(), 52);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto card = rect().adjusted(16, 3, -16, -3);
		p.setPen(Qt::NoPen);
		p.setBrush(_hovered ? st::windowBgOver : st::windowBg);
		p.drawRoundedRect(card, 9, 9);

		const auto photoSize = 34;
		const auto photoX = card.left() + 10;
		const auto photoY = card.top() + (card.height() - photoSize) / 2;
		const auto s = _session.get();
		const auto u = (s && _userId) ? s->data().userLoaded(_userId) : nullptr;
		if (u) {
			u->paintUserpicLeft(p, _userpic, photoX, photoY, width(), photoSize);
		} else {
			p.setBrush(_badgeColor);
			p.drawEllipse(photoX, photoY, photoSize, photoSize);
			p.setPen(Qt::white);
			p.setFont(st::semiboldFont);
			p.drawText(QRect(photoX, photoY, photoSize, photoSize), Qt::AlignCenter, _title.left(1).toUpper());
		}

		if (_isOnline) {
			p.setPen(QPen(st::windowBg->c, 1.8));
			p.setBrush(QColor(0x22, 0xC5, 0x5E));
			p.drawEllipse(photoX + photoSize - 9, photoY + photoSize - 9, 10, 10);
		}

		const auto left = photoX + photoSize + 10;
		auto right = card.right() - 10;

		if (!_badgeText.isEmpty()) {
			p.setFont(st::dialogsDateFont);
			const auto bw = std::min(110, st::dialogsDateFont->width(_badgeText) + 14);
			const auto br = QRect(right - bw, card.top() + (card.height() - 20) / 2, bw, 20);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(_badgeColor.red(), _badgeColor.green(), _badgeColor.blue(), 34));
			p.drawRoundedRect(br, 6, 6);
			p.setPen(_badgeColor);
			p.drawText(br, Qt::AlignCenter, st::dialogsDateFont->elided(_badgeText, bw - 8));
			right = br.left() - 8;
		}

		const auto avail = std::max(0, right - left);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(left, card.top() + 5, avail, 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(IsolateBidi(_title), avail));

		p.setFont(st::dialogsDateFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(left, card.top() + 24, avail, 16),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(_subtitle, avail));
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
		if (e->button() == Qt::LeftButton && _onClick) {
			_onClick();
		}
	}

private:
	base::weak_ptr<Main::Session> _session;
	UserId _userId = 0;
	QString _title;
	QString _subtitle;
	QString _badgeText;
	QColor _badgeColor;
	bool _isOnline = false;
	Fn<void()> _onClick;
	mutable Ui::PeerUserpicView _userpic;
	bool _hovered = false;

};

class CurrentAvatarCard final : public Ui::RpWidget {
public:
	CurrentAvatarCard(
		QWidget *parent,
		base::weak_ptr<Main::Session> session,
		PeerId peerId,
		PhotoId photoId,
		int dcId,
		int historyCount,
		Fn<void()> onCopyPhotoId)
	: RpWidget(parent)
	, _session(std::move(session))
	, _peerId(peerId)
	, _photoId(photoId)
	, _dcId(dcId)
	, _historyCount(historyCount)
	, _onCopyPhotoId(std::move(onCopyPhotoId)) {
		setMouseTracking(true);
		resize(width(), 96);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto card = rect().adjusted(16, 6, -16, -6);
		p.setPen(QPen(st::windowBgOver->c, 1.0));
		p.setBrush(st::windowBg);
		p.drawRoundedRect(card, 12, 12);

		const auto photoSize = 62;
		const auto px = card.left() + 14;
		const auto py = card.top() + (card.height() - photoSize) / 2;
		const auto s = _session.get();
		const auto peer = (s && _peerId) ? s->data().peerLoaded(_peerId) : nullptr;
		if (peer) {
			peer->paintUserpicLeft(p, _userpic, px, py, width(), photoSize);
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowBgActive);
			p.drawEllipse(px, py, photoSize, photoSize);
		}

		const auto left = px + photoSize + 14;
		const auto right = card.right() - 14;
		const auto hasPhoto = (_photoId != 0 && _photoId != PeerData::kUnknownPhotoId);

		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(left, card.top() + 12, right - left, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			hasPhoto
				? Tr(u"Active Chat Avatar"_q, u"صورة المحادثة الحالية"_q)
				: Tr(u"No Custom Avatar Set"_q, u"لا توجد صورة مخصّصة"_q));

		p.setFont(st::dialogsDateFont);
		p.setPen(st::windowSubTextFg);
		const auto metaLine = hasPhoto
			? u"Photo ID: %1  ·  %2"_q.arg(_photoId).arg(QString::fromStdString(DatacenterLabel(_dcId)))
			: Tr(u"Default placeholder avatar"_q, u"صورة افتراضية"_q);
		p.drawText(
			QRect(left, card.top() + 34, right - left, 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(metaLine, right - left));

		const auto histLine = Tr(
			u"Recorded avatar changes in chat history: %1"_q,
			u"تغييرات الصور المسجّلة في السجل: %1"_q).arg(_historyCount);
		p.drawText(
			QRect(left, card.top() + 54, right - left - (hasPhoto ? 90 : 0), 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(histLine, std::max(0, right - left - (hasPhoto ? 90 : 0))));

		if (hasPhoto) {
			const auto lbl = u"Copy ID"_q;
			const auto bw = st::dialogsDateFont->width(lbl) + 16;
			_copyRect = QRect(right - bw, card.bottom() - 30, bw, 22);
			p.setPen(Qt::NoPen);
			p.setBrush(_hoverCopy ? st::windowBgActive->c : QColor(0x3B, 0x82, 0xF6, 36));
			p.drawRoundedRect(_copyRect, 7, 7);
			p.setPen(_hoverCopy ? Qt::white : QColor(0x3B, 0x82, 0xF6));
			p.drawText(_copyRect, Qt::AlignCenter, lbl);
		}
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto over = !_copyRect.isNull() && _copyRect.contains(e->pos());
		if (_hoverCopy != over) {
			_hoverCopy = over;
			setCursor(over ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hoverCopy) {
			_hoverCopy = false;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton && !_copyRect.isNull() && _copyRect.contains(e->pos()) && _onCopyPhotoId) {
			_onCopyPhotoId();
		}
	}

private:
	base::weak_ptr<Main::Session> _session;
	PeerId _peerId = 0;
	PhotoId _photoId = 0;
	int _dcId = 0;
	int _historyCount = 0;
	Fn<void()> _onCopyPhotoId;
	mutable Ui::PeerUserpicView _userpic;
	QRect _copyRect;
	bool _hoverCopy = false;

};

} // namespace

ChannelInspector &ChannelInspector::Instance() {
	static ChannelInspector instance;
	return instance;
}

QString ChannelInspector::buildInviteSummaryText(const InvitePreviewFacts &f) const {
	QStringList lines;
	const auto entityType = f.isBroadcast
		? Tr(u"Broadcast Channel"_q, u"قناة بث"_q)
		: f.isMegagroup
		? Tr(u"Supergroup"_q, u"مجموعة خارقة"_q)
		: f.isChannel
		? Tr(u"Channel"_q, u"قناة"_q)
		: Tr(u"Basic Group"_q, u"مجموعة عادية"_q);

	const auto joinMode = f.isRequestNeeded
		? Tr(u"Approval Required"_q, u"يتطلب موافقة الإدارة"_q)
		: Tr(u"Direct Join"_q, u"انضمام مباشر"_q);

	lines.append(Tr(u"Type: %1  |  Join: %2"_q, u"النوع: %1  |  الانضمام: %2"_q)
		.arg(entityType, joinMode));
	lines.append(Tr(u"Members: %1  |  Data Center: %2"_q, u"الأعضاء: %1  |  مركز البيانات: %2"_q)
		.arg(f.participantsCount)
		.arg(QString::fromStdString(DatacenterLabel(f.dcId))));

	if (f.photoId > 0) {
		lines.append(Tr(
			u"Avatar ID: %1  |  Uploaded: %2 (exists since >=)"_q,
			u"معرّف الصورة: %1  |  تاريخ الرفع: %2"_q)
			.arg(f.photoId)
			.arg(FormatUnixDate(f.photoDate)));
	}

	QStringList badges;
	if (f.isVerified) badges.append(u"Verified"_q);
	if (f.isScam) badges.append(u"SCAM"_q);
	if (f.isFake) badges.append(u"FAKE"_q);
	if (f.isPublic) badges.append(u"Public"_q);
	if (f.subscriptionStars > 0) {
		badges.append(u"Paid: %1 Stars / %2d"_q.arg(f.subscriptionStars).arg(f.subscriptionPeriodDays));
	}
	if (!badges.isEmpty()) {
		lines.append(Tr(u"Flags: %1"_q, u"الشارات: %1"_q).arg(badges.join(u" · "_q)));
	}

	if (!f.visibleParticipants.empty()) {
		auto bots = 0;
		auto prem = 0;
		auto online = 0;
		const auto nowSec = base::unixtime::now();
		for (const auto u : f.visibleParticipants) {
			if (!u) continue;
			if (u->isBot()) ++bots;
			if (u->isPremium()) ++prem;
			if (IsStrictlyServerOnline(u, nowSec)) ++online;
		}
		lines.append(Tr(
			u"Visible Sample: %1 (Online: %2, Premium: %3, Bots: %4)"_q,
			u"العينة الظاهرة: %1 (متصل: %2، بريميوم: %3، بوتات: %4)"_q)
			.arg(int(f.visibleParticipants.size()))
			.arg(online)
			.arg(prem)
			.arg(bots));
	}

	const auto refs = ExtractAboutReferences(f.about.toStdString());
	if (!refs.usernames.empty() || !refs.inviteHashes.empty() || !refs.domains.empty()) {
		QStringList refParts;
		if (!refs.usernames.empty()) {
			refParts.append(u"%1 @mentions"_q.arg(int(refs.usernames.size())));
		}
		if (!refs.inviteHashes.empty()) {
			refParts.append(u"%1 invite links"_q.arg(int(refs.inviteHashes.size())));
		}
		if (!refs.domains.empty()) {
			refParts.append(u"%1 external domains"_q.arg(int(refs.domains.size())));
		}
		lines.append(Tr(u"Bio References: %1"_q, u"روابط بالوصف: %1"_q).arg(refParts.join(u", "_q)));
	}
	return lines.join('\n');
}

void ChannelInspector::showFullInspectorBox(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	if (!UnifiedSettings::Store::Instance().isChannelInspectorEnabledFast()) {
		controller->showToast(Tr(
			u"Channel Inspector is disabled in Unified Tools settings."_q,
			u"محقق القنوات معطّل في الإعدادات."_q));
		return;
	}
	const auto session = &controller->session();
	const auto accountId = session->userId().bare;
	const auto weakSession = base::make_weak(session);
	const auto weakCtrl = base::make_weak(controller);
	const auto peerId = peer->id;
	const auto peerTitle = peer->name();
	const auto cacheKey = "peer_v2:" + std::to_string(peerId.value);
	const auto nowMs = static_cast<int64_t>(crl::now());

	if (!_cache.canStartRequest(accountId, cacheKey, nowMs)) {
		controller->showToast(Tr(
			u"Inspector is cooling down (FloodWait or already loading)."_q,
			u"الفحص قيد التحميل أو بانتظار تهدئة FloodWait."_q));
		return;
	}
	if (!_cache.beginRequest(accountId, cacheKey)) {
		return;
	}

	struct State {
		int activeTab = 0;
		int membersCount = 0;
		int adminsCount = 0;
		int onlineCount = 0;
		int sampleBots = 0;
		int samplePremium = 0;
		int slowmodeSec = 0;
		int createdDate = 0;
		int dcId = 0;
		int boostLevel = 0;
		int restrictedCount = 0;
		int kickedCount = 0;
		int avatarHistoryCount = 0;
		int joined1d = 0;
		int joined7d = 0;
		int joined30d = 0;
		PhotoId photoId = 0;
		QString typeBadge;
		QColor typeColor = QColor(0x3B, 0x82, 0xF6);
		QString handleText;
		QString idText;
		QStringList extraBadges;
		QString privacyReport;
		QString aboutText;
		QString extractedRefsText;
		std::vector<MediaCounterItem> mediaItems;
		std::vector<AdminRowData> admins;
		std::vector<JoinRowData> joins;
		QString mediaStatus = u"Loading media counters..."_q;
		QString adminsStatus = u"Loading administrators..."_q;
		QString joinsStatus = u"Loading recent member joins..."_q;
		bool mediaLoaded = false;
		bool adminsLoaded = false;
		bool joinsLoaded = false;
		bool avatarsLoaded = false;
		int pending = 0;
		bool hadFloodError = false;
		bool rebuildPending = false;
		std::vector<mtpRequestId> reqIds;
		rpl::event_stream<> updated;
	};
	const auto st = std::make_shared<State>();

	// Immediate O(1) deep metadata extraction from loaded PeerData
	{
		const auto uname = peer->username();
		st->handleText = uname.isEmpty() ? Tr(u"Private entity"_q, u"كيان خاص"_q) : (u"@"_q + uname);
		st->dcId = ExtractPeerDcId(peer);
		st->photoId = peer->userpicPhotoId();

		if (const auto ch = peer->asChannel()) {
			st->idText = u"-100%1"_q.arg(peerToChannel(peerId).bare);
			st->membersCount = std::max(0, ch->membersCount());
			st->adminsCount = std::max(0, ch->adminsCount());
			st->slowmodeSec = ch->slowmodeSeconds();
			st->createdDate = ch->date;
			st->boostLevel = ch->levelHint();
			st->restrictedCount = ch->restrictedCount();
			st->kickedCount = ch->kickedCount();
			if (ch->isForum()) {
				st->typeBadge = u"Forum"_q;
				st->typeColor = QColor(0x8B, 0x5C, 0xF6);
			} else if (ch->isBroadcast()) {
				st->typeBadge = u"Channel"_q;
				st->typeColor = QColor(0x3B, 0x82, 0xF6);
			} else {
				st->typeBadge = u"Supergroup"_q;
				st->typeColor = QColor(0x10, 0xB9, 0x81);
			}

			const auto flags = ch->flags();
			if (flags & ChannelDataFlag::Verified) st->extraBadges.append(u"Verified"_q);
			if (flags & ChannelDataFlag::Scam) st->extraBadges.append(u"SCAM"_q);
			if (flags & ChannelDataFlag::Fake) st->extraBadges.append(u"FAKE"_q);
			if (!uname.isEmpty()) st->extraBadges.append(u"Public"_q);
			if (!ch->allowsForwarding()) st->extraBadges.append(u"No Forward"_q);
			if (ch->antiSpamMode()) st->extraBadges.append(u"Anti-Spam"_q);
			if (flags & ChannelDataFlag::RequestToJoin) st->extraBadges.append(u"Approval Join"_q);
			if (flags & ChannelDataFlag::ParticipantsHidden) st->extraBadges.append(u"Hidden Members"_q);

			QStringList priv;
			priv.append(u"• Content Protection: %1"_q.arg(
				!ch->allowsForwarding() ? u"Protected (No Forwarding / Saving)"_q : u"Standard (Forwarding Allowed)"_q));
			priv.append(u"• Join Policy: %1"_q.arg(
				(flags & ChannelDataFlag::RequestToJoin)
					? u"Admin Approval Required"_q
					: (flags & ChannelDataFlag::JoinToWrite)
					? u"Join Required to Send Messages"_q
					: u"Open Join"_q));
			priv.append(u"• Member Privacy: %1  ·  Pre-History: %2"_q.arg(
				(flags & ChannelDataFlag::ParticipantsHidden) ? u"Members Hidden"_q : u"Members Visible"_q,
				(flags & ChannelDataFlag::PreHistoryHidden) ? u"Hidden for New Members"_q : u"Visible"_q));
			priv.append(u"• Moderation: Anti-Spam %1  ·  Forum %2  ·  Linked Chat %3"_q.arg(
				ch->antiSpamMode() ? u"Aggressive"_q : u"Standard"_q,
				ch->isForum() ? u"Enabled"_q : u"Off"_q,
				(flags & ChannelDataFlag::HasLink) ? u"Connected"_q : u"None"_q));
			if (st->boostLevel > 0 || st->kickedCount > 0 || st->restrictedCount > 0) {
				priv.append(u"• Boost Level: %1  ·  Banned: %2  ·  Restricted: %3"_q
					.arg(st->boostLevel).arg(st->kickedCount).arg(st->restrictedCount));
			}
			priv.append(u"• Created / Anchor Date: %1"_q.arg(FormatUnixDate(st->createdDate)));
			st->privacyReport = priv.join('\n');
		} else if (const auto chat = peer->asChat()) {
			st->idText = u"-%1"_q.arg(peerToChat(peerId).bare);
			st->membersCount = std::max(0, chat->count);
			st->typeBadge = u"Basic Group"_q;
			st->typeColor = QColor(0x06, 0xB6, 0xD4);
			const auto nowSec = base::unixtime::now();
			for (const auto &u : chat->participants) {
				if (IsStrictlyServerOnline(u, nowSec)) ++st->onlineCount;
				if (u->isBot()) ++st->sampleBots;
				if (u->isPremium()) ++st->samplePremium;
			}
			st->privacyReport = u"• Legacy Basic Group (%1 members loaded)\n• Online Now: %2  ·  Premium: %3  ·  Bots: %4"_q
				.arg(st->membersCount).arg(st->onlineCount).arg(st->samplePremium).arg(st->sampleBots);
		} else {
			st->idText = QString::number(peerId.value);
			st->typeBadge = u"Chat"_q;
		}

		st->aboutText = peer->about().trimmed();
		if (!st->aboutText.isEmpty()) {
			const auto refs = ExtractAboutReferences(st->aboutText.toStdString());
			QStringList rl;
			for (const auto &u : refs.usernames) rl.append(u"@"_q + QString::fromStdString(u));
			for (const auto &h : refs.inviteHashes) rl.append(u"t.me/+"_q + QString::fromStdString(h));
			for (const auto &d : refs.domains) rl.append(QString::fromStdString(d));
			if (!rl.isEmpty()) {
				st->extractedRefsText = rl.join(u"  ·  "_q);
			}
		}
	}

	const auto buildPlainTextReport = [=] {
		QStringList out;
		out.append(u"=== Channel/Group Inspector: %1 ==="_q.arg(peerTitle));
		out.append(u"Type: %1 | Handle: %2 | ID: %3"_q.arg(st->typeBadge, st->handleText, st->idText));
		out.append(u"Members: %1 | Online Now: %2 | Admins: %3 | DC: %4 | Slowmode: %5s | Age: %6"_q
			.arg(st->membersCount)
			.arg(st->onlineCount)
			.arg(st->adminsCount)
			.arg(QString::fromStdString(DatacenterLabel(st->dcId)))
			.arg(st->slowmodeSec)
			.arg(FormatAgeShort(st->createdDate)));
		if (!st->privacyReport.isEmpty()) {
			out.append(u"\n[Security & Privacy]\n"_q + st->privacyReport);
		}
		if (!st->aboutText.isEmpty()) {
			out.append(u"\n[About]\n"_q + st->aboutText);
		}
		if (!st->mediaItems.empty()) {
			QStringList mp;
			for (const auto &m : st->mediaItems) {
				mp.append(u"%1: %2"_q.arg(m.label).arg(m.count));
			}
			out.append(u"\n[Media]\n"_q + mp.join(u" | "_q));
		}
		if (!st->admins.empty()) {
			QStringList ap;
			for (const auto &a : st->admins) {
				ap.append(u"%1 %2 (%3)"_q.arg(a.isOwner ? u"★"_q : u"•"_q, a.name, a.rank));
			}
			out.append(u"\n[Admins]\n"_q + ap.join('\n'));
		}
		if (!st->joins.empty()) {
			out.append(u"\n[Recent Joins: 24h=%1 | 7d=%2 | 30d=%3]"_q.arg(st->joined1d).arg(st->joined7d).arg(st->joined30d));
			for (const auto &j : st->joins) {
				out.append(u"• %1 — %2 (%3)"_q.arg(j.name, j.joinDate, j.statusText));
			}
		}
		return out.join('\n');
	};

	const auto finalizeIfDone = [=] {
		if (st->pending > 0) {
			--st->pending;
		}
		if (st->pending == 0) {
			_cache.failRequest(accountId, cacheKey, static_cast<int64_t>(crl::now()), 0);
		}
		st->updated.fire({});
	};

	const auto isChannel = (peer->asChannel() != nullptr);
	st->pending = isChannel ? 4 : 2;

	// 1. Media Distribution via messages.getSearchCounters (8 filters)
	{
		QVector<MTPMessagesFilter> filters;
		filters.push_back(MTP_inputMessagesFilterPhotos());
		filters.push_back(MTP_inputMessagesFilterVideo());
		filters.push_back(MTP_inputMessagesFilterRoundVideo());
		filters.push_back(MTP_inputMessagesFilterGif());
		filters.push_back(MTP_inputMessagesFilterDocument());
		filters.push_back(MTP_inputMessagesFilterMusic());
		filters.push_back(MTP_inputMessagesFilterVoice());
		filters.push_back(MTP_inputMessagesFilterUrl());

		const auto reqId = session->api().request(MTPmessages_GetSearchCounters(
			MTP_flags(0),
			peer->input(),
			MTPInputPeer(),
			MTP_int(0),
			MTP_vector<MTPMessagesFilter>(filters)
		)).done([=](const MTPVector<MTPmessages_SearchCounter> &res) {
			const std::array<std::pair<QString, QColor>, 8> meta = {{
				{ u"Photos"_q, QColor(0x3B, 0x82, 0xF6) },
				{ u"Videos"_q, QColor(0x8B, 0x5C, 0xF6) },
				{ u"Round Videos"_q, QColor(0xEC, 0x48, 0x99) },
				{ u"GIFs"_q, QColor(0xF5, 0x9E, 0x0B) },
				{ u"Files"_q, QColor(0x10, 0xB9, 0x81) },
				{ u"Music"_q, QColor(0x06, 0xB6, 0xD4) },
				{ u"Voice"_q, QColor(0xF9, 0x73, 0x16) },
				{ u"Links"_q, QColor(0x63, 0x66, 0xF1) },
			}};
			st->mediaItems.clear();
			auto idx = 0;
			for (const auto &c : res.v) {
				if (idx < 8) {
					st->mediaItems.push_back(MediaCounterItem{
						.label = meta[idx].first,
						.count = c.c_messages_searchCounter().vcount().v,
						.color = meta[idx].second,
					});
				}
				++idx;
			}
			st->mediaLoaded = true;
			finalizeIfDone();
		}).fail([=](const MTP::Error &err) {
			const auto fs = ParseFloodSec(err.type());
			if (fs > 0) {
				st->hadFloodError = true;
				_cache.failRequest(accountId, cacheKey, static_cast<int64_t>(crl::now()), fs);
			}
			st->mediaStatus = Tr(u"Media counters unavailable (%1)"_q, u"تعذّر جلب إحصائيات الوسائط (%1)"_q).arg(err.type());
			st->mediaLoaded = true;
			finalizeIfDone();
		}).handleFloodErrors().send();
		st->reqIds.push_back(reqId);
	}

	// 2. Avatar History via messages.search(ChatPhotos)
	{
		const auto reqId = session->api().request(MTPmessages_Search(
			MTP_flags(0),
			peer->input(),
			MTP_string(""),
			MTP_inputPeerEmpty(),
			MTPInputPeer(),
			MTPVector<MTPReaction>(),
			MTP_int(0),
			MTP_inputMessagesFilterChatPhotos(),
			MTP_int(0),
			MTP_int(0),
			MTP_int(0),
			MTP_int(0),
			MTP_int(50),
			MTP_int(0),
			MTP_int(0),
			MTP_long(0)
		)).done([=](const MTPmessages_Messages &res) {
			auto total = 0;
			res.match([&](const MTPDmessages_messages &d) {
				total = int(d.vmessages().v.size());
			}, [&](const MTPDmessages_messagesSlice &d) {
				total = d.vcount().v;
			}, [&](const MTPDmessages_channelMessages &d) {
				total = d.vcount().v;
			}, [&](const MTPDmessages_messagesNotModified &) {
			});
			st->avatarHistoryCount = total;
			st->avatarsLoaded = true;
			finalizeIfDone();
		}).fail([=](const MTP::Error &err) {
			const auto fs = ParseFloodSec(err.type());
			if (fs > 0) {
				st->hadFloodError = true;
				_cache.failRequest(accountId, cacheKey, static_cast<int64_t>(crl::now()), fs);
			}
			st->avatarsLoaded = true;
			finalizeIfDone();
		}).handleFloodErrors().send();
		st->reqIds.push_back(reqId);
	}

	// 3 & 4. Admins & Recent Members/Joins/Online Sample for Channels/Supergroups
	if (const auto ch = peer->asChannel()) {
		const auto req1 = session->api().request(MTPchannels_GetParticipants(
			ch->inputChannel(),
			MTP_channelParticipantsAdmins(),
			MTP_int(0),
			MTP_int(50),
			MTP_long(0)
		)).done([=](const MTPchannels_ChannelParticipants &res) {
			const auto s = weakSession.get();
			if (!s) return;
			const auto nowSec = base::unixtime::now();
			st->admins.clear();
			res.match([&](const MTPDchannels_channelParticipants &d) {
				s->data().processUsers(d.vusers());
				for (const auto &p : d.vparticipants().v) {
					p.match([&](const MTPDchannelParticipantCreator &c) {
						const auto uid = UserId(c.vuser_id().v);
						const auto u = s->data().userLoaded(uid);
						st->admins.push_back(AdminRowData{
							.userId = uid,
							.name = u ? u->name() : u"User %1"_q.arg(uid.bare),
							.username = (u && !u->username().isEmpty()) ? (u"@"_q + u->username()) : u"ID %1"_q.arg(uid.bare),
							.rank = c.vrank() ? qs(*c.vrank()) : u"Owner"_q,
							.isOwner = true,
							.isOnline = u ? IsStrictlyServerOnline(u, nowSec) : false,
						});
					}, [&](const MTPDchannelParticipantAdmin &a) {
						const auto uid = UserId(a.vuser_id().v);
						const auto u = s->data().userLoaded(uid);
						st->admins.push_back(AdminRowData{
							.userId = uid,
							.name = u ? u->name() : u"User %1"_q.arg(uid.bare),
							.username = (u && !u->username().isEmpty()) ? (u"@"_q + u->username()) : u"ID %1"_q.arg(uid.bare),
							.rank = a.vrank() ? qs(*a.vrank()) : u"Admin"_q,
							.isOwner = false,
							.isOnline = u ? IsStrictlyServerOnline(u, nowSec) : false,
						});
					}, [&](const auto &) {
					});
				}
			}, [&](const MTPDchannels_channelParticipantsNotModified &) {
			});
			if (!st->admins.empty()) {
				st->adminsCount = std::max(st->adminsCount, int(st->admins.size()));
			}
			st->adminsLoaded = true;
			if (st->admins.empty()) {
				st->adminsStatus = Tr(u"Administrators list is hidden by privacy settings."_q, u"قائمة المشرفين مخفية بإعدادات الخصوصية."_q);
			}
			finalizeIfDone();
		}).fail([=](const MTP::Error &err) {
			const auto fs = ParseFloodSec(err.type());
			if (fs > 0) {
				st->hadFloodError = true;
				_cache.failRequest(accountId, cacheKey, static_cast<int64_t>(crl::now()), fs);
			}
			st->adminsLoaded = true;
			st->adminsStatus = Tr(u"Admins list unavailable (insufficient rights)."_q, u"قائمة المشرفين غير متاحة (صلاحيات غير كافية)."_q);
			finalizeIfDone();
		}).handleFloodErrors().send();
		st->reqIds.push_back(req1);

		const auto req2 = session->api().request(MTPchannels_GetParticipants(
			ch->inputChannel(),
			MTP_channelParticipantsRecent(),
			MTP_int(0),
			MTP_int(200),
			MTP_long(0)
		)).done([=](const MTPchannels_ChannelParticipants &res) {
			const auto s = weakSession.get();
			if (!s) return;
			const auto nowSec = base::unixtime::now();
			st->joined1d = 0;
			st->joined7d = 0;
			st->joined30d = 0;
			st->onlineCount = 0;
			st->sampleBots = 0;
			st->samplePremium = 0;
			st->joins.clear();
			res.match([&](const MTPDchannels_channelParticipants &d) {
				s->data().processUsers(d.vusers());
				for (const auto &mu : d.vusers().v) {
					if (mu.type() == mtpc_user) {
						const auto uid = UserId(mu.c_user().vid().v);
						if (const auto u = s->data().userLoaded(uid)) {
							if (u->isBot()) {
								++st->sampleBots;
							} else {
								if (IsStrictlyServerOnline(u, nowSec)) ++st->onlineCount;
								if (u->isPremium()) ++st->samplePremium;
							}
						}
					}
				}
				for (const auto &p : d.vparticipants().v) {
					p.match([&](const MTPDchannelParticipant &m) {
						const auto dt = m.vdate().v;
						const auto age = nowSec - dt;
						if (age <= 86400) ++st->joined1d;
						if (age <= 7 * 86400) ++st->joined7d;
						if (age <= 30 * 86400) ++st->joined30d;
						if (st->joins.size() < 25) {
							const auto uid = UserId(m.vuser_id().v);
							const auto u = s->data().userLoaded(uid);
							st->joins.push_back(JoinRowData{
								.userId = uid,
								.name = u ? u->name() : u"User %1"_q.arg(uid.bare),
								.joinDate = FormatUnixDate(dt),
								.statusText = u ? FormatUserStatus(u, nowSec) : u"—"_q,
								.statusColor = u ? ColorForUserStatus(u, nowSec) : QColor(0x64, 0x74, 0x8B),
								.isOnline = u ? IsStrictlyServerOnline(u, nowSec) : false,
							});
						}
					}, [&](const auto &) {
					});
				}
			}, [&](const MTPDchannels_channelParticipantsNotModified &) {
			});
			st->joinsLoaded = true;
			if (st->joins.empty()) {
				st->joinsStatus = Tr(u"Member join log is hidden by group privacy."_q, u"سجل الانضمام مخفي بإعدادات المجموعة."_q);
			}
			finalizeIfDone();
		}).fail([=](const MTP::Error &err) {
			const auto fs = ParseFloodSec(err.type());
			if (fs > 0) {
				st->hadFloodError = true;
				_cache.failRequest(accountId, cacheKey, static_cast<int64_t>(crl::now()), fs);
			}
			st->joinsLoaded = true;
			st->joinsStatus = Tr(u"Member join log unavailable."_q, u"سجل الانضمام غير متاح."_q);
			finalizeIfDone();
		}).handleFloodErrors().send();
		st->reqIds.push_back(req2);
	} else {
		st->adminsLoaded = true;
		st->joinsLoaded = true;
		st->adminsStatus = Tr(u"Basic group admin details are shown in Chat Info."_q, u"تفاصيل المشرفين متاحة في معلومات المجموعة."_q);
		st->joinsStatus = Tr(u"Join timestamps are only provided for Supergroups."_q, u"تواريخ الانضمام متوفرة للمجموعات الخارقة فقط."_q);
	}

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Tr(u"Channel & Group Inspector"_q, u"محقّق القنوات والمجموعات"_q)));
		box->setWidth(480);

		box->lifetime().add([=] {
			if (st->pending > 0) {
				_cache.failRequest(accountId, cacheKey, static_cast<int64_t>(crl::now()), 0);
			}
			if (const auto s = weakSession.get()) {
				for (const auto id : st->reqIds) {
					if (id) s->api().request(id).cancel();
				}
			}
		});

		// Pinned top header + segmented tab bar (zero clipping, instant tab switching!)
		auto pinnedTop = object_ptr<Ui::VerticalLayout>(box);
		pinnedTop->add(object_ptr<InspectorHeaderCard>(
			pinnedTop,
			weakSession,
			peerId,
			peerTitle,
			st->handleText,
			st->idText,
			st->typeBadge,
			st->typeColor,
			st->extraBadges,
			[=](QString idVal) {
				if (const auto cb = QGuiApplication::clipboard()) {
					cb->setText(idVal);
				}
				if (const auto c = weakCtrl.get()) {
					c->showToast(Tr(u"Copied ID: %1"_q, u"تم نسخ المعرّف: %1"_q).arg(idVal));
				}
			}));

		const auto weakBox = QPointer<Ui::GenericBox>(box.get());
		const auto rebuildFn = std::make_shared<Fn<void()>>();
		const auto weakRebuild = std::weak_ptr<Fn<void()>>(rebuildFn);
		box->lifetime().add([rebuildFn] { *rebuildFn = nullptr; });

		const auto scheduleRebuild = [=] {
			if (st->rebuildPending) return;
			st->rebuildPending = true;
			crl::on_main([=] {
				if (!weakBox) return;
				st->rebuildPending = false;
				if (const auto fn = weakRebuild.lock(); fn && *fn) {
					(*fn)();
				}
			});
		};

		const auto tabBar = pinnedTop->add(object_ptr<SegmentedTabBar>(
			pinnedTop,
			std::vector<QString>{
				Tr(u"Overview"_q, u"نظرة عامة"_q),
				Tr(u"Media"_q, u"الوسائط"_q),
				Tr(u"Admins"_q, u"المشرفون"_q),
				Tr(u"Joins"_q, u"الانضمام"_q),
				Tr(u"Avatars"_q, u"الصور"_q),
			},
			[=](int idx) {
				st->activeTab = idx;
				scheduleRebuild();
			}));
		box->setPinnedToTopContent(std::move(pinnedTop));

		const auto content = box->verticalLayout()->add(
			object_ptr<Ui::VerticalLayout>(box));

		*rebuildFn = [=] {
			if (!weakBox) return;
			content->clear();

			if (st->adminsLoaded && !st->admins.empty()) {
				tabBar->setLabel(2, Tr(u"Admins (%1)"_q, u"المشرفون (%1)"_q).arg(int(st->admins.size())));
			}
			if (st->joinsLoaded && !st->joins.empty()) {
				tabBar->setLabel(3, Tr(u"Joins (%1)"_q, u"الانضمام (%1)"_q).arg(int(st->joins.size())));
			}

			if (st->activeTab == 0) {
				// Tab 0: Overview & Deep Privacy Metadata
				const auto dcShort = st->dcId > 0 ? u"DC %1"_q.arg(st->dcId) : u"—"_q;
				const auto slowStr = st->slowmodeSec > 0 ? u"%1s"_q.arg(st->slowmodeSec) : u"Off"_q;
				content->add(object_ptr<InspectorMetricsGrid>(
					content,
					std::array<InspectorMetricsGrid::Tile, 6>{{
						{ u"Members"_q, Lang::FormatCountToShort(st->membersCount).string, QColor(0x3B, 0x82, 0xF6) },
						{ u"Online Now"_q, QString::number(st->onlineCount), QColor(0x22, 0xC5, 0x5E) },
						{ u"Admins"_q, QString::number(st->adminsCount), QColor(0xF5, 0x9E, 0x0B) },
						{ u"Data Center"_q, dcShort, QColor(0x8B, 0x5C, 0xF6) },
						{ u"Slowmode"_q, slowStr, QColor(0x06, 0xB6, 0xD4) },
						{ u"Age"_q, FormatAgeShort(st->createdDate), QColor(0xEC, 0x48, 0x99) },
					}}));

				if (st->joinsLoaded && (st->joined1d > 0 || st->joined7d > 0 || st->samplePremium > 0 || st->sampleBots > 0)) {
					content->add(
						object_ptr<Ui::FlatLabel>(
							content,
							Tr(u"Activity & Sample Composition"_q, u"النشاط وتكوين العينة"_q),
							st::defaultSubsectionTitle),
						QMargins(16, 8, 16, 2));
					content->add(
						object_ptr<Ui::FlatLabel>(
							content,
							u"Joined: 24h = %1  ·  7d = %2  ·  30d = %3\nSample Breakdown: Online %4  ·  Premium %5  ·  Bots %6"_q
								.arg(st->joined1d).arg(st->joined7d).arg(st->joined30d)
								.arg(st->onlineCount).arg(st->samplePremium).arg(st->sampleBots),
							st::boxLabel),
						QMargins(16, 2, 16, 8));
				}

				content->add(
					object_ptr<Ui::FlatLabel>(
						content,
						Tr(u"Security & Privacy Profile"_q, u"الأمان وإعدادات الخصوصية"_q),
						st::defaultSubsectionTitle),
					QMargins(16, 6, 16, 2));
				const auto privLbl = content->add(
					object_ptr<Ui::FlatLabel>(content, st->privacyReport, st::boxLabel),
					QMargins(16, 2, 16, 8));
				privLbl->setSelectable(true);

				if (!st->aboutText.isEmpty()) {
					content->add(
						object_ptr<Ui::FlatLabel>(
							content,
							Tr(u"Description / Bio"_q, u"الوصف"_q),
							st::defaultSubsectionTitle),
						QMargins(16, 6, 16, 2));
					const auto aboutLbl = content->add(
						object_ptr<Ui::FlatLabel>(content, st->aboutText, st::boxLabel),
						QMargins(16, 2, 16, 6));
					aboutLbl->setSelectable(true);
				}
				if (!st->extractedRefsText.isEmpty()) {
					content->add(
						object_ptr<Ui::FlatLabel>(
							content,
							Tr(u"Extracted Links & @Mentions"_q, u"الروابط والمعرّفات المستخرجة"_q),
							st::defaultSubsectionTitle),
						QMargins(16, 6, 16, 2));
					const auto refLbl = content->add(
						object_ptr<Ui::FlatLabel>(content, st->extractedRefsText, st::boxLabel),
						QMargins(16, 2, 16, 10));
					refLbl->setSelectable(true);
				}
			} else if (st->activeTab == 1) {
				// Tab 1: Visual Media Distribution Bars
				if (!st->mediaItems.empty()) {
					content->add(object_ptr<MediaBarsWidget>(content, st->mediaItems), QMargins(0, 6, 0, 8));
				} else {
					content->add(
						object_ptr<Ui::FlatLabel>(content, st->mediaStatus, st::boxLabel),
						QMargins(16, 14, 16, 14));
				}
			} else if (st->activeTab == 2) {
				// Tab 2: Admins
				if (st->admins.empty()) {
					content->add(
						object_ptr<Ui::FlatLabel>(content, st->adminsStatus, st::boxLabel),
						QMargins(16, 14, 16, 14));
				} else {
					for (const auto &a : st->admins) {
						const auto uid = a.userId;
						content->add(object_ptr<InspectorMemberRow>(
							content,
							weakSession,
							uid,
							a.name,
							a.username,
							a.isOwner ? (u"★ "_q + a.rank) : a.rank,
							a.isOwner ? QColor(0xF5, 0x9E, 0x0B) : QColor(0x3B, 0x82, 0xF6),
							a.isOnline,
							[=] {
								if (weakBox) weakBox->closeBox();
								const auto s2 = weakSession.get();
								const auto c2 = weakCtrl.get();
								if (s2 && c2) {
									if (const auto u2 = s2->data().userLoaded(uid)) {
										c2->showPeerInfo(u2);
									}
								}
							}));
					}
				}
			} else if (st->activeTab == 3) {
				// Tab 3: Recent Join Log (BiDi-safe & clickable)
				if (st->joinsLoaded && !st->joins.empty()) {
					content->add(
						object_ptr<Ui::FlatLabel>(
							content,
							Tr(u"Recent Joins · 24h: %1  |  7d: %2  |  30d: %3"_q, u"الانضمامات · 24س: %1  |  7أ: %2  |  30ي: %3"_q)
								.arg(st->joined1d).arg(st->joined7d).arg(st->joined30d),
							st::defaultSubsectionTitle),
						QMargins(16, 8, 16, 4));
					for (const auto &j : st->joins) {
						const auto uid = j.userId;
						content->add(object_ptr<InspectorMemberRow>(
							content,
							weakSession,
							uid,
							j.name,
							u"Joined %1"_q.arg(j.joinDate),
							j.statusText,
							j.statusColor,
							j.isOnline,
							[=] {
								if (weakBox) weakBox->closeBox();
								const auto s2 = weakSession.get();
								const auto c2 = weakCtrl.get();
								if (s2 && c2) {
									if (const auto u2 = s2->data().userLoaded(uid)) {
										c2->showPeerInfo(u2);
									}
								}
							}));
					}
				} else {
					content->add(
						object_ptr<Ui::FlatLabel>(content, st->joinsStatus, st::boxLabel),
						QMargins(16, 14, 16, 14));
				}
			} else if (st->activeTab == 4) {
				// Tab 4: Active Avatar Preview + Photo History
				content->add(object_ptr<CurrentAvatarCard>(
					content,
					weakSession,
					peerId,
					st->photoId,
					st->dcId,
					st->avatarHistoryCount,
					[=] {
						if (const auto cb = QGuiApplication::clipboard()) {
							cb->setText(QString::number(st->photoId));
						}
						if (const auto c2 = weakCtrl.get()) {
							c2->showToast(Tr(u"Photo ID copied"_q, u"تم نسخ معرّف الصورة"_q));
						}
					}));
			}

			content->resizeToWidth(box->width());
		};

		st->updated.events(
		) | rpl::on_next([=] {
			scheduleRebuild();
		}, box->lifetime());

		(*rebuildFn)();

		box->addButton(
			rpl::single(Tr(u"Copy Report"_q, u"نسخ التقرير"_q)),
			[=] {
				if (const auto cb = QGuiApplication::clipboard()) {
					cb->setText(buildPlainTextReport());
				}
				if (const auto c = weakCtrl.get()) {
					c->showToast(Tr(u"Inspector report copied"_q, u"تم نسخ التقرير"_q));
				}
			});
		box->addLeftButton(
			rpl::single(Tr(u"Search+ & Online"_q, u"بحث متقدم + أونلاين"_q)),
			[=] {
				if (weakBox) weakBox->closeBox();
				const auto s2 = weakSession.get();
				const auto c2 = weakCtrl.get();
				if (s2 && c2) {
					if (const auto h = s2->data().historyLoaded(peerId)) {
						ShowSearchPlusBox(c2, h);
					}
				}
			});
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

void ChannelInspector::showInviteInspectorBox(
		not_null<Window::SessionController*> controller,
		const QString &inviteHash) {
	if (!UnifiedSettings::Store::Instance().isChannelInspectorEnabledFast()) {
		return;
	}
	const auto session = &controller->session();
	const auto accountId = session->userId().bare;
	const auto key = "inv:" + inviteHash.toStdString();
	const auto nowMs = static_cast<int64_t>(crl::now());
	const auto weakCtrl = base::make_weak(controller);
	const auto weakSession = base::make_weak(session);

	if (const auto cached = _cache.getCached(accountId, key, nowMs)) {
		controller->show(Box([=](not_null<Ui::GenericBox*> box) {
			box->setTitle(rpl::single(Tr(u"Invite Link Inspector (Cached)"_q, u"فحص رابط الدعوة (مخزّن)"_q)));
			box->setWidth(460);
			const auto lbl = box->verticalLayout()->add(
				object_ptr<Ui::FlatLabel>(box, QString::fromStdString(*cached), st::boxLabel),
				QMargins(16, 10, 16, 12));
			lbl->setSelectable(true);
			box->addButton(tr::lng_close(), [=] { box->closeBox(); });
		}));
		return;
	}
	if (!_cache.canStartRequest(accountId, key, nowMs)) {
		controller->showToast(Tr(
			u"Invite check is cooling down (FloodWait or already loading)."_q,
			u"فحص الدعوة قيد التحميل أو بانتظار تهدئة FloodWait."_q));
		return;
	}
	if (!_cache.beginRequest(accountId, key)) {
		return;
	}

	session->api().request(MTPmessages_CheckChatInvite(
		MTP_string(inviteHash)
	)).done([=](const MTPChatInvite &result) {
		const auto s = weakSession.get();
		const auto c = weakCtrl.get();
		if (!s || !c) {
			_cache.failRequest(accountId, key, static_cast<int64_t>(crl::now()), 0);
			return;
		}
		result.match([&](const MTPDchatInviteAlready &d) {
			_cache.failRequest(accountId, key, static_cast<int64_t>(crl::now()), 0);
			if (const auto peer = s->data().processChat(d.vchat())) {
				showFullInspectorBox(c, peer);
			}
		}, [&](const MTPDchatInvitePeek &d) {
			_cache.failRequest(accountId, key, static_cast<int64_t>(crl::now()), 0);
			if (const auto peer = s->data().processChat(d.vchat())) {
				showFullInspectorBox(c, peer);
			}
		}, [&](const MTPDchatInvite &d) {
			InvitePreviewFacts f;
			f.hash = inviteHash;
			f.title = qs(d.vtitle());
			f.about = d.vabout().value_or_empty();
			f.participantsCount = d.vparticipants_count().v;
			f.isPublic = d.is_public();
			f.isChannel = d.is_channel();
			f.isMegagroup = d.is_megagroup();
			f.isBroadcast = d.is_broadcast();
			f.isRequestNeeded = d.is_request_needed();
			f.isVerified = d.is_verified();
			f.isScam = d.is_scam();
			f.isFake = d.is_fake();
			d.vphoto().match([&](const MTPDphoto &p) {
				f.photoId = p.vid().v;
				f.photoDate = p.vdate().v;
				f.dcId = p.vdc_id().v;
			}, [&](const auto &) {
			});
			if (const auto sub = d.vsubscription_pricing()) {
				const auto &sp = sub->c_starsSubscriptionPricing();
				f.subscriptionStars = int(sp.vamount().v);
				f.subscriptionPeriodDays = sp.vperiod().v / 86400;
			}
			std::vector<UserId> participantIds;
			if (const auto parts = d.vparticipants()) {
				for (const auto &u : parts->v) {
					if (const auto user = s->data().processUser(u)) {
						f.visibleParticipants.push_back(user);
						participantIds.push_back(peerToUser(user->id));
					}
				}
			}
			const auto summary = buildInviteSummaryText(f);
			_cache.finishRequest(accountId, key, summary.toStdString(), static_cast<int64_t>(crl::now()));

			c->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setTitle(rpl::single(Tr(
					u"Pre-Join Inspector — %1"_q,
					u"فحص ما قبل الانضمام — %1"_q).arg(f.title)));
				box->setWidth(460);

				const auto lbl = box->verticalLayout()->add(
					object_ptr<Ui::FlatLabel>(box, summary, st::boxLabel),
					QMargins(16, 10, 16, 10));
				lbl->setSelectable(true);

				if (!participantIds.empty()) {
					box->verticalLayout()->add(
						object_ptr<Ui::FlatLabel>(
							box,
							Tr(u"Visible Members (Click to Open Profile)"_q, u"الأعضاء الظاهرون (انقر لفتح الملف الشخصي)"_q),
							st::defaultSubsectionTitle),
						QMargins(16, 6, 16, 4));
					const auto nowSec = base::unixtime::now();
					for (const auto uid : participantIds) {
						const auto ss = weakSession.get();
						const auto u = ss ? ss->data().userLoaded(uid) : nullptr;
						if (!u) continue;
						const auto uname = u->username().isEmpty()
							? u"ID %1"_q.arg(uid.bare)
							: (u"@"_q + u->username());
						box->verticalLayout()->add(object_ptr<InspectorMemberRow>(
							box,
							weakSession,
							uid,
							u->name(),
							uname,
							FormatUserStatus(u, nowSec),
							ColorForUserStatus(u, nowSec),
							IsStrictlyServerOnline(u, nowSec),
							[=] {
								box->closeBox();
								const auto ss2 = weakSession.get();
								const auto cc2 = weakCtrl.get();
								if (ss2 && cc2) {
									if (const auto user2 = ss2->data().userLoaded(uid)) {
										cc2->showPeerInfo(user2);
									}
								}
							}));
					}
				}

				box->addButton(
					rpl::single(Tr(u"Copy Report"_q, u"نسخ التقرير"_q)),
					[=] {
						if (const auto cb = QGuiApplication::clipboard()) {
							cb->setText(f.title + '\n' + summary);
						}
						if (const auto cc2 = weakCtrl.get()) {
							cc2->showToast(Tr(u"Report copied"_q, u"تم نسخ التقرير"_q));
						}
					});
				box->addButton(tr::lng_close(), [=] { box->closeBox(); });
			}));
		});
	}).fail([=](const MTP::Error &err) {
		_cache.failRequest(accountId, key, static_cast<int64_t>(crl::now()), ParseFloodSec(err.type()));
		if (const auto c = weakCtrl.get()) {
			c->showToast(Tr(
				u"Invite check failed: %1"_q,
				u"فشل فحص رابط الدعوة: %1"_q).arg(err.type()));
		}
	}).handleFloodErrors().send();
}

bool ChannelInspector::tryHandleChatCommand(
		not_null<Window::SessionController*> controller,
		not_null<History*> history,
		const QString &text) {
	if (!UnifiedSettings::Store::Instance().isChannelInspectorEnabledFast()) {
		return false;
	}
	const auto trimmed = text.trimmed();
	if (!trimmed.startsWith(u".chinfo"_q, Qt::CaseInsensitive)
		&& !trimmed.startsWith(u".chstats"_q, Qt::CaseInsensitive)
		&& !trimmed.startsWith(u".avatars"_q, Qt::CaseInsensitive)) {
		return false;
	}
	const auto space = trimmed.indexOf(' ');
	const auto arg = (space > 0) ? trimmed.mid(space + 1).trimmed() : QString();
	if (arg.isEmpty()) {
		showFullInspectorBox(controller, history->peer);
		return true;
	}
	const auto lookup = MultiQueryParser::ParseDirectLookup(arg.toStdString());
	if (lookup.kind == DirectLookupKind::InviteHash) {
		showInviteInspectorBox(controller, QString::fromStdString(lookup.value));
		return true;
	}
	if (lookup.kind == DirectLookupKind::Username) {
		const auto uname = QString::fromStdString(lookup.value);
		const auto session = &controller->session();
		if (const auto existing = session->data().peerByUsername(uname)) {
			showFullInspectorBox(controller, existing);
			return true;
		}
		const auto weakSession = base::make_weak(session);
		const auto weakCtrl = base::make_weak(controller);
		session->api().request(MTPcontacts_ResolveUsername(
			MTP_flags(0),
			MTP_string(uname),
			MTPstring()
		)).done([=](const MTPcontacts_ResolvedPeer &res) {
			const auto s = weakSession.get();
			const auto c = weakCtrl.get();
			if (!s || !c) return;
			const auto &d = res.c_contacts_resolvedPeer();
			s->data().processUsers(d.vusers());
			s->data().processChats(d.vchats());
			if (const auto p = s->data().peerLoaded(peerFromMTP(d.vpeer()))) {
				showFullInspectorBox(c, p);
			}
		}).fail([=](const MTP::Error &e) {
			if (const auto c = weakCtrl.get()) {
				c->showToast(Tr(u"Resolve failed: %1"_q, u"تعذّر العثور على المعرّف: %1"_q).arg(e.type()));
			}
		}).handleFloodErrors().send();
		return true;
	}
	showFullInspectorBox(controller, history->peer);
	return true;
}

void ChannelInspector::clearSession(uint64 accountId) {
	_cache.clearAccount(accountId);
}

} // namespace Ayu::Intelligence

// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/unified_suite_bento/unified_suite_bento_box.h"

#include "ayu/ayu_settings.h"
#include "ayu/data/ayu_database.h"
#include "ayu/features/account_health/protection_manager.h"
#include "ayu/features/account_health/spambot_appeal_manager.h"
#include "ayu/features/account_health/spambot_checker.h"
#include "ayu/features/activity_log/activity_timeline_box.h"
#include "ayu/features/activity_log/contacts_activity_tracker.h"
#include "ayu/features/bulk_send/bulk_send_manager.h"
#include "ayu/features/intelligence/advanced_search_box.h"
#include "ayu/features/privacy_automation/privacy_automation_controller.h"
#include "ayu/features/unified_hub/unified_hub_manager.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "ayu/features/unified_suite_bento/unified_suite_bento_core.h"
#include "ayu/ui/bulk_send/bulk_send_box.h"
#include "ayu/ui/power_tools/power_tools_boxes.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_user.h"
#include "lang/lang_numbers_animation.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_dialogs.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_window.h"

#include <QtCore/QPointer>
#include <QtGui/QMouseEvent>
#include <QtGui/QPen>
#include <algorithm>

namespace Ayu::UnifiedSuiteBento {
namespace {

constexpr auto kBentoBoxWidth = 540;
constexpr auto kBentoHeaderHeight = 62;

[[nodiscard]] QColor AccentToColor(BentoAccent accent) {
	switch (accent) {
	case BentoAccent::Green: return QColor(0x22, 0xC5, 0x5E);
	case BentoAccent::Amber: return QColor(0xF5, 0x9E, 0x0B);
	case BentoAccent::Red: return QColor(0xEF, 0x44, 0x44);
	case BentoAccent::Blue: return QColor(0x3B, 0x82, 0xF6);
	case BentoAccent::Purple: return QColor(0x8B, 0x5C, 0xF6);
	case BentoAccent::Neutral:
	default:
		return st::windowSubTextFg->c;
	}
}

[[nodiscard]] QString IsolateBidi(const QString &text) {
	return QChar(0x2068) + text + QChar(0x2069);
}

[[nodiscard]] BentoHealthSummary CollectHealthSummary() {
	BentoHealthSummary out;
	if (!Core::IsAppLaunched() || !Core::App().domain().started()) {
		return out;
	}
	auto &checker = Ayu::AccountHealth::SpamBotChecker::Instance();
	using SBS = Ayu::AccountHealth::SemanticBadgeState;
	for (const auto &acc : Core::App().domain().orderedAccounts()) {
		const auto s = acc->maybeSession();
		if (!s) {
			continue;
		}
		++out.totalAccounts;
		const auto badge = checker.semanticBadgeFor(s->userId().bare);
		if (badge.state == SBS::Clean) {
			++out.clean;
		} else if (badge.state == SBS::UnderReview) {
			++out.underReview;
		} else if (badge.state == SBS::TempLimited) {
			++out.tempLimited;
		} else if (badge.state == SBS::Restricted) {
			++out.restricted;
		}
	}
	return out;
}

class BentoHeaderWidget final : public Ui::RpWidget {
public:
	BentoHeaderWidget(
		QWidget *parent,
		Fn<void()> onOpenHub,
		Fn<void()> onClose)
	: RpWidget(parent)
	, _onOpenHub(std::move(onOpenHub))
	, _onClose(std::move(onClose)) {
		setMouseTracking(true);
		resize(kBentoBoxWidth, kBentoHeaderHeight);
		refreshCounts();
	}

	void refreshCounts() {
		auto total = 0;
		if (Core::IsAppLaunched() && Core::App().domain().started()) {
			for (const auto &acc : Core::App().domain().orderedAccounts()) {
				if (acc && acc->maybeSession()) {
					++total;
				}
			}
		}
		_accountCount = total;
		_hubUnread = Ayu::UnifiedHub::Manager::Instance().totalUnreadCount();
		update();
	}

protected:
	void resizeEvent(QResizeEvent *e) override {
		layoutButtons();
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto purple = QColor(0x8B, 0x5C, 0xF6);
		const auto padL = 16;

		// Branded 34x34 rounded emblem
		const auto emblemRect = QRect(padL, (height() - 34) / 2, 34, 34);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(purple.red(), purple.green(), purple.blue(), 36));
		p.drawRoundedRect(emblemRect, 10, 10);
		p.setPen(QPen(QColor(purple.red(), purple.green(), purple.blue(), 110), 1.0));
		p.setBrush(Qt::NoBrush);
		p.drawRoundedRect(emblemRect.adjusted(0, 0, -1, -1), 10, 10);

		// Crisp 4-tile Bento vector glyph inside emblem
		p.setPen(Qt::NoPen);
		p.setBrush(purple);
		const auto gx = emblemRect.left() + 9;
		const auto gy = emblemRect.top() + 9;
		p.drawRoundedRect(QRect(gx, gy, 7, 7), 2, 2);
		p.drawRoundedRect(QRect(gx + 9, gy, 7, 5), 2, 2);
		p.drawRoundedRect(QRect(gx, gy + 9, 7, 7), 2, 2);
		p.drawRoundedRect(QRect(gx + 9, gy + 7, 7, 9), 2, 2);

		// Close button (rightmost)
		layoutButtons();
		{
			const auto r = _closeRect;
			if (_hoverClose) {
				p.setPen(Qt::NoPen);
				p.setBrush(st::windowBgOver);
				p.drawEllipse(r);
			}
			const auto fg = _hoverClose ? st::windowFg->c : st::windowSubTextFg->c;
			p.setPen(QPen(fg, 1.8, Qt::SolidLine, Qt::RoundCap));
			const auto cx = r.center().x() + 0.5;
			const auto cy = r.center().y() + 0.5;
			p.drawLine(QPointF(cx - 4.5, cy - 4.5), QPointF(cx + 4.5, cy + 4.5));
			p.drawLine(QPointF(cx + 4.5, cy - 4.5), QPointF(cx - 4.5, cy + 4.5));
		}

		// Quick Unified Hub pill button
		{
			const auto r = _hubRect;
			const auto accent = st::windowBgActive->c;
			p.setPen(QPen(QColor(accent.red(), accent.green(), accent.blue(), _hoverHub ? 150 : 88), 1.0));
			p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), _hoverHub ? 50 : 28));
			p.drawRoundedRect(r, 9, 9);
			p.setFont(st::semiboldFont);
			p.setPen(accent);
			const auto label = (_hubUnread > 0)
				? u"Hub · %1"_q.arg(Lang::FormatCountToShort(_hubUnread).string)
				: Ayu::UnifiedI18n::Tr(u"Unified Hub"_q, u"Unified Hub"_q);
			p.drawText(r, Qt::AlignCenter, st::semiboldFont->elided(label, r.width() - 12));
		}

		// Title + connected accounts badge
		const auto textLeft = emblemRect.right() + 12;
		const auto textRight = _hubRect.left() - 10;
		const auto avail = std::max(0, textRight - textLeft);

		const auto titleText = Ayu::UnifiedI18n::Tr(
			u"Unified Suite"_q,
			u"حزمة Unified Suite"_q);
		const auto subText = Ayu::UnifiedI18n::Tr(
			u"%1 connected accounts · Bento Control"_q,
			u"%1 حسابات متصلة · لوحة التحكم السريعة"_q).arg(_accountCount);

		p.setFont(st::boxTitleFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(textLeft, 10, avail, 22),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::boxTitleFont->elided(titleText, avail));

		p.setFont(st::dialogsDateFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(textLeft, 34, avail, 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(subText, avail));

		// Bottom 1px separator
		p.fillRect(0, height() - st::lineWidth, width(), st::lineWidth, st::windowBgOver);
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto pos = e->pos();
		const auto hHub = _hubRect.contains(pos);
		const auto hClose = _closeRect.contains(pos);
		if (hHub != _hoverHub || hClose != _hoverClose) {
			_hoverHub = hHub;
			_hoverClose = hClose;
			setCursor((hHub || hClose) ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hoverHub || _hoverClose) {
			_hoverHub = false;
			_hoverClose = false;
			setCursor(style::cur_default);
			update();
		}
	}

	void mouseReleaseEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		if (_closeRect.contains(e->pos())) {
			if (_onClose) {
				_onClose();
			}
			return;
		}
		if (_hubRect.contains(e->pos())) {
			if (_onOpenHub) {
				_onOpenHub();
			}
		}
	}

private:
	void layoutButtons() {
		const auto closeSize = 32;
		_closeRect = QRect(
			width() - 14 - closeSize,
			(height() - closeSize) / 2,
			closeSize,
			closeSize);
		const auto hubW = 104;
		const auto hubH = 30;
		_hubRect = QRect(
			_closeRect.left() - 8 - hubW,
			(height() - hubH) / 2,
			hubW,
			hubH);
	}

	Fn<void()> _onOpenHub;
	Fn<void()> _onClose;
	QRect _hubRect;
	QRect _closeRect;
	bool _hoverHub = false;
	bool _hoverClose = false;
	int _accountCount = 0;
	int _hubUnread = 0;

};

class BentoGridWidget final : public Ui::RpWidget {
public:
	BentoGridWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		Fn<void()> closeBox)
	: RpWidget(parent)
	, _controller(base::make_weak(controller))
	, _closeBox(std::move(closeBox)) {
		setMouseTracking(true);
		_layout = ComputeBentoGridLayout(kBentoBoxWidth);
		resize(kBentoBoxWidth, _layout.totalHeight);
		refreshData();
		loadAsyncDbCounts(true);
		bindLiveSignals();
	}

protected:
	void resizeEvent(QResizeEvent *e) override {
		_layout = ComputeBentoGridLayout(width());
		if (height() != _layout.totalHeight) {
			resize(width(), _layout.totalHeight);
		}
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		paintAccountHealthTile(p, tileRect(BentoTileId::AccountHealth), _hovered == int(BentoTileId::AccountHealth));
		paintActivityLogTile(p, tileRect(BentoTileId::ActivityLog), _hovered == int(BentoTileId::ActivityLog));
		paintBulkDmTile(p, tileRect(BentoTileId::BulkDm), _hovered == int(BentoTileId::BulkDm));
		paintSearchPlusTile(p, tileRect(BentoTileId::SearchPlus), _hovered == int(BentoTileId::SearchPlus));
		paintQuickRepliesTile(p, tileRect(BentoTileId::QuickReplies), _hovered == int(BentoTileId::QuickReplies));
		paintToggleTile(
			p,
			tileRect(BentoTileId::StayOnline),
			_hovered == int(BentoTileId::StayOnline),
			Ayu::UnifiedI18n::Tr(u"Stay Online"_q, u"البقاء متصلاً"_q),
			_stayOnlineSubtitle,
			_stayOnlineOn,
			QColor(0x22, 0xC5, 0x5E));
		paintToggleTile(
			p,
			tileRect(BentoTileId::BlurNotifications),
			_hovered == int(BentoTileId::BlurNotifications),
			Ayu::UnifiedI18n::Tr(u"Blur Notifications"_q, u"تضبيب الإشعارات"_q),
			_blurSubtitle,
			_blurEffectiveOn,
			_blurAccentColor);
		paintSettingsBar(p, tileRect(BentoTileId::Settings), _hovered == int(BentoTileId::Settings));
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto idx = hitTest(e->pos());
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

	void mouseReleaseEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		const auto idx = hitTest(e->pos());
		if (idx < 0) {
			return;
		}
		activateTile(static_cast<BentoTileId>(idx));
	}

private:
	[[nodiscard]] QRect tileRect(BentoTileId id) const {
		const auto &r = _layout.tiles[size_t(id)];
		return QRect(r.x, r.y, r.w, r.h);
	}

	[[nodiscard]] int hitTest(QPoint pt) const {
		for (auto i = 0; i < 8; ++i) {
			if (tileRect(static_cast<BentoTileId>(i)).contains(pt)) {
				return i;
			}
		}
		return -1;
	}

	void drawCardFrame(Painter &p, const QRect &r, bool hovered, const QColor &accent) const {
		p.setPen(QPen(
			hovered
				? QColor(accent.red(), accent.green(), accent.blue(), 130)
				: st::windowBgOver->c,
			1.0));
		p.setBrush(hovered ? st::windowBgOver : st::windowBg);
		p.drawRoundedRect(r.adjusted(0, 0, -1, -1), 12, 12);
	}

	void drawIconChip(Painter &p, QPoint topLeft, const style::icon &icon, const QColor &accent) const {
		const auto chip = QRect(topLeft.x(), topLeft.y(), 28, 28);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 32));
		p.drawRoundedRect(chip, 8, 8);
		icon.paintInCenter(p, chip, accent);
	}

	void drawPillBadge(Painter &p, int rightEdge, int topY, const QString &text, const QColor &accent, int maxW) const {
		if (text.isEmpty() || maxW <= 16) {
			return;
		}
		p.setFont(st::dialogsDateFont);
		const auto elided = st::dialogsDateFont->elided(text, std::max(0, maxW - 14));
		const auto w = std::min(st::dialogsDateFont->width(elided) + 14, maxW);
		const auto rect = QRect(rightEdge - w, topY, w, 22);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 34));
		p.drawRoundedRect(rect, 7, 7);
		p.setPen(accent);
		p.drawText(rect, Qt::AlignCenter, elided);
	}

	void drawSwitch(Painter &p, int rightEdge, int centerY, bool on, const QColor &accent) const {
		constexpr auto swW = 38;
		constexpr auto swH = 22;
		const auto r = QRect(rightEdge - swW, centerY - swH / 2, swW, swH);
		p.setPen(Qt::NoPen);
		p.setBrush(on
			? accent
			: QColor(st::windowSubTextFg->c.red(), st::windowSubTextFg->c.green(), st::windowSubTextFg->c.blue(), 70));
		p.drawRoundedRect(r, swH / 2.0, swH / 2.0);

		const auto knobSize = 16;
		const auto knobX = on ? (r.right() - knobSize - 3) : (r.left() + 3);
		const auto knobY = r.top() + (swH - knobSize) / 2;
		p.setBrush(Qt::white);
		p.drawEllipse(QRect(knobX, knobY, knobSize, knobSize));
	}

	void paintAccountHealthTile(Painter &p, const QRect &r, bool hovered) const {
		const auto accent = AccentToColor(_healthDisplay.accent);
		drawCardFrame(p, r, hovered, accent);
		drawIconChip(p, { r.left() + 12, r.top() + 12 }, st::menuIconSettings, accent);

		const auto badge = QString::fromStdString(_healthDisplay.badge);
		drawPillBadge(p, r.right() - 12, r.top() + 15, badge, accent, r.width() / 2);

		const auto title = Ayu::UnifiedI18n::Tr(u"Account Health"_q, u"صحة الحسابات"_q);
		const auto sub = Ayu::UnifiedI18n::Tr(
			QString::fromStdString(_healthDisplay.subtitleEn),
			QString::fromStdString(_healthDisplay.subtitleAr));
		const auto textAvail = std::max(0, r.width() - 24);

		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(r.left() + 12, r.top() + 48, textAvail, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(title, textAvail));

		p.setFont(st::dialogsDateFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(r.left() + 12, r.top() + 69, textAvail, 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(sub, textAvail));
	}

	void paintActivityLogTile(Painter &p, const QRect &r, bool hovered) const {
		const auto accent = QColor(0x3B, 0x82, 0xF6);
		drawCardFrame(p, r, hovered, accent);
		drawIconChip(p, { r.left() + 12, r.top() + 12 }, st::menuIconStats, accent);

		const auto countStr = (_todayEvents > 0)
			? Lang::FormatCountToShort(_todayEvents).string
			: u"0"_q;
		p.setFont(st::boxTitleFont);
		p.setPen(accent);
		p.drawText(
			QRect(r.left() + 48, r.top() + 12, std::max(0, r.width() - 60), 28),
			Qt::AlignVCenter | Qt::AlignRight,
			countStr);

		const auto title = Ayu::UnifiedI18n::Tr(
			u"Contacts Activity Log"_q,
			u"سجل نشاط جهات الاتصال"_q);
		const auto sub = Ayu::UnifiedI18n::Tr(
			u"%1 events today · Insights & Watchlist"_q,
			u"%1 حدثاً اليوم · الإحصاءات والمراقبة"_q).arg(_todayEvents);
		const auto textAvail = std::max(0, r.width() - 24);

		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(r.left() + 12, r.top() + 48, textAvail, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(title, textAvail));

		p.setFont(st::dialogsDateFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(r.left() + 12, r.top() + 69, textAvail, 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(sub, textAvail));
	}

	void paintBulkDmTile(Painter &p, const QRect &r, bool hovered) const {
		const auto accent = QColor(0xF5, 0x9E, 0x0B);
		drawCardFrame(p, r, hovered, accent);
		drawIconChip(p, { r.left() + 10, r.top() + 10 }, st::menuIconAddToFolder, accent);
		drawPillBadge(p, r.right() - 10, r.top() + 13, _bulkBadge, accent, r.width() - 48);

		const auto title = Ayu::UnifiedI18n::Tr(u"Bulk DM Tracker"_q, u"الإرسال الجماعي"_q);
		const auto sub = Ayu::UnifiedI18n::Tr(u"Campaigns & logs"_q, u"الحملات والسجل"_q);
		const auto avail = std::max(0, r.width() - 20);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(QRect(r.left() + 10, r.top() + 44, avail, 19), Qt::AlignVCenter | Qt::AlignLeft, st::semiboldFont->elided(title, avail));
		p.setFont(st::dialogsDateFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(QRect(r.left() + 10, r.top() + 63, avail, 16), Qt::AlignVCenter | Qt::AlignLeft, st::dialogsDateFont->elided(sub, avail));
	}

	void paintSearchPlusTile(Painter &p, const QRect &r, bool hovered) const {
		const auto accent = QColor(0x8B, 0x5C, 0xF6);
		drawCardFrame(p, r, hovered, accent);
		drawIconChip(p, { r.left() + 10, r.top() + 10 }, st::menuIconSearch, accent);
		drawPillBadge(p, r.right() - 10, r.top() + 13, u"ID+"_q, accent, 52);

		const auto title = Ayu::UnifiedI18n::Tr(u"Search+"_q, u"البحث المتقدم"_q);
		const auto sub = Ayu::UnifiedI18n::Tr(u"Multi-Query & ID"_q, u"متعدد · Online"_q);
		const auto avail = std::max(0, r.width() - 20);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(QRect(r.left() + 10, r.top() + 44, avail, 19), Qt::AlignVCenter | Qt::AlignLeft, st::semiboldFont->elided(title, avail));
		p.setFont(st::dialogsDateFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(QRect(r.left() + 10, r.top() + 63, avail, 16), Qt::AlignVCenter | Qt::AlignLeft, st::dialogsDateFont->elided(sub, avail));
	}

	void paintQuickRepliesTile(Painter &p, const QRect &r, bool hovered) const {
		const auto accent = QColor(0x22, 0xC5, 0x5E);
		drawCardFrame(p, r, hovered, accent);
		drawIconChip(p, { r.left() + 10, r.top() + 10 }, st::menuIconEdit, accent);
		const auto badge = u"%1"_q.arg(_quickRepliesCount);
		drawPillBadge(p, r.right() - 10, r.top() + 13, badge, accent, 52);

		const auto title = Ayu::UnifiedI18n::Tr(u"Quick Replies"_q, u"الردود السريعة"_q);
		const auto sub = Ayu::UnifiedI18n::Tr(u"Global templates"_q, u"قوالب جاهزة"_q);
		const auto avail = std::max(0, r.width() - 20);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(QRect(r.left() + 10, r.top() + 44, avail, 19), Qt::AlignVCenter | Qt::AlignLeft, st::semiboldFont->elided(title, avail));
		p.setFont(st::dialogsDateFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(QRect(r.left() + 10, r.top() + 63, avail, 16), Qt::AlignVCenter | Qt::AlignLeft, st::dialogsDateFont->elided(sub, avail));
	}

	void paintToggleTile(
			Painter &p,
			const QRect &r,
			bool hovered,
			const QString &title,
			const QString &subtitle,
			bool isOn,
			const QColor &accent) const {
		drawCardFrame(p, r, hovered, isOn ? accent : st::windowBgActive->c);

		// Status accent dot
		const auto dotColor = isOn ? accent : st::windowSubTextFg->c;
		p.setPen(Qt::NoPen);
		p.setBrush(dotColor);
		p.drawEllipse(r.left() + 14, r.top() + 20, 8, 8);

		drawSwitch(p, r.right() - 12, r.center().y(), isOn, accent);

		const auto textLeft = r.left() + 30;
		const auto textAvail = std::max(0, (r.right() - 58) - textLeft);

		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(textLeft, r.top() + 13, textAvail, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(title, textAvail));

		p.setFont(st::dialogsDateFont);
		p.setPen(isOn ? accent : st::windowSubTextFg->c);
		p.drawText(
			QRect(textLeft, r.top() + 34, textAvail, 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(subtitle, textAvail));
	}

	void paintSettingsBar(Painter &p, const QRect &r, bool hovered) const {
		const auto accent = st::windowBgActive->c;
		drawCardFrame(p, r, hovered, accent);
		drawIconChip(p, { r.left() + 12, r.top() + (r.height() - 28) / 2 }, st::menuIconManage, accent);

		// Right chevron ›
		p.setPen(QPen(hovered ? st::windowFg->c : st::windowSubTextFg->c, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		const auto cx = r.right() - 18.0;
		const auto cy = r.center().y() + 0.5;
		p.drawLine(QPointF(cx - 3.0, cy - 4.5), QPointF(cx + 2.0, cy));
		p.drawLine(QPointF(cx + 2.0, cy), QPointF(cx - 3.0, cy + 4.5));

		const auto textLeft = r.left() + 50;
		const auto avail = std::max(0, (r.right() - 32) - textLeft);
		const auto title = Ayu::UnifiedI18n::Tr(
			u"Unified Tools Settings"_q,
			u"إعدادات حزمة Unified"_q);
		const auto sub = Ayu::UnifiedI18n::Tr(
			u"Hub · Activity Ring · Protection · Search+ · Activity Log"_q,
			u"المركز الموحد · حلقة النشاط · الحماية · البحث · السجل"_q);

		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(QRect(textLeft, r.top() + 8, avail, 20), Qt::AlignVCenter | Qt::AlignLeft, st::semiboldFont->elided(title, avail));
		p.setFont(st::dialogsDateFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(QRect(textLeft, r.top() + 28, avail, 17), Qt::AlignVCenter | Qt::AlignLeft, st::dialogsDateFont->elided(sub, avail));
	}

	void activateTile(BentoTileId id) {
		const auto ctrl = _controller.get();
		if (!ctrl) {
			return;
		}
		const auto closeAndRun = [&](Fn<void(not_null<Window::SessionController*>)> fn) {
			if (_closeBox) {
				_closeBox();
			}
			const auto weakCtrl = _controller;
			crl::on_main(ctrl, [weakCtrl, fn = std::move(fn)] {
				if (const auto c = weakCtrl.get()) {
					fn(c);
				}
			});
		};

		switch (id) {
		case BentoTileId::AccountHealth:
			closeAndRun([](not_null<Window::SessionController*> c) {
				Ayu::PowerTools::ShowAccountHealthBox(c);
			});
			return;
		case BentoTileId::ActivityLog:
			closeAndRun([](not_null<Window::SessionController*> c) {
				Ayu::ActivityLog::ShowActivityTimelineBox(c, 0);
			});
			return;
		case BentoTileId::BulkDm:
			closeAndRun([](not_null<Window::SessionController*> c) {
				Ayu::BulkSend::ShowBulkSendProgressBox(c);
			});
			return;
		case BentoTileId::SearchPlus:
			closeAndRun([](not_null<Window::SessionController*> c) {
				Ayu::Intelligence::ShowSearchPlusBox(c, nullptr);
			});
			return;
		case BentoTileId::QuickReplies:
			closeAndRun([](not_null<Window::SessionController*> c) {
				Ayu::PowerTools::ShowQuickRepliesBox(c);
			});
			return;
		case BentoTileId::StayOnline: {
			const auto uid = ctrl->session().userId().bare;
			const auto next = !AyuSettings::stayOnline(uid).enabled();
			AyuSettings::setStayOnlineEnabled(uid, next);
		} return;
		case BentoTileId::BlurNotifications: {
			auto &privacy = Ayu::PrivacyAutomation::Controller::Instance();
			const auto snap = privacy.blurSnapshot();
			const auto target = !snap.effectiveBlur;
			if (!target && snap.bossKeyBlurLock) {
				privacy.setManualBlur(false);
				ctrl->showToast(Ayu::UnifiedI18n::Tr(
					u"Boss Key lock cleared — notifications unblurred."_q,
					u"تم إلغاء قفل الطوارئ — تم إيقاف تضبيب الإشعارات."_q));
				return;
			}
			if (!target && (snap.autoBlurScreenShare || snap.autoBlurIdle)) {
				privacy.setManualBlur(false);
				const auto src = QString::fromStdString(snap.autoReasonLabel);
				ctrl->showToast(Ayu::UnifiedI18n::Tr(
					u"Auto-Blur is active (%1) — disable Auto-Blur in Settings > Protection."_q,
					u"التعتيم التلقائي نشط (%1) — أوقفه من الإعدادات > الحماية."_q).arg(src));
				return;
			}
			if (!target && snap.streamerModeBlur) {
				privacy.setManualBlur(false);
				ctrl->showToast(Ayu::UnifiedI18n::Tr(
					u"Streamer Mode blur is active — disable Streamer Mode to turn off."_q,
					u"تضبيب وضع البث نشط — أوقف وضع البث لتعطيله."_q));
				return;
			}
			privacy.setManualBlur(target);
		} return;
		case BentoTileId::Settings:
			closeAndRun([](not_null<Window::SessionController*> c) {
				Ayu::ActivityLog::ShowUnifiedToolsSettingsBox(c);
			});
			return;
		}
	}

	void loadAsyncDbCounts(bool includeQuickReplies) {
		const auto ctrl = _controller.get();
		if (!ctrl) {
			return;
		}
		const auto uid = ctrl->session().userId().bare;
		const auto cutoff = base::unixtime::now() - 86400;
		const auto weakSelf = QPointer<BentoGridWidget>(this);
		crl::async([weakSelf, uid, cutoff, includeQuickReplies] {
			auto sentToday = 0;
			for (const auto &row : AyuDatabase::getBulkSendRecords(static_cast<ID>(uid), 250)) {
				if (row.status == "sent" && row.sentDate >= cutoff) {
					++sentToday;
				}
			}
			const auto qrCount = includeQuickReplies
				? int(AyuDatabase::getAllQuickReplies().size())
				: -1;
			crl::on_main(weakSelf.data(), [weakSelf, sentToday, qrCount] {
				if (!weakSelf) {
					return;
				}
				weakSelf->_bulkSentToday = sentToday;
				if (qrCount >= 0) {
					weakSelf->_quickRepliesCount = qrCount;
				}
				weakSelf->refreshData();
			});
		});
	}

	void refreshData() {
		const auto ctrl = _controller.get();
		if (!ctrl) {
			return;
		}
		_healthDisplay = FormatBentoHealthDisplay(CollectHealthSummary());
		_todayEvents = Ayu::ActivityLog::ContactsActivityTracker::Instance().todayEventsCount();

		const auto bulk = Ayu::BulkSend::Manager::Instance().snapshot();
		_bulkBadge = QString::fromStdString(FormatBentoBulkBadge(
			bulk.sent,
			bulk.total,
			bulk.state == Ayu::BulkSend::JobState::Running,
			bulk.state == Ayu::BulkSend::JobState::Paused,
			bulk.state == Ayu::BulkSend::JobState::FloodWait,
			_bulkSentToday));

		const auto &stay = AyuSettings::stayOnline(&ctrl->session());
		_stayOnlineOn = stay.enabled();
		const auto activeAccName = IsolateBidi(ctrl->session().user()->name());
		_stayOnlineSubtitle = _stayOnlineOn
			? Ayu::UnifiedI18n::Tr(u"Active · %1"_q, u"نشط · %1"_q).arg(activeAccName)
			: Ayu::UnifiedI18n::Tr(u"Off · %1"_q, u"متوقف · %1"_q).arg(activeAccName);

		const auto blur = Ayu::PrivacyAutomation::Controller::Instance().blurSnapshot();
		_blurEffectiveOn = blur.effectiveBlur;
		if (blur.bossKeyBlurLock) {
			_blurSubtitle = Ayu::UnifiedI18n::Tr(u"Boss Key Lock"_q, u"قفل طوارئ نشط"_q);
			_blurAccentColor = QColor(0xEF, 0x44, 0x44);
		} else if (blur.autoBlurScreenShare || blur.autoBlurIdle) {
			_blurSubtitle = Ayu::UnifiedI18n::Tr(u"Auto (%1)"_q, u"تلقائي (%1)"_q)
				.arg(QString::fromStdString(blur.autoReasonLabel));
			_blurAccentColor = QColor(0x8B, 0x5C, 0xF6);
		} else if (blur.streamerModeBlur) {
			_blurSubtitle = Ayu::UnifiedI18n::Tr(u"Streamer Mode"_q, u"وضع البث"_q);
			_blurAccentColor = QColor(0x8B, 0x5C, 0xF6);
		} else if (blur.effectiveBlur) {
			_blurSubtitle = Ayu::UnifiedI18n::Tr(u"Manual · All accounts"_q, u"يدوي · كل الحسابات"_q);
			_blurAccentColor = QColor(0x22, 0xC5, 0x5E);
		} else {
			_blurSubtitle = Ayu::UnifiedI18n::Tr(u"Off · Global sync"_q, u"متوقف · مزامنة عامة"_q);
			_blurAccentColor = QColor(0x22, 0xC5, 0x5E);
		}
		update();
	}

	void bindLiveSignals() {
		const auto ctrl = _controller.get();
		if (!ctrl) {
			return;
		}
		rpl::merge(
			Ayu::AccountHealth::SpamBotChecker::Instance().changes(),
			Ayu::AccountHealth::SpamBotAppealManager::Instance().changes(),
			Ayu::AccountHealth::ProtectionManager::Instance().changes(),
			Ayu::UnifiedSettings::Store::Instance().changes(),
			Ayu::PrivacyAutomation::Controller::Instance().changes(),
			Core::App().domain().accountsChanges()
		) | rpl::on_next([=] {
			refreshData();
		}, lifetime());

		Ayu::ActivityLog::ContactsActivityTracker::Instance().todayEventsCountValue(
		) | rpl::skip(1) | rpl::on_next([=](int) {
			refreshData();
		}, lifetime());

		Ayu::BulkSend::Manager::Instance().statusValue(
		) | rpl::skip(1) | rpl::on_next([=](const Ayu::BulkSend::StatusSnapshot &) {
			refreshData();
		}, lifetime());

		Ayu::BulkSend::Manager::Instance().historyChanged(
		) | rpl::on_next([=] {
			loadAsyncDbCounts(false);
		}, lifetime());

		AyuSettings::stayOnline(&ctrl->session()).enabledValue(
		) | rpl::skip(1) | rpl::on_next([=](bool) {
			refreshData();
		}, lifetime());
	}

	base::weak_ptr<Window::SessionController> _controller;
	Fn<void()> _closeBox;
	BentoGridLayout _layout;
	BentoHealthDisplay _healthDisplay;
	QString _bulkBadge;
	QString _stayOnlineSubtitle;
	QString _blurSubtitle;
	QColor _blurAccentColor = QColor(0x22, 0xC5, 0x5E);
	int _todayEvents = 0;
	int _quickRepliesCount = 0;
	int _bulkSentToday = 0;
	bool _stayOnlineOn = false;
	bool _blurEffectiveOn = false;
	int _hovered = -1;

};

} // namespace

void ShowUnifiedSuiteBentoBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setWidth(kBentoBoxWidth);
		box->setNoContentMargin(true);

		const auto weakBox = QPointer<Ui::GenericBox>(box.get());
		const auto weakCtrl = base::make_weak(controller);
		const auto closeFn = [weakBox] {
			if (weakBox) {
				weakBox->closeBox();
			}
		};

		auto pinnedTop = object_ptr<Ui::VerticalLayout>(box);
		const auto header = pinnedTop->add(object_ptr<BentoHeaderWidget>(
			pinnedTop,
			[weakBox, weakCtrl] {
				if (weakBox) {
					weakBox->closeBox();
				}
				if (const auto ctrl = weakCtrl.get()) {
					const auto win = &ctrl->window();
					crl::on_main(win, [win] {
						win->openUnifiedHub();
					});
				}
			},
			closeFn));
		Ayu::UnifiedHub::Manager::Instance().unreadCountValue(
		) | rpl::skip(1) | rpl::on_next([=](int) {
			header->refreshCounts();
		}, header->lifetime());
		Core::App().domain().accountsChanges(
		) | rpl::on_next([=] {
			header->refreshCounts();
		}, header->lifetime());
		box->setPinnedToTopContent(std::move(pinnedTop));

		const auto container = box->verticalLayout();
		container->add(object_ptr<BentoGridWidget>(
			container,
			controller,
			closeFn));
	}));
}

} // namespace Ayu::UnifiedSuiteBento

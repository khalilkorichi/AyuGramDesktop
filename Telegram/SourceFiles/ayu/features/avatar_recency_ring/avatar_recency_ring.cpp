// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/avatar_recency_ring/avatar_recency_ring.h"

#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "ayu/ui/ayu_userpic.h"
#include "base/unixtime.h"
#include "data/data_peer.h"
#include "data/data_user.h"
#include "ui/painter.h"

#include <QtGui/QPainter>
#include <QtGui/QPen>

namespace Ayu::AvatarRecencyRing {

RingVisualState ComputeForPeer(PeerData *peer, int64_t nowSec) noexcept {
	const auto &store = Ayu::UnifiedSettings::Store::Instance();
	if (!store.isAvatarRecencyRingEnabledFast() || !peer) {
		return {};
	}
	const auto user = peer->asUser();
	if (!user) {
		return {};
	}

	const auto effectiveNow = (nowSec > 0)
		? nowSec
		: static_cast<int64_t>(base::unixtime::now());
	const auto ls = user->lastseen();
	const auto isHidden = ls.isHidden();
	const auto isOnline = !isHidden && ls.isOnline(static_cast<TimeId>(effectiveNow));
	const auto wasOnline = (!isHidden && ls.onlineTill() > 0)
		? static_cast<int64_t>(ls.onlineTill())
		: 0;
	const auto isDeleted = user->isInaccessible()
		|| ((user->flags() & UserDataFlag::Deleted) != UserDataFlag(0));

	RingInput in;
	in.isUser = true;
	in.isBot = user->isBot();
	in.isSelf = user->isSelf();
	in.isDeleted = isDeleted;
	in.isSupport = user->isSupport() || peer->isServiceUser();
	in.isHidden = isHidden;
	in.isOnline = isOnline;
	in.wasOnlineSec = wasOnline;
	in.nowSec = effectiveNow;

	RingConfig cfg;
	cfg.enabled = true;
	cfg.showForHiddenStatus = store.isAvatarRecencyRingShowHiddenFast();
	cfg.smoothGradient = store.isAvatarRecencyRingSmoothGradientFast();
	cfg.veryRecentMaxSec = static_cast<int64_t>(store.ringVeryRecentMinFast()) * 60;
	cfg.shortOfflineMaxSec = static_cast<int64_t>(store.ringShortOfflineMinFast()) * 60;
	cfg.mediumOfflineMaxSec = static_cast<int64_t>(store.ringMediumOfflineHoursFast()) * 3600;
	cfg.veryLongOfflineSec = static_cast<int64_t>(store.ringVeryLongDaysFast()) * 86400;

	return ComputeRingState(in, cfg);
}

QString FormatRingTooltip(PeerData *peer, int64_t nowSec) {
	using Ayu::UnifiedI18n::Tr;
	const auto &store = Ayu::UnifiedSettings::Store::Instance();
	if (!store.isAvatarRecencyRingEnabledFast() || !peer) {
		return QString();
	}
	const auto user = peer->asUser();
	if (!user
		|| user->isBot()
		|| user->isSelf()
		|| user->isSupport()
		|| peer->isServiceUser()
		|| user->isInaccessible()
		|| ((user->flags() & UserDataFlag::Deleted) != UserDataFlag(0))) {
		return QString();
	}

	const auto effectiveNow = (nowSec > 0)
		? nowSec
		: static_cast<int64_t>(base::unixtime::now());
	const auto ls = user->lastseen();
	if (ls.isHidden()) {
		if (ls.isRecently()) {
			return Tr(
				u"Activity Ring: Last seen recently (hidden)"_q,
				u"حلقة النشاط: آخر ظهور قريباً (مخفي)"_q);
		}
		if (ls.isWithinWeek()) {
			return Tr(
				u"Activity Ring: Last seen within a week (hidden)"_q,
				u"حلقة النشاط: آخر ظهور خلال أسبوع (مخفي)"_q);
		}
		if (ls.isWithinMonth()) {
			return Tr(
				u"Activity Ring: Last seen within a month (hidden)"_q,
				u"حلقة النشاط: آخر ظهور خلال شهر (مخفي)"_q);
		}
		return Tr(
			u"Activity Ring: Last seen hidden"_q,
			u"حلقة النشاط: آخر ظهور مخفي"_q);
	}
	if (ls.isOnline(static_cast<TimeId>(effectiveNow))) {
		return Tr(
			u"Activity Ring: Online now"_q,
			u"حلقة النشاط: متصل الآن"_q);
	}
	const auto wasOnline = (ls.onlineTill() > 0)
		? static_cast<int64_t>(ls.onlineTill())
		: 0;
	if (wasOnline <= 0 || effectiveNow <= 0) {
		return Tr(
			u"Activity Ring: Last seen unknown"_q,
			u"حلقة النشاط: آخر ظهور غير متوفر"_q);
	}

	const auto elapsed = std::max<int64_t>(0, effectiveNow - wasOnline);
	if (elapsed < 60) {
		return Tr(
			u"Activity Ring: Offline just now"_q,
			u"حلقة النشاط: أوفلاين منذ لحظات"_q);
	}
	if (elapsed < 3600) {
		const auto m = elapsed / 60;
		return Tr(
			u"Activity Ring: Offline %1m ago"_q,
			u"حلقة النشاط: أوفلاين منذ %1 دقيقة"_q).arg(m);
	}
	if (elapsed < 86400) {
		const auto h = elapsed / 3600;
		const auto m = (elapsed % 3600) / 60;
		if (m > 0) {
			return Tr(
				u"Activity Ring: Offline %1h %2m ago"_q,
				u"حلقة النشاط: أوفلاين منذ %1س %2د"_q).arg(h).arg(m);
		}
		return Tr(
			u"Activity Ring: Offline %1h ago"_q,
			u"حلقة النشاط: أوفلاين منذ %1 ساعة"_q).arg(h);
	}
	const auto d = elapsed / 86400;
	const auto h = (elapsed % 86400) / 3600;
	if (h > 0 && d < 7) {
		return Tr(
			u"Activity Ring: Offline %1d %2h ago"_q,
			u"حلقة النشاط: أوفلاين منذ %1 يوم و%2 ساعة"_q).arg(d).arg(h);
	}
	return Tr(
		u"Activity Ring: Offline %1d ago"_q,
		u"حلقة النشاط: أوفلاين منذ %1 يوم"_q).arg(d);
}

bool PaintRingState(
		QPainter &p,
		const QRectF &avatarRect,
		const RingVisualState &state,
		float strokeWidth,
		float outset,
		bool respectAyuShape,
		int outerWidth) {
	if (!state.visible || avatarRect.width() <= 0.0 || avatarRect.height() <= 0.0) {
		return false;
	}

	auto baseRect = avatarRect;
	if (outerWidth > 0 && style::RightToLeft()) {
		baseRect.moveLeft(static_cast<qreal>(outerWidth) - avatarRect.x() - avatarRect.width());
	}

	p.save();
	auto hq = PainterHighQualityEnabler(p);
	const auto color = QColor::fromRgba(static_cast<QRgb>(state.argbColor));
	const auto effectiveWidth = (strokeWidth > 0.0f) ? strokeWidth : state.strokeWidth;
	const auto penWidth = std::clamp(effectiveWidth, 1.0f, 3.5f);
	const auto ringRect = baseRect.adjusted(-outset, -outset, outset, outset);

	p.setPen(QPen(color, penWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.setBrush(Qt::NoBrush);

	if (!respectAyuShape || AyuUserpic::IsCircle()) {
		p.drawEllipse(ringRect);
	} else {
		const auto radius = AyuUserpic::ComputeRadiusF(ringRect.width());
		p.drawRoundedRect(ringRect, radius, radius);
	}
	p.restore();
	return true;
}

bool PaintRing(
		QPainter &p,
		const QRectF &avatarRect,
		PeerData *peer,
		float strokeWidth,
		float outset,
		bool respectAyuShape,
		int outerWidth,
		int64_t nowSec) {
	const auto state = ComputeForPeer(peer, nowSec);
	return PaintRingState(
		p,
		avatarRect,
		state,
		strokeWidth,
		outset,
		respectAyuShape,
		outerWidth);
}

} // namespace Ayu::AvatarRecencyRing

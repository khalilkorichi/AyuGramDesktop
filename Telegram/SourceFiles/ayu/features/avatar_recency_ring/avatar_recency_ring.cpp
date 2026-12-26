// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/avatar_recency_ring/avatar_recency_ring.h"

#include "ayu/features/unified_settings/unified_feature_settings.h"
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

	return ComputeRingState(in, cfg);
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

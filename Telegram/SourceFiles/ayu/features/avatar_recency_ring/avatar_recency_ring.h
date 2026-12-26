// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/avatar_recency_ring/avatar_recency_ring_core.h"

#include <QtCore/QRectF>
#include <QtCore/QString>
#include <QtGui/QColor>

class PeerData;
class QPainter;

namespace Ayu::AvatarRecencyRing {

// Fast O(1) lookup for a Telegram PeerData. Returns visible=false immediately
// when the feature is disabled in UnifiedSettings (Zero Overhead).
[[nodiscard]] RingVisualState ComputeForPeer(
	PeerData *peer,
	int64_t nowSec = 0) noexcept;

// Localized hover tooltip describing ring status and exact offline duration.
[[nodiscard]] QString FormatRingTooltip(
	PeerData *peer,
	int64_t nowSec = 0);

// Draws a precomputed recency ring around `avatarRect` (zero redundant computation).
// Pass `outerWidth > 0` when matching `paintUserpicLeft(..., outerWidth, ...)` so RTL mirrors identically.
bool PaintRingState(
	QPainter &p,
	const QRectF &avatarRect,
	const RingVisualState &state,
	float strokeWidth = 2.0f,
	float outset = 1.5f,
	bool respectAyuShape = true,
	int outerWidth = 0);

// Draws an antialiased recency ring around `avatarRect` using QPainter.
// Strictly O(1) in-memory: zero I/O, zero allocations, zero network calls.
// Returns true if a ring was painted.
bool PaintRing(
	QPainter &p,
	const QRectF &avatarRect,
	PeerData *peer,
	float strokeWidth = 2.0f,
	float outset = 1.5f,
	bool respectAyuShape = true,
	int outerWidth = 0,
	int64_t nowSec = 0);

} // namespace Ayu::AvatarRecencyRing

// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/intelligence/round_video_detector_core.h"

#include <QtCore/QString>

class HistoryItem;

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::Intelligence {

class RoundVideoDetector final {
public:
	static RoundVideoDetector &Instance();

	// Fast O(1) zero-I/O badge text for BottomInfo ("iOS", "Android", "PC", "Web", or empty).
	// Returns empty string immediately when disabled or when platform is Unknown.
	[[nodiscard]] QString fastBadgeForItem(not_null<const HistoryItem*> item);

	// Deep analysis (inspects up to first 4KB of cached MP4 header if available locally).
	[[nodiscard]] RoundVideoDetection inspectItemDeep(not_null<const HistoryItem*> item);

	void showDetailsBox(
		not_null<Window::SessionController*> controller,
		not_null<HistoryItem*> item);

	void clearSession(uint64 accountId);

private:
	RoundVideoDetector() = default;

	RoundVideoLruCache _cache{ 1000 };
};

} // namespace Ayu::Intelligence

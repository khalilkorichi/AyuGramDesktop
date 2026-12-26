// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base/basic_types.h"

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::ActivityLog {

// Opens Unified Multi-Account Contacts Activity Log & Chronological Timeline.
// Pass filterTargetUserId > 0 to view a single contact's personal timeline.
void ShowActivityTimelineBox(
	not_null<Window::SessionController*> controller,
	uint64 filterTargetUserId = 0);

// Opens Ignored Contacts Manager for Unified Contacts Activity Timeline
// (select specific contacts to ignore so their activity is neither tracked nor shown).
void ShowIgnoredContactsBox(
	not_null<Window::SessionController*> controller);

// Opens Unified Power Features Settings (Suites A, B, and C toggles, retention, clear log).
void ShowUnifiedToolsSettingsBox(
	not_null<Window::SessionController*> controller);

} // namespace Ayu::ActivityLog

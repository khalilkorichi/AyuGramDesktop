// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base/basic_types.h"

namespace Ui {
class AbstractButton;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::UnifiedSuiteBento {

// Attaches the 2000ms long-press gesture + circular progress ring onto a
// hamburger menu button (≡). Short click (<2000ms) preserves normal MainMenu;
// holding for 2000ms opens Unified Suite Bento and consumes MouseRelease.
void AttachHamburgerLongPress(
	not_null<Ui::AbstractButton*> button,
	not_null<Window::SessionController*> controller);

} // namespace Ayu::UnifiedSuiteBento

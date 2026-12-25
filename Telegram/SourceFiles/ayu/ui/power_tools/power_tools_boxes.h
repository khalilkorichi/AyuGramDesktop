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

namespace Ayu::PowerTools {

void ShowQuickRepliesBox(not_null<Window::SessionController*> controller);
void ShowAccountHealthBox(not_null<Window::SessionController*> controller);
void ShowSingleAccountHealthBox(
	not_null<Window::SessionController*> controller,
	uint64 userId);
void ShowStayOnlineScheduleBox(
	not_null<Window::SessionController*> controller,
	uint64 userId);

} // namespace Ayu::PowerTools

// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base/basic_types.h"
#include "data/data_types.h"

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::BulkSend {

void OpenFromSelection(
	not_null<Window::SessionController*> controller,
	const MessageIdsList &ids,
	Fn<void()> clearSelected);

void ShowBulkSendProgressBox(not_null<Window::SessionController*> controller);

} // namespace Ayu::BulkSend

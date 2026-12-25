// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/data/entities.h"
#include "data/data_peer_id.h"

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::UnifiedHub {

void ShowUnifiedHubBox(not_null<Window::SessionController*> controller);
void ShowChatCrmBox(
	not_null<Window::SessionController*> controller,
	ID userId,
	PeerId peerId);

} // namespace Ayu::UnifiedHub

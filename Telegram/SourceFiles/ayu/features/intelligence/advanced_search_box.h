// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

class History;

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::Intelligence {

// Opens Search+ & Advanced Chat Search modal:
// - Multi-query search (word1|word2|word3) with chronological dedup & term highlighting
// - Direct lookup by numeric ID, phone number, @username, or t.me invite link
// - Group member sorting, left-members message search, and real-time "Online Now" filter
void ShowSearchPlusBox(
	not_null<Window::SessionController*> controller,
	History *targetHistory = nullptr);

} // namespace Ayu::Intelligence

// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/bulk_send/bulk_send_manager.h"
#include "base/basic_types.h"
#include "data/data_types.h"

#include <QtCore/QString>
#include <vector>

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::BulkSend {

void OpenFromSelection(
	not_null<Window::SessionController*> controller,
	const MessageIdsList &ids,
	Fn<void()> clearSelected);

void OpenWithRecipients(
	not_null<Window::SessionController*> controller,
	std::vector<Recipient> recipients,
	const QString &sourceTitle = QString(),
	Fn<void()> onStarted = nullptr);

void ShowBulkSendProgressBox(not_null<Window::SessionController*> controller);

} // namespace Ayu::BulkSend

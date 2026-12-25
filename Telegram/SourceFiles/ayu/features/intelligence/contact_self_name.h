// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base/basic_types.h"

#include <QtCore/QString>
#include <QtNetwork/QNetworkAccessManager>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>

class PeerData;
class UserData;

namespace Ui {
class RpWidget;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::Intelligence {

// Fetches a saved contact's real Telegram Self Name via public https://t.me/<username>
// with in-memory TTL cache and in-flight deduplication.
// Supports click-to-toggle and long-press-to-copy inside Profile TopBar.
class ContactSelfNameController final {
public:
	static ContactSelfNameController &Instance();

	[[nodiscard]] bool isEligible(PeerData *peer) const;

	void fetchSelfName(
		not_null<UserData*> user,
		Fn<void(QString selfName, QString errorReason)> done);

	void attachToProfileTitle(
		not_null<Ui::RpWidget*> titleWidget,
		not_null<PeerData*> peer,
		not_null<Window::SessionController*> controller,
		Fn<QString()> currentTextGetter,
		Fn<void(std::optional<QString>)> setDisplayOverride);

	void clearCache();
	void shutdown();

private:
	struct CachedName {
		QString selfName;
		crl::time expiresAt = 0;
	};

	ContactSelfNameController() = default;

	[[nodiscard]] static QString ParsePublicNameFromHtml(const QString &html);

	std::unique_ptr<QNetworkAccessManager> _network;
	crl::time _rateLimitUntil = 0;
	std::unordered_map<QString, CachedName> _cache;
	std::unordered_map<QString, std::vector<Fn<void(QString, QString)>>> _inFlight;
};

} // namespace Ayu::Intelligence

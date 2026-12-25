// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/intelligence/contact_self_name.h"

#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "base/timer.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_user.h"
#include "mtproto/mtproto_proxy_data.h"
#include "ui/rp_widget.h"
#include "window/window_session_controller.h"

#include <QtCore/QEvent>
#include <QtCore/QRegularExpression>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtGui/QMouseEvent>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#ifdef Q_OS_WIN
#pragma comment(lib, "dnsapi.lib")
#endif // Q_OS_WIN

namespace Ayu::Intelligence {
namespace {

using Ayu::UnifiedI18n::Tr;

constexpr auto kCacheTtlMs = crl::time(10 * 60 * 1000);
constexpr auto kMaxCacheEntries = std::size_t(256);
constexpr auto kMaxHtmlBytes = qint64(512 * 1024);
constexpr auto kRequestTimeoutMs = 8000;
constexpr auto kRateLimitBackoffMs = crl::time(60 * 1000);
constexpr auto kLongPressMs = crl::time(550);

[[nodiscard]] QString DecodeBasicHtmlEntities(QString s) {
	s.replace(u"&amp;"_q, u"&"_q);
	s.replace(u"&lt;"_q, u"<"_q);
	s.replace(u"&gt;"_q, u">"_q);
	s.replace(u"&quot;"_q, u"\""_q);
	s.replace(u"&#39;"_q, u"'"_q);
	s.replace(u"&apos;"_q, u"'"_q);
	s.replace(u"&nbsp;"_q, u" "_q);
	static const QRegularExpression kHex(u"&#x([0-9A-Fa-f]{1,6});"_q);
	static const QRegularExpression kDec(u"&#([0-9]{1,7});"_q);
	auto pos = qsizetype(0);
	for (auto m = kHex.match(s, pos); m.hasMatch(); m = kHex.match(s, pos)) {
		auto ok = false;
		const auto cp = m.captured(1).toUInt(&ok, 16);
		if (ok && cp > 0 && cp <= 0x10FFFF) {
			const auto ucs = static_cast<char32_t>(cp);
			const auto rep = QString::fromUcs4(&ucs, 1);
			s.replace(m.capturedStart(), m.capturedLength(), rep);
			pos = m.capturedStart() + rep.size();
		} else {
			pos = m.capturedEnd();
		}
	}
	pos = 0;
	for (auto m = kDec.match(s, pos); m.hasMatch(); m = kDec.match(s, pos)) {
		auto ok = false;
		const auto cp = m.captured(1).toUInt(&ok, 10);
		if (ok && cp > 0 && cp <= 0x10FFFF) {
			const auto ucs = static_cast<char32_t>(cp);
			const auto rep = QString::fromUcs4(&ucs, 1);
			s.replace(m.capturedStart(), m.capturedLength(), rep);
			pos = m.capturedStart() + rep.size();
		} else {
			pos = m.capturedEnd();
		}
	}
	return s;
}

[[nodiscard]] bool IsValidUsername(const QString &u) {
	static const QRegularExpression kRe(u"^[A-Za-z0-9_]{3,64}$"_q);
	return kRe.match(u).hasMatch();
}

[[nodiscard]] QString NormalizeCompare(QString s) {
	return s.simplified().toCaseFolded();
}

class TitleToggleFilter final : public QObject {
public:
	TitleToggleFilter(
		not_null<Ui::RpWidget*> target,
		not_null<UserData*> user,
		not_null<Window::SessionController*> controller,
		Fn<QString()> currentTextGetter,
		Fn<void(std::optional<QString>)> setDisplayOverride)
	: QObject(target.get())
	, _user(user)
	, _controller(controller)
	, _currentTextGetter(std::move(currentTextGetter))
	, _setDisplayOverride(std::move(setDisplayOverride))
	, _longPressTimer([=] { handleLongPress(); }) {
		target->installEventFilter(this);
		target->setCursor(style::cur_pointer);
	}

protected:
	bool eventFilter(QObject *obj, QEvent *e) override {
		if (!UnifiedSettings::Store::Instance().isContactSelfNameEnabledFast()) {
			return QObject::eventFilter(obj, e);
		}
		if (e->type() == QEvent::MouseButtonPress) {
			const auto me = static_cast<QMouseEvent*>(e);
			if (me->button() == Qt::LeftButton) {
				_pressed = true;
				_longPressed = false;
				_pressPos = me->pos();
				_longPressTimer.callOnce(kLongPressMs);
				// Do NOT swallow MouseButtonPress so MarqueeLabel text drag-selection keeps working.
				return false;
			}
		} else if (e->type() == QEvent::MouseMove) {
			const auto me = static_cast<QMouseEvent*>(e);
			if (_pressed && (me->pos() - _pressPos).manhattanLength() >= 6) {
				_pressed = false;
				_longPressTimer.cancel();
			}
		} else if (e->type() == QEvent::MouseButtonRelease) {
			const auto me = static_cast<QMouseEvent*>(e);
			if (me->button() == Qt::LeftButton && _pressed) {
				_pressed = false;
				_longPressTimer.cancel();
				if (!_longPressed && (me->pos() - _pressPos).manhattanLength() < 6) {
					handleClick();
				}
				return false;
			}
		} else if (e->type() == QEvent::Leave) {
			_pressed = false;
			_longPressTimer.cancel();
		}
		return QObject::eventFilter(obj, e);
	}

private:
	void handleLongPress() {
		if (!_pressed) {
			return;
		}
		_longPressed = true;
		const auto text = _currentTextGetter ? _currentTextGetter() : QString();
		if (!text.isEmpty()) {
			if (const auto cb = QGuiApplication::clipboard()) {
				cb->setText(text);
			}
			_controller->showToast(Tr(
				u"Copied: %1"_q,
				u"تم النسخ: %1"_q).arg(text));
		}
	}

	void handleClick() {
		if (_showingSelfName) {
			_showingSelfName = false;
			if (_setDisplayOverride) {
				_setDisplayOverride(std::nullopt);
			}
			_controller->showToast(Tr(
				u"Showing saved contact name"_q,
				u"عرض الاسم المحفوظ في جهات الاتصال"_q));
			return;
		}
		if (!_cachedSelfName.isEmpty()) {
			applySelfName(_cachedSelfName);
			return;
		}
		if (_fetching) {
			return;
		}
		_fetching = true;
		const auto guard = QPointer<TitleToggleFilter>(this);
		ContactSelfNameController::Instance().fetchSelfName(
			_user,
			[=](QString selfName, QString err) {
				if (!guard) {
					return;
				}
				guard->_fetching = false;
				if (selfName.isEmpty()) {
					guard->_controller->showToast(!err.isEmpty()
						? err
						: Tr(
							u"Could not resolve Telegram Self Name."_q,
							u"تعذّر جلب الاسم الأصلي في Telegram."_q));
					return;
				}
				guard->_cachedSelfName = selfName;
				guard->applySelfName(selfName);
			});
	}

	void applySelfName(const QString &selfName) {
		const auto savedName = _user->name();
		if (NormalizeCompare(selfName) == NormalizeCompare(savedName)) {
			_controller->showToast(Tr(
				u"Telegram Self Name matches your saved contact name (%1)."_q,
				u"الاسم الأصلي مطابق تماماً للاسم المحفوظ (%1)."_q).arg(selfName));
			return;
		}
		_showingSelfName = true;
		if (_setDisplayOverride) {
			_setDisplayOverride(u"%1  [Self]"_q.arg(selfName));
		}
		_controller->showToast(Tr(
			u"Showing Telegram Self Name (click again to revert, hold to copy)"_q,
			u"عرض الاسم الأصلي في Telegram (انقر مجدداً للرجوع، اضغط مطولاً للنسخ)"_q));
	}

	not_null<UserData*> _user;
	not_null<Window::SessionController*> _controller;
	Fn<QString()> _currentTextGetter;
	Fn<void(std::optional<QString>)> _setDisplayOverride;
	base::Timer _longPressTimer;
	QString _cachedSelfName;
	QPoint _pressPos;
	bool _pressed = false;
	bool _longPressed = false;
	bool _fetching = false;
	bool _showingSelfName = false;
};

} // namespace

ContactSelfNameController &ContactSelfNameController::Instance() {
	static ContactSelfNameController instance;
	return instance;
}

bool ContactSelfNameController::isEligible(PeerData *peer) const {
	if (!UnifiedSettings::Store::Instance().isContactSelfNameEnabledFast() || !peer) {
		return false;
	}
	const auto user = peer->asUser();
	return user
		&& !user->isSelf()
		&& !user->isBot()
		&& user->isContact()
		&& IsValidUsername(user->username());
}

QString ContactSelfNameController::ParsePublicNameFromHtml(const QString &html) {
	static const QRegularExpression kReTitle(
		u"<div[^>]+class=\"[^\"]*tgme_page_title[^\"]*\"[^>]*>\\s*<span[^>]*>(.*?)</span>"_q,
		QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
	static const QRegularExpression kReOg1(
		u"<meta[^>]+property=\"og:title\"[^>]+content=\"([^\"]+)\""_q,
		QRegularExpression::CaseInsensitiveOption);
	static const QRegularExpression kReOg2(
		u"<meta[^>]+content=\"([^\"]+)\"[^>]+property=\"og:title\""_q,
		QRegularExpression::CaseInsensitiveOption);
	static const QRegularExpression kStripTags(u"<[^>]+>"_q);

	QString raw;
	if (const auto m = kReTitle.match(html); m.hasMatch()) {
		raw = m.captured(1);
	} else if (const auto m1 = kReOg1.match(html); m1.hasMatch()) {
		raw = m1.captured(1);
	} else if (const auto m2 = kReOg2.match(html); m2.hasMatch()) {
		raw = m2.captured(1);
	}
	if (raw.isEmpty()) {
		return QString();
	}
	raw.remove(kStripTags);
	const auto decoded = DecodeBasicHtmlEntities(raw).simplified();
	if (decoded.isEmpty() || decoded.startsWith(u"telegram:"_q, Qt::CaseInsensitive)) {
		return QString();
	}
	return decoded;
}

void ContactSelfNameController::fetchSelfName(
		not_null<UserData*> user,
		Fn<void(QString, QString)> done) {
	if (!UnifiedSettings::Store::Instance().isContactSelfNameEnabledFast()) {
		if (done) done(QString(), QString());
		return;
	}
	const auto now = crl::now();
	if (now < _rateLimitUntil) {
		if (done) {
			done(QString(), Tr(
				u"Rate-limited temporarily. Try again in a minute."_q,
				u"تم تقييد الطلبات مؤقتاً، حاول بعد دقيقة."_q));
		}
		return;
	}
	const auto username = user->username().trimmed();
	if (!IsValidUsername(username)) {
		if (done) {
			done(QString(), Tr(
				u"Contact has no public @username to query Self Name."_q,
				u"جهة الاتصال لا تملك معرّف @username عام للاستعلام عن الاسم الأصلي."_q));
		}
		return;
	}
	const auto key = username.toLower();
	if (const auto it = _cache.find(key); it != _cache.end() && now < it->second.expiresAt) {
		if (done) {
			done(it->second.selfName, QString());
		}
		return;
	}

	auto &waiters = _inFlight[key];
	if (done) {
		waiters.push_back(std::move(done));
	}
	if (waiters.size() > 1) {
		return; // In-flight deduplication
	}

	if (!_network) {
		_network = std::make_unique<QNetworkAccessManager>();
	}

	// Respect app proxy settings.
	const auto &proxySettings = Core::App().settings().proxy();
	auto netProxy = QNetworkProxy(QNetworkProxy::DefaultProxy);
	if (proxySettings.isEnabled()) {
		const auto proxy = proxySettings.selected();
		if (proxy.type == MTP::ProxyData::Type::Socks5
			|| proxy.type == MTP::ProxyData::Type::Http) {
			netProxy = ToNetworkProxy(ToDirectIpProxy(proxy));
		}
	}
	_network->setProxy(netProxy);

	QNetworkRequest req(QUrl(u"https://t.me/%1"_q.arg(username)));
	req.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0) ContactSelfName/1.0");
	req.setRawHeader("Accept-Language", "en,ar,ru;q=0.8");
	req.setTransferTimeout(kRequestTimeoutMs);

	const auto reply = _network->get(req);
	QObject::connect(reply, &QNetworkReply::finished, reply, [=] {
		reply->deleteLater();
		QString parsed;
		QString err;
		const auto httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		if (httpCode == 429) {
			_rateLimitUntil = crl::now() + kRateLimitBackoffMs;
			err = Tr(
				u"Rate-limited by t.me (HTTP 429). Please retry shortly."_q,
				u"طلبات كثيرة على t.me (429)، حاول بعد قليل."_q);
		} else if (!UnifiedSettings::Store::Instance().isContactSelfNameEnabledFast()) {
			err = QString();
		} else if (reply->error() != QNetworkReply::NoError) {
			err = Tr(
				u"Network error fetching Self Name."_q,
				u"تعذّر الاتصال لجلب الاسم الأصلي."_q);
		} else {
			const auto data = reply->read(kMaxHtmlBytes);
			parsed = ParsePublicNameFromHtml(QString::fromUtf8(data));
			if (!parsed.isEmpty()) {
				if (_cache.size() >= kMaxCacheEntries) {
					_cache.erase(_cache.begin());
				}
				_cache[key] = CachedName{ parsed, crl::now() + kCacheTtlMs };
			} else {
				err = Tr(
					u"No public Self Name available for @%1."_q,
					u"لا يتوفر اسم أصلي عام لـ @%1."_q).arg(username);
			}
		}
		auto callbacks = std::move(_inFlight[key]);
		_inFlight.erase(key);
		for (auto &cb : callbacks) {
			if (cb) {
				cb(parsed, err);
			}
		}
	});
}

void ContactSelfNameController::attachToProfileTitle(
		not_null<Ui::RpWidget*> titleWidget,
		not_null<PeerData*> peer,
		not_null<Window::SessionController*> controller,
		Fn<QString()> currentTextGetter,
		Fn<void(std::optional<QString>)> setDisplayOverride) {
	if (!isEligible(peer)) {
		return;
	}
	new TitleToggleFilter(
		titleWidget,
		peer->asUser(),
		controller,
		std::move(currentTextGetter),
		std::move(setDisplayOverride));
}

void ContactSelfNameController::clearCache() {
	_cache.clear();
}

void ContactSelfNameController::shutdown() {
	_inFlight.clear();
	_cache.clear();
	_network.reset();
}

} // namespace Ayu::Intelligence

// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/unified_account_switcher/unified_account_switcher.h"

#include "apiwrap.h"
#include "ayu/features/unified_hub/unified_hub_manager.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/userpic_view.h"
#include "ui/widgets/box_content_divider.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_dialogs.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"

#include <QtCore/QPointer>
#include <QtGui/QMouseEvent>
#include <QtGui/QPen>
#include <algorithm>
#include <unordered_set>
#include <vector>

namespace Ayu::UnifiedAccountSwitcher {
namespace {

using Ayu::UnifiedI18n::Tr;

[[nodiscard]] QString IsolateBidi(const QString &s) {
	return QChar(0x2068) + s + QChar(0x2069);
}

[[nodiscard]] bool IsPeerLocallyReachable(
		not_null<Main::Session*> targetSession,
		PeerId peerId) {
	const auto peer = targetSession->data().peerLoaded(peerId);
	if (!peer) {
		return false;
	}
	if (const auto user = peer->asUser()) {
		return !user->isInaccessible()
			&& (user->accessHash() != 0 || user->isSelf() || user->isContact());
	}
	if (const auto ch = peer->asChannel()) {
		return ch->accessHash() != 0;
	}
	return true;
}

[[nodiscard]] int ParseFloodWaitSec(const QString &errType) {
	if (!errType.startsWith(u"FLOOD_WAIT_"_q)) {
		return 0;
	}
	const auto idx = errType.lastIndexOf('_');
	auto ok = false;
	const auto sec = (idx >= 0) ? errType.mid(idx + 1).toInt(&ok) : 30;
	return (ok && sec > 0) ? sec : 30;
}

// Pinned Header Banner Card inside Account Switcher Picker Box
class SwitcherHeaderCard final : public Ui::RpWidget {
public:
	SwitcherHeaderCard(
		QWidget *parent,
		base::weak_ptr<Main::Session> peerSession,
		PeerId peerId,
		QString peerName,
		QString peerMeta,
		QString originAccountName,
		bool isSwitched,
		Fn<void()> onResetToOriginal)
	: RpWidget(parent)
	, _peerSession(std::move(peerSession))
	, _peerId(peerId)
	, _peerName(std::move(peerName))
	, _peerMeta(std::move(peerMeta))
	, _originAccountName(std::move(originAccountName))
	, _isSwitched(isSwitched)
	, _onResetToOriginal(std::move(onResetToOriginal)) {
		setMouseTracking(true);
		resize(width(), isSwitched ? 108 : 78);
	}

protected:
	int resizeGetHeight(int newWidth) override {
		return _isSwitched ? 108 : 78;
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto card = QRect(16, 4, std::max(0, width() - 32), 68);
		p.setPen(QPen(st::windowBgOver->c, 1.0));
		p.setBrush(st::windowBg);
		p.drawRoundedRect(card, 12, 12);

		// Target peer avatar
		const auto photoSize = 44;
		const auto px = card.left() + 12;
		const auto py = card.top() + (card.height() - photoSize) / 2;
		const auto s = _peerSession.get();
		const auto peer = (s && _peerId) ? s->data().peerLoaded(_peerId) : nullptr;
		if (peer) {
			peer->paintUserpicLeft(p, _userpic, px, py, width(), photoSize);
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowBgActive);
			p.drawEllipse(px, py, photoSize, photoSize);
			p.setPen(Qt::white);
			p.setFont(st::semiboldFont);
			p.drawText(QRect(px, py, photoSize, photoSize), Qt::AlignCenter, _peerName.left(1).toUpper());
		}

		const auto textLeft = px + photoSize + 12;
		const auto textRight = card.right() - 12;

		// Top-right badge: Original vs Switched
		const auto badgeText = _isSwitched
			? Tr(u"Switched"_q, u"حساب مُبدّل"_q)
			: Tr(u"Original"_q, u"الأصلي"_q);
		const auto badgeColor = _isSwitched
			? QColor(0x3B, 0x82, 0xF6)
			: QColor(0x8B, 0x5C, 0xF6);
		p.setFont(st::dialogsDateFont);
		const auto badgeW = st::dialogsDateFont->width(badgeText) + 14;
		const auto badgeRect = QRect(textRight - badgeW, card.top() + 10, badgeW, 20);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(badgeColor.red(), badgeColor.green(), badgeColor.blue(), 34));
		p.drawRoundedRect(badgeRect, 7, 7);
		p.setPen(badgeColor);
		p.drawText(badgeRect, Qt::AlignCenter, badgeText);

		// Target peer title
		const auto titleAvail = std::max(0, badgeRect.left() - textLeft - 8);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(textLeft, card.top() + 10, titleAvail, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(IsolateBidi(_peerName), titleAvail));

		// Meta + Permanent Original Account info
		const auto metaLine = _peerMeta.isEmpty()
			? Tr(u"Original: %1"_q, u"الأصلي: %1"_q).arg(IsolateBidi(_originAccountName))
			: (_peerMeta + u" · "_q + Tr(u"Original: %1"_q, u"الأصلي: %1"_q).arg(IsolateBidi(_originAccountName)));
		const auto metaAvail = std::max(0, textRight - textLeft);
		p.setFont(st::dialogsDateFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(textLeft, card.top() + 34, metaAvail, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(metaLine, metaAvail));

		// Quick 1-click "Switch back to Original" bar when currently switched
		if (_isSwitched) {
			_resetRect = QRect(16, card.bottom() + 6, std::max(0, width() - 32), 26);
			const auto violet = QColor(0x8B, 0x5C, 0xF6);
			p.setPen(QPen(QColor(violet.red(), violet.green(), violet.blue(), 90), 1.0));
			p.setBrush(_hoverReset
				? violet
				: QColor(violet.red(), violet.green(), violet.blue(), 28));
			p.drawRoundedRect(_resetRect, 8, 8);
			p.setFont(st::dialogsDateFont);
			p.setPen(_hoverReset ? Qt::white : violet);
			const auto btnText = Tr(
				u"★ Switch back to Original (%1)"_q,
				u"★ العودة للحساب الأصلي (%1)"_q).arg(IsolateBidi(_originAccountName));
			p.drawText(
				_resetRect.adjusted(10, 0, -10, 0),
				Qt::AlignCenter,
				st::dialogsDateFont->elided(btnText, std::max(0, _resetRect.width() - 20)));
		} else {
			_resetRect = QRect();
		}
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto over = _isSwitched && _resetRect.contains(e->pos());
		if (_hoverReset != over) {
			_hoverReset = over;
			setCursor(over ? style::cur_pointer : style::cur_default);
			update();
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hoverReset) {
			_hoverReset = false;
			setCursor(style::cur_default);
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton && _isSwitched && _resetRect.contains(e->pos())) {
			if (_onResetToOriginal) {
				_onResetToOriginal();
			}
		}
	}

private:
	base::weak_ptr<Main::Session> _peerSession;
	PeerId _peerId = 0;
	QString _peerName;
	QString _peerMeta;
	QString _originAccountName;
	bool _isSwitched = false;
	Fn<void()> _onResetToOriginal;
	mutable Ui::PeerUserpicView _userpic;
	QRect _resetRect;
	bool _hoverReset = false;

};

// Sleek 58px Account Option Card with Avatar, permanent Original badge, Active check, & Reachability pill
class AccountOptionCard final : public Ui::RpWidget {
public:
	AccountOptionCard(
		QWidget *parent,
		base::weak_ptr<Main::Session> accountSession,
		uint64_t accountId,
		QString accountName,
		QString accountHandle,
		QColor accentColor,
		bool isOriginal,
		bool isActive,
		bool locallyKnown,
		bool canResolveByUsername,
		Fn<void()> onSelect)
	: RpWidget(parent)
	, _accountSession(std::move(accountSession))
	, _accountId(accountId)
	, _accountName(std::move(accountName))
	, _accountHandle(std::move(accountHandle))
	, _accentColor(accentColor)
	, _isOriginal(isOriginal)
	, _isActive(isActive)
	, _locallyKnown(locallyKnown)
	, _canResolveByUsername(canResolveByUsername)
	, _onSelect(std::move(onSelect)) {
		setMouseTracking(true);
		setCursor(style::cur_pointer);
		resize(width(), 58);
	}

protected:
	int resizeGetHeight(int newWidth) override {
		return 58;
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.fillRect(rect(), st::boxBg);

		const auto card = rect().adjusted(16, 3, -16, -3);
		const auto borderCol = _isActive
			? QColor(0x22, 0xC5, 0x5E)
			: _isOriginal
			? QColor(0x8B, 0x5C, 0xF6, 150)
			: (_hovered ? st::windowBgActive->c : st::windowBgOver->c);
		p.setPen(QPen(borderCol, _isActive ? 1.5 : 1.0));
		p.setBrush(_hovered ? st::windowBgOver : st::windowBg);
		p.drawRoundedRect(card, 10, 10);

		// Account Avatar
		const auto photoSize = 36;
		const auto px = card.left() + 10;
		const auto py = card.top() + (card.height() - photoSize) / 2;
		const auto s = _accountSession.get();
		if (s) {
			s->user()->paintUserpicLeft(p, _userpic, px, py, width(), photoSize);
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(_accentColor);
			p.drawEllipse(px, py, photoSize, photoSize);
			p.setPen(Qt::white);
			p.setFont(st::semiboldFont);
			p.drawText(QRect(px, py, photoSize, photoSize), Qt::AlignCenter, _accountName.left(1).toUpper());
		}

		// Account color ring accent dot on avatar corner
		p.setPen(QPen(st::windowBg->c, 1.8));
		p.setBrush(_accentColor);
		p.drawEllipse(px + photoSize - 9, py + photoSize - 9, 10, 10);

		const auto left = px + photoSize + 10;
		auto right = card.right() - 10;

		p.setFont(st::dialogsDateFont);

		// Top-right badges: [✓ Active] + [★ Original]
		if (_isActive) {
			const auto actText = Tr(u"✓ Active"_q, u"✓ نشط"_q);
			const auto actW = st::dialogsDateFont->width(actText) + 12;
			const auto actRect = QRect(right - actW, card.top() + 7, actW, 18);
			const auto green = QColor(0x22, 0xC5, 0x5E);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(green.red(), green.green(), green.blue(), 36));
			p.drawRoundedRect(actRect, 6, 6);
			p.setPen(green);
			p.drawText(actRect, Qt::AlignCenter, actText);
			right = actRect.left() - 5;
		}
		if (_isOriginal) {
			const auto origText = Tr(u"★ Original"_q, u"★ الأصلي"_q);
			const auto origW = st::dialogsDateFont->width(origText) + 12;
			const auto origRect = QRect(right - origW, card.top() + 7, origW, 18);
			const auto violet = QColor(0x8B, 0x5C, 0xF6);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(violet.red(), violet.green(), violet.blue(), 38));
			p.drawRoundedRect(origRect, 6, 6);
			p.setPen(violet);
			p.drawText(origRect, Qt::AlignCenter, origText);
			right = origRect.left() - 6;
		}

		// Account display name (BiDi-safe, elided)
		const auto nameAvail = std::max(0, right - left);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(left, card.top() + 6, nameAvail, 20),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(IsolateBidi(_accountName), nameAvail));

		// Bottom-right reachability status pill
		QString reachText;
		QColor reachColor;
		if (_locallyKnown) {
			reachText = Tr(u"Ready"_q, u"متاح فوراً"_q);
			reachColor = QColor(0x22, 0xC5, 0x5E);
		} else if (_canResolveByUsername) {
			reachText = Tr(u"Resolve @username"_q, u"عبر المعرّف"_q);
			reachColor = QColor(0x3B, 0x82, 0xF6);
		} else {
			reachText = Tr(u"Needs @username"_q, u"يتطلب معرّف"_q);
			reachColor = QColor(0xF5, 0x9E, 0x0B);
		}
		p.setFont(st::dialogsDateFont);
		const auto reachW = st::dialogsDateFont->width(reachText) + 12;
		const auto reachRect = QRect(card.right() - 10 - reachW, card.bottom() - 24, reachW, 18);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(reachColor.red(), reachColor.green(), reachColor.blue(), 28));
		p.drawRoundedRect(reachRect, 6, 6);
		p.setPen(reachColor);
		p.drawText(reachRect, Qt::AlignCenter, reachText);

		// Bottom-left handle / ID
		const auto subAvail = std::max(0, reachRect.left() - left - 6);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(left, card.bottom() - 24, subAvail, 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::dialogsDateFont->elided(_accountHandle, subAvail));
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto over = rect().adjusted(16, 3, -16, -3).contains(e->pos());
		if (_hovered != over) {
			_hovered = over;
			update();
		}
	}

	void leaveEventHook(QEvent *e) override {
		if (_hovered) {
			_hovered = false;
			update();
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton && _onSelect) {
			_onSelect();
		}
	}

private:
	base::weak_ptr<Main::Session> _accountSession;
	uint64_t _accountId = 0;
	QString _accountName;
	QString _accountHandle;
	QColor _accentColor;
	bool _isOriginal = false;
	bool _isActive = false;
	bool _locallyKnown = false;
	bool _canResolveByUsername = false;
	Fn<void()> _onSelect;
	mutable Ui::PeerUserpicView _userpic;
	bool _hovered = false;

};

} // namespace

Controller &Controller::Instance() {
	static Controller instance;
	return instance;
}

void Controller::initialize() {
	if (_initialized) {
		return;
	}
	_initialized = true;
	auto &store = Ayu::UnifiedSettings::Store::Instance();
	store.initialize();
	_bindings.loadOverrides(store.unifiedHubActiveAccounts());
}

void Controller::ensureInitialized() const {
	if (!_initialized) {
		const_cast<Controller*>(this)->initialize();
	}
}

void Controller::shutdown() {
	if (Core::IsAppLaunched() && Core::App().domain().started()) {
		for (const auto &[k, reqId] : _pendingRequests) {
			if (!reqId) continue;
			if (const auto s = Ayu::UnifiedHub::Manager::Instance().resolveSession(static_cast<ID>(k.first))) {
				s->api().request(reqId).cancel();
			}
		}
	}
	_pendingRequests.clear();
}

void Controller::cancelPendingForAccount(uint64_t targetAccountId) {
	const auto s = Ayu::UnifiedHub::Manager::Instance().resolveSession(static_cast<ID>(targetAccountId));
	for (auto it = _pendingRequests.begin(); it != _pendingRequests.end();) {
		if (it->first.first == targetAccountId) {
			if (s && it->second) {
				s->api().request(it->second).cancel();
			}
			it = _pendingRequests.erase(it);
		} else {
			++it;
		}
	}
	_resolveCache.clearAccount(targetAccountId);
}

void Controller::ensureLogoutCleanupHook(
		not_null<Main::Session*> targetSession,
		uint64_t targetAccountId) {
	if (!_watchedSessions.insert(targetSession.get()).second) {
		return;
	}
	targetSession->lifetime().add([this, raw = targetSession.get(), targetAccountId] {
		_watchedSessions.erase(raw);
		for (auto it = _pendingRequests.begin(); it != _pendingRequests.end();) {
			if (it->first.first == targetAccountId) {
				it = _pendingRequests.erase(it);
			} else {
				++it;
			}
		}
		_resolveCache.clearAccount(targetAccountId);
	});
}

void Controller::persistOverrides() {
	Ayu::UnifiedSettings::Store::Instance().setUnifiedHubActiveAccounts(
		_bindings.rawOverrides());
}

std::optional<HubAccountBinding> Controller::findHubBindingForOpenChat(
		uint64_t currentSessionAccountId,
		PeerId openPeerId) const {
	ensureInitialized();
	if (!currentSessionAccountId || !openPeerId) {
		return std::nullopt;
	}
	const auto &entries = Ayu::UnifiedHub::Manager::Instance().entries();
	if (entries.empty()) {
		return std::nullopt;
	}
	const auto targetRaw = openPeerId.value;
	// 1. Switched entry matching activeAccountId == currentSessionAccountId
	if (!_bindings.rawOverrides().empty()) {
		for (const auto &e : entries) {
			if (static_cast<uint64_t>(e.peerId) != targetRaw) {
				continue;
			}
			const auto originId = static_cast<uint64_t>(e.userId);
			const auto active = _bindings.activeAccountFor(originId, targetRaw);
			if (active == currentSessionAccountId && originId != currentSessionAccountId) {
				return HubAccountBinding{
					.originAccountId = originId,
					.activeAccountId = active,
					.peerIdRaw = targetRaw,
				};
			}
		}
	}
	// 2. Native entry where originAccountId == currentSessionAccountId
	for (const auto &e : entries) {
		if (static_cast<uint64_t>(e.peerId) == targetRaw
			&& static_cast<uint64_t>(e.userId) == currentSessionAccountId) {
			const auto originId = static_cast<uint64_t>(e.userId);
			return HubAccountBinding{
				.originAccountId = originId,
				.activeAccountId = _bindings.activeAccountFor(originId, targetRaw),
				.peerIdRaw = targetRaw,
			};
		}
	}
	// 3. Fallback: entry exists in Hub under another origin
	for (const auto &e : entries) {
		if (static_cast<uint64_t>(e.peerId) == targetRaw) {
			return HubAccountBinding{
				.originAccountId = static_cast<uint64_t>(e.userId),
				.activeAccountId = currentSessionAccountId,
				.peerIdRaw = targetRaw,
			};
		}
	}
	return std::nullopt;
}

HubAccountBinding Controller::resolveBindingForOpenChat(
		uint64_t currentSessionAccountId,
		PeerId openPeerId) const {
	if (const auto found = findHubBindingForOpenChat(currentSessionAccountId, openPeerId)) {
		return *found;
	}
	return HubAccountBinding{
		.originAccountId = currentSessionAccountId,
		.activeAccountId = currentSessionAccountId,
		.peerIdRaw = openPeerId.value,
	};
}

uint64_t Controller::effectiveAccountForEntry(
		uint64_t originAccountId,
		PeerId peerId) const {
	ensureInitialized();
	if (!originAccountId || !peerId) {
		return originAccountId;
	}
	const auto active = _bindings.activeAccountFor(originAccountId, peerId.value);
	if (active == originAccountId) {
		return originAccountId;
	}
	if (Ayu::UnifiedHub::Manager::Instance().resolveSession(static_cast<ID>(active)) != nullptr) {
		return active;
	}
	return originAccountId;
}

bool Controller::isEntrySwitched(
		uint64_t originAccountId,
		PeerId peerId) const {
	ensureInitialized();
	const auto eff = effectiveAccountForEntry(originAccountId, peerId);
	return ComputeBadgeKind(originAccountId, eff) == SwitchBadgeKind::Switched;
}

void Controller::setActiveAccountForEntry(
		uint64_t originAccountId,
		PeerId peerId,
		uint64_t targetAccountId) {
	ensureInitialized();
	if (!originAccountId || !peerId) {
		return;
	}
	const auto prev = _bindings.activeAccountFor(originAccountId, peerId.value);
	_bindings.setActiveAccount(originAccountId, peerId.value, targetAccountId);
	const auto next = _bindings.activeAccountFor(originAccountId, peerId.value);
	if (prev != next) {
		persistOverrides();
		_changes.fire({});
	}
}

void Controller::resetEntryToOriginal(uint64_t originAccountId, PeerId peerId) {
	setActiveAccountForEntry(originAccountId, peerId, originAccountId);
}

void Controller::removeEntry(uint64_t originAccountId, PeerId peerId) {
	ensureInitialized();
	if (!originAccountId || !peerId) {
		return;
	}
	const auto prevSize = _bindings.rawOverrides().size();
	_bindings.removeEntry(originAccountId, peerId.value);
	if (_bindings.rawOverrides().size() != prevSize) {
		persistOverrides();
		_changes.fire({});
	}
}

void Controller::switchOpenChatToAccount(
		not_null<Window::SessionController*> controller,
		uint64_t originAccountId,
		PeerId currentPeerId,
		uint64_t targetAccountId) {
	ensureInitialized();
	if (!currentPeerId || !targetAccountId) {
		return;
	}

	auto &hub = Ayu::UnifiedHub::Manager::Instance();
	const auto currentSession = &controller->session();
	const auto currentAccountId = currentSession->userId().bare;
	const auto effectiveOrigin = originAccountId ? originAccountId : currentAccountId;

	auto currentPeer = currentSession->data().peerLoaded(currentPeerId);
	if (!currentPeer && effectiveOrigin) {
		currentPeer = hub.resolvePeer(static_cast<ID>(effectiveOrigin), currentPeerId);
	}
	const auto username = currentPeer ? currentPeer->username().trimmed() : QString();
	const auto targetSession = hub.resolveSession(static_cast<ID>(targetAccountId));
	const auto targetLoggedIn = (targetSession != nullptr);
	const auto locallyKnown = targetLoggedIn && IsPeerLocallyReachable(targetSession, currentPeerId);

	const auto activeWindowPeer = controller->activeChatCurrent().peer();
	const auto alreadyViewingThisExactChat = (currentAccountId == targetAccountId)
		&& activeWindowPeer
		&& (activeWindowPeer->id == currentPeerId);
	const auto planCurrentAccountId = alreadyViewingThisExactChat ? currentAccountId : uint64_t(0);

	const auto plan = PlanAccountSwitch(
		planCurrentAccountId,
		targetAccountId,
		targetLoggedIn,
		locallyKnown,
		!username.isEmpty());

	if (plan == SwitchPlanKind::TargetAccountUnavailable) {
		controller->showToast(Tr(
			u"Target account is not currently logged in."_q,
			u"الحساب الهدف غير مسجّل الدخول حالياً."_q));
		return;
	}

	if (plan == SwitchPlanKind::AlreadyActive) {
		setActiveAccountForEntry(effectiveOrigin, currentPeerId, targetAccountId);
		return;
	}

	if (plan == SwitchPlanKind::InstantLocal) {
		setActiveAccountForEntry(effectiveOrigin, currentPeerId, targetAccountId);
		controller->window().openUnifiedChat(
			static_cast<long long>(targetAccountId),
			currentPeerId);
		return;
	}

	if (plan == SwitchPlanKind::UnreachableNoUsername) {
		const auto targetName = hub.accountDisplayName(static_cast<ID>(targetAccountId));
		controller->showToast(Tr(
			u"Cannot open in %1: this user has no @username and no prior chat or common group in that account."_q,
			u"تعذّر الفتح في %1: هذا المستخدم ليس لديه @username ولا توجد محادثة أو مجموعة مشتركة معه في ذلك الحساب."_q).arg(targetName));
		return;
	}

	// SwitchPlanKind::NeedsUsernameResolve
	const auto normUname = UsernameResolveCacheCore::NormalizeUsername(username.toStdString());
	const auto nowSec = static_cast<int64_t>(base::unixtime::now());

	// 1. Check TTL cache first (Quick Win: verify cachedPeerId == currentPeerId!)
	if (const auto cachedRaw = _resolveCache.lookupCachedPeer(targetAccountId, normUname, nowSec)) {
		const auto cachedPeerId = PeerId(*cachedRaw);
		if (cachedPeerId == currentPeerId && IsPeerLocallyReachable(targetSession, cachedPeerId)) {
			setActiveAccountForEntry(effectiveOrigin, currentPeerId, targetAccountId);
			controller->window().openUnifiedChat(
				static_cast<long long>(targetAccountId),
				cachedPeerId);
			return;
		}
	}

	// 2. Check FloodWait backoff for target account
	if (_resolveCache.isFloodBlocked(targetAccountId, nowSec)) {
		const auto rem = _resolveCache.floodRemainingSec(targetAccountId, nowSec);
		controller->showToast(Tr(
			u"Rate-limited on target account. Please retry in %1s."_q,
			u"تقييد مؤقت على الحساب الهدف. حاول مرة أخرى بعد %1 ثانية."_q).arg(rem));
		return;
	}

	// 3. In-flight deduplication
	if (!_resolveCache.tryBeginInFlight(targetAccountId, normUname)) {
		controller->showToast(Tr(
			u"Resolving @%1 in target account..."_q,
			u"جارٍ البحث عن @%1 في الحساب الهدف..."_q).arg(username));
		return;
	}

	const auto weakCtrl = base::make_weak(controller);
	const auto weakTarget = base::make_weak(targetSession);
	const auto targetName = hub.accountDisplayName(static_cast<ID>(targetAccountId));
	ensureLogoutCleanupHook(targetSession, targetAccountId);
	controller->showToast(Tr(
		u"Opening @%1 in %2..."_q,
		u"جارٍ فتح @%1 في %2..."_q).arg(username, targetName));

	const auto reqKey = std::make_pair(targetAccountId, normUname);
	const auto reqId = targetSession->api().request(MTPcontacts_ResolveUsername(
		MTP_flags(0),
		MTP_string(username),
		MTPstring()
	)).done([=](const MTPcontacts_ResolvedPeer &res) {
		_pendingRequests.erase(reqKey);
		_resolveCache.endInFlight(targetAccountId, normUname);

		const auto ts = weakTarget.get();
		const auto c = weakCtrl.get();
		if (!ts || !c) {
			return;
		}
		const auto &d = res.c_contacts_resolvedPeer();
		ts->data().processUsers(d.vusers());
		ts->data().processChats(d.vchats());
		const auto resolvedPeerId = peerFromMTP(d.vpeer());
		if (!resolvedPeerId || !ts->data().peerLoaded(resolvedPeerId)) {
			c->showToast(Tr(
				u"Could not resolve @%1 in %2."_q,
				u"تعذّر العثور على @%1 في %2."_q).arg(username, targetName));
			return;
		}
		if (resolvedPeerId != currentPeerId) {
			c->showToast(Tr(
				u"@%1 resolved to a different account/chat; staying on current account."_q,
				u"المعرّف @%1 تغيّر لطرف آخر؛ تم الإبقاء على الحساب الحالي."_q).arg(username));
			return;
		}
		_resolveCache.putCachedPeer(
			targetAccountId,
			normUname,
			resolvedPeerId.value,
			static_cast<int64_t>(base::unixtime::now()));
		setActiveAccountForEntry(effectiveOrigin, currentPeerId, targetAccountId);
		c->window().openUnifiedChat(
			static_cast<long long>(targetAccountId),
			resolvedPeerId);
	}).fail([=](const MTP::Error &err) {
		_pendingRequests.erase(reqKey);
		_resolveCache.endInFlight(targetAccountId, normUname);

		if (const auto waitSec = ParseFloodWaitSec(err.type()); waitSec > 0) {
			_resolveCache.recordFloodWait(
				targetAccountId,
				waitSec,
				static_cast<int64_t>(base::unixtime::now()));
		}
		if (const auto c = weakCtrl.get()) {
			c->showToast(Tr(
				u"Switch failed in %1 (%2). Staying on current account."_q,
				u"تعذّر التبديل إلى %1 (%2). تم الإبقاء على الحساب الحالي."_q).arg(targetName, err.type()));
		}
	}).handleFloodErrors().send();
	_pendingRequests[reqKey] = reqId;
}

void Controller::showAccountPickerBox(
		not_null<Window::SessionController*> controller,
		PeerData *peer,
		uint64_t explicitOriginAccountId) {
	ensureInitialized();
	if (!peer) {
		return;
	}
	if (!Ayu::UnifiedSettings::Store::Instance().isUnifiedInChatAccountSwitcherEnabledFast()) {
		return;
	}

	auto &hub = Ayu::UnifiedHub::Manager::Instance();
	const auto currentSession = &peer->session();
	const auto currentAccountId = currentSession->userId().bare;
	const auto peerId = peer->id;
	const auto binding = explicitOriginAccountId
		? HubAccountBinding{
			.originAccountId = explicitOriginAccountId,
			.activeAccountId = currentAccountId,
			.peerIdRaw = peerId.value,
		}
		: resolveBindingForOpenChat(currentAccountId, peerId);
	const auto originAccountId = binding.originAccountId ? binding.originAccountId : currentAccountId;
	const auto isSwitched = (ComputeBadgeKind(originAccountId, currentAccountId) == SwitchBadgeKind::Switched);

	const auto peerName = peer->name();
	const auto username = peer->username().trimmed();
	const auto peerMeta = username.isEmpty()
		? (peer->isUser() ? u"ID %1"_q.arg(peerToUser(peerId).bare) : QString())
		: (u"@"_q + username);
	const auto originAccountName = hub.accountDisplayName(static_cast<ID>(originAccountId));

	const auto weakCtrl = base::make_weak(controller);
	const auto weakCurrentSession = base::make_weak(currentSession);

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Tr(
			u"Switch Messaging Account"_q,
			u"تبديل حساب المراسلة"_q)));
		box->setWidth(st::boxWideWidth);

		const auto weakBox = QPointer<Ui::GenericBox>(box.get());

		// Pinned Top Header Card
		auto pinnedTop = object_ptr<Ui::VerticalLayout>(box);
		pinnedTop->add(object_ptr<SwitcherHeaderCard>(
			pinnedTop,
			weakCurrentSession,
			peerId,
			peerName,
			peerMeta,
			originAccountName,
			isSwitched,
			[=] {
				if (weakBox) weakBox->closeBox();
				if (const auto c = weakCtrl.get()) {
					Controller::Instance().switchOpenChatToAccount(
						c,
						originAccountId,
						peerId,
						originAccountId);
				}
			}));
		pinnedTop->add(object_ptr<Ui::BoxContentDivider>(pinnedTop, 6));
		box->setPinnedToTopContent(std::move(pinnedTop));

		const auto list = box->verticalLayout();
		list->add(
			object_ptr<Ui::FlatLabel>(
				list,
				Tr(u"Select an account to message this chat:"_q,
				   u"اختر الحساب الذي تريد المراسلة به في هذه المحادثة:"_q),
				st::defaultSubsectionTitle),
			QMargins(16, 10, 16, 6));

		struct AccRow {
			uint64_t accountId = 0;
			base::weak_ptr<Main::Session> session;
			QString name;
			QString handle;
			QColor accent;
			bool isOriginal = false;
			bool isActive = false;
			bool locallyKnown = false;
			bool canResolveByUsername = false;
		};

		std::vector<AccRow> rows;
		if (Core::IsAppLaunched() && Core::App().domain().started()) {
			for (const auto &[idx, account] : Core::App().domain().accounts()) {
				const auto s = account->maybeSession();
				if (!s) continue;
				const auto accId = s->userId().bare;
				const auto selfUser = s->user();
				const auto handle = selfUser->username().isEmpty()
					? u"ID %1"_q.arg(accId)
					: (u"@"_q + selfUser->username());
				const auto localOk = (accId == currentAccountId)
					|| IsPeerLocallyReachable(s, peerId);
				rows.push_back(AccRow{
					.accountId = accId,
					.session = base::make_weak(s),
					.name = Ayu::UnifiedHub::Manager::Instance().accountDisplayName(static_cast<ID>(accId)),
					.handle = handle,
					.accent = Ayu::UnifiedHub::Manager::Instance().accountAccentColor(static_cast<ID>(accId)),
					.isOriginal = (accId == originAccountId),
					.isActive = (accId == currentAccountId),
					.locallyKnown = localOk,
					.canResolveByUsername = !localOk && !username.isEmpty(),
				});
			}
		}

		// Sort: Original first, then Active, then locally Ready, then others
		std::stable_sort(rows.begin(), rows.end(), [](const AccRow &a, const AccRow &b) {
			if (a.isOriginal != b.isOriginal) return a.isOriginal > b.isOriginal;
			if (a.isActive != b.isActive) return a.isActive > b.isActive;
			if (a.locallyKnown != b.locallyKnown) return a.locallyKnown > b.locallyKnown;
			return false;
		});

		if (rows.empty()) {
			list->add(
				object_ptr<Ui::FlatLabel>(
					list,
					Tr(u"No active accounts available."_q, u"لا توجد حسابات نشطة متاحة."_q),
					st::boxLabel),
				QMargins(16, 10, 16, 10));
		} else {
			for (const auto &r : rows) {
				const auto targetId = r.accountId;
				list->add(object_ptr<AccountOptionCard>(
					list,
					r.session,
					r.accountId,
					r.name,
					r.handle,
					r.accent,
					r.isOriginal,
					r.isActive,
					r.locallyKnown,
					r.canResolveByUsername,
					[=] {
						if (weakBox) weakBox->closeBox();
						if (const auto c = weakCtrl.get()) {
							Controller::Instance().switchOpenChatToAccount(
								c,
								originAccountId,
								peerId,
								targetId);
						}
					}));
			}
		}

		list->add(
			object_ptr<Ui::FlatLabel>(
				list,
				Tr(
					u"The Original badge permanently marks the account that first added this chat to Unified Hub."_q,
					u"شارة «الأصلي» تبقى ملازمة بشكل دائم للحساب الذي أُضيفت به المحادثة لأول مرة إلى Unified Hub."_q),
				st::boxDividerLabel),
			QMargins(16, 10, 16, 8));

		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

} // namespace Ayu::UnifiedAccountSwitcher

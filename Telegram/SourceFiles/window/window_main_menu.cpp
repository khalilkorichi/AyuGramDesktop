/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "window/window_main_menu.h"

#include "api/api_news_feed.h"
#include "apiwrap.h"
#include "base/event_filter.h"
#include "base/qt_signal_producer.h"
#include "boxes/about_box.h"
#include "boxes/contacts_box.h"
#include "boxes/premium_preview_box.h"
#include "calls/group/calls_group_common.h"
#include "calls/calls_box_controller.h"
#include "calls/calls_instance.h"
#include "core/application.h"
#include "core/click_handler_types.h"
#include "core/update_channel.h"
#include "data/data_changes.h"
#include "data/data_document_media.h"
#include "data/data_folder.h"
#include "data/data_group_call.h"
#include "data/data_session.h"
#include "data/data_stories.h"
#include "data/data_user.h"
#include "info/profile/info_profile_badge.h"
#include "info/profile/info_profile_emoji_status_panel.h"
#include "info/profile/info_profile_icon.h"
#include "info/stories/info_stories_widget.h"
#include "info/info_memento.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_app_config.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "mtproto/mtproto_config.h"
#include "settings/sections/settings_advanced.h"
#include "settings/sections/settings_calls.h"
#include "settings/sections/settings_information.h"
#include "settings/settings_common.h"
#include "storage/localstorage.h"
#include "storage/storage_account.h"
#include "support/support_templates.h"
#include "tde2e/tde2e_api.h"
#include "tde2e/tde2e_integration.h"
#include "ui/boxes/confirm_box.h"
#include "ui/chat/chat_theme.h"
#include "ui/controls/swipe_handler.h"
#include "ui/controls/userpic_button.h"
#include "ui/effects/snowflakes.h"
#include "ui/effects/toggle_arrow.h"
#include "ui/text/text_options.h"
#include "ui/text/text_utilities.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/scroll_area.h"
#include "ui/widgets/shadow.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/new_badges.h"
#include "ui/painter.h"
#include "ui/ui_utility.h"
#include "ui/unread_badge_paint.h"
#include "ui/vertical_list.h"
#include "wallet/wallet_panel.h"
#include "window/themes/window_theme.h"
#include "window/window_controller.h"
#include "window/window_main_menu_helpers.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"

#include "styles/style_chat.h" // popupMenuExpandedSeparator
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_wallet.h"
#include "styles/style_window.h"
#include "styles/style_window_main_menu.h"

#include <QtGui/QWindow>
#include <QtGui/QScreen>

#include <QtGui/QGuiApplication>
#include <QtGui/QClipboard>

// AyuGram includes
#include "ayu/ayu_settings.h"
#include "ayu/features/account_health/protection_manager.h"
#include "ayu/features/account_health/spambot_appeal_manager.h"
#include "ayu/features/account_health/spambot_checker.h"
#include "ayu/features/activity_log/activity_timeline_box.h"
#include "ayu/features/activity_log/contacts_activity_tracker.h"
#include "ayu/features/privacy_automation/privacy_automation_controller.h"
#include "ayu/features/bulk_send/bulk_send_manager.h"
#include "ayu/features/intelligence/advanced_search_box.h"
#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "ayu/ui/bulk_send/bulk_send_box.h"
#include "ayu/ui/power_tools/power_tools_boxes.h"
#include "ayu/ui/settings/settings_main.h"
#include "ayu/utils/telegram_helpers.h"
#include "boxes/abstract_box.h"
#include "lang_auto.h"
#include "styles/style_ayu_icons.h"
#include "styles/style_info.h"


namespace Window {
namespace {

constexpr auto kPlayStatusLimit = 12;

[[nodiscard]] bool CanCheckSpecialEvent() {
	static const auto result = [] {
		const auto now = QDate::currentDate();
		return (now.month() == 12) || (now.month() == 1 && now.day() == 1);
	}();
	return result;
}

[[nodiscard]] bool CheckSpecialEvent() {
	const auto now = QDate::currentDate();
	return (now.month() == 12 && now.day() >= 24)
		|| (now.month() == 1 && now.day() == 1);
}

[[nodiscard]] rpl::producer<TextWithEntities> SetStatusLabel(
		not_null<Main::Session*> session) {
	return tr::ayu_AyuPreferences() | rpl::map([](const QString &text) {
		return tr::link(text);
	});
}

} // namespace

class MainMenu::ToggleAccountsButton final : public Ui::AbstractButton {
public:
	ToggleAccountsButton(QWidget *parent, not_null<Main::Account*> current);

	[[nodiscard]] int rightSkip() const {
		return _rightSkip.current();
	}
	[[nodiscard]] rpl::producer<int> rightSkipValue() const {
		return _rightSkip.value();
	}

private:
	void paintEvent(QPaintEvent *e) override;
	void paintUnreadBadge(Painter &p);

	void validateUnreadBadge();
	[[nodiscard]] QString computeUnreadBadge() const;

	const not_null<Main::Account*> _current;
	rpl::variable<int> _rightSkip = 0;
	Ui::Animations::Simple _toggledAnimation;
	bool _toggled = false;

	QString _unreadBadge;
	bool _unreadBadgeStale = false;

};

class MainMenu::ResetScaleButton final : public Ui::AbstractButton {
public:
	ResetScaleButton(QWidget *parent);

protected:
	void paintEvent(QPaintEvent *e) override;

	static constexpr auto kText = "100%";

};

MainMenu::ToggleAccountsButton::ToggleAccountsButton(
	QWidget *parent,
	not_null<Main::Account*> current)
: AbstractButton(parent)
, _current(current) {
	rpl::single(rpl::empty) | rpl::then(
		Core::App().unreadBadgeChanges()
	) | rpl::on_next([=] {
		_unreadBadgeStale = true;
		if (!_toggled) {
			validateUnreadBadge();
			update();
		}
	}, lifetime());

	auto &settings = Core::App().settings();
	if (Core::App().domain().accounts().size() < 2
		&& settings.mainMenuAccountsShown()) {
		settings.setMainMenuAccountsShown(false);
	}
	settings.mainMenuAccountsShownValue(
	) | rpl::filter([=](bool value) {
		return (_toggled != value);
	}) | rpl::on_next([=](bool value) {
		_toggled = value;
		_toggledAnimation.start(
			[=] { update(); },
			_toggled ? 0. : 1.,
			_toggled ? 1. : 0.,
			st::slideWrapDuration);
		validateUnreadBadge();
	}, lifetime());
	_toggledAnimation.stop();
}

void MainMenu::ToggleAccountsButton::paintEvent(QPaintEvent *e) {
	auto p = Painter(this);

	const auto path = Ui::ToggleUpDownArrowPath(
		0. + width() - st::mainMenuTogglePosition.x(),
		0. + height() - st::mainMenuTogglePosition.y(),
		st::mainMenuToggleSize,
		st::mainMenuToggleFourStrokes,
		_toggledAnimation.value(_toggled ? 1. : 0.));

	auto hq = PainterHighQualityEnabler(p);
	p.fillPath(path, st::windowSubTextFg);

	paintUnreadBadge(p);
}

void MainMenu::ToggleAccountsButton::paintUnreadBadge(Painter &p) {
	const auto progress = 1. - _toggledAnimation.value(_toggled ? 1. : 0.);
	if (!progress) {
		return;
	}
	validateUnreadBadge();
	if (_unreadBadge.isEmpty()) {
		return;
	}

	auto st = Settings::Badge::Style();
	const auto right = width()
		- st::mainMenuTogglePosition.x()
		- st::mainMenuToggleSize * 3;
	const auto top = height()
		- st::mainMenuTogglePosition.y()
		- st::mainMenuBadgeSize / 2;
	p.setOpacity(progress);
	Ui::PaintUnreadBadge(p, _unreadBadge, right, top, st);
}

void MainMenu::ToggleAccountsButton::validateUnreadBadge() {
	const auto base = st::mainMenuTogglePosition.x()
		+ 2 * st::mainMenuToggleSize;
	if (_toggled) {
		_rightSkip = base;
		return;
	} else if (!_unreadBadgeStale) {
		return;
	}
	_unreadBadge = computeUnreadBadge();

	auto skip = base;
	if (!_unreadBadge.isEmpty()) {
		const auto st = Settings::Badge::Style();
		skip += 2 * st::mainMenuToggleSize
			+ Ui::CountUnreadBadgeSize(_unreadBadge, st).width();
	}
	_rightSkip = skip;
}

QString MainMenu::ToggleAccountsButton::computeUnreadBadge() const {
	const auto state = OtherAccountsUnreadStateCurrent(_current);
	return state.allMuted
		? QString()
		: (state.count > 0)
		? Lang::FormatCountToShort(state.count).string
		: QString();
}

MainMenu::ResetScaleButton::ResetScaleButton(QWidget *parent)
: AbstractButton(parent) {
	const auto margin = st::mainMenuCloudButton.height
		- st::mainMenuCloudSize;
	const auto textWidth = st::mainMenuResetScaleFont->width(kText);
	const auto innerWidth = st::mainMenuResetScaleLeft
		+ textWidth
		+ st::mainMenuResetScaleRight;
	const auto width = margin + innerWidth;
	resize(width, st::mainMenuCloudButton.height);
}

void MainMenu::ResetScaleButton::paintEvent(QPaintEvent *e) {
	Painter p(this);

	const auto innerHeight = st::mainMenuCloudSize;
	const auto radius = innerHeight / 2;
	const auto margin = st::mainMenuCloudButton.height
		- st::mainMenuCloudSize;
	const auto textWidth = st::mainMenuResetScaleFont->width(kText);
	const auto innerWidth = st::mainMenuResetScaleLeft
		+ textWidth
		+ st::mainMenuResetScaleRight;
	const auto left = margin / 2;
	const auto top = margin / 2;
	p.setPen(Qt::NoPen);
	p.setBrush(st::mainMenuCloudBg);
	p.drawRoundedRect(left, top, innerWidth, innerHeight, radius, radius);

	st::settingsIconInterfaceScale.paint(
		p,
		left + st::mainMenuResetScaleIconLeft,
		top + ((innerHeight - st::settingsIconInterfaceScale.height()) / 2),
		width(),
		st::mainMenuCloudFg->c);

	p.setFont(st::mainMenuResetScaleFont);
	p.setPen(st::mainMenuCloudFg);
	p.drawText(
		left + st::mainMenuResetScaleLeft,
		top + st::mainMenuResetScaleTop + st::mainMenuResetScaleFont->ascent,
		kText);
}

MainMenu::MainMenu(
	QWidget *parent,
	not_null<SessionController*> controller)
: LayerWidget(parent)
, _controller(controller)
, _userpicButton(
	this,
	_controller->session().user(),
	st::mainMenuUserpic)
, _toggleAccounts(this, &controller->session().account())
, _setEmojiStatus(this, SetStatusLabel(&controller->session()))
, _emojiStatusPanel(std::make_unique<Info::Profile::EmojiStatusPanel>())
, _badge(std::make_unique<Info::Profile::Badge>(
	this,
	st::settingsInfoPeerBadge,
	&controller->session(),
	Info::Profile::BadgeContentForPeer(controller->session().user()),
	_emojiStatusPanel.get(),
	[=] { return controller->isGifPausedAtLeastFor(GifPauseReason::Layer); },
	kPlayStatusLimit,
	Info::Profile::BadgeType::Premium))
, _exteraBadge(std::make_unique<Info::Profile::Badge>(
	this,
	st::infoPeerBadge,
	&controller->session(),
	ExteraBadgeTypeFromPeer(controller->session().user()),
	nullptr,
	[=] { return controller->isGifPausedAtLeastFor(GifPauseReason::Layer); },
	0,
	(Info::Profile::BadgeType::Extera
		| Info::Profile::BadgeType::ExteraSupporter
		| Info::Profile::BadgeType::ExteraCustom)))
, _scroll(this, st::defaultSolidScroll)
, _inner(_scroll->setOwnedWidget(
	object_ptr<Ui::VerticalLayout>(_scroll.data())))
, _topShadowSkip(_inner->add(
	object_ptr<Ui::FixedHeightWidget>(_inner.get(), st::lineWidth)))
, _accounts(_inner->add(object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
	_inner.get(),
	object_ptr<Ui::VerticalLayout>(_inner.get()))))
, _shadow(_inner->add(object_ptr<Ui::SlideWrap<Ui::PlainShadow>>(
	_inner.get(),
	object_ptr<Ui::PlainShadow>(_inner.get()))))
, _menu(_inner->add(
	object_ptr<Ui::VerticalLayout>(_inner.get()),
	{ 0, st::mainMenuSkip, 0, 0 }))
, _footer(_inner->add(object_ptr<Ui::RpWidget>(_inner.get())))
, _telegram(
	Ui::CreateChild<Ui::FlatLabel>(_footer.get(), st::mainMenuTelegramLabel))
, _version(AddVersionLabel(_footer)) {
	setAttribute(Qt::WA_OpaquePaintEvent);

	setupUserpicButton();
	setupAccountsToggle();
	setupSetEmojiStatus();
	setupAccounts();
	setupArchive();
	setupMenu();

	const auto shadow = Ui::CreateChild<Ui::PlainShadow>(this);
	widthValue(
	) | rpl::on_next([=](int width) {
		const auto line = st::lineWidth;
		shadow->setGeometry(0, st::mainMenuCoverHeight - line, width, line);
	}, shadow->lifetime());

	_nightThemeSwitch.setCallback([this] {
		Expects(_nightThemeToggle != nullptr);

		const auto nightMode = Window::Theme::IsNightMode();
		if (_nightThemeToggle->toggled() != nightMode) {
			Window::Theme::ToggleNightMode();
			Window::Theme::KeepApplied();
		}
	});

	_footer->heightValue(
	) | rpl::on_next([=] {
		_telegram->moveToLeft(st::mainMenuFooterLeft, _footer->height() - st::mainMenuTelegramBottom - _telegram->height());
		_version->moveToLeft(st::mainMenuFooterLeft, _footer->height() - st::mainMenuVersionBottom - _version->height());
	}, _footer->lifetime());

	rpl::combine(
		heightValue(),
		_inner->heightValue()
	) | rpl::on_next([=] {
		updateInnerControlsGeometry();
	}, _inner->lifetime());

	parentResized();

	_telegram->setMarkedText(tr::link(
		u"AyuGram Desktop"_q,
		u"https://ayugram.one"_q));
	_telegram->setLinksTrusted();
	// The canary version is too long for the "Version {version}" form.
	_version->setMarkedText(
		tr::link(
			Core::BuildIsCanary
				? currentVersionShortText()
				: tr::lng_settings_current_version(
					tr::now,
					lt_version,
					currentVersionShortText()),
			1) // Link 1.
		.append(QChar(' '))
		.append(QChar(8211))
		.append(QChar(' '))
		.append(tr::link(tr::lng_menu_about(tr::now), 2))); // Link 2.
	_version->setLink(
		1,
		std::make_shared<UrlClickHandler>(Core::App().changelogLink()));
	_version->setLink(
		2,
		std::make_shared<LambdaClickHandler>([=] {
			controller->show(Box(AboutBox, controller));
		}));

	rpl::combine(
		_toggleAccounts->rightSkipValue(),
		rpl::single(rpl::empty) | rpl::then(_badge->updated()),
		rpl::single(rpl::empty) | rpl::then(_exteraBadge->updated())
	) | rpl::on_next([=] {
		moveBadge();
	}, lifetime());
	_badge->setPremiumClickCallback([=] {
		chooseEmojiStatus();
	});
	{
		const auto user = controller->session().user();
		const auto isCustomBadge = isCustomBadgePeer(getBareID(user));
		const auto isExtera = isExteraPeer(getBareID(user));
		const auto isSupporter = isSupporterPeer(getBareID(user));
		if (isExtera || isSupporter || isCustomBadge) {
			_exteraBadge->setPremiumClickCallback(badgeClickHandler(user));
		}
	}

	_controller->session().downloaderTaskFinished(
	) | rpl::on_next([=] {
		update();
	}, lifetime());

	initResetScaleButton();

	if (CanCheckSpecialEvent() && CheckSpecialEvent()) {
		const auto snowLifetime = lifetime().make_state<rpl::lifetime>();
		const auto rebuild = [=] {
			const auto snowRaw = Ui::CreateChild<Ui::RpWidget>(this);
			const auto snow = snowLifetime->make_state<Ui::Snowflakes>(
				[=](const QRect &r) { snowRaw->update(r); });
			snow->setBrush(QColor(230, 230, 230));
			_showFinished.value(
			) | rpl::on_next([=](bool shown) {
				snow->setPaused(!shown);
			}, snowRaw->lifetime());
			snowRaw->paintRequest(
			) | rpl::on_next([=](const QRect &r) {
				auto p = Painter(snowRaw);
				p.fillRect(r, st::mainMenuBg);
				drawName(p);
				snow->paint(p, snowRaw->rect());
			}, snowRaw->lifetime());
			widthValue(
			) | rpl::on_next([=](int width) {
				snowRaw->setGeometry(0, 0, width, st::mainMenuCoverHeight);
			}, snowRaw->lifetime());
			snowRaw->show();
			snowRaw->lower();
			snowRaw->setAttribute(Qt::WA_TransparentForMouseEvents);
			snowLifetime->add([=] { base::unique_qptr{ snowRaw }; });
		};
		Window::Theme::IsNightModeValue(
		) | rpl::on_next([=](bool isNightMode) {
			snowLifetime->destroy();
			if (isNightMode) {
				rebuild();
			}
		}, lifetime());
	}

	setupSwipe();
}

MainMenu::~MainMenu() = default;

void MainMenu::moveBadge() {
	const auto badgeWidth = _badge->widget()
		? _badge->widget()->width()
		: 0;
	const auto exteraBadgeWidth = _exteraBadge->widget()
		? _exteraBadge->widget()->width()
		: 0;
	if (!badgeWidth && !exteraBadgeWidth) {
		return;
	}
	const auto nameGap = badgeWidth ? st::semiboldFont->spacew : 0;
	const auto exteraGap = exteraBadgeWidth
		? st::infoVerifiedCheckPosition.x()
		: 0;
	const auto reserved = nameGap
		+ badgeWidth
		+ exteraGap
		+ exteraBadgeWidth;
	const auto available = width()
		- st::mainMenuCoverNameLeft
		- _toggleAccounts->rightSkip()
		- reserved;
	const auto nameLeft = st::mainMenuCoverNameLeft;
	const auto nameEnd = nameLeft
		+ std::min(_name.maxWidth(), available);
	if (_badge->widget()) {
		_badge->move(
			nameEnd + nameGap,
			st::mainMenuCoverNameTop,
			st::mainMenuCoverNameTop + st::semiboldFont->height);
	}
	if (_exteraBadge->widget()) {
		_exteraBadge->move(
			nameEnd + nameGap + badgeWidth,
			st::mainMenuCoverNameTop,
			st::mainMenuCoverNameTop + st::semiboldFont->height);
	}
}

void MainMenu::setupArchive() {
	using namespace Settings;

	const auto controller = _controller;
	const auto folder = [=] {
		return controller->session().data().folderLoaded(Data::Folder::kId);
	};
	const auto showArchive = [=](Qt::KeyboardModifiers modifiers) {
		if (const auto f = folder()) {
			if (modifiers & Qt::ControlModifier) {
				controller->showInNewWindow(Window::SeparateId(
					Window::SeparateType::Archive,
					&controller->session()));
			} else {
				controller->openFolder(f);
			}
			controller->window().hideSettingsAndLayer();
			controller->removeLayerBlackout();
		}
	};
	const auto checkArchive = [=] {
		const auto f = folder();
		return f
			&& (!f->chatsList()->empty() || f->storiesCount() > 0)
			&& controller->session().settings().archiveInMainMenu();
	};

	const auto wrap = _menu->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			_menu,
			object_ptr<Ui::VerticalLayout>(_menu)));
	const auto inner = wrap->entity();
	wrap->toggle(checkArchive(), anim::type::instant);

	const auto button = AddButtonWithIcon(
		inner,
		tr::lng_archived_name(),
		st::mainMenuButton,
		{ &st::menuIconArchiveOpen });
	inner->add(
		object_ptr<Ui::PlainShadow>(inner),
		{ 0, st::mainMenuSkip, 0, st::mainMenuSkip });
	button->setAcceptBoth(true);
	button->clicks(
	) | rpl::on_next([=](Qt::MouseButton which) {
		if (which == Qt::LeftButton) {
			showArchive(button->clickModifiers());
			return;
		} else if (which != Qt::RightButton) {
			return;
		}
		_contextMenu = base::make_unique_q<Ui::PopupMenu>(
			this,
			st::popupMenuExpandedSeparator);
		Window::FillDialogsEntryMenu(
			_controller,
			Dialogs::EntryState{
				.key = folder(),
				.section = Dialogs::EntryState::Section::ContextMenu,
			},
			Ui::Menu::CreateAddActionCallback(_contextMenu));
		_contextMenu->popup(QCursor::pos());
	}, button->lifetime());

	const auto now = folder();
	auto folderValue = now
		? (rpl::single(now) | rpl::type_erased)
		: controller->session().data().chatsListChanges(
		) | rpl::filter([](Data::Folder *folder) {
			return folder && (folder->id() == Data::Folder::kId);
		}) | rpl::take(1);

	using namespace Settings;
	Badge::AddUnread(button, rpl::single(rpl::empty) | rpl::then(std::move(
		folderValue
	) | rpl::map([=](not_null<Data::Folder*> folder) {
		return folder->owner().chatsList(folder)->unreadStateChanges();
	}) | rpl::flatten_latest() | rpl::to_empty) | rpl::map([=] {
		const auto loaded = folder();
		const auto state = loaded
			? loaded->chatListBadgesState()
			: Dialogs::BadgesState();
		return Badge::UnreadBadge{ state.unreadCounter, true };
	}));

	rpl::merge(
		controller->session().data().chatsListChanges(
		) | rpl::filter([](Data::Folder *folder) {
			return folder && (folder->id() == Data::Folder::kId);
		}) | rpl::to_empty,
		controller->session().data().stories().sourcesChanged(
			Data::StorySourcesList::Hidden
		)
	) | rpl::on_next([=] {
		const auto isArchiveVisible = checkArchive();
		wrap->toggle(isArchiveVisible, anim::type::normal);
		if (!isArchiveVisible) {
			_contextMenu = nullptr;
		}
		update();
	}, lifetime());
}

void MainMenu::setupUserpicButton() {
	_userpicButton->setClickedCallback([=] { toggleAccounts(); });
	_userpicButton->show();
}

void MainMenu::toggleAccounts() {
	auto &settings = Core::App().settings();
	const auto shown = !settings.mainMenuAccountsShown();
	settings.setMainMenuAccountsShown(shown);
	Core::App().saveSettingsDelayed();
}

void MainMenu::setupAccounts() {
	const auto inner = _accounts->entity();

	inner->add(object_ptr<Ui::FixedHeightWidget>(inner, st::mainMenuSkip));
	auto events = Settings::SetupAccounts(inner, _controller);
	inner->add(object_ptr<Ui::FixedHeightWidget>(inner, st::mainMenuSkip));

	std::move(
		events.closeRequests
	) | rpl::on_next([=] {
		closeLayer();
	}, inner->lifetime());

	_accounts->toggleOn(Core::App().settings().mainMenuAccountsShownValue());
	_accounts->finishAnimating();

	_shadow->setDuration(0)->toggleOn(_accounts->shownValue());
}

void MainMenu::setupAccountsToggle() {
	_toggleAccounts->show();
	_toggleAccounts->setAcceptBoth();
	_toggleAccounts->addClickHandler([=](Qt::MouseButton button) {
		if (button == Qt::LeftButton) {
			toggleAccounts();
		}
	});
}

void MainMenu::setupSetEmojiStatus() {
	_setEmojiStatus->overrideLinkClickHandler([=] {
		_controller->showSettings(Settings::AyuMain::Id());
	});
}

void MainMenu::parentResized() {
	resize(st::mainMenuWidth, parentWidget()->height());
}

void MainMenu::showFinished() {
	_showFinished = true;

	_controller->checkHighlightControl(
		u"main-menu/emoji-status"_q,
		_setEmojiStatus,
		Settings::SubsectionTitleHighlight());
	_controller->checkHighlightControl(
		u"main-menu/night-mode"_q,
		_nightThemeToggle);
}

void MainMenu::setupMenu() {
	using namespace Settings;

	const auto &settings = AyuSettings::getInstance();

	const auto controller = _controller;
	const auto addAction = [&](
			rpl::producer<QString> text,
			IconDescriptor &&descriptor) {
		return AddButtonWithIcon(
			_menu,
			std::move(text),
			st::mainMenuButton,
			std::move(descriptor));
	};
	const auto addBadgedAction = [&](
			rpl::producer<QString> text,
			IconDescriptor &&descriptor,
			rpl::producer<bool> shown,
			QDate firstPublicReleaseDateWithBadge,
			int badgeExtraDays = 0) {
		const auto result = _menu->add(
			object_ptr<Ui::SlideWrap<Ui::SettingsButton>>(
				_menu,
				CreateButtonWithIcon(
					_menu,
					rpl::duplicate(text),
					st::mainMenuButton,
					std::move(descriptor))));
		Ui::NewBadge::AddAfterButtonText(
			result->entity(),
			std::move(text),
			st::mainMenuButton,
			firstPublicReleaseDateWithBadge,
			badgeExtraDays);
		result->toggleOn(std::move(shown));
		result->finishAnimating();
		return result->entity();
	};
	if (!_controller->session().supportMode()) {
		if (settings.showMyProfileInDrawer())
		_menu->add(
			CreateButtonWithIcon(
				_menu,
				tr::lng_menu_my_profile(),
				st::mainMenuButton,
				{ &st::menuIconProfile })
		)->setClickedCallback([=] {
			controller->showSection(
				Info::Stories::MakeMyProfile(controller->session().user()));
		});

		if (settings.showBotsInDrawer())
		SetupMenuBots(_menu, controller);

		if (settings.showMyProfileInDrawer() || settings.showBotsInDrawer())
		_menu->add(
			object_ptr<Ui::PlainShadow>(_menu),
			{ 0, st::mainMenuSkip, 0, st::mainMenuSkip });

		if (settings.showNewGroupInDrawer())
		AddMyChannelsBox(addAction(
			tr::lng_create_group_title(),
			{ &st::menuIconGroups }
		), controller, true)->addClickHandler([=](Qt::MouseButton which) {
			if (which == Qt::LeftButton) {
				controller->showNewGroup();
			}
		});

		if (settings.showNewChannelInDrawer())
		AddMyChannelsBox(addAction(
			tr::lng_create_channel_title(),
			{ &st::menuIconChannel }
		), controller, false)->addClickHandler([=](Qt::MouseButton which) {
			if (which == Qt::LeftButton) {
				controller->showNewChannel();
			}
		});

		if (settings.showContactsInDrawer())
		addAction(
			tr::lng_menu_contacts(),
			{ &st::menuIconUserShow }
		)->setClickedCallback([=] {
			controller->show(PrepareContactsBox(controller));
		});
		if (settings.showCallsInDrawer())
		addAction(
			tr::lng_menu_calls(),
			{ &st::menuIconPhone }
		)->setClickedCallback([=] {
			::Calls::ShowCallsBox(controller);
		});
		if (settings.showSavedMessagesInDrawer())
		addAction(
			tr::lng_saved_messages(),
			{ &st::menuIconSavedMessages }
		)->setClickedCallback([=] {
			controller->showPeerHistory(controller->session().user());
		});

		if (settings.showLReadToggleInDrawer()) {
			addAction(
				tr::ayu_LReadMessages(),
				{ &st::ayuLReadMenuIcon }
			)->setClickedCallback([=] {
				auto &ghost = AyuSettings::ghost(&controller->session());
				const auto prev = ghost.sendReadMessages();
				ghost.setSendReadMessages(false);

				const auto chats = controller->session().data().chatsList();
				MarkAsReadChatList(chats);

				ghost.setSendReadMessages(prev);
			});
		}

		if (settings.showSReadToggleInDrawer()) {
			const auto callback = [=](Fn<void()> &&close) {
				auto &ghost = AyuSettings::ghost(&controller->session());
				const auto prev = ghost.sendReadMessages();
				ghost.setSendReadMessages(true);

				auto chats = controller->session().data().chatsList();
				MarkAsReadChatList(chats);

				// slight delay for forums to send packets
				dispatchToMainThread(crl::guard(controller, [=] {
					AyuSettings::ghost(
						&controller->session()
					).setSendReadMessages(prev);
				}), 200);
				close();
			};

			addAction(
				tr::ayu_SReadMessages(),
				{ &st::ayuSReadMenuIcon }
			)->setClickedCallback([=] {
				controller->show(Ui::MakeConfirmBox({
					.text = tr::ayu_ReadConfirmationBoxQuestion(),
					.confirmed = callback,
					.confirmText = tr::ayu_ReadConfirmationBoxActionText(),
				}));
			});
		}

		const auto session = &controller->session();
		if (settings.showMoneyInDrawer())
		addBadgedAction(
			tr::lng_wallet_menu(),
			{ &st::walletMenuIcon },
			session->appConfig().value(
			) | rpl::map([=] {
				return session->appConfig().walletAvailable();
			}) | rpl::distinct_until_changed(),
			QDate(2026, 10, 9),
			14
		)->setClickedCallback([=] {
			controller->window().hideSettingsAndLayer();
			Wallet::ShowWallet(session);
		});
		if (settings.showNewsInDrawer())
		addBadgedAction(
			tr::lng_menu_news(),
			{ &st::menuIconNews },
			Api::NewsAvailableValue(session),
			QDate(2026, 12, 3)
		)->setClickedCallback([=] {
			controller->window().hideSettingsAndLayer();
			controller->openNews();
			controller->removeLayerBlackout();
		});
	} else {
		addAction(
			tr::lng_profile_add_contact(),
			{ &st::menuIconProfile }
		)->setClickedCallback([=] {
			controller->showAddContact();
		});
		addAction(
			rpl::single(u"Fix chats order"_q),
			{ &st::menuIconPin }
		)->toggleOn(rpl::single(
			_controller->session().settings().supportFixChatsOrder()
		))->toggledChanges(
		) | rpl::on_next([=](bool fix) {
			_controller->session().settings().setSupportFixChatsOrder(fix);
			_controller->session().saveSettings();
		}, _menu->lifetime());
		addAction(
			rpl::single(u"Reload templates"_q),
			{ &st::menuIconRestore }
		)->setClickedCallback([=] {
			_controller->session().supportTemplates().reload();
		});
	}
	addAction(
		tr::lng_menu_settings(),
		{ &st::menuIconSettings }
	)->setClickedCallback([=] {
		controller->showSettings();
	});

	if (settings.showNightModeToggleInDrawer()) {

	_nightThemeToggle = addAction(
		tr::lng_menu_night_mode(),
		{ &st::menuIconNightMode }
	)->toggleOn(_nightThemeSwitches.events_starting_with(
		Window::Theme::IsNightMode()
	));
	_nightThemeToggle->toggledChanges(
	) | rpl::filter([=](bool night) {
		return (night != Window::Theme::IsNightMode());
	}) | rpl::on_next([=](bool night) {
		if (Window::Theme::Background()->editingTheme()) {
			_nightThemeSwitches.fire(!night);
			controller->show(Ui::MakeInformBox(
				tr::lng_theme_editor_cant_change_theme()));
			return;
		}
		const auto weak = base::make_weak(this);
		const auto toggle = [=] {
			if (!weak) {
				Window::Theme::ToggleNightMode();
				Window::Theme::KeepApplied();
			} else {
				_nightThemeSwitch.callOnce(st::mainMenu.itemToggle.duration);
			}
		};
		Window::Theme::ToggleNightModeWithConfirmation(
			&_controller->window(),
			toggle);
	}, _nightThemeToggle->lifetime());

	Core::App().settings().systemDarkModeValue(
	) | rpl::on_next([=](std::optional<bool> darkMode) {
		const auto darkModeEnabled
			= Core::App().settings().systemDarkModeEnabled();
		if (darkModeEnabled && darkMode.has_value()) {
			_nightThemeSwitches.fire_copy(*darkMode);
		}
	}, _nightThemeToggle->lifetime());

	}

	if (settings.showGhostToggleInDrawer()) {
		const auto session = &controller->session();
		auto ghostActiveChanges = settings.useGlobalGhostModeValue(
		) | rpl::map([=](bool) {
			return AyuSettings::ghost(session).ghostModeActiveValue();
		}) | rpl::flatten_latest();

		const auto ghostModeToggle = addAction(
			tr::ayu_GhostModeToggle(),
			{ &st::ayuGhostIcon }
		)->toggleOn(std::move(ghostActiveChanges));

		ghostModeToggle->toggledChanges(
		) | rpl::on_next([=](bool ghostMode) {
			AyuSettings::ghost(session).setGhostModeEnabled(ghostMode);
		}, ghostModeToggle->lifetime());
	}

	if (settings.showStreamerToggleInDrawer()) {
		const auto streamerModeToggle = addAction(
			tr::ayu_StreamerModeToggle(),
			{ &st::ayuStreamerModeMenuIcon }
		)->toggleOn(settings.streamerModeValue());

		streamerModeToggle->toggledChanges(
		) | rpl::on_next([=](bool enabled) {
			AyuSettings::getInstance().setStreamerMode(enabled);
		}, streamerModeToggle->lifetime());
	}

	// AyuGram Unified Suite — organized titled section with live status badges
	{
		const auto session = &controller->session();
		const auto uid = session->userId().bare;

		_menu->add(
			object_ptr<Ui::PlainShadow>(_menu),
			{ 0, st::mainMenuSkip, 0, st::mainMenuSkip });

		_menu->add(
			object_ptr<Ui::FlatLabel>(
				_menu,
				Ayu::UnifiedI18n::Tr(u"Unified Suite"_q, u"حزمة Unified Suite"_q),
				st::defaultSubsectionTitle),
			{ st::mainMenuCoverNameLeft, 4, 16, 4 });

		// Live Account Health badge: unified 4-state semantic summary across logged-in accounts
		const auto computeHealthBadge = []() -> QString {
			if (!Core::IsAppLaunched() || !Core::App().domain().started()) {
				return QString();
			}
			auto total = 0;
			auto clean = 0;
			auto underReview = 0;
			auto limited = 0;
			auto &checker = Ayu::AccountHealth::SpamBotChecker::Instance();
			using SBS = Ayu::AccountHealth::SemanticBadgeState;
			for (const auto &acc : Core::App().domain().orderedAccounts()) {
				const auto s = acc->maybeSession();
				if (!s) continue;
				++total;
				const auto badge = checker.semanticBadgeFor(s->userId().bare);
				if (badge.state == SBS::Clean) {
					++clean;
				} else if (badge.state == SBS::UnderReview) {
					++underReview;
				} else if (badge.state == SBS::TempLimited || badge.state == SBS::Restricted) {
					++limited;
				}
			}
			if (total <= 0) return QString();
			if (limited > 0) {
				return u"%1 !"_q.arg(limited);
			}
			if (underReview > 0) {
				return u"%1 ⏳"_q.arg(underReview);
			}
			if (clean > 0) {
				return u"%1/%2 ✓"_q.arg(clean).arg(total);
			}
			return QString();
		};
		auto healthBadge = rpl::merge(
			rpl::single(rpl::empty),
			Ayu::AccountHealth::SpamBotChecker::Instance().changes(),
			Ayu::AccountHealth::SpamBotAppealManager::Instance().changes(),
			Ayu::AccountHealth::ProtectionManager::Instance().changes(),
			Ayu::UnifiedSettings::Store::Instance().changes(),
			Core::App().domain().accountsChanges()
		) | rpl::map(computeHealthBadge) | rpl::distinct_until_changed();

		AddButtonWithLabel(
			_menu,
			rpl::single(Ayu::UnifiedI18n::Tr(u"Account Health"_q, u"صحة الحسابات"_q)),
			std::move(healthBadge),
			st::mainMenuButton,
			{ &st::menuIconSettings }
		)->setClickedCallback([=] {
			Ayu::PowerTools::ShowAccountHealthBox(controller);
		});

		// Live Bulk DM Tracker badge (active progress or paused state)
		auto bulkBadge = Ayu::BulkSend::Manager::Instance().statusValue(
		) | rpl::map([](const Ayu::BulkSend::StatusSnapshot &s) -> QString {
			if (s.total > 0 && (s.state == Ayu::BulkSend::JobState::Running
				|| s.state == Ayu::BulkSend::JobState::FloodWait)) {
				return u"%1/%2"_q.arg(s.sent).arg(s.total);
			}
			if (s.total > 0 && s.state == Ayu::BulkSend::JobState::Paused) {
				return u"⏸ %1/%2"_q.arg(s.sent).arg(s.total);
			}
			return QString();
		}) | rpl::distinct_until_changed();

		AddButtonWithLabel(
			_menu,
			rpl::single(Ayu::UnifiedI18n::Tr(u"Bulk DM Tracker"_q, u"متتبّع الإرسال الجماعي"_q)),
			std::move(bulkBadge),
			st::mainMenuButton,
			{ &st::menuIconAddToFolder }
		)->setClickedCallback([=] {
			Ayu::BulkSend::ShowBulkSendProgressBox(controller);
		});

		addAction(
			rpl::single(Ayu::UnifiedI18n::Tr(
				u"Search+ (Multi-Query & ID)"_q,
				u"البحث المتقدم (Search+)"_q)),
			{ &st::menuIconSearch }
		)->setClickedCallback([=] {
			Ayu::Intelligence::ShowSearchPlusBox(controller, nullptr);
		});

		// Live Contacts Activity Log badge (today's event count — zero main-thread DB query!)
		auto activityBadge = Ayu::ActivityLog::ContactsActivityTracker::Instance()
			.todayEventsCountValue()
		| rpl::map([](int count) -> QString {
			return (count > 0)
				? Lang::FormatCountToShort(count).string
				: QString();
		}) | rpl::distinct_until_changed();

		AddButtonWithLabel(
			_menu,
			rpl::single(Ayu::UnifiedI18n::Tr(
				u"Contacts Activity Log"_q,
				u"سجل نشاط جهات الاتصال"_q)),
			std::move(activityBadge),
			st::mainMenuButton,
			{ &st::menuIconStats }
		)->setClickedCallback([=] {
			Ayu::ActivityLog::ShowActivityTimelineBox(controller, 0);
		});

		addAction(
			rpl::single(Ayu::UnifiedI18n::Tr(u"Quick Replies"_q, u"الردود السريعة"_q)),
			{ &st::menuIconEdit }
		)->setClickedCallback([=] {
			Ayu::PowerTools::ShowQuickRepliesBox(controller);
		});

		const auto stayOnlineToggle = addAction(
			rpl::single(Ayu::UnifiedI18n::Tr(u"Stay Online"_q, u"البقاء متصلاً"_q)),
			{ &st::menuIconProfile }
		)->toggleOn(AyuSettings::stayOnline(session).enabledValue());

		stayOnlineToggle->toggledChanges(
		) | rpl::filter([=](bool enabled) {
			return enabled != AyuSettings::stayOnline(uid).enabled();
		}) | rpl::on_next([=](bool enabled) {
			AyuSettings::setStayOnlineEnabled(uid, enabled);
		}, stayOnlineToggle->lifetime());

		auto blurLabel = rpl::single(rpl::empty) | rpl::then(
			Ayu::PrivacyAutomation::Controller::Instance().changes()
		) | rpl::map([] {
			const auto snap = Ayu::PrivacyAutomation::Controller::Instance().blurSnapshot();
			if (snap.bossKeyBlurLock) {
				return Ayu::UnifiedI18n::Tr(
					u"Blur Notifications (Boss Key)"_q,
					u"تضبيب الإشعارات (طوارئ)"_q);
			}
			if (snap.autoBlurScreenShare || snap.autoBlurIdle) {
				return Ayu::UnifiedI18n::Tr(
					u"Blur Notifications (Auto)"_q,
					u"تضبيب الإشعارات (تلقائي)"_q);
			}
			if (snap.streamerModeBlur) {
				return Ayu::UnifiedI18n::Tr(
					u"Blur Notifications (Streamer)"_q,
					u"تضبيب الإشعارات (بث)"_q);
			}
			return Ayu::UnifiedI18n::Tr(
				u"Blur Notifications"_q,
				u"تضبيب الإشعارات"_q);
		});

		const auto blurResync = _menu->lifetime().make_state<rpl::event_stream<bool>>();
		const auto blurToggle = addAction(
			std::move(blurLabel),
			{ &st::menuIconNotifications }
		)->toggleOn(rpl::merge(
			Ayu::PrivacyAutomation::Controller::Instance().effectiveBlurValue(),
			blurResync->events()));

		blurToggle->toggledChanges(
		) | rpl::on_next([=](bool enabled) {
			auto &privacy = Ayu::PrivacyAutomation::Controller::Instance();
			const auto snap = privacy.blurSnapshot();
			if (!enabled && (snap.autoBlurScreenShare || snap.autoBlurIdle)) {
				privacy.setManualBlur(false);
				blurResync->fire_copy(true);
				const auto src = QString::fromStdString(snap.autoReasonLabel);
				controller->showToast(Ayu::UnifiedI18n::Tr(
					u"Auto-Blur is active (%1) — disable Auto-Blur in Unified Tools Settings > Protection to turn off now."_q,
					u"التعتيم التلقائي نشط (%1) — أوقفه من إعدادات حزمة Unified > الحماية لتعطيله الآن."_q).arg(src));
				return;
			}
			if (!enabled && snap.streamerModeBlur) {
				privacy.setManualBlur(false);
				blurResync->fire_copy(true);
				controller->showToast(Ayu::UnifiedI18n::Tr(
					u"Streamer Mode blur is active — disable Streamer Mode or its blur option to turn off."_q,
					u"التضبيب مفعّل تلقائياً بسبب وضع البث — أوقف وضع البث لتعطيله."_q));
				return;
			}
			if (enabled != snap.effectiveBlur || (!enabled && snap.bossKeyBlurLock)) {
				privacy.setManualBlur(enabled);
			}
		}, blurToggle->lifetime());

		addAction(
			rpl::single(Ayu::UnifiedI18n::Tr(
				u"Unified Tools Settings"_q,
				u"إعدادات حزمة Unified"_q)),
			{ &st::menuIconManage }
		)->setClickedCallback([=] {
			Ayu::ActivityLog::ShowUnifiedToolsSettingsBox(controller);
		});
	}
}

void MainMenu::resizeEvent(QResizeEvent *e) {
	_inner->resizeToWidth(width());
	updateControlsGeometry();
}

void MainMenu::updateControlsGeometry() {
	_userpicButton->moveToLeft(
		st::mainMenuUserpicLeft,
		st::mainMenuUserpicTop);
	if (_resetScaleButton) {
		_resetScaleButton->moveToRight(0, 0);
	}
	_setEmojiStatus->moveToLeft(
		st::mainMenuCoverStatusLeft,
		st::mainMenuCoverStatusTop,
		width());
	_toggleAccounts->setGeometry(
		0,
		st::mainMenuCoverNameTop,
		width(),
		st::mainMenuCoverHeight - st::mainMenuCoverNameTop);
	// Allow cover shadow over the scrolled content.
	const auto top = st::mainMenuCoverHeight - st::lineWidth;
	_scroll->setGeometry(0, top, width(), height() - top);
	updateInnerControlsGeometry();
}

void MainMenu::updateInnerControlsGeometry() {
	const auto contentHeight = _accounts->height()
		+ _shadow->height()
		+ st::mainMenuSkip
		+ _menu->height();
	const auto available = height() - st::mainMenuCoverHeight - contentHeight;
	const auto footerHeight = std::max(
		available,
		st::mainMenuFooterHeightMin);
	if (_footer->height() != footerHeight) {
		_footer->resize(_footer->width(), footerHeight);
	}
}

void MainMenu::chooseEmojiStatus() {
	if (_controller->showFrozenError()) {
		return;
	} else if (const auto widget = _badge->widget()) {
		setupEmojiStatusDismiss();
		_emojiStatusPanel->show(_controller, widget, _badge->sizeTag());
	} else {
		ShowPremiumPreviewBox(_controller, PremiumFeature::EmojiStatus);
	}
}

void MainMenu::setupEmojiStatusDismiss() {
	if (_emojiStatusDismissSetup) {
		return;
	}
	_emojiStatusDismissSetup = true;

	base::install_event_filter(this, parentWidget(), [=](
			not_null<QEvent*> e) {
		if (e->type() != QEvent::MouseButtonPress
			|| !_emojiStatusPanel->shown()) {
			return base::EventFilterResult::Continue;
		}
		_emojiStatusPanel->hideAnimated();
		return base::EventFilterResult::Cancel;
	});
}

bool MainMenu::eventHook(QEvent *event) {
	const auto type = event->type();
	if (type == QEvent::TouchBegin
		|| type == QEvent::TouchUpdate
		|| type == QEvent::TouchEnd
		|| type == QEvent::TouchCancel) {
		QGuiApplication::sendEvent(_inner, event);
	}
	return RpWidget::eventHook(event);
}

void MainMenu::hideEvent(QHideEvent *e) {
	_emojiStatusPanel->hideFast();
}

void MainMenu::paintEvent(QPaintEvent *e) {
	auto p = Painter(this);
	const auto clip = e->rect();
	const auto cover = QRect(0, 0, width(), st::mainMenuCoverHeight);

	p.fillRect(clip, st::mainMenuBg);
	if (cover.intersects(clip)) {
		drawName(p);
	}
}

void MainMenu::drawName(Painter &p) {
	const auto widthText = width()
		- st::mainMenuCoverNameLeft
		- _toggleAccounts->rightSkip();

	const auto user = _controller->session().user();
	if (_nameVersion < user->nameVersion()) {
		_nameVersion = user->nameVersion();
		_name.setText(
			st::semiboldTextStyle,
			user->name(),
			Ui::NameTextOptions());
		moveBadge();
	}
	p.setFont(st::semiboldFont);
	p.setPen(st::windowBoldFg);
	const auto badgeWidth = _badge->widget()
		? _badge->widget()->width()
		: 0;
	const auto exteraBadgeWidth = _exteraBadge->widget()
		? _exteraBadge->widget()->width()
		: 0;
	const auto nameGap = badgeWidth ? st::semiboldFont->spacew : 0;
	const auto exteraGap = exteraBadgeWidth
		? st::infoVerifiedCheckPosition.x()
		: 0;
	const auto reserved = nameGap
		+ badgeWidth
		+ exteraGap
		+ exteraBadgeWidth;
	_name.drawLeftElided(
		p,
		st::mainMenuCoverNameLeft,
		st::mainMenuCoverNameTop,
		widthText - reserved,
		width());
}

void MainMenu::initResetScaleButton() {
	_controller->widget()->screenValue(
	) | rpl::map([](not_null<QScreen*> screen) {
		return rpl::single(
			screen->availableGeometry()
		) | rpl::then(
			base::qt_signal_producer(
				screen.get(),
				&QScreen::availableGeometryChanged
			)
		);
	}) | rpl::flatten_latest(
	) | rpl::map([](QRect available) {
		return (available.width() >= st::windowMinWidth)
			&& (available.height() >= st::windowMinHeight);
	}) | rpl::distinct_until_changed(
	) | rpl::on_next([=](bool good) {
		if (good) {
			_resetScaleButton.destroy();
		} else {
			_resetScaleButton.create(this);
			_resetScaleButton->addClickHandler([] {
				cSetConfigScale(style::kScaleDefault);
				Local::writeSettings();
				Core::Restart();
			});
			_resetScaleButton->show();
			updateControlsGeometry();
		}
	}, lifetime());
}

OthersUnreadState OtherAccountsUnreadStateCurrent(
		not_null<Main::Account*> current) {
	const auto &domain = Core::App().domain();
	auto counter = 0;
	auto allMuted = true;
	for (const auto &[index, account] : domain.accounts()) {
		if (account.get() == current) {
			continue;
		} else if (const auto session = account->maybeSession()) {
			counter += session->data().unreadWithMentionsBadge();
			if (!session->data().unreadWithMentionsBadgeMuted()) {
				allMuted = false;
			}
		}
	}
	return {
		.count = counter,
		.allMuted = allMuted,
	};
}

rpl::producer<OthersUnreadState> OtherAccountsUnreadState(
		not_null<Main::Account*> current) {
	return rpl::single(rpl::empty) | rpl::then(
		Core::App().unreadBadgeChanges()
	) | rpl::map([=] {
		return OtherAccountsUnreadStateCurrent(current);
	});
}

base::EventFilterResult MainMenu::redirectToInnerChecked(not_null<QEvent*> e) {
	if (_insideEventRedirect) {
		return base::EventFilterResult::Continue;
	}
	const auto weak = base::make_weak(this);
	_insideEventRedirect = true;
	QGuiApplication::sendEvent(_inner, e);
	if (weak) {
		_insideEventRedirect = false;
	}
	return base::EventFilterResult::Cancel;
}

void MainMenu::setupSwipe() {
	const auto outer = _controller->widget()->body();
	base::install_event_filter(this, outer, [=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (type == QEvent::TouchBegin
			|| type == QEvent::TouchUpdate
			|| type == QEvent::TouchEnd
			|| type == QEvent::TouchCancel) {
			return redirectToInnerChecked(e);
		} else if (type == QEvent::Wheel) {
			const auto w = static_cast<QWheelEvent*>(e.get());
			const auto d = Ui::ScrollDeltaF(w);
			if (std::abs(d.x()) > std::abs(d.y())) {
				return redirectToInnerChecked(e);
			}
		}
		return base::EventFilterResult::Continue;
	});
	const auto handles = outer->testAttribute(Qt::WA_AcceptTouchEvents);
	if (!handles) {
		outer->setAttribute(Qt::WA_AcceptTouchEvents);
		lifetime().add([=] {
			outer->setAttribute(Qt::WA_AcceptTouchEvents, false);
		});
	}

	auto update = [=](Ui::Controls::SwipeContextData data) {
		if (data.translation < 0) {
			if (!_swipeBackData.callback) {
				_swipeBackData = Ui::Controls::SetupSwipeBack(
					this,
					[=]() -> std::pair<QColor, QColor> {
						return {
							st::historyForwardChooseBg->c,
							st::historyForwardChooseFg->c,
						};
					});
			}
			_swipeBackData.callback(data);
			return;
		} else if (_swipeBackData.lifetime) {
			_swipeBackData = {};
		}
	};

	auto init = [=](Ui::Controls::SwipeHandlerInitData data) {
		if (data.direction != Qt::LeftToRight) {
			return Ui::Controls::SwipeHandlerFinishData();
		}
		if (_emojiStatusPanel && _emojiStatusPanel->hasFocus()) {
			return Ui::Controls::SwipeHandlerFinishData();
		}
		return Ui::Controls::DefaultSwipeBackHandlerFinishData([=] {
			closeLayer();
		});
	};

	Ui::Controls::SetupSwipeHandler({
		.widget = _inner,
		.scroll = _scroll.data(),
		.update = std::move(update),
		.init = std::move(init),
	});
}

} // namespace Window

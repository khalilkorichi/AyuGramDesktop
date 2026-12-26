// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base/object_ptr.h"
#include "base/timer.h"
#include "window/section_memento.h"
#include "window/section_widget.h"

namespace Ui {
class CrossButton;
class IconButton;
class InputField;
class ScrollArea;
class RoundButton;
} // namespace Ui

namespace Ayu::UnifiedHub {

class SectionMemento final : public Window::SectionMemento {
public:
	object_ptr<Window::SectionWidget> createWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		Window::Column column,
		const QRect &geometry) override;

};

class SectionWidget final : public Window::SectionWidget {
public:
	SectionWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller);
	~SectionWidget();

	bool showInternal(
		not_null<Window::SectionMemento*> memento,
		const Window::SectionShow &params) override;
	bool showBackInternal() override;
	QPixmap grabForShowAnimation(
		const Window::SectionSlideParams &params) override;
	void checkActivation() override;

	bool floatPlayerHandleWheelEvent(QEvent *e) override;
	QRect floatPlayerAvailableRect() override;

protected:
	void resizeEvent(QResizeEvent *e) override;
	void paintEvent(QPaintEvent *e) override;
	void doSetInnerFocus() override;

private:
	class TopBar;
	class AccountFilterBar;
	class ListWidget;

	void updateControlsGeometry();
	void updateSubtitle();
	void refreshAll();
	void onOnlineStatusDebounced();
	void saveUiState() const;

	const object_ptr<TopBar> _topBar;
	const object_ptr<Ui::InputField> _search;
	const object_ptr<Ui::CrossButton> _searchClear;
	const object_ptr<AccountFilterBar> _accountFilter;
	const object_ptr<Ui::ScrollArea> _scroll;
	not_null<ListWidget*> _list;
	base::Timer _ringRepaintTimer;
	base::Timer _onlineDebounceTimer;
	bool _restoringState = false;

};

} // namespace Ayu::UnifiedHub

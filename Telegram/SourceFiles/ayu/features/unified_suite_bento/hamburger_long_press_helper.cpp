// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/unified_suite_bento/hamburger_long_press_helper.h"

#include "ayu/features/unified_suite_bento/hamburger_long_press_core.h"
#include "ayu/features/unified_suite_bento/unified_suite_bento_box.h"
#include "base/timer.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/widgets/buttons.h"
#include "window/window_session_controller.h"

#include "styles/style_window.h"

#include <QtCore/QEvent>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtGui/QMouseEvent>
#include <QtGui/QPen>
#include <algorithm>
#include <cmath>

namespace Ayu::UnifiedSuiteBento {
namespace {

constexpr auto kTickIntervalMs = crl::time(16);

class RingOverlay final : public Ui::RpWidget {
public:
	explicit RingOverlay(QWidget *parent)
	: RpWidget(parent) {
		setAttribute(Qt::WA_TransparentForMouseEvents);
		setAttribute(Qt::WA_NoSystemBackground);
		setGeometry(parent->rect());
		hide();
	}

	void setProgress(bool visible, double progress) {
		const auto clamped = std::clamp(progress, 0.0, 1.0);
		if (_visible == visible && std::abs(_progress - clamped) < 0.002) {
			return;
		}
		_visible = visible;
		_progress = clamped;
		if (_visible) {
			setGeometry(parentWidget() ? parentWidget()->rect() : rect());
			raise();
			show();
			update();
		} else {
			hide();
		}
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		if (!_visible || width() <= 8 || height() <= 8) {
			return;
		}
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);

		const auto side = std::min(width(), height());
		const auto diameter = std::clamp(side - 8, 22, 38);
		const auto cx = width() / 2.0;
		const auto cy = height() / 2.0;
		const auto ringRect = QRectF(
			cx - diameter / 2.0,
			cy - diameter / 2.0,
			diameter,
			diameter);

		// Subtle track ring
		const auto purple = QColor(0x8B, 0x5C, 0xF6);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(QColor(purple.red(), purple.green(), purple.blue(), 52), 2.4));
		p.drawEllipse(ringRect);

		// Smooth clockwise progress arc starting at 12 o'clock (90 * 16)
		const auto spanAngle = -int(std::lround(_progress * 360.0 * 16.0));
		if (spanAngle != 0) {
			p.setPen(QPen(purple, 2.6, Qt::SolidLine, Qt::RoundCap));
			p.drawArc(ringRect, 90 * 16, spanAngle);
		}
	}

private:
	bool _visible = false;
	double _progress = 0.0;

};

class HamburgerLongPressFilter final : public QObject {
public:
	HamburgerLongPressFilter(
		not_null<Ui::AbstractButton*> button,
		not_null<Window::SessionController*> controller)
	: QObject(button)
	, _button(button)
	, _controller(controller)
	, _overlay(Ui::CreateChild<RingOverlay>(button.get()))
	, _timer([=] { onTick(); }) {
		button->installEventFilter(this);
	}

	~HamburgerLongPressFilter() override {
		_timer.cancel();
	}

protected:
	bool eventFilter(QObject *watched, QEvent *event) override {
		if (watched != _button.data()) {
			return QObject::eventFilter(watched, event);
		}
		switch (event->type()) {
		case QEvent::Resize: {
			if (_overlay && _button) {
				_overlay->setGeometry(_button->rect());
			}
		} break;

		case QEvent::MouseButtonPress: {
			const auto me = static_cast<QMouseEvent*>(event);
			if (me->button() == Qt::LeftButton) {
				_core.onPress(static_cast<int64_t>(crl::now()));
				_timer.callEach(kTickIntervalMs);
			}
		} break;

		case QEvent::MouseMove: {
			if (_core.isPressed() && !_core.shouldSuppressRelease() && _button) {
				const auto me = static_cast<QMouseEvent*>(event);
				const auto allowed = _button->rect().adjusted(-8, -8, 8, 8);
				if (!allowed.contains(me->pos())) {
					cancelGesture();
				}
			}
		} break;

		case QEvent::MouseButtonRelease: {
			const auto me = static_cast<QMouseEvent*>(event);
			if (me->button() == Qt::LeftButton) {
				_timer.cancel();
				if (_overlay) {
					_overlay->setProgress(false, 0.0);
				}
				if (_core.onRelease()) {
					if (_button) {
						_button->clearState();
					}
					event->accept();
					return true;
				}
			}
		} break;

		case QEvent::Leave:
		case QEvent::Hide:
		case QEvent::FocusOut:
		case QEvent::WindowDeactivate: {
			if (_core.isPressed() && !_core.shouldSuppressRelease()) {
				cancelGesture();
			}
		} break;

		default:
			break;
		}
		return QObject::eventFilter(watched, event);
	}

private:
	void cancelGesture() {
		_timer.cancel();
		_core.onCancel();
		if (_overlay) {
			_overlay->setProgress(false, 0.0);
		}
	}

	void onTick() {
		if (!_button || !_controller) {
			cancelGesture();
			return;
		}
		const auto nowMs = static_cast<int64_t>(crl::now());
		const auto action = _core.onTick(nowMs);
		if (action == LongPressAction::OpenBento) {
			_timer.cancel();
			if (_overlay) {
				_overlay->setProgress(false, 0.0);
			}
			_button->clearState();
			const auto weakCtrl = _controller;
			crl::on_main(weakCtrl.get(), [weakCtrl] {
				if (const auto ctrl = weakCtrl.get()) {
					ShowUnifiedSuiteBentoBox(ctrl);
				}
			});
			return;
		}
		const auto snap = _core.snapshot(nowMs);
		if (_overlay) {
			_overlay->setProgress(snap.ringVisible, snap.progress);
		}
	}

	QPointer<Ui::AbstractButton> _button;
	base::weak_ptr<Window::SessionController> _controller;
	QPointer<RingOverlay> _overlay;
	base::Timer _timer;
	HamburgerLongPressCore _core;

};

} // namespace

void AttachHamburgerLongPress(
		not_null<Ui::AbstractButton*> button,
		not_null<Window::SessionController*> controller) {
	// Owned by button via QObject parent; automatically cleaned up on destroy.
	new HamburgerLongPressFilter(button, controller);
}

} // namespace Ayu::UnifiedSuiteBento

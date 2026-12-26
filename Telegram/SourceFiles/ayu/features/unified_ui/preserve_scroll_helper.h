// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ui/layers/generic_box.h"
#include "ui/wrap/vertical_layout.h"

#include <QtCore/QPointer>
#include <algorithm>
#include <crl/crl_on_main.h>

namespace Ayu::UnifiedUi {

// Computes the valid maximum scrollTop for a GenericBox's scrollable content.
[[nodiscard]] inline int MaxScrollTopForBox(not_null<Ui::GenericBox*> box) {
	const auto contentH = box->verticalLayout()->height();
	const auto viewH = std::max(0, box->scrollHeight());
	return std::max(0, contentH - viewH);
}

// Restores a previously captured scrollTop on a GenericBox safely after Qt layout settles.
// Guards against box destruction via QPointer and clamps cleanly into [0, maxScrollTop].
inline void RestoreBoxScroll(
		QPointer<Ui::GenericBox> weakBox,
		int savedY) {
	if (!weakBox || savedY <= 0) {
		return;
	}
	const auto apply = [weakBox, savedY] {
		if (!weakBox) {
			return;
		}
		const auto maxY = MaxScrollTopForBox(weakBox.data());
		const auto clamped = std::clamp(savedY, 0, maxY);
		if (weakBox->scrollTop() != clamped) {
			weakBox->scrollToY(clamped);
		}
	};
	apply();
	crl::on_main(weakBox.data(), apply);
}

// Unified helper to execute a layout mutation on any Ui::GenericBox without losing scrollTop.
// Eliminates the scrollTop -> 0 jump caused by VerticalLayout::clear() + rebuild.
inline void PreserveBoxScroll(
		not_null<Ui::GenericBox*> box,
		Fn<void()> mutateLayout) {
	const auto savedY = std::max(0, box->scrollTop());
	const auto weakBox = QPointer<Ui::GenericBox>(box.get());
	if (mutateLayout) {
		mutateLayout();
	}
	RestoreBoxScroll(weakBox, savedY);
}

} // namespace Ayu::UnifiedUi

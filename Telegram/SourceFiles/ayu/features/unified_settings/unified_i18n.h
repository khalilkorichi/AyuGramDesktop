// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "lang/lang_instance.h"

#include <QtCore/QString>

namespace Ayu::UnifiedI18n {

[[nodiscard]] inline QString ActiveLang() {
	const auto id = Lang::GetInstance().id().toLower();
	return !id.isEmpty() ? id : Lang::GetInstance().baseId().toLower();
}

[[nodiscard]] inline bool IsArabic() {
	return ActiveLang().startsWith(u"ar"_q);
}

[[nodiscard]] inline bool IsRussian() {
	const auto l = ActiveLang();
	return l.startsWith(u"ru"_q) || l.startsWith(u"uk"_q) || l.startsWith(u"be"_q);
}

[[nodiscard]] inline QString Tr(
		const QString &en,
		const QString &ar,
		const QString &ru = QString()) {
	if (IsArabic() && !ar.isEmpty()) {
		return ar;
	}
	if (IsRussian() && !ru.isEmpty()) {
		return ru;
	}
	return en;
}

} // namespace Ayu::UnifiedI18n

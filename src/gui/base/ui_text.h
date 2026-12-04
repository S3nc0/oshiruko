// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef MOZC_GUI_BASE_UI_TEXT_H_
#define MOZC_GUI_BASE_UI_TEXT_H_

#include <QString>
#include <QStringList>

namespace mozc::gui {

// True when the windows show Japanese. Follows the same rule as the
// translators (QTranslator::load with QLocale()): the first preferred UI
// language that has a translation wins, and only English and Japanese have
// one. Anything else shows English.
bool IsJapaneseUi();

// Same rule for a given list of preferred UI languages ("ja-JP", "en", ...).
bool IsJapaneseUiForLanguages(const QStringList& ui_languages);

// Returns |english| or |japanese| (both UTF-8) for the current UI language.
// For text that is not in a .qtts file.
QString UiText(const char* english, const char* japanese);

}  // namespace mozc::gui

#endif  // MOZC_GUI_BASE_UI_TEXT_H_

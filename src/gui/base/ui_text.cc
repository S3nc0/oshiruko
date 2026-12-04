// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

#include "gui/base/ui_text.h"

#include <QLocale>
#include <QString>
#include <QStringList>

namespace mozc::gui {

bool IsJapaneseUiForLanguages(const QStringList& ui_languages) {
  for (const QString& language : ui_languages) {
    if (language.startsWith(QLatin1String("ja"), Qt::CaseInsensitive)) {
      return true;
    }
    if (language.startsWith(QLatin1String("en"), Qt::CaseInsensitive)) {
      return false;
    }
  }
  return false;
}

bool IsJapaneseUi() { return IsJapaneseUiForLanguages(QLocale().uiLanguages()); }

QString UiText(const char* english, const char* japanese) {
  return QString::fromUtf8(IsJapaneseUi() ? japanese : english);
}

}  // namespace mozc::gui

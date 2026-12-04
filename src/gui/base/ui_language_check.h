// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef MOZC_GUI_BASE_UI_LANGUAGE_CHECK_H_
#define MOZC_GUI_BASE_UI_LANGUAGE_CHECK_H_

#include <QLocale>
#include <QString>
#include <QStringList>
#include <QTranslator>
#include <memory>
#include <string>
#include <vector>

class QMenu;
class QWidget;

namespace mozc::gui {

// Tests only. Finds text a user can see in |window| that is in the wrong
// language: Japanese in the English UI, or a string with no Japanese at all
// in the Japanese UI (beyond names, keys and units that stay in Latin
// letters, such as Zenz, TSV, Enter or ms).
//
// Looks at labels, buttons, group boxes, tab titles, combo box items, spin box
// prefixes, suffixes and special texts, placeholders, read-only text views,
// table headers, tooltips, the menus of tool buttons and the window title. Widgets on tab pages that are
// not in front count as shown; widgets hidden on purpose do not.
//
// |allowed| lists text that may stay as it is in either language, such as
// sample Japanese input or the name of a dictionary. A string is allowed when
// it contains one of them (for Japanese in the English UI, the allowed part
// is removed before checking the rest). Names of installed fonts in font
// menus are skipped.
//
// Returns one line per problem: "<object name or class>: <text>".
std::vector<std::string> FindTextInTheWrongLanguage(
    const QWidget* window, bool japanese_ui,
    const QStringList& allowed = QStringList());

// The same for the items of a menu, such as a context menu while it is open.
// The titles of submenus are checked, not their items.
std::vector<std::string> FindTextInTheWrongLanguage(
    const QMenu* menu, bool japanese_ui,
    const QStringList& allowed = QStringList());

// Shows the UI in |language| ("en" or "ja") while it lives: sets the default
// locale and installs the translations ":/<name>_<language>.qm" of |names|
// that the test has, over ":/tr_<other language>.qm", which GuiUtil::InitQt
// installs on a Mac whose first language is the other one. The result is the
// same on every Mac. Puts everything back when destroyed.
class ScopedUiLanguage {
 public:
  ScopedUiLanguage(const char* language, const QStringList& names);
  ScopedUiLanguage(const ScopedUiLanguage&) = delete;
  ScopedUiLanguage& operator=(const ScopedUiLanguage&) = delete;
  ~ScopedUiLanguage();

  bool japanese() const { return japanese_; }

 private:
  const bool japanese_;
  const QLocale previous_;
  std::vector<std::unique_ptr<QTranslator>> translators_;
};

// The checks behind it, for single strings.
bool ContainsJapanese(const QString& text);
bool LooksEnglishOnly(const QString& text);

}  // namespace mozc::gui

#endif  // MOZC_GUI_BASE_UI_LANGUAGE_CHECK_H_

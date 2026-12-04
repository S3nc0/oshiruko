// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

#include "gui/base/ui_language_check.h"

#include <QAbstractButton>
#include <QAction>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSpinBox>
#include <QStackedWidget>
#include <QString>
#include <QStringList>
#include <QTabBar>
#include <QTableWidget>
#include <QTextDocument>
#include <QTextEdit>
#include <QToolButton>
#include <QWidget>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace mozc::gui {
namespace {

// Words that stay in Latin letters in the Japanese UI: names, keys, units,
// file formats and the like. Compared without case.
const QStringList& LatinWordsInJapaneseUi() {
  static const QStringList* const words = new QStringList{
      // Names.
      "Oshiruko", "Zenz", "Zenzai", "ATOK", "MS-IME", "IME", "AZIK",
      "Simplified-AZIK", "Kotoeri", "Unicode", "Microsoft", "Google",
      "macOS", "Windows", "Linux", "Qt", "Git", "Rust",
      // Formats and units.
      "TSV", "JSON", "CSV", "UTF-8", "UTF", "Shift", "JIS", "ASCII", "MiB",
      "KB", "MB", "px", "pt", "ms", "OK",
      // Keys.
      "Space", "Enter", "Tab", "Backspace", "Escape", "Esc", "Delete", "Ctrl",
      "Command", "Option", "Alt", "Revert", "Undo", "Home", "End",
      // Context classes shown in the feedback data.
      "empty", "japanese_only", "mixed_japanese_ascii", "sensitive_like",
      // Text that names input columns of the English spelling files.
      "input", "preferred", "mode", "enabled", "auto", "candidate", "true",
      "false", "schema_version", "rules"};
  return *words;
}

QString PlainText(const QString& text) {
  if (!Qt::mightBeRichText(text)) {
    return text;
  }
  QTextDocument document;
  document.setHtml(text);
  return document.toPlainText();
}

// A widget counts as shown unless it, or a widget above it, was hidden on
// purpose. Pages of tab widgets and other stacked widgets that are not in
// front count as shown.
bool IsShownInWindow(const QWidget* widget, const QWidget* window) {
  for (const QWidget* w = widget; w != nullptr && w != window;
       w = w->parentWidget()) {
    if (!w->isHidden()) {
      continue;
    }
    if (qobject_cast<const QStackedWidget*>(w->parentWidget()) != nullptr) {
      continue;
    }
    return false;
  }
  return true;
}

QString Where(const QWidget* widget) {
  return widget->objectName().isEmpty()
             ? QString::fromLatin1(widget->metaObject()->className())
             : widget->objectName();
}

}  // namespace

bool ContainsJapanese(const QString& text) {
  for (const QChar c : text) {
    const char16_t u = c.unicode();
    // Hiragana, katakana (not the middle dot ・ used as punctuation),
    // CJK ideographs and half-width katakana.
    if ((u >= 0x3041 && u <= 0x30FA) || (u >= 0x30FC && u <= 0x30FF) ||
        (u >= 0x4E00 && u <= 0x9FFF) || (u >= 0xFF66 && u <= 0xFF9F)) {
      return true;
    }
  }
  return false;
}

bool LooksEnglishOnly(const QString& text) {
  if (ContainsJapanese(text)) {
    return false;
  }
  static const QRegularExpression kWord(
      QStringLiteral("[A-Za-z][A-Za-z_\\-]*[A-Za-z]"));
  // Colours such as #FFFFFF are values, not words.
  static const QRegularExpression kColour(
      QStringLiteral("#[0-9A-Fa-f]{3,8}\\b"));
  QString rest = text;
  rest.remove(kColour);
  auto it = kWord.globalMatch(rest);
  while (it.hasNext()) {
    const QString word = it.next().captured(0);
    if (!LatinWordsInJapaneseUi().contains(word, Qt::CaseInsensitive)) {
      return true;
    }
  }
  return false;
}

namespace {

// Collects text in the wrong language, once per place and text.
class Checker {
 public:
  Checker(bool japanese_ui, const QStringList& allowed)
      : japanese_ui_(japanese_ui), parts_(allowed) {
    // Longer parts first, so that a part inside another one is not removed
    // from it first.
    std::sort(parts_.begin(), parts_.end(),
              [](const QString& a, const QString& b) {
                return a.size() > b.size();
              });
  }

  void Check(const QString& where, const QString& raw) {
    const QString text = PlainText(raw).trimmed();
    if (text.isEmpty()) {
      return;
    }
    QString rest = text;
    for (const QString& part : parts_) {
      if (!japanese_ui_) {
        rest.remove(part);
      } else if (text.contains(part)) {
        return;
      }
    }
    const bool wrong =
        japanese_ui_ ? LooksEnglishOnly(rest) : ContainsJapanese(rest);
    if (!wrong) {
      return;
    }
    const QString line = where + QStringLiteral(": ") + text;
    if (!seen_.contains(line)) {
      seen_.insert(line);
      problems_.push_back(line.toStdString());
    }
  }

  // The items of |menu|, and the titles of its submenus (not their items).
  void CheckMenu(const QString& where, const QMenu* menu) {
    for (const QAction* action : menu->actions()) {
      if (action->isVisible() && !action->isSeparator()) {
        Check(where, QString(action->text()).remove(QLatin1Char('&')));
      }
    }
  }

  std::vector<std::string> problems() const { return problems_; }

 private:
  const bool japanese_ui_;
  QStringList parts_;
  QSet<QString> seen_;
  std::vector<std::string> problems_;
};

}  // namespace

std::vector<std::string> FindTextInTheWrongLanguage(
    const QMenu* menu, bool japanese_ui, const QStringList& allowed) {
  Checker checker(japanese_ui, allowed);
  checker.CheckMenu(Where(menu), menu);
  return checker.problems();
}

std::vector<std::string> FindTextInTheWrongLanguage(
    const QWidget* window, bool japanese_ui, const QStringList& allowed) {
  Checker checker(japanese_ui, allowed);
  // Font names in font menus are names, not text of the window.
  const QStringList families = QFontDatabase::families();
  const QSet<QString> font_names(families.begin(), families.end());
  const auto check = [&checker](const QWidget* widget, const QString& text) {
    checker.Check(Where(widget), text);
  };

  check(window, window->windowTitle());
  QList<const QWidget*> widgets{window};
  for (const QWidget* child : window->findChildren<const QWidget*>()) {
    widgets.append(child);
  }
  for (const QWidget* widget : widgets) {
    if (widget != window && (widget->isWindow() ||
                             !IsShownInWindow(widget, window))) {
      continue;
    }
    check(widget, widget->toolTip());
    if (const auto* tool = qobject_cast<const QToolButton*>(widget);
        tool != nullptr && tool->menu() != nullptr) {
      checker.CheckMenu(Where(widget), tool->menu());
    }
    if (const auto* push = qobject_cast<const QPushButton*>(widget);
        push != nullptr && push->menu() != nullptr) {
      checker.CheckMenu(Where(widget), push->menu());
    }
    if (const auto* label = qobject_cast<const QLabel*>(widget)) {
      check(widget, label->text());
    } else if (const auto* button =
                   qobject_cast<const QAbstractButton*>(widget)) {
      check(widget, button->text());
    } else if (const auto* group = qobject_cast<const QGroupBox*>(widget)) {
      check(widget, group->title());
    } else if (const auto* tabs = qobject_cast<const QTabBar*>(widget)) {
      for (int i = 0; i < tabs->count(); ++i) {
        if (tabs->isTabVisible(i)) {
          check(widget, tabs->tabText(i));
          check(widget, tabs->tabToolTip(i));
        }
      }
    } else if (const auto* combo = qobject_cast<const QComboBox*>(widget)) {
      for (int i = 0; i < combo->count(); ++i) {
        if (!font_names.contains(combo->itemText(i))) {
          check(widget, combo->itemText(i));
        }
      }
    } else if (const auto* spin = qobject_cast<const QSpinBox*>(widget)) {
      check(widget, spin->prefix());
      check(widget, spin->suffix());
      check(widget, spin->specialValueText());
    } else if (const auto* spin =
                   qobject_cast<const QDoubleSpinBox*>(widget)) {
      check(widget, spin->prefix());
      check(widget, spin->suffix());
      check(widget, spin->specialValueText());
    } else if (const auto* edit = qobject_cast<const QLineEdit*>(widget)) {
      // Only what the window itself writes: the placeholder, and read-only
      // text. Text a user types is data.
      check(widget, edit->placeholderText());
    } else if (const auto* plain =
                   qobject_cast<const QPlainTextEdit*>(widget)) {
      check(widget, plain->placeholderText());
      if (plain->isReadOnly()) {
        check(widget, plain->toPlainText());
      }
    } else if (const auto* rich = qobject_cast<const QTextEdit*>(widget)) {
      check(widget, rich->placeholderText());
      if (rich->isReadOnly()) {
        check(widget, rich->toPlainText());
      }
    }
    if (const auto* table = qobject_cast<const QTableWidget*>(widget)) {
      for (int i = 0; i < table->columnCount(); ++i) {
        if (const QTableWidgetItem* item = table->horizontalHeaderItem(i);
            item != nullptr && !table->isColumnHidden(i)) {
          check(widget, item->text());
          check(widget, item->toolTip());
        }
      }
    }
  }
  return checker.problems();
}

ScopedUiLanguage::ScopedUiLanguage(const char* language,
                                   const QStringList& names)
    : japanese_(QString::fromLatin1(language) == QLatin1String("ja")) {
  QLocale::setDefault(
      QLocale(japanese_ ? QLocale::Japanese : QLocale::English));
  // GuiUtil::InitQt installs ":/tr_<language>.qm" for the first language of
  // the Mac, so on some Macs the other language sits under the translations
  // of the test. Put it there on every Mac: a string missing from the
  // translations of the test then shows in the other language and fails
  // the check, whatever the language list of the Mac is.
  const QString other = japanese_ ? QStringLiteral("en") : QStringLiteral("ja");
  QStringList files = {QStringLiteral(":/tr_%1.qm").arg(other)};
  for (const QString& name : names) {
    files.append(
        QStringLiteral(":/%1_%2.qm").arg(name, QString::fromLatin1(language)));
  }
  // The translator installed last is asked first.
  for (const QString& file : files) {
    auto translator = std::make_unique<QTranslator>();
    if (translator->load(file)) {
      QCoreApplication::installTranslator(translator.get());
      translators_.push_back(std::move(translator));
    }
  }
}

ScopedUiLanguage::~ScopedUiLanguage() {
  for (auto& translator : translators_) {
    QCoreApplication::removeTranslator(translator.get());
  }
  QLocale::setDefault(previous_);
}

}  // namespace mozc::gui

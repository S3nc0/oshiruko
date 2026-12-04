// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

// The English tab of the settings dialog: the three settings of English mode.
// Everything about the tab is in this file; config_dialog.cc only calls the
// five functions below at the places where it loads, saves and resets.
//
// Saving follows the Appearance page: a field is written only when its control
// shows something other than what the stored value shows, so opening the
// dialog and pressing OK or Apply leaves the stored settings as they are, and
// a field that was absent stays absent.

#include <QAbstractItemDelegate>
#include <QAbstractItemView>
#include <QCheckBox>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMetaObject>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QString>
#include <QStringList>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>
#include <algorithm>
#include <string>
#include <vector>

#include "absl/strings/ascii.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "gui/config_dialog/config_dialog.h"
#include "protocol/config.pb.h"

namespace mozc {
namespace gui {
namespace {

// The bundle identifier the item stood for when it was last accepted. A new
// item has none.
constexpr int kAcceptedTextRole = Qt::UserRole;

// The bundle identifiers of |apps| (one per line): each without surrounding
// white space, none empty and none twice, in the order they stand.
std::vector<std::string> ParseApps(const std::string& apps) {
  std::vector<std::string> result;
  for (absl::string_view line : absl::StrSplit(apps, '\n')) {
    line = absl::StripAsciiWhitespace(line);
    if (line.empty()) {
      continue;
    }
    bool seen = false;
    for (const std::string& app : result) {
      if (app == line) {
        seen = true;
        break;
      }
    }
    if (!seen) {
      result.emplace_back(line);
    }
  }
  return result;
}

// The identifiers the list shows now. A row that is still empty (a new one
// being typed) or repeats an earlier one is not part of the setting.
std::vector<std::string> AppsOf(const QListWidget* list) {
  std::string joined;
  for (int i = 0; i < list->count(); ++i) {
    joined += list->item(i)->text().toStdString();
    joined += '\n';
  }
  return ParseApps(joined);
}

// Removes the rows that were added with Add and never accepted: empty, and no
// editor open on them. |refused| is a row that was just refused: it goes even
// if its editor is still open. It looks at the list as it is when it runs and
// keeps no pointer to a row (a QPersistentModelIndex is invalidated by Qt when
// its row goes), so it is safe whatever happened to the list since it was
// queued: rows removed, the list rebuilt, the list gone. It is queued, not
// called, from the signals of the row itself.
void RemoveUnacceptedEmptyRows(QListWidget* list,
                               const QPersistentModelIndex& refused) {
  for (int i = list->count() - 1; i >= 0; --i) {
    QListWidgetItem* item = list->item(i);
    const QModelIndex index = list->model()->index(i, 0);
    const bool is_refused = refused.isValid() && refused.row() == i;
    if (item->text().isEmpty() &&
        item->data(kAcceptedTextRole).toString().isEmpty() &&
        (is_refused || list->indexWidget(index) == nullptr)) {
      delete list->takeItem(i);
    }
  }
}

void QueueRemovalOfEmptyRows(QListWidget* list,
                             QPersistentModelIndex refused = {}) {
  QPointer<QListWidget> guard(list);
  QMetaObject::invokeMethod(
      list,
      [guard, refused]() {
        if (guard != nullptr) {
          RemoveUnacceptedEmptyRows(guard, refused);
        }
      },
      Qt::QueuedConnection);
}

QLabel* MakeNote(const QString& text, QWidget* parent) {
  auto* note = new QLabel(text, parent);
  note->setWordWrap(true);
  note->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
  // Aligned with the text of the check box above it.
  note->setContentsMargins(22, 0, 0, 0);
  // A little smaller than the check box above it, whichever way the style
  // sizes its font.
  QFont font = note->font();
  if (font.pointSizeF() > 0) {
    font.setPointSizeF(font.pointSizeF() * 0.92);
    note->setFont(font);
  } else if (font.pixelSize() > 0) {
    font.setPixelSize(std::max(1, static_cast<int>(font.pixelSize() * 0.92)));
    note->setFont(font);
  }
  return note;
}

}  // namespace

void ConfigDialog::InitializeEnglishControls() {
  auto* tab = new QWidget;
  tab->setObjectName(QStringLiteral("englishTab"));
  auto* root = new QVBoxLayout(tab);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  // Header in the style of the Appearance page: title, Reset, line.
  auto* header = new QWidget(tab);
  auto* header_layout = new QHBoxLayout(header);
  header_layout->setContentsMargins(9, 9, 9, 9);
  header_layout->setSpacing(0);
  auto* title = new QLabel(tr("English mode"), header);
  title->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
  auto* reset = new QPushButton(tr("Reset"), header);
  reset->setObjectName(QStringLiteral("englishResetButton"));
  reset->setToolTip(tr("Reset the English settings to their defaults"));
  reset->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  auto* line = new QFrame(header);
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Sunken);
  line->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  header_layout->addWidget(title, 0, Qt::AlignVCenter);
  header_layout->addSpacing(8);
  header_layout->addWidget(reset, 0, Qt::AlignVCenter);
  header_layout->addSpacing(8);
  header_layout->addWidget(line, 1, Qt::AlignVCenter);
  root->addWidget(header);

  auto* body = new QWidget(tab);
  auto* body_layout = new QVBoxLayout(body);
  body_layout->setContentsMargins(24, 0, 24, 9);
  body_layout->setSpacing(6);
  root->addWidget(body);

  // 1. The switch for English mode.
  auto* suggestions = new QCheckBox(tr("English suggestions"), body);
  suggestions->setObjectName(QStringLiteral("englishSuggestionsCheckBox"));
  body_layout->addWidget(suggestions);
  body_layout->addWidget(MakeNote(
      tr("Off gives plain typing in \"A\", exactly as before. Turning it off "
         "applies when you return to the app; turning it on applies when you "
         "next switch to \"A\" or change input source."),
      body));
  body_layout->addSpacing(8);

  // Everything below follows the switch.
  auto* details = new QWidget(body);
  details->setObjectName(QStringLiteral("englishDetailsWidget"));
  auto* details_layout = new QVBoxLayout(details);
  details_layout->setContentsMargins(0, 0, 0, 0);
  details_layout->setSpacing(6);
  body_layout->addWidget(details);

  // 2. The apps that keep direct input.
  auto* apps_title = new QLabel(tr("Keep direct input in these apps"), details);
  QFont bold = apps_title->font();
  bold.setBold(true);
  apps_title->setFont(bold);
  details_layout->addWidget(apps_title);
  auto* apps_note = MakeNote(
      tr("Bundle IDs, for example com.apple.Terminal. Adding the app you are "
         "typing in applies when you return to it; removing an app applies "
         "when you next switch to \"A\" or change input source."),
      details);
  apps_note->setContentsMargins(0, 0, 0, 0);
  details_layout->addWidget(apps_note);

  auto* apps = new QListWidget(details);
  apps->setObjectName(QStringLiteral("englishDirectInputAppsList"));
  apps->setAccessibleName(tr("Keep direct input in these apps"));
  apps->setSelectionMode(QAbstractItemView::ExtendedSelection);
  apps->setEditTriggers(QAbstractItemView::DoubleClicked |
                        QAbstractItemView::EditKeyPressed |
                        QAbstractItemView::SelectedClicked);
  apps->setMinimumHeight(140);
  apps->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  details_layout->addWidget(apps, 1);

  auto* message = new QLabel(
      tr("A bundle ID can't be empty or appear twice."), details);
  message->setObjectName(QStringLiteral("englishAppsMessageLabel"));
  message->setWordWrap(true);
  message->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
  message->hide();
  details_layout->addWidget(message);

  auto* buttons = new QHBoxLayout();
  buttons->setSpacing(6);
  auto* add = new QPushButton(tr("Add"), details);
  add->setObjectName(QStringLiteral("englishAddAppButton"));
  auto* remove = new QPushButton(tr("Remove"), details);
  remove->setObjectName(QStringLiteral("englishRemoveAppButton"));
  remove->setEnabled(false);
  auto* restore = new QPushButton(tr("Restore defaults"), details);
  restore->setObjectName(QStringLiteral("englishRestoreAppsButton"));
  buttons->addWidget(add);
  buttons->addWidget(remove);
  buttons->addStretch(1);
  buttons->addWidget(restore);
  details_layout->addLayout(buttons);
  details_layout->addSpacing(8);

  // 3. Learning the user's words.
  auto* learn = new QCheckBox(tr("Learn my words"), details);
  learn->setObjectName(QStringLiteral("englishLearnWordsCheckBox"));
  details_layout->addWidget(learn);
  details_layout->addWidget(MakeNote(
      tr("Keeps single words and how often you use them, encrypted on this "
         "Mac. \"Clear personalization data\" on the Dictionary tab deletes "
         "them."),
      details));
  body_layout->addStretch(1);

  // Behaviour.
  QObject::connect(reset, &QPushButton::clicked, this,
                   [this]() { ResetEnglishControls(); });
  QObject::connect(suggestions, &QCheckBox::toggled, this, [this](bool) {
    UpdateEnglishControls();
    EnableApplyButton();
  });
  QObject::connect(learn, &QCheckBox::toggled, this,
                   [this](bool) { EnableApplyButton(); });

  QObject::connect(add, &QPushButton::clicked, this, [apps, message]() {
    message->hide();
    // A new, empty row that the user types into. It becomes part of the
    // setting when an identifier is accepted.
    auto* item = new QListWidgetItem;
    item->setFlags(item->flags() | Qt::ItemIsEditable);
    {
      const QSignalBlocker block(apps);
      apps->addItem(item);
    }
    apps->clearSelection();
    apps->setCurrentItem(item);
    apps->scrollToItem(item);
    apps->editItem(item);
  });
  QObject::connect(remove, &QPushButton::clicked, this, [this, apps, message]() {
    message->hide();
    for (QListWidgetItem* item : apps->selectedItems()) {
      delete apps->takeItem(apps->row(item));
    }
    EnableApplyButton();
  });
  QObject::connect(restore, &QPushButton::clicked, this,
                   [this, apps, message, remove]() {
    message->hide();
    const QSignalBlocker block(apps);
    apps->clear();
    remove->setEnabled(false);
    for (const std::string& app :
         ParseApps(config::Config::default_instance()
                       .english_direct_input_apps())) {
      auto* item = new QListWidgetItem(QString::fromStdString(app));
      item->setFlags(item->flags() | Qt::ItemIsEditable);
      item->setData(kAcceptedTextRole, item->text());
      apps->addItem(item);
    }
    EnableApplyButton();
  });
  QObject::connect(
      apps, &QListWidget::itemSelectionChanged, this,
      [apps, remove]() { remove->setEnabled(!apps->selectedItems().isEmpty()); });
  // An edited identifier is trimmed and checked. One that is empty or already
  // in the list is refused: the row goes back to what it was, and a new row
  // goes away.
  QObject::connect(
      apps, &QListWidget::itemChanged, this,
      [this, apps, message](QListWidgetItem* item) {
        const QString text = item->text().trimmed();
        bool repeated = false;
        for (int i = 0; i < apps->count(); ++i) {
          if (apps->item(i) != item && apps->item(i)->text().trimmed() == text) {
            repeated = true;
          }
        }
        const QSignalBlocker block(apps);
        if (text.isEmpty() || repeated) {
          const QString before = item->data(kAcceptedTextRole).toString();
          item->setText(before);
          message->show();
          if (before.isEmpty()) {
            // A new row goes away, but not inside the signal of the row.
            QueueRemovalOfEmptyRows(
                apps, QPersistentModelIndex(
                          apps->model()->index(apps->row(item), 0)));
          }
        } else {
          item->setText(text);
          item->setData(kAcceptedTextRole, text);
          message->hide();
        }
        EnableApplyButton();
      });

  // Escape in the editor of a new row leaves nothing to accept, and no change
  // signal: the empty row has to go when the editor closes.
  QObject::connect(apps->itemDelegate(), &QAbstractItemDelegate::closeEditor,
                   apps, [apps]() { QueueRemovalOfEmptyRows(apps); });

  englishTab_ = tab;
  configDialogTabWidget->insertTab(
      configDialogTabWidget->indexOf(inputAppearanceTab) + 1, tab,
      tr("English"));
}

void ConfigDialog::ConvertEnglishFromProto(const config::Config& config) {
  auto* suggestions = findChild<QCheckBox*>("englishSuggestionsCheckBox");
  auto* learn = findChild<QCheckBox*>("englishLearnWordsCheckBox");
  auto* apps = findChild<QListWidget*>("englishDirectInputAppsList");
  if (suggestions == nullptr || learn == nullptr || apps == nullptr) {
    return;
  }
  {
    const QSignalBlocker block_suggestions(suggestions);
    suggestions->setChecked(config.english_suggestions());
  }
  {
    const QSignalBlocker block_learn(learn);
    learn->setChecked(config.english_learn_words());
  }
  {
    const QSignalBlocker block_apps(apps);
    apps->clear();
    for (const std::string& app : ParseApps(config.english_direct_input_apps())) {
      auto* item = new QListWidgetItem(QString::fromStdString(app));
      item->setFlags(item->flags() | Qt::ItemIsEditable);
      item->setData(kAcceptedTextRole, item->text());
      apps->addItem(item);
    }
  }
  if (auto* message = findChild<QLabel*>("englishAppsMessageLabel")) {
    message->hide();
  }
  // The list was rebuilt without its selection signal.
  if (auto* remove = findChild<QPushButton*>("englishRemoveAppButton")) {
    remove->setEnabled(false);
  }
  UpdateEnglishControls();
}

void ConfigDialog::ConvertEnglishToProto(config::Config* config) const {
  const auto* suggestions = findChild<QCheckBox*>("englishSuggestionsCheckBox");
  const auto* learn = findChild<QCheckBox*>("englishLearnWordsCheckBox");
  const auto* apps = findChild<QListWidget*>("englishDirectInputAppsList");
  if (suggestions == nullptr || learn == nullptr || apps == nullptr) {
    return;
  }
  // The getters return the default of a field that is absent, which is what
  // the control showed when it was loaded.
  if (suggestions->isChecked() != config->english_suggestions()) {
    config->set_english_suggestions(suggestions->isChecked());
  }
  if (learn->isChecked() != config->english_learn_words()) {
    config->set_english_learn_words(learn->isChecked());
  }
  const std::vector<std::string> shown = AppsOf(apps);
  if (shown != ParseApps(config->english_direct_input_apps())) {
    config->set_english_direct_input_apps(absl::StrJoin(shown, "\n"));
  }
}

void ConfigDialog::ResetEnglishControls() {
  // What a profile without these fields gives: the defaults of the Config.
  const config::Config& defaults = config::Config::default_instance();
  auto* apps = findChild<QListWidget*>("englishDirectInputAppsList");
  ConvertEnglishFromProto(defaults);
  if (apps != nullptr) {
    apps->clearSelection();
  }
  EnableApplyButton();
}

void ConfigDialog::UpdateEnglishControls() {
  const auto* suggestions = findChild<QCheckBox*>("englishSuggestionsCheckBox");
  auto* details = findChild<QWidget*>("englishDetailsWidget");
  if (suggestions != nullptr && details != nullptr) {
    // The app list and the learning only matter while English mode is on.
    details->setEnabled(suggestions->isChecked());
  }
}

}  // namespace gui
}  // namespace mozc

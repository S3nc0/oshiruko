// Copyright 2010-2021, Google Inc.
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//     * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

// Qt component of configure dialog for Mozc
#include "gui/config_dialog/config_dialog.h"

#include <QAbstractItemView>
#include <QAction>
#include <QInputDialog>
#include <QSet>
#include <QUuid>
#include <QAbstractScrollArea>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QByteArray>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFont>
#include <QCheckBox>
#include <QClipboard>
#include <QFrame>
#include <QFormLayout>
#include <QGridLayout>
#include <QGuiApplication>
#include <QStyleHints>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QLinearGradient>
#include <QFontMetrics>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QIcon>
#include <QPixmap>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QStyle>
#include <QStringList>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTabWidget>
#include <QPlainTextEdit>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QVariant>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <istream>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <memory>
#include <sstream>
#include <string>
#include <vector>
#include <utility>

#ifdef _WIN32
#include <msctf.h>
#include <objbase.h>
#endif  // _WIN32

#include <QColor>
#include <QColorDialog>
#include <QMouseEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QTabBar>
#include <QScreen>

#include "absl/log/check.h"
#include "absl/log/log.h"
#include "absl/strings/string_view.h"
#include "base/config_file_stream.h"
#include "base/hash.h"
#include "client/client.h"
#include "composer/english_input_exceptions.h"
#include "config/config_handler.h"
#include "config/external_dictionary_config.h"
#include "config/roman_table_presets.h"
#include "gui/base/util.h"
#include "gui/base/external_dictionary_settings_dialog.h"
#include "gui/base/ui_text.h"
#include "gui/config_dialog/dialog_teardown.h"
#include "gui/config_dialog/keymap_editor.h"
#include "gui/config_dialog/oshiruko_window_preview.h"
#include "gui/config_dialog/roman_table_editor.h"
#include "google/protobuf/descriptor.h"
#include "google/protobuf/message.h"
#include "protocol/config.pb.h"
#include "renderer/conversion_status_indicator.h"
#include "renderer/renderer_color_theme.h"
#include "renderer/renderer_material_theme.h"
#include "renderer/renderer_style_config.h"
#include "renderer/renderer_style_handler.h"
#include "session/keymap.h"
#include "session/zenz_feedback_store.h"

#if defined(__ANDROID__) || defined(__wasm__)
#error "This platform is not supported."
#endif  // __ANDROID__ || __wasm__

#ifdef _WIN32
// clang-format off
#include <shellapi.h>
#include <windows.h>
#include <QGuiApplication>
// clang-format on

#include "base/run_level.h"
#include "gui/base/win_util.h"
#include "win32/base/imm_util.h"
#endif  // _WIN32

#ifdef __APPLE__
#include <TargetConditionals.h>

#include "base/mac/mac_util.h"
#endif  // __APPLE__

namespace {
template <typename T>
void Connect(const QList<T *> &objects, const char *signal,
             const QObject *receiver, const char *slot) {
  for (typename QList<T *>::const_iterator itr = objects.begin();
       itr != objects.end(); ++itr) {
    QObject::connect(*itr, signal, receiver, slot);
  }
}

QAbstractScrollArea *FindAncestorScrollArea(QWidget *widget) {
  for (QWidget *parent = widget->parentWidget(); parent != nullptr;
       parent = parent->parentWidget()) {
    if (QAbstractScrollArea *scroll_area =
            qobject_cast<QAbstractScrollArea *>(parent)) {
      return scroll_area;
    }
  }
  return nullptr;
}

// Controls whose value a wheel gesture must never change. A scroll bar is a
// QAbstractSlider too, but it is how a scroll area scrolls, so it is left alone:
// handing its event to the scroll area would come straight back to it.
bool IsWheelProtectedControl(const QWidget *widget) {
  if (qobject_cast<const QScrollBar *>(widget) != nullptr) {
    return false;
  }
  return qobject_cast<const QComboBox *>(widget) != nullptr ||
         qobject_cast<const QAbstractSlider *>(widget) != nullptr ||
         qobject_cast<const QAbstractSpinBox *>(widget) != nullptr;
}

// Scrolls the innermost scroll area around `source` that can still move, so a
// list inside a page scrolls first and the page takes over at its end.
void ForwardWheelEventToScrollArea(QWidget *source, QWheelEvent *event) {
  for (QAbstractScrollArea *scroll_area = FindAncestorScrollArea(source);
       scroll_area != nullptr;
       scroll_area = FindAncestorScrollArea(scroll_area)) {
    QWidget *viewport = scroll_area->viewport();
    const QPointF viewport_position =
        viewport->mapFromGlobal(event->globalPosition());
    QWheelEvent forwarded_event(
        viewport_position, event->globalPosition(), event->pixelDelta(),
        event->angleDelta(), event->buttons(), event->modifiers(),
        event->phase(), event->inverted(), Qt::MouseEventNotSynthesized,
        event->pointingDevice());
    QCoreApplication::sendEvent(viewport, &forwarded_event);
    if (forwarded_event.isAccepted()) {
      return;
    }
  }
}

// The rules |editor| shows now, serialized, to compare two states of it.
std::string CharacterFormRulesShownBy(mozc::gui::CharacterFormEditor *editor) {
  mozc::config::Config rules;
  editor->Save(&rules);
  return rules.SerializeAsString();
}

// True when |field| of |message| holds the default value of the field.
bool HoldsDefault(const google::protobuf::Message &message,
                  const google::protobuf::FieldDescriptor *field) {
  using google::protobuf::FieldDescriptor;
  const google::protobuf::Reflection *reflection = message.GetReflection();
  switch (field->cpp_type()) {
    case FieldDescriptor::CPPTYPE_INT32:
      return reflection->GetInt32(message, field) ==
             field->default_value_int32();
    case FieldDescriptor::CPPTYPE_INT64:
      return reflection->GetInt64(message, field) ==
             field->default_value_int64();
    case FieldDescriptor::CPPTYPE_UINT32:
      return reflection->GetUInt32(message, field) ==
             field->default_value_uint32();
    case FieldDescriptor::CPPTYPE_UINT64:
      return reflection->GetUInt64(message, field) ==
             field->default_value_uint64();
    case FieldDescriptor::CPPTYPE_DOUBLE:
      return reflection->GetDouble(message, field) ==
             field->default_value_double();
    case FieldDescriptor::CPPTYPE_FLOAT:
      return reflection->GetFloat(message, field) ==
             field->default_value_float();
    case FieldDescriptor::CPPTYPE_BOOL:
      return reflection->GetBool(message, field) ==
             field->default_value_bool();
    case FieldDescriptor::CPPTYPE_ENUM:
      return reflection->GetEnumValue(message, field) ==
             field->default_value_enum()->number();
    case FieldDescriptor::CPPTYPE_STRING:
      return reflection->GetString(message, field) ==
             field->default_value_string();
    case FieldDescriptor::CPPTYPE_MESSAGE:
      return false;
  }
  return false;
}

// Opening the dialog and pressing OK or Apply writes nothing the user did not
// change, as on the Appearance page: a field that |stored| does not have shows
// its default in its control, so it stays absent unless the dialog now gives
// it another value. Fields |stored| has are kept as the dialog wrote them, and
// lists are left to the code that writes them.
void KeepUntouchedFieldsAbsent(const google::protobuf::Message &stored,
                               google::protobuf::Message *config) {
  const google::protobuf::Reflection *reflection = config->GetReflection();
  const google::protobuf::Descriptor *descriptor = config->GetDescriptor();
  for (int i = 0; i < descriptor->field_count(); ++i) {
    const google::protobuf::FieldDescriptor *field = descriptor->field(i);
    if (field->is_repeated() || !reflection->HasField(*config, field)) {
      continue;
    }
    if (field->cpp_type() ==
        google::protobuf::FieldDescriptor::CPPTYPE_MESSAGE) {
      // An absent message reads as its default instance.
      google::protobuf::Message *message =
          reflection->MutableMessage(config, field);
      KeepUntouchedFieldsAbsent(
          stored.GetReflection()->GetMessage(stored, field), message);
      if (!stored.GetReflection()->HasField(stored, field) &&
          message->ByteSizeLong() == 0) {
        reflection->ClearField(config, field);
      }
      continue;
    }
    if (!stored.GetReflection()->HasField(stored, field) &&
        HoldsDefault(*config, field)) {
      reflection->ClearField(config, field);
    }
  }
}

int FindComboBoxItemByData(QComboBox *combo_box, const QString &data) {
  if (combo_box == nullptr) {
    return -1;
  }

  for (int i = 0; i < combo_box->count(); ++i) {
    if (combo_box->itemData(i).toString().compare(
            data, Qt::CaseInsensitive) == 0) {
      return i;
    }
  }

  return -1;
}

void AddComboBoxFontItemIfMissing(QComboBox *combo_box,
                                  const QString &font_name) {
  if (combo_box == nullptr || font_name.isEmpty()) {
    return;
  }

  if (FindComboBoxItemByData(combo_box, font_name) < 0) {
    combo_box->addItem(font_name, font_name);
  }
}

void SetComboBoxCurrentFontNameOrAdd(QComboBox *combo_box,
                                     const QString &font_name) {
  if (combo_box == nullptr) {
    return;
  }

  if (font_name.isEmpty()) {
    const int default_index = FindComboBoxItemByData(combo_box, QString());
    if (default_index >= 0) {
      combo_box->setCurrentIndex(default_index);
    }
    return;
  }

  int index = FindComboBoxItemByData(combo_box, font_name);
  if (index < 0) {
    combo_box->addItem(font_name, font_name);
    index = combo_box->count() - 1;
  }

  combo_box->setCurrentIndex(index);
}

bool FontFamilyExists(const QStringList &families, const QString &family) {
  return families.contains(family, Qt::CaseInsensitive);
}

void InitializeCandidateRubyFontComboBox(QComboBox *combo_box) {
  if (combo_box == nullptr) {
    return;
  }

  combo_box->clear();

  combo_box->setSizeAdjustPolicy(
      QComboBox::AdjustToMinimumContentsLengthWithIcon);
  combo_box->setMinimumContentsLength(18);
  combo_box->setMinimumWidth(180);
  combo_box->setMaximumWidth(280);

  // Empty data means the platform/default font.
  combo_box->addItem(
      QCoreApplication::translate("ConfigDialog", "Default"),
      QString());

  QFontDatabase font_database;
  const QStringList all_families = font_database.families();
  const QStringList japanese_families =
      font_database.families(QFontDatabase::Japanese);

  QStringList font_families;

  for (const QString &family : japanese_families) {
    // Skip vertical font aliases such as "@Yu Gothic".
    if (family.startsWith(QLatin1Char('@'))) {
      continue;
    }
    if (!FontFamilyExists(font_families, family)) {
      font_families.append(family);
    }
  }

  // Some Japanese UI fonts may not be returned by the Japanese writing-system
  // query on every environment.  Add known useful families if they exist, then
  // sort the final list so users can find fonts by name.
  const QStringList supplemental_families = {
      QString::fromUtf8("BIZ UDPGothic"),
      QString::fromUtf8("BIZ UDGothic"),
      QString::fromUtf8("Meiryo"),
      QString::fromUtf8("Meiryo UI"),
      QString::fromUtf8("MS Gothic"),
      QString::fromUtf8("MS PGothic"),
      QString::fromUtf8("Noto Sans CJK JP"),
      QString::fromUtf8("Noto Sans JP"),
      QString::fromUtf8("Yu Gothic"),
      QString::fromUtf8("Yu Gothic UI"),
  };

  for (const QString &family : supplemental_families) {
    if (FontFamilyExists(all_families, family) &&
        !FontFamilyExists(font_families, family)) {
      font_families.append(family);
    }
  }

  font_families.sort(Qt::CaseInsensitive);

  for (const QString &family : font_families) {
    AddComboBoxFontItemIfMissing(combo_box, family);
  }

  combo_box->setCurrentIndex(0);
}

}  // namespace

namespace mozc {
namespace gui {

namespace {
#ifdef _WIN32
void NotifyDisplayAttributeUpdate();
#endif  // _WIN32

QString ExternalDictionarySummary(size_t files) {
  return files == 1 ? UiText("1 file added", "登録済み：1 ファイル")
                    : UiText("%1 files added", "登録済み：%1 ファイル")
                          .arg(static_cast<int>(files));
}
}  // namespace

ConfigDialog::ConfigDialog()
    : client_(client::ClientFactory::NewClient()),
      initial_ime_hot_key_disabled_(false),
      initial_startup_enabled_(false),
      suppress_apply_button_update_(true),
      initial_preedit_method_(0),
      initial_use_keyboard_to_change_preedit_method_(false),
      initial_use_mode_indicator_(true),
      initial_windows_ime_icon_style_(
          static_cast<int>(config::Config::WINDOWS_IME_ICON_DEFAULT)) {
  setupUi(this);

  // Both scrollable tabs must preserve the native tab-page background and
  // avoid stylesheets that can affect checkbox and separator rendering.
  const auto prepare_scroll_area = [](QScrollArea* area, QWidget* contents) {
    area->setFrameShape(QFrame::NoFrame);
    area->setAutoFillBackground(false);
    area->viewport()->setAutoFillBackground(false);
    contents->setAutoFillBackground(false);
    area->setAttribute(Qt::WA_StyledBackground, false);
    area->viewport()->setAttribute(Qt::WA_StyledBackground, false);
    contents->setAttribute(Qt::WA_StyledBackground, false);
    area->viewport()->setAttribute(Qt::WA_TranslucentBackground, true);
    contents->setAttribute(Qt::WA_TranslucentBackground, true);
    area->viewport()->setAttribute(Qt::WA_NoSystemBackground, true);
    contents->setAttribute(Qt::WA_NoSystemBackground, true);
    area->setStyleSheet(QString());
    area->viewport()->setStyleSheet(QString());
    contents->setStyleSheet(QString());
  };
  prepare_scroll_area(inputSupportScrollArea,
                      inputSupportScrollAreaWidgetContents);
  prepare_scroll_area(inputAppearanceScrollArea,
                      inputAppearanceScrollAreaWidgetContents);

  // Keep short dialog windows usable on every tab. The Advanced and
  // Appearance pages already have scroll areas in the .ui file; the other
  // pages must also scroll instead of compressing wrapped explanatory text.
  // Reparent the existing page layout so generated widget pointers, signal
  // connections, translations and tab ordering remain unchanged.
  const auto make_scrollable_tab = [&prepare_scroll_area](
                                       QWidget* tab, const char* object_name) {
    QLayout* contents_layout = tab->layout();
    CHECK(contents_layout != nullptr);
    // The contents widget starts inside the tab, so moving the page into it
    // stays within this window and keeps the tab order of the .ui file. A
    // widget without a parent is a window of its own, and moving the page
    // there rebuilt the focus chain in creation order (Tab skipped half of
    // the General page).
    auto* contents = new QWidget(tab);
    contents->setLayout(contents_layout);
    contents_layout->setSizeConstraint(QLayout::SetMinAndMaxSize);

    auto* area = new QScrollArea(tab);
    area->setObjectName(QString::fromLatin1(object_name));
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    area->setWidget(contents);
    prepare_scroll_area(area, contents);

    auto* outer_layout = new QVBoxLayout(tab);
    outer_layout->setContentsMargins(0, 0, 0, 0);
    outer_layout->setSpacing(0);
    outer_layout->addWidget(area);
  };
  make_scrollable_tab(basicTab, "basicScrollArea");
  make_scrollable_tab(dictionaryTab, "dictionaryScrollArea");
  make_scrollable_tab(suggestionsTab, "suggestionsScrollArea");
  make_scrollable_tab(privacyTab, "privacyScrollArea");
  make_scrollable_tab(miscTab, "miscScrollArea");
  // Show every tab: without scroll buttons the tab bar asks for the width of
  // all tabs, and the dialog is at least that wide. With them, the English
  // labels pushed the last tab (Misc) behind two arrows.
  configDialogTabWidget->setUsesScrollButtons(false);
  configDialogTabWidget->tabBar()->setElideMode(Qt::ElideNone);
  // The English tab follows the Appearance tab and scrolls like the others.
  InitializeEnglishControls();
  make_scrollable_tab(englishTab_, "englishScrollArea");

  // Move the existing TSF preedit widgets without recreating them. The
  // existing signal connections, config fields, and translations are reused.
  inputSupportContentLayout->removeWidget(preeditDisplayColorGroupBox);
  preeditDisplayColorGroupBox->setParent(
      inputAppearanceScrollAreaWidgetContents);
  inputAppearanceContentLayout->insertWidget(0, preeditDisplayColorGroupBox);
  preeditDisplayColorGroupBox->show();

  // Linux uses a reduced, functional renderer appearance editor below. TSF-only
  // preedit controls remain hidden, but the tab itself is available.

  Qt::WindowFlags flags = windowFlags();
  flags &= ~Qt::WindowContextHelpButtonHint;
  setWindowFlags(flags);
  setWindowModality(Qt::NonModal);

#ifdef _WIN32
  miscStartupWidget->setVisible(false);
#endif  // _WIN32

#ifdef __APPLE__
  miscDefaultIMEWidget->setVisible(false);
  miscAdministrationWidget->setVisible(false);
  setWindowTitle(tr("%1 Preferences").arg(GuiUtil::ProductName()));
#endif  // __APPLE__

#if defined(__linux__)
  miscDefaultIMEWidget->setVisible(false);
  miscAdministrationWidget->setVisible(false);
  miscStartupWidget->setVisible(false);
#endif  // __linux__

#ifdef NDEBUG
  // disable logging options
  miscLoggingWidget->setVisible(false);

#if defined(__linux__)
  // The last "misc" tab has no valid configs on Linux
  const int misc_index = configDialogTabWidget->indexOf(miscTab);
  if (misc_index >= 0) {
    configDialogTabWidget->removeTab(misc_index);
  }
#endif  // __linux__
#endif  // NDEBUG

  suggestionsSizeSpinBox->setRange(1, 9);

  pendingRomanDimnessSpinBox->setRange(0, 100);
  pendingRomanDimnessSpinBox->setSingleStep(1);
  pendingRomanDimnessSpinBox->setSuffix(QString::fromUtf8(" %"));

  liveConversionDelaySpinBox->setRange(0, 1000);
  liveConversionDelaySpinBox->setSingleStep(1);
  liveConversionDelaySpinBox->setSuffix(QString::fromUtf8(" ms"));
  liveConversionDelaySpinBox->setSpecialValueText(
      UiText("Immediately", "即時"));

  liveConversionMinKeyLengthSpinBox->setRange(1, 20);
  liveConversionMinKeyLengthSpinBox->setSingleStep(1);
  liveConversionMinKeyLengthSpinBox->setSuffix(UiText(" characters", " 文字"));

  zenzLiveCorrectionDelaySpinBox->setRange(0, 5000);
  zenzLiveCorrectionDelaySpinBox->setSingleStep(1);
  zenzLiveCorrectionDelaySpinBox->setSuffix(QString::fromUtf8(" ms"));
  zenzLiveCorrectionDelaySpinBox->setSpecialValueText(
      UiText("Immediately", "即時"));

  zenzDeferredPresentationTimeoutSpinBox->setRange(0, 3000);
  zenzDeferredPresentationTimeoutSpinBox->setSingleStep(50);
  zenzDeferredPresentationTimeoutSpinBox->setSuffix(
      QString::fromUtf8(" ms"));

  zenzLiveCorrectionMinKeyLengthSpinBox->setRange(2, 20);
  zenzLiveCorrectionMinKeyLengthSpinBox->setSingleStep(1);
  zenzLiveCorrectionMinKeyLengthSpinBox->setSuffix(
      UiText(" characters", " 文字"));

  zenzLiveCorrectionProfileLineEdit->setMaxLength(128);
  zenzLiveCorrectionTopicLineEdit->setMaxLength(128);
  zenzLiveCorrectionStyleLineEdit->setMaxLength(128);
  zenzLiveCorrectionSettingsLineEdit->setMaxLength(128);

  zenzLiveCorrectionRightContextLengthSpinBox->setRange(0, 128);
  zenzLiveCorrectionRightContextLengthSpinBox->setSingleStep(1);
  zenzLiveCorrectionRightContextLengthSpinBox->setSuffix(
      UiText(" characters", " 文字"));
  zenzLiveCorrectionRightContextLengthSpinBox->setSpecialValueText(
      UiText("Off", "使わない"));

  zenzFeedbackMinKeyLengthSpinBox->setRange(1, 20);
  zenzFeedbackMinKeyLengthSpinBox->setSingleStep(1);
  zenzFeedbackMinKeyLengthSpinBox->setSuffix(
      UiText(" or more characters", " 文字以上"));

  zenzFeedbackAutoBlockRejectThresholdSpinBox->setRange(1, 999);
  zenzFeedbackAutoBlockRejectThresholdSpinBox->setSingleStep(1);
  zenzFeedbackAutoBlockRejectThresholdSpinBox->setSuffix(
      UiText(" or more", " 回以上"));

  zenzFeedbackAutoBlockMinimumRejectPercentageSpinBox->setRange(1, 100);
  zenzFeedbackAutoBlockMinimumRejectPercentageSpinBox->setSingleStep(1);
  zenzFeedbackAutoBlockMinimumRejectPercentageSpinBox->setSuffix(
      UiText(" % or more", " % 以上"));

  punctuationsSettingComboBox->addItem(QString::fromUtf8("、。"));
  punctuationsSettingComboBox->addItem(QString::fromUtf8("，．"));
  punctuationsSettingComboBox->addItem(QString::fromUtf8("、．"));
  punctuationsSettingComboBox->addItem(QString::fromUtf8("，。"));

  symbolsSettingComboBox->addItem(QString::fromUtf8("「」・"));
  symbolsSettingComboBox->addItem(QString::fromUtf8("[]／"));
  symbolsSettingComboBox->addItem(QString::fromUtf8("「」／"));
  symbolsSettingComboBox->addItem(QString::fromUtf8("[]・"));

  keymapSettingComboBox->addItem(tr("Custom keymap"));
  keymapSettingComboBox->addItem(tr("ATOK"));
  keymapSettingComboBox->addItem(tr("MS-IME"));
  keymapSettingComboBox->addItem(tr("Kotoeri"));

  keymapname_sessionkeymap_map_[tr("ATOK")] = config::Config::ATOK;
  keymapname_sessionkeymap_map_[tr("MS-IME")] = config::Config::MSIME;
  keymapname_sessionkeymap_map_[tr("Kotoeri")] = config::Config::KOTOERI;

  inputModeComboBox->addItem(tr("Romaji"));
  inputModeComboBox->addItem(tr("Kana"));
#ifdef _WIN32
  // These options changing the preedit method by a hot key are only
  // supported by Windows.
  inputModeComboBox->addItem(tr("Romaji (switchable)"));
  inputModeComboBox->addItem(tr("Kana (switchable)"));
#endif  // _WIN32

  spaceCharacterFormComboBox->addItem(tr("Follow input mode"));
  spaceCharacterFormComboBox->addItem(tr("Fullwidth"));
  spaceCharacterFormComboBox->addItem(tr("Halfwidth"));

  selectionShortcutModeComboBox->addItem(tr("No shortcut"));
  selectionShortcutModeComboBox->addItem(tr("1 -- 9"));
  selectionShortcutModeComboBox->addItem(tr("A -- L"));

  historyLearningLevelComboBox->addItem(tr("Yes"));
  historyLearningLevelComboBox->addItem(tr("Yes (don't record new data)"));
  historyLearningLevelComboBox->addItem(tr("No"));

  shiftKeyModeSwitchComboBox->addItem(tr("Off"));
  shiftKeyModeSwitchComboBox->addItem(tr("Alphanumeric"));
  shiftKeyModeSwitchComboBox->addItem(tr("Katakana"));

  numpadCharacterFormComboBox->addItem(tr("Follow input mode"));
  numpadCharacterFormComboBox->addItem(tr("Fullwidth"));
  numpadCharacterFormComboBox->addItem(tr("Halfwidth"));
  numpadCharacterFormComboBox->addItem(tr("Direct input"));

  verboseLevelComboBox->addItem(tr("0"));
  verboseLevelComboBox->addItem(tr("1"));
  verboseLevelComboBox->addItem(tr("2"));

  yenSignComboBox->addItem(tr("Yen Sign ¥"));
  yenSignComboBox->addItem(tr("Backslash \\"));

#ifdef _WIN32
  modeIndicatorThemeComboBox->clear();
  modeIndicatorThemeComboBox->addItem(
      tr("System theme"),
      static_cast<int>(
          config::Config::WINDOWS_MODE_INDICATOR_THEME_SYSTEM));
  modeIndicatorThemeComboBox->addItem(
      tr("Dark"),
      static_cast<int>(config::Config::WINDOWS_MODE_INDICATOR_THEME_DARK));
  modeIndicatorThemeComboBox->addItem(
      tr("Light"),
      static_cast<int>(config::Config::WINDOWS_MODE_INDICATOR_THEME_LIGHT));
  modeIndicatorThemeComboBox->addItem(
      tr("Custom"),
      static_cast<int>(config::Config::WINDOWS_MODE_INDICATOR_THEME_CUSTOM));
#endif  // _WIN32

#ifndef __APPLE__
  // On Windows/Linux, yenSignCombBox can be hidden.
  yenSignLabel->hide();
  yenSignComboBox->hide();
  // On Windows/Linux, useJapaneseLayout checkbox should be invisible.
  useJapaneseLayout->hide();
#endif  // !__APPLE__

  InitializeWindowsImeIconStyleControls();
  InitializeRendererAppearanceControls();

#ifndef _WIN32
  // Mode indicator is available only on Windows.
  useModeIndicator->hide();
  modeIndicatorThemeComboBox->hide();

  // Preedit display color customization is available only on Windows TSF.
  preeditDisplayColorGroupBox->hide();
#endif  // !_WIN32
#if !defined(_WIN32) && !defined(__APPLE__)
  // Detailed renderer appearance controls are supported by the Windows and
  // macOS desktop renderers.
  useDarkModeCandidateWindow->hide();
  candidateRubyFontLabel->hide();
  candidateRubyFontComboBox->hide();
  showLiveConversionRubyWindow->hide();
#endif  // !defined(_WIN32) && !defined(__APPLE__)

  // Reset texts explicitly for translations.
  configDialogButtonBox->button(QDialogButtonBox::Ok)->setText(tr("OK"));
  configDialogButtonBox->button(QDialogButtonBox::Cancel)
      ->setText(tr("Cancel"));
  configDialogButtonBox->button(QDialogButtonBox::Apply)->setText(tr("Apply"));
#if defined(__linux__)
  // Keep Qt's native button style and ordering.  Make the primary action
  // explicit and give all three actions a consistent minimum hit target.
  QPushButton* ok_button = configDialogButtonBox->button(QDialogButtonBox::Ok);
  ok_button->setText(tr("OK"));
  ok_button->setDefault(true);
  QPushButton* action_buttons[] = {
      ok_button, configDialogButtonBox->button(QDialogButtonBox::Cancel),
      configDialogButtonBox->button(QDialogButtonBox::Apply)};
  for (QPushButton* button : action_buttons) {
    button->setMinimumSize(88, 34);
  }
#endif  // __linux__

  // signal/slot
  QObject::connect(configDialogButtonBox, SIGNAL(clicked(QAbstractButton *)),
                   this, SLOT(clicked(QAbstractButton *)));
  QObject::connect(clearUserHistoryButton, SIGNAL(clicked()), this,
                   SLOT(ClearUserHistory()));
  QObject::connect(clearUserPredictionButton, SIGNAL(clicked()), this,
                   SLOT(ClearUserPrediction()));
  QObject::connect(clearUnusedUserPredictionButton, SIGNAL(clicked()), this,
                   SLOT(ClearUnusedUserPrediction()));
  QObject::connect(editZenzFeedbackButton, SIGNAL(clicked()), this,
                   SLOT(EditZenzFeedback()));
  QObject::connect(editUserDictionaryButton, SIGNAL(clicked()), this,
                   SLOT(EditUserDictionary()));
  // Keep the external overlay distinct from user_dictionary.db.
  auto* external_header = new QFrame(dictionaryTab);
  auto* header_layout = new QHBoxLayout(external_header);
  header_layout->setContentsMargins(9, 9, 9, 9);
  header_layout->setSpacing(6);
  header_layout->addWidget(
      new QLabel(UiText("External dictionaries", "外部辞書"),
                 external_header));
  auto* separator = new QFrame(external_header);
  separator->setFrameShape(QFrame::HLine);
  separator->setFrameShadow(QFrame::Sunken);
  header_layout->addWidget(separator, 1);
  auto* external_controls = new QFrame(dictionaryTab);
  auto* controls_layout = new QVBoxLayout(external_controls);
  controls_layout->setContentsMargins(24, 9, 24, 9);
  controls_layout->setSpacing(8);
  // Place the management action at the right edge of the same row as
  // the enable switch; the registered-file summary follows directly below.
  auto* external_action_row = new QHBoxLayout();
  external_dictionary_enabled_ =
      new QCheckBox(UiText("Use external TSV dictionaries",
                           "外部 TSV 辞書を使用する"),
                    external_controls);
  external_action_row->addWidget(external_dictionary_enabled_);
  external_action_row->addStretch(1);
  auto* manage_external =
      new QPushButton(UiText("External Dictionaries…", "外部辞書の設定…"),
                      external_controls);
  manage_external->setObjectName(QStringLiteral("externalDictionariesButton"));
  external_action_row->addWidget(manage_external);
  controls_layout->addLayout(external_action_row);
  external_dictionary_summary_ =
      new QLabel(ExternalDictionarySummary(0), external_controls);
  external_dictionary_summary_->setWordWrap(true);
  external_dictionary_summary_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  controls_layout->addWidget(external_dictionary_summary_);
  const int insert_index = dictionaryTabLayout->indexOf(userDictionaryGroup);
  dictionaryTabLayout->insertWidget(insert_index + 1, external_header);
  dictionaryTabLayout->insertWidget(insert_index + 2, external_controls);
  QObject::connect(manage_external, &QPushButton::clicked, this, [this]() {
    bool enabled = external_dictionary_enabled_->isChecked();
    auto sources = external_dictionary_sources_;
    if (ExternalDictionarySettingsDialog::Edit(this, &enabled, &sources)) {
      external_dictionary_sources_ = std::move(sources);
      external_dictionary_enabled_->setChecked(enabled);
      external_dictionary_summary_->setText(
          ExternalDictionarySummary(external_dictionary_sources_.size()));
      EnableApplyButton();
    }
  });
  QObject::connect(inspectDictionaryCostButton, SIGNAL(clicked()), this,
                   SLOT(InspectDictionaryCosts()));
#if !defined(_WIN32) && !(defined(__APPLE__) && TARGET_OS_OSX)
  // Hide the inspector on platforms without a dedicated query transport.
  inspectDictionaryCostButton->setVisible(false);
  dictionaryCostHeader->setVisible(false);
  dictionaryCostGroup->setVisible(false);
#endif
  QObject::connect(editKeymapButton, SIGNAL(clicked()), this,
                   SLOT(EditKeymap()));
  QObject::connect(resetToDefaultsButton, SIGNAL(clicked()), this,
                   SLOT(ResetToDefaults()));
  QObject::connect(editRomanTableButton, SIGNAL(clicked()), this,
                   SLOT(EditRomanTable()));
  QObject::connect(editEnglishExceptionsButton, SIGNAL(clicked()), this,
                   SLOT(EditEnglishInputExceptions()));
  QObject::connect(enableEnglishExceptionsCheckBox, SIGNAL(toggled(bool)),
                   this, SLOT(EnableApplyButton()));
  QObject::connect(romanTablePresetComboBox,
                   QOverload<int>::of(&QComboBox::currentIndexChanged),
                   this, &ConfigDialog::SelectRomanPreset);
  editKeymapButton->setText(tr("Edit..."));
  editRomanTableButton->setText(tr("Edit..."));
  QObject::connect(inputModeComboBox, SIGNAL(currentIndexChanged(int)), this,
                   SLOT(SelectInputModeSetting(int)));
  QObject::connect(dimPendingRomanInputCheckBox, SIGNAL(toggled(bool)),
                   pendingRomanDimnessLabel, SLOT(setEnabled(bool)));
  QObject::connect(dimPendingRomanInputCheckBox, SIGNAL(toggled(bool)),
                   pendingRomanDimnessSpinBox, SLOT(setEnabled(bool)));
  QObject::connect(liveConversionCheckBox, SIGNAL(stateChanged(int)), this,
                   SLOT(SelectLiveConversionSetting(int)));
  QObject::connect(zenzLiveCorrectionCheckBox, SIGNAL(stateChanged(int)), this,
                   SLOT(SelectZenzLiveCorrectionSetting(int)));
  QObject::connect(zenzDeferLiveConversionDisplayCheckBox,
                   SIGNAL(stateChanged(int)), this,
                   SLOT(SelectZenzDeferredPresentationSetting(int)));
  QObject::connect(zenzLiveCorrectionRightContextCheckBox,
                   SIGNAL(stateChanged(int)), this,
                   SLOT(SelectZenzRightContextSetting(int)));
  QObject::connect(zenzFeedbackReuseCheckBox,
                   SIGNAL(stateChanged(int)), this,
                   SLOT(SelectZenzFeedbackReuseSetting(int)));
  QObject::connect(zenzFeedbackMinKeyLengthCheckBox,
                   &QCheckBox::stateChanged, this, [this](int) {
                     SelectZenzFeedbackReuseSetting(
                         zenzFeedbackReuseCheckBox->isChecked());
                   });
  QObject::connect(zenzFeedbackAutoBlockCheckBox,
                   SIGNAL(stateChanged(int)), this,
                   SLOT(SelectZenzFeedbackAutoBlockSetting(int)));
  QObject::connect(useAutoConversion, SIGNAL(stateChanged(int)), this,
                   SLOT(SelectAutoConversionSetting(int)));
  QObject::connect(useDirectCommit, SIGNAL(stateChanged(int)), this,
                   SLOT(SelectDirectCommitSetting(int)));
  QObject::connect(useModeIndicator, SIGNAL(toggled(bool)),
                   modeIndicatorThemeComboBox, SLOT(setEnabled(bool)));
  QObject::connect(historySuggestCheckBox, SIGNAL(stateChanged(int)), this,
                   SLOT(SelectSuggestionSetting(int)));
  QObject::connect(dictionarySuggestCheckBox, SIGNAL(stateChanged(int)), this,
                   SLOT(SelectSuggestionSetting(int)));
  QObject::connect(realtimeConversionCheckBox, SIGNAL(stateChanged(int)), this,
                   SLOT(SelectSuggestionSetting(int)));
  QObject::connect(launchAdministrationDialogButton, SIGNAL(clicked()), this,
                   SLOT(LaunchAdministrationDialog()));
  QObject::connect(setDefaultImeButton, SIGNAL(clicked()), this,
                   SLOT(SetMozkeyAsDefaultIme()));
  QObject::connect(restoreDefaultImeButton, SIGNAL(clicked()), this,
                   SLOT(RestorePreviousDefaultImeSetting()));

  QObject::connect(inputPreeditTextColorButton, SIGNAL(clicked()), this,
                   SLOT(SelectPreeditColor()));
  QObject::connect(inputPreeditBackgroundColorButton, SIGNAL(clicked()), this,
                   SLOT(SelectPreeditColor()));
  QObject::connect(inputPreeditUnderlineColorButton, SIGNAL(clicked()), this,
                   SLOT(SelectPreeditColor()));
  QObject::connect(targetPreeditTextColorButton, SIGNAL(clicked()), this,
                   SLOT(SelectPreeditColor()));
  QObject::connect(targetPreeditBackgroundColorButton, SIGNAL(clicked()), this,
                   SLOT(SelectPreeditColor()));
  QObject::connect(targetPreeditUnderlineColorButton, SIGNAL(clicked()), this,
                   SLOT(SelectPreeditColor()));
  QObject::connect(zenzPreeditTextColorButton, SIGNAL(clicked()), this,
                   SLOT(SelectPreeditColor()));
  QObject::connect(zenzPreeditBackgroundColorButton, SIGNAL(clicked()), this,
                   SLOT(SelectPreeditColor()));
  QObject::connect(zenzPreeditUnderlineColorButton, SIGNAL(clicked()), this,
                   SLOT(SelectPreeditColor()));

  QObject::connect(inputPreeditTextColorCheckBox, SIGNAL(toggled(bool)),
                   inputPreeditTextColorButton, SLOT(setEnabled(bool)));
  QObject::connect(inputPreeditBackgroundColorCheckBox, SIGNAL(toggled(bool)),
                   inputPreeditBackgroundColorButton, SLOT(setEnabled(bool)));
  QObject::connect(inputPreeditUnderlineColorCheckBox, SIGNAL(toggled(bool)),
                   inputPreeditUnderlineColorButton, SLOT(setEnabled(bool)));
  QObject::connect(targetPreeditTextColorCheckBox, SIGNAL(toggled(bool)),
                   targetPreeditTextColorButton, SLOT(setEnabled(bool)));
  QObject::connect(targetPreeditBackgroundColorCheckBox, SIGNAL(toggled(bool)),
                   targetPreeditBackgroundColorButton, SLOT(setEnabled(bool)));
  QObject::connect(targetPreeditUnderlineColorCheckBox, SIGNAL(toggled(bool)),
                   targetPreeditUnderlineColorButton, SLOT(setEnabled(bool)));
  QObject::connect(zenzPreeditTextColorCheckBox, SIGNAL(toggled(bool)),
                   zenzPreeditTextColorButton, SLOT(setEnabled(bool)));
  QObject::connect(zenzPreeditBackgroundColorCheckBox, SIGNAL(toggled(bool)),
                   zenzPreeditBackgroundColorButton, SLOT(setEnabled(bool)));
  QObject::connect(zenzPreeditUnderlineColorCheckBox, SIGNAL(toggled(bool)),
                   zenzPreeditUnderlineColorButton, SLOT(setEnabled(bool)));

  InitializeCandidateRubyFontComboBox(candidateRubyFontComboBox);

  // Event handlers to update 'Apply' button state.
  Connect(findChildren<QCheckBox *>(), SIGNAL(stateChanged(int)), this,
          SLOT(EnableApplyButton()));
  Connect(findChildren<QComboBox *>(), SIGNAL(currentIndexChanged(int)), this,
          SLOT(EnableApplyButton()));
  Connect(findChildren<QSpinBox *>(), SIGNAL(valueChanged(int)), this,
          SLOT(EnableApplyButton()));
  Connect(findChildren<QLineEdit *>(), SIGNAL(textEdited(QString)), this,
          SLOT(EnableApplyButton()));
  // 'Apply' button is disabled on launching.
  configDialogButtonBox->button(QDialogButtonBox::Apply)->setEnabled(false);

  // Prevent mouse-wheel and trackpad scrolling from silently changing
  // combo-box and spin-box values anywhere in this dialog.  Install the
  // filter on the application so controls created later by item delegates are
  // covered too.
  if (QCoreApplication *application = QCoreApplication::instance()) {
    application->installEventFilter(this);
  }

  // A click on the message under the Secret mode checkbox toggles it. The
  // filter on the application above already sees the label's events, so the
  // label gets no filter of its own: with both, one click toggled twice.

#ifndef _WIN32
  defaultImeButtonsWidget->setVisible(false);
  checkDefaultLine->setVisible(false);
  checkDefaultLabel->setVisible(false);
#endif  // !_WIN32

#ifdef _WIN32
  launchAdministrationDialogButton->setEnabled(true);
  // if the current application is not elevated by UAC,
  // add a shield icon
  if (!mozc::RunLevel::IsElevatedByUAC()) {
    const QIcon &vista_shield_icon =
        QApplication::style()->standardIcon(QStyle::SP_VistaShield);
    launchAdministrationDialogButton->setIcon(vista_shield_icon);
  }

#else   // _WIN32
  launchAdministrationDialogButton->setEnabled(false);
  launchAdministrationDialogButton->setVisible(false);
  administrationLine->setVisible(false);
  administrationLabel->setVisible(false);
  dictionaryPreloadingAndUACLabel->setVisible(false);
#endif  // _WIN32

  GuiUtil::ReplaceWidgetLabels(this);

  Reload();

#ifdef _WIN32
  IMEHotKeyDisabledCheckBox->setChecked(WinUtil::GetIMEHotKeyDisabled());
#else   // _WIN32
  IMEHotKeyDisabledCheckBox->setVisible(false);
#endif  // _WIN32

  // Every page and the whole tab bar fit the width of the dialog. Done again
  // when the dialog is shown, once the style has set the final sizes.
  FitPagesToTheirContents();
#if defined(__linux__)
  // The .ui file uses a compact cross-platform default. Linux has a larger
  // interactive appearance editor: give it a useful initial viewport while
  // retaining native fonts, DPI scaling, resizability and the visible footer.
  if (const QScreen* screen = QGuiApplication::primaryScreen()) {
    const QRect available = screen->availableGeometry();
    resize(std::min(690, std::max(480, available.width() - 48)),
           std::min(670, std::max(420, available.height() - 72)));
  } else {
    resize(690, 670);
  }
#endif  // __linux__
  RecordCurrentStateAsApplied();
  suppress_apply_button_update_ = false;
  EnableApplyButton();
}

commands::Output::ConfigUpdateResult ConfigDialog::SetConfig(
    const config::Config& config, config::Config* committed) {
  if (!server_config_snapshot_) {
    return commands::Output::CONFIG_UPDATE_UNKNOWN;
  }
  if (!client_->CheckVersionOrRestartServer()) {
    return commands::Output::CONFIG_UPDATE_FAILED;
  }
  return client_->CompareAndSetConfig(*server_config_snapshot_, config,
                                      committed);
}

ConfigDialog::~ConfigDialog() {
  // The child widgets are deleted after this, and an editor that still has
  // focus (an English app name being typed, a table cell) commits its text
  // while it goes. Nothing of this dialog may run from here on: no slot, no
  // lambda, and no event filter on the application.
  if (QCoreApplication *application = QCoreApplication::instance()) {
    application->removeEventFilter(this);
  }
  // The style hints are not a child: their colour scheme signal reaches the
  // previews of this dialog.
  if (QGuiApplication::instance() != nullptr &&
      QGuiApplication::styleHints() != nullptr) {
    QObject::disconnect(QGuiApplication::styleHints(), nullptr, this, nullptr);
  }
  DisconnectChildrenFrom(this);
}

bool ConfigDialog::GetConfig(config::Config *config) {
  if (!client_->CheckVersionOrRestartServer()) {
    LOG(ERROR) << "CheckVersionOrRestartServer failed";
    return false;
  }

  if (!client_->GetConfig(config)) {
    LOG(ERROR) << "GetConfig failed";
    return false;
  }

  return true;
}

void ConfigDialog::Reload() {
  config::Config config;
  if (!GetConfig(&config)) {
    server_config_snapshot_.reset();
    QMessageBox::critical(this, windowTitle(),
                          tr("Failed to get current config values."));
  } else {
    server_config_snapshot_ = config;
  }

  const bool was_suppressed = suppress_apply_button_update_;
  suppress_apply_button_update_ = true;
  ConvertFromProto(config);
  UpdateDependentControls();
  suppress_apply_button_update_ = was_suppressed;
  initial_preedit_method_ = static_cast<int>(config.preedit_method());
  initial_use_keyboard_to_change_preedit_method_ =
      config.use_keyboard_to_change_preedit_method();
  initial_use_mode_indicator_ = config.use_mode_indicator();
  initial_windows_ime_icon_style_ =
      static_cast<int>(config.windows_ime_icon_style());

  initial_use_custom_preedit_text_color_ =
      config.use_custom_preedit_text_color();
  initial_preedit_text_color_ = config.preedit_text_color();

  initial_use_custom_preedit_background_color_ =
      config.use_custom_preedit_background_color();
  initial_preedit_background_color_ = config.preedit_background_color();

  initial_use_custom_preedit_underline_color_ =
      config.use_custom_preedit_underline_color();
  initial_preedit_underline_color_ = config.preedit_underline_color();

  initial_use_custom_preedit_target_text_color_ =
      config.use_custom_preedit_target_text_color();
  initial_preedit_target_text_color_ = config.preedit_target_text_color();

  initial_use_custom_preedit_target_background_color_ =
      config.use_custom_preedit_target_background_color();
  initial_preedit_target_background_color_ =
      config.preedit_target_background_color();

  initial_use_custom_preedit_target_underline_color_ =
      config.use_custom_preedit_target_underline_color();
  initial_preedit_target_underline_color_ =
      config.preedit_target_underline_color();

  initial_use_custom_zenz_live_correction_text_color_ =
      config.use_custom_zenz_live_correction_text_color();
  initial_zenz_live_correction_text_color_ =
      config.zenz_live_correction_text_color();
  initial_use_custom_zenz_live_correction_background_color_ =
      config.use_custom_zenz_live_correction_background_color();
  initial_zenz_live_correction_background_color_ =
      config.zenz_live_correction_background_color();
  initial_use_custom_zenz_live_correction_underline_color_ =
      config.use_custom_zenz_live_correction_underline_color();
  initial_zenz_live_correction_underline_color_ =
      config.zenz_live_correction_underline_color();
}

#ifdef _WIN32
namespace {
// Forward declarations for Windows TSF profile icon update.  Definitions are
// placed near other local helpers below.
QString TrConfigDialog(const char* source);
bool IsTsfProfileIconCurrent(config::Config::WindowsImeIconStyle style);
bool ApplyTsfProfileIconStyle(config::Config::WindowsImeIconStyle style,
                              bool* refresh_succeeded);
bool RefreshTsfProfileIcon();
}  // namespace
#endif  // _WIN32

bool ConfigDialog::Update() {
  if (zenzDeferredPresentationTimeoutSpinBox->value() < 50) {
    QMessageBox::warning(
        this, windowTitle(),
        tr("Zenz correction maximum wait must be at least 50 ms."));
    zenzDeferredPresentationTimeoutSpinBox->setFocus();
    zenzDeferredPresentationTimeoutSpinBox->selectAll();
    return false;
  }

  config::Config config;
  ConvertToProto(&config);
  if (config.enable_external_dictionary() &&
      config.external_dictionary_paths_size() == 0) {
    QMessageBox::warning(this, windowTitle(),
                         UiText("Add an external dictionary file.", "外部辞書ファイルを追加してください。"));
    return false;
  }

  if (config.session_keymap() == config::Config::CUSTOM &&
      config.custom_keymap_table().empty()) {
    QMessageBox::warning(this, windowTitle(),
                         tr("The current custom keymap table is empty. "
                            "When custom keymap is selected, "
                            "you must customize it."));
    return false;
  }

  // The immutable server snapshot is independent of staged editor state.
  // Compare and save in a single server operation, not two IPC requests.
  config::Config committed;
  const auto result = SetConfig(config, &committed);
  if (result == commands::Output::CONFIG_UPDATE_CONFLICT) {
    QMessageBox::warning(
        this, windowTitle(),
        UiText("The Oshiruko settings changed while you were editing.\n"
               "So nothing is overwritten, open the settings again.",
               "編集中に Oshiruko の設定が更新されました。"
               "\n変更内容の上書きを防ぐため、設定画面を開き直してください。"));
    return false;
  }
  if (result == commands::Output::CONFIG_UPDATE_UNKNOWN) {
    server_config_snapshot_.reset();
    QMessageBox::warning(
        this, windowTitle(),
        UiText("Could not check the current settings or whether they were "
               "saved.\nOpen the settings again and check them.",
               "現在の設定または保存結果を確認できませんでした。"
               "\n設定画面を開き直し、現在の設定を確認してください。"));
    return false;
  }
  if (result != commands::Output::CONFIG_UPDATE_SUCCESS) {
    QMessageBox::critical(this, windowTitle(), tr("Failed to update config"));
    return false;
  }

  // Always adopt the exact server snapshot. Rebuild controls only if the
  // server actually corrected values, not for metadata or zero verbose level.
  const bool refresh_display =
      config::ConfigHandler::RequiresDisplayRefresh(config, committed);
  server_config_snapshot_ = committed;
  base_config_ = committed;
  config = std::move(committed);
  if (refresh_display) {
    const bool was_suppressed = suppress_apply_button_update_;
    suppress_apply_button_update_ = true;
#ifdef __APPLE__
    // ConvertFromProto also reads the login item, which is not part of Config.
    const bool requested_startup = startupCheckBox->isChecked();
#endif  // __APPLE__
    ConvertFromProto(config);
    UpdateDependentControls();
#ifdef __APPLE__
    startupCheckBox->setChecked(requested_startup);
#endif  // __APPLE__
    suppress_apply_button_update_ = was_suppressed;
  }

  const bool preedit_setting_changed =
      (initial_preedit_method_ != static_cast<int>(config.preedit_method())) ||
      (initial_use_keyboard_to_change_preedit_method_ !=
       config.use_keyboard_to_change_preedit_method());

  const bool use_mode_indicator_changed =
      (initial_use_mode_indicator_ != config.use_mode_indicator());

#ifdef _WIN32
  const bool windows_ime_icon_style_changed =
      (initial_windows_ime_icon_style_ !=
       static_cast<int>(config.windows_ime_icon_style()));
  const bool windows_ime_icon_registry_mismatch =
      !IsTsfProfileIconCurrent(config.windows_ime_icon_style());
#endif  // _WIN32

  const bool preedit_display_color_changed =
      initial_use_custom_preedit_text_color_ !=
          config.use_custom_preedit_text_color() ||
      initial_preedit_text_color_ != config.preedit_text_color() ||
      initial_use_custom_preedit_background_color_ !=
          config.use_custom_preedit_background_color() ||
      initial_preedit_background_color_ !=
          config.preedit_background_color() ||
      initial_use_custom_preedit_underline_color_ !=
          config.use_custom_preedit_underline_color() ||
      initial_preedit_underline_color_ !=
          config.preedit_underline_color() ||
      initial_use_custom_preedit_target_text_color_ !=
          config.use_custom_preedit_target_text_color() ||
      initial_preedit_target_text_color_ !=
          config.preedit_target_text_color() ||
      initial_use_custom_preedit_target_background_color_ !=
          config.use_custom_preedit_target_background_color() ||
      initial_preedit_target_background_color_ !=
          config.preedit_target_background_color() ||
      initial_use_custom_preedit_target_underline_color_ !=
          config.use_custom_preedit_target_underline_color() ||
      initial_preedit_target_underline_color_ !=
          config.preedit_target_underline_color() ||
      initial_use_custom_zenz_live_correction_text_color_ !=
          config.use_custom_zenz_live_correction_text_color() ||
      initial_zenz_live_correction_text_color_ !=
          config.zenz_live_correction_text_color() ||
      initial_use_custom_zenz_live_correction_background_color_ !=
          config.use_custom_zenz_live_correction_background_color() ||
      initial_zenz_live_correction_background_color_ !=
          config.zenz_live_correction_background_color() ||
      initial_use_custom_zenz_live_correction_underline_color_ !=
          config.use_custom_zenz_live_correction_underline_color() ||
      initial_zenz_live_correction_underline_color_ !=
          config.zenz_live_correction_underline_color();

#if defined(_WIN32)
  if (preedit_setting_changed) {
    QMessageBox::information(this, windowTitle(),
                             tr("Romaji/Kana setting is enabled from"
                                " new applications."));
    initial_preedit_method_ = static_cast<int>(config.preedit_method());
    initial_use_keyboard_to_change_preedit_method_ =
        config.use_keyboard_to_change_preedit_method();
  }
#endif  // _WIN32

#ifdef _WIN32
  if (use_mode_indicator_changed) {
    QMessageBox::information(this, windowTitle(),
                             tr("Input mode indicator setting is enabled from"
                                " new applications."));
    initial_use_mode_indicator_ = config.use_mode_indicator();
  }

#ifdef _WIN32
  if (windows_ime_icon_style_changed || windows_ime_icon_registry_mismatch) {
    const bool update_succeeded = ApplyTsfProfileIconStyle(
        config.windows_ime_icon_style(), nullptr);

    QMessageBox::information(
        this, windowTitle(),
        update_succeeded
            ? TrConfigDialog(
                  "IME icon setting has been applied to Windows. "
                  "The taskbar and IME list icons may not update immediately. "
                  "If they do not update, restart Windows.")
            : TrConfigDialog("IME icon setting has been saved, but it could not be "
                             "applied to Windows. If you canceled administrator approval, "
                             "click Apply again."));
    initial_windows_ime_icon_style_ =
        static_cast<int>(config.windows_ime_icon_style());
  }
#endif  // _WIN32

  if (preedit_display_color_changed) {
    NotifyDisplayAttributeUpdate();

    initial_use_custom_preedit_text_color_ =
        config.use_custom_preedit_text_color();
    initial_preedit_text_color_ = config.preedit_text_color();

    initial_use_custom_preedit_background_color_ =
        config.use_custom_preedit_background_color();
    initial_preedit_background_color_ = config.preedit_background_color();

    initial_use_custom_preedit_underline_color_ =
        config.use_custom_preedit_underline_color();
    initial_preedit_underline_color_ = config.preedit_underline_color();

    initial_use_custom_preedit_target_text_color_ =
        config.use_custom_preedit_target_text_color();
    initial_preedit_target_text_color_ = config.preedit_target_text_color();

    initial_use_custom_preedit_target_background_color_ =
        config.use_custom_preedit_target_background_color();
    initial_preedit_target_background_color_ =
        config.preedit_target_background_color();

    initial_use_custom_preedit_target_underline_color_ =
        config.use_custom_preedit_target_underline_color();
    initial_preedit_target_underline_color_ =
        config.preedit_target_underline_color();

    initial_use_custom_zenz_live_correction_text_color_ =
        config.use_custom_zenz_live_correction_text_color();
    initial_zenz_live_correction_text_color_ =
        config.zenz_live_correction_text_color();
    initial_use_custom_zenz_live_correction_background_color_ =
        config.use_custom_zenz_live_correction_background_color();
    initial_zenz_live_correction_background_color_ =
        config.zenz_live_correction_background_color();
    initial_use_custom_zenz_live_correction_underline_color_ =
        config.use_custom_zenz_live_correction_underline_color();
    initial_zenz_live_correction_underline_color_ =
        config.zenz_live_correction_underline_color();
  }
#endif  // _WIN32

#ifdef _WIN32
  // SetIMEHotKeyDisabled already checks the current registry value.
  if (!WinUtil::SetIMEHotKeyDisabled(IMEHotKeyDisabledCheckBox->isChecked())) {
    LOG(ERROR) << "Failed to update IME HotKey status";
    // Config is already committed. Keep the OS operation retryable without
    // treating the committed config as pending edits.
    ConvertToProto(&last_applied_config_);
    initial_ime_hot_key_disabled_ = WinUtil::GetIMEHotKeyDisabled();
    EnableApplyButton();
    QMessageBox::warning(
        this, windowTitle(),
        UiText("The settings were saved, but the Windows IME hot key setting "
               "could not be applied.\nPlease apply again.",
               "設定は保存されましたが、Windows の IME ホットキー設定を"
               "反映できませんでした。\nもう一度適用してください。"));
    return false;
  }
#endif  // _WIN32

#ifdef __APPLE__
  if (startupCheckBox->isChecked()) {
    if (!MacUtil::CheckPrelauncherLoginItemStatus()) {
      MacUtil::AddPrelauncherLoginItem();
    }
  } else {
    if (MacUtil::CheckPrelauncherLoginItemStatus()) {
      MacUtil::RemovePrelauncherLoginItem();
    }
  }
#endif  // __APPLE__

  RecordCurrentStateAsApplied();
  EnableApplyButton();

  return true;
}

#define SET_COMBOBOX(combobox, enumname, field)                    \
  do {                                                             \
    (combobox)->setCurrentIndex(static_cast<int>(config.field())); \
  } while (0)

#define SET_CHECKBOX(checkbox, field)       \
  do {                                      \
    (checkbox)->setChecked(config.field()); \
  } while (0)

#define GET_COMBOBOX(combobox, enumname, field)                              \
  do {                                                                       \
    config->set_##field(                                                     \
        static_cast<config::Config_##enumname>((combobox)->currentIndex())); \
  } while (0)

#define GET_CHECKBOX(checkbox, field)             \
  do {                                            \
    config->set_##field((checkbox)->isChecked()); \
  } while (0)

namespace {

static constexpr int kPreeditMethodSize = 2;

constexpr uint32_t kDefaultPendingRomanDimnessPercent = 85;
constexpr uint32_t kMinPendingRomanDimnessPercent = 0;
constexpr uint32_t kMaxPendingRomanDimnessPercent = 100;

constexpr uint32_t kDefaultLiveConversionDelayMsec = 228;
constexpr uint32_t kMaxLiveConversionDelayMsec = 1000;
constexpr uint32_t kDefaultLiveConversionMinKeyLength = 2;
constexpr uint32_t kMinLiveConversionMinKeyLength = 1;
constexpr uint32_t kMaxLiveConversionMinKeyLength = 20;
constexpr uint32_t kDefaultZenzLiveCorrectionDelayMsec = 700;
constexpr uint32_t kMaxZenzLiveCorrectionDelayMsec = 5000;
constexpr uint32_t kDefaultZenzDeferredPresentationTimeoutMsec = 250;
constexpr uint32_t kMinZenzDeferredPresentationTimeoutMsec = 50;
constexpr uint32_t kMaxZenzDeferredPresentationTimeoutMsec = 3000;
constexpr uint32_t kDefaultZenzLiveCorrectionMinKeyLength = 2;
constexpr uint32_t kMinZenzLiveCorrectionMinKeyLength = 2;
constexpr uint32_t kMaxZenzLiveCorrectionMinKeyLength = 20;
constexpr uint32_t kMaxZenzLiveCorrectionRightContextLength = 128;
constexpr uint32_t kDefaultZenzAutoBlockMinimumRejectCount = 1;
constexpr uint32_t kMinZenzAutoBlockMinimumRejectCount = 1;
constexpr uint32_t kMaxZenzAutoBlockMinimumRejectCount = 999;
constexpr uint32_t kDefaultZenzAutoBlockMinimumRejectPercentage = 50;
constexpr uint32_t kMinZenzAutoBlockMinimumRejectPercentage = 1;
constexpr uint32_t kMaxZenzAutoBlockMinimumRejectPercentage = 100;

constexpr uint32_t kDefaultInputPreeditTextColor = 0xff5000;
constexpr uint32_t kDefaultInputPreeditBackgroundColor = 0xffffcc;
constexpr uint32_t kDefaultInputPreeditUnderlineColor = 0x30dcc8;

constexpr uint32_t kDefaultTargetPreeditTextColor = 0x000000;
constexpr uint32_t kDefaultTargetPreeditBackgroundColor = 0xddeeff;
constexpr uint32_t kDefaultTargetPreeditUnderlineColor = 0xc1a5ab;

constexpr uint32_t kDefaultZenzPreeditTextColor = 0x000000;
constexpr uint32_t kDefaultZenzPreeditBackgroundColor = 0xddeeff;
constexpr uint32_t kDefaultZenzPreeditUnderlineColor = 0xc4dc6c;

const config::Config::WindowsModeIndicatorCustomStyle&
GetDefaultModeIndicatorCustomStyle() {
  static const config::Config::WindowsModeIndicatorCustomStyle style;
  return style;
}

// BalloonImage uses a direct 2-D Gaussian convolution. Keep the custom
// indicator blur range close to its 4 px default to avoid disproportionate
// redraw cost, especially on high-DPI displays.
constexpr int kMaxModeIndicatorShadowBlur = 6;

constexpr int kDefaultRendererFontWeight = 400;
constexpr int kMinRendererFontWeight = 100;
constexpr int kMaxRendererFontWeight = 900;
constexpr int kRendererFontWeightStep = 100;

QColor RgbHexToQColor(const uint32_t rgb) {
  return QColor((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff);
}

uint32_t QColorToRgbHex(const QColor &color) {
  return (static_cast<uint32_t>(color.red()) << 16) |
         (static_cast<uint32_t>(color.green()) << 8) |
         static_cast<uint32_t>(color.blue());
}

QString RgbHexText(const uint32_t rgb) {
  return QString("#%1").arg(rgb, 6, 16, QLatin1Char('0')).toUpper();
}

void SetColorButton(QPushButton *button, const uint32_t rgb) {
  if (button == nullptr) {
    return;
  }

  const QString background = RgbHexText(rgb);

  const int r = static_cast<int>((rgb >> 16) & 0xff);
  const int g = static_cast<int>((rgb >> 8) & 0xff);
  const int b = static_cast<int>(rgb & 0xff);
  const int luminance = (r * 299 + g * 587 + b * 114) / 1000;
  const QString foreground =
      luminance < 128 ? QStringLiteral("#ffffff") : QStringLiteral("#000000");

  button->setProperty("rgb", rgb);
  button->setText(background);
  button->setStyleSheet(
      QString("background-color: %1; color: %2;")
          .arg(background, foreground));
}

uint32_t GetColorButtonRgb(const QPushButton *button,
                           const uint32_t default_rgb) {
  if (button == nullptr) {
    return default_rgb;
  }

  const QVariant value = button->property("rgb");
  if (!value.isValid()) {
    return default_rgb;
  }

  return value.toUInt();
}

struct CandidateWindowPaletteDefaults {
  uint32_t background_color;
  uint32_t text_color;
  uint32_t selected_background_color;
  uint32_t selected_border_color;
  uint32_t border_color;
  uint32_t shortcut_text_color;
  uint32_t shortcut_background_color;
  uint32_t description_text_color;
  uint32_t footer_text_color;
  uint32_t footer_background_color;
  uint32_t footer_border_color;
  uint32_t scrollbar_background_color;
  uint32_t scrollbar_indicator_color;
};

struct RubyWindowPaletteDefaults {
  uint32_t background_color;
  uint32_t text_color;
  uint32_t border_color;
};

// Built-in colours: the Material 3 green scheme of the renderer, read from the
// same table (renderer/renderer_material_theme.cc), so the dialog and the
// renderer cannot drift apart. These are also the starting colours of CUSTOM.
CandidateWindowPaletteDefaults MaterialCandidatePaletteDefaults(bool dark) {
  const renderer::MaterialCandidatePalette palette =
      renderer::GetMaterialCandidatePalette(renderer::MaterialSeed::kGreen,
                                            dark);
  return {palette.colors[0],  palette.colors[1],  palette.colors[2],
          palette.colors[3],  palette.colors[4],  palette.colors[5],
          palette.colors[6],  palette.colors[7],  palette.colors[8],
          palette.colors[9],  palette.colors[10], palette.colors[11],
          palette.colors[12]};
}

RubyWindowPaletteDefaults MaterialRubyPaletteDefaults(bool dark) {
  const renderer::MaterialRubyPalette palette =
      renderer::GetMaterialRubyPalette(renderer::MaterialSeed::kGreen, dark);
  return {palette.background_color, palette.text_color, palette.border_color};
}

const CandidateWindowPaletteDefaults kLightCandidatePalette =
    MaterialCandidatePaletteDefaults(false);
const CandidateWindowPaletteDefaults kDarkCandidatePalette =
    MaterialCandidatePaletteDefaults(true);
const RubyWindowPaletteDefaults kLightRubyPalette =
    MaterialRubyPaletteDefaults(false);
const RubyWindowPaletteDefaults kDarkRubyPalette =
    MaterialRubyPaletteDefaults(true);

constexpr const char* kCandidatePaletteButtonNames[] = {
    "BackgroundColorButton", "TextColorButton", "SelectedBackgroundColorButton",
    "SelectedBorderColorButton", "BorderColorButton", "ShortcutTextColorButton",
    "ShortcutBackgroundColorButton", "DescriptionTextColorButton",
    "FooterTextColorButton", "FooterBackgroundColorButton",
    "FooterBorderColorButton", "ScrollbarBackgroundColorButton",
    "ScrollbarIndicatorColorButton"};

constexpr const char* kRubyPaletteButtonNames[] = {
    "BackgroundColorButton", "TextColorButton", "BorderColorButton"};

QComboBox* FindComboBox(const QObject* parent, const char* name) {
  return parent->findChild<QComboBox*>(QString::fromLatin1(name));
}

QSpinBox* FindSpinBox(const QObject* parent, const char* name) {
  return parent->findChild<QSpinBox*>(QString::fromLatin1(name));
}
QString TrConfigDialog(const char* source) {
  return QCoreApplication::translate("ConfigDialog", source);
}

int NormalizeRendererFontWeight(uint32_t weight) {
  const uint32_t clamped_weight =
      std::clamp(weight, static_cast<uint32_t>(kMinRendererFontWeight),
                 static_cast<uint32_t>(kMaxRendererFontWeight));
  const int clamped = static_cast<int>(clamped_weight);
  return ((clamped + kRendererFontWeightStep / 2) /
          kRendererFontWeightStep) *
         kRendererFontWeightStep;
}

void InitializeRendererFontWeightComboBox(QComboBox* combo) {
  if (combo == nullptr) {
    return;
  }
  combo->addItem(TrConfigDialog("Thin (100)"), 100);
  combo->addItem(TrConfigDialog("Extra Light (200)"), 200);
  combo->addItem(TrConfigDialog("Light (300)"), 300);
  combo->addItem(TrConfigDialog("Regular (400)"), 400);
  combo->addItem(TrConfigDialog("Medium (500)"), 500);
  combo->addItem(TrConfigDialog("SemiBold (600)"), 600);
  combo->addItem(TrConfigDialog("Bold (700)"), 700);
  combo->addItem(TrConfigDialog("Extra Bold (800)"), 800);
  combo->addItem(TrConfigDialog("Black (900)"), 900);
  const int default_index = combo->findData(kDefaultRendererFontWeight);
  combo->setCurrentIndex(default_index >= 0 ? default_index : 0);
}

QPushButton* FindButton(const QObject* parent, const QString& name) {
  return parent->findChild<QPushButton*>(name);
}

void SetComboCurrentData(QComboBox* combo, int value) {
  if (combo == nullptr) {
    return;
  }
  const int index = combo->findData(value);
  combo->setCurrentIndex(index >= 0 ? index : 0);
}

int GetComboCurrentData(const QComboBox* combo, int default_value) {
  if (combo == nullptr) {
    return default_value;
  }
  const QVariant data = combo->currentData();
  return data.isValid() ? data.toInt() : default_value;
}

void SetCandidatePaletteButtons(QObject* parent, const QString& prefix,
                                const CandidateWindowPaletteDefaults& palette) {
  const uint32_t values[] = {
      palette.background_color,
      palette.text_color,
      palette.selected_background_color,
      palette.selected_border_color,
      palette.border_color,
      palette.shortcut_text_color,
      palette.shortcut_background_color,
      palette.description_text_color,
      palette.footer_text_color,
      palette.footer_background_color,
      palette.footer_border_color,
      palette.scrollbar_background_color,
      palette.scrollbar_indicator_color,
  };
  for (size_t i = 0; i < std::size(kCandidatePaletteButtonNames); ++i) {
    SetColorButton(FindButton(parent, prefix + kCandidatePaletteButtonNames[i]),
                   values[i]);
  }
}

CandidateWindowPaletteDefaults GetCandidatePaletteButtons(
    const QObject* parent, const QString& prefix,
    const CandidateWindowPaletteDefaults& defaults) {
  CandidateWindowPaletteDefaults palette = defaults;
  uint32_t* values[] = {
      &palette.background_color,
      &palette.text_color,
      &palette.selected_background_color,
      &palette.selected_border_color,
      &palette.border_color,
      &palette.shortcut_text_color,
      &palette.shortcut_background_color,
      &palette.description_text_color,
      &palette.footer_text_color,
      &palette.footer_background_color,
      &palette.footer_border_color,
      &palette.scrollbar_background_color,
      &palette.scrollbar_indicator_color,
  };
  for (size_t i = 0; i < std::size(kCandidatePaletteButtonNames); ++i) {
    *values[i] = GetColorButtonRgb(
        FindButton(parent, prefix + kCandidatePaletteButtonNames[i]),
        *values[i]);
  }
  return palette;
}

// Preserve optional palette field presence when the controls have not
// actually changed any of the 13 stored colors.  A default-only read must not
// create a new message in base_config_ on an unrelated Apply operation.
bool CandidatePaletteMatchesProto(
    const CandidateWindowPaletteDefaults& colors,
    const config::Config::CandidateWindowColorPalette& proto) {
  return colors.background_color == proto.background_color() &&
         colors.text_color == proto.text_color() &&
         colors.selected_background_color == proto.selected_background_color() &&
         colors.selected_border_color == proto.selected_border_color() &&
         colors.border_color == proto.border_color() &&
         colors.shortcut_text_color == proto.shortcut_text_color() &&
         colors.shortcut_background_color == proto.shortcut_background_color() &&
         colors.description_text_color == proto.description_text_color() &&
         colors.footer_text_color == proto.footer_text_color() &&
         colors.footer_background_color == proto.footer_background_color() &&
         colors.footer_border_color == proto.footer_border_color() &&
         colors.scrollbar_background_color == proto.scrollbar_background_color() &&
         colors.scrollbar_indicator_color == proto.scrollbar_indicator_color();
}

// The theme of the candidate window as stored, including a profile that only
// has the older dark-mode switch.
int StoredCandidateWindowTheme(const config::Config& config) {
  if (config.has_candidate_window_color_theme()) {
    return static_cast<int>(config.candidate_window_color_theme());
  }
  if (config.has_use_dark_mode_candidate_window()) {
    return static_cast<int>(config.use_dark_mode_candidate_window()
                                ? config::Config::RENDERER_WINDOW_COLOR_DARK
                                : config::Config::RENDERER_WINDOW_COLOR_LIGHT);
  }
  return static_cast<int>(config::Config::RENDERER_WINDOW_COLOR_AUTO);
}

// Writes the themes the controls show, but leaves a theme that did not change
// as it is stored (absent, or only in the older dark-mode switch).
void SaveWindowThemes(int candidate, const int* suggest, const int* ruby,
                      config::Config* config) {
  if (candidate != StoredCandidateWindowTheme(*config)) {
    config->set_candidate_window_color_theme(
        static_cast<config::Config::RendererWindowColorTheme>(candidate));
    config->set_use_dark_mode_candidate_window(
        candidate == static_cast<int>(config::Config::RENDERER_WINDOW_COLOR_DARK));
  }
  if (suggest != nullptr &&
      *suggest != static_cast<int>(config->suggest_window_color_theme())) {
    config->set_suggest_window_color_theme(
        static_cast<config::Config::RendererWindowColorTheme>(*suggest));
  }
  if (ruby != nullptr &&
      *ruby != static_cast<int>(config->ruby_window_color_theme())) {
    config->set_ruby_window_color_theme(
        static_cast<config::Config::RendererWindowColorTheme>(*ruby));
  }
}

// The value a spin box is loaded with for a stored uint32: a value above INT_MAX
// must reach the box as a large number, which the box clamps to its maximum
// (as the renderer does), not wrap to a negative one that becomes the minimum.
int SpinValueOf(uint32_t stored) {
  return static_cast<int>(
      std::min<uint32_t>(stored, std::numeric_limits<int>::max()));
}

// The Appearance page writes a field only when its control shows something
// other than what the stored value shows. Opening the dialog and pressing OK
// or Apply without a change then leaves the stored profile as it is: a field
// that was absent stays absent (so a later change of a default still reaches
// the profile), and a value outside the current limits is kept (older versions
// allowed 0-24 px and 20-100 %; the renderer clamps it when drawing). The field
// is written once the user picks another value.
//
// Writes the value of |spin| unless the control only shows the stored value
// moved into its range. |stored| is the stored value as the control is loaded
// with it (for the shadow angle, already reduced modulo 360).
template <typename Setter>
void SaveSpinUnlessClamped(const QSpinBox* spin, int64_t stored,
                           Setter set_value) {
  if (spin == nullptr) {
    return;
  }
  const int64_t shown = std::clamp<int64_t>(stored, spin->minimum(),
                                            spin->maximum());
  if (spin->value() != shown) {
    set_value(spin->value());
  }
}

// The twin for a combo box with numeric item data (enums, font weights).
// |stored| is the stored value as the control is loaded with it; a value that
// has no item shows the first item.
template <typename Setter>
void SaveComboUnlessShown(const QComboBox* combo, int stored,
                          Setter set_value) {
  if (combo == nullptr) {
    return;
  }
  const int index = std::max(combo->findData(stored), 0);
  const int shown = combo->itemData(index).toInt();
  const QVariant current = combo->currentData();
  if (current.isValid() && current.toInt() != shown) {
    set_value(current.toInt());
  }
}

// The twin for a font combo box, whose item data is the family name (empty for
// "default font").
template <typename Setter>
void SaveFontUnlessShown(const QComboBox* combo, const std::string& stored,
                         Setter set_value) {
  if (combo == nullptr) {
    return;
  }
  const QString current = combo->currentData().toString();
  if (current != QString::fromStdString(stored)) {
    set_value(current.toStdString());
  }
}

// The twin for a colour button.
template <typename Setter>
void SaveColorUnlessShown(const QPushButton* button, uint32_t stored,
                          Setter set_value) {
  const uint32_t current = GetColorButtonRgb(button, stored);
  if (current != stored) {
    set_value(current);
  }
}

void SetRubyPaletteButtons(QObject* parent, const QString& prefix,
                           const RubyWindowPaletteDefaults& palette) {
  const uint32_t values[] = {palette.background_color, palette.text_color,
                             palette.border_color};
  for (size_t i = 0; i < std::size(kRubyPaletteButtonNames); ++i) {
    SetColorButton(FindButton(parent, prefix + kRubyPaletteButtonNames[i]),
                   values[i]);
  }
}

RubyWindowPaletteDefaults GetRubyPaletteButtons(
    const QObject* parent, const QString& prefix,
    const RubyWindowPaletteDefaults& defaults) {
  RubyWindowPaletteDefaults palette = defaults;
  uint32_t* values[] = {&palette.background_color, &palette.text_color,
                        &palette.border_color};
  for (size_t i = 0; i < std::size(kRubyPaletteButtonNames); ++i) {
    *values[i] = GetColorButtonRgb(
        FindButton(parent, prefix + kRubyPaletteButtonNames[i]), *values[i]);
  }
  return palette;
}

void SetCandidatePaletteButtonsFromProto(
    QObject* parent, const QString& prefix,
    const config::Config::CandidateWindowColorPalette& proto) {
  SetCandidatePaletteButtons(
      parent, prefix,
      {proto.background_color(), proto.text_color(),
       proto.selected_background_color(), proto.selected_border_color(),
       proto.border_color(), proto.shortcut_text_color(),
       proto.shortcut_background_color(), proto.description_text_color(),
       proto.footer_text_color(), proto.footer_background_color(),
       proto.footer_border_color(), proto.scrollbar_background_color(),
       proto.scrollbar_indicator_color()});
}

void SetRubyPaletteButtonsFromProto(
    QObject* parent, const QString& prefix,
    const config::Config::RubyWindowColorPalette& proto) {
  SetRubyPaletteButtons(parent, prefix,
                        {proto.background_color(), proto.text_color(),
                         proto.border_color()});
}

void SaveCandidatePaletteToProto(
    const QObject* parent, const QString& prefix,
    config::Config::CandidateWindowColorPalette* proto) {
  const CandidateWindowPaletteDefaults palette =
      GetCandidatePaletteButtons(parent, prefix, kLightCandidatePalette);
  proto->set_background_color(palette.background_color);
  proto->set_text_color(palette.text_color);
  proto->set_selected_background_color(palette.selected_background_color);
  proto->set_selected_border_color(palette.selected_border_color);
  proto->set_border_color(palette.border_color);
  proto->set_shortcut_text_color(palette.shortcut_text_color);
  proto->set_shortcut_background_color(palette.shortcut_background_color);
  proto->set_description_text_color(palette.description_text_color);
  proto->set_footer_text_color(palette.footer_text_color);
  proto->set_footer_background_color(palette.footer_background_color);
  proto->set_footer_border_color(palette.footer_border_color);
  proto->set_scrollbar_background_color(palette.scrollbar_background_color);
  proto->set_scrollbar_indicator_color(palette.scrollbar_indicator_color);
}

void SaveRubyPaletteToProto(const QObject* parent, const QString& prefix,
                            config::Config::RubyWindowColorPalette* proto) {
  const RubyWindowPaletteDefaults palette =
      GetRubyPaletteButtons(parent, prefix, kLightRubyPalette);
  proto->set_background_color(palette.background_color);
  proto->set_text_color(palette.text_color);
  proto->set_border_color(palette.border_color);
}

// The ruby twin of CandidatePaletteMatchesProto: the palette is saved only
// when a chip differs from the stored (or default) colours.
bool RubyPaletteMatchesProto(
    const RubyWindowPaletteDefaults& colors,
    const config::Config::RubyWindowColorPalette& proto) {
  return colors.background_color == proto.background_color() &&
         colors.text_color == proto.text_color() &&
         colors.border_color == proto.border_color();
}

QString ToQString(absl::string_view s) {
  return QString::fromUtf8(s.data(), static_cast<int>(s.size()));
}

QString FeedbackReasonLabel(absl::string_view reason) {
  if (reason == "feedback_preferred") {
    return UiText("Preferred", "優先スコアあり");
  }
  if (reason == "feedback_hard_rejected") {
    return UiText("Blocked by you", "手動ブロック中");
  }
  if (reason == "feedback_auto_blocked") {
    return UiText("Blocked automatically", "自動ブロック中");
  }
  if (reason == "feedback_reject_count_dominant") {
    return UiText("Mostly rejected", "却下数優勢");
  }
  if (reason == "feedback_rejected" || reason == "feedback_downgraded") {
    return UiText("Ranked lower", "却下スコアあり");
  }
  return UiText("Neutral", "中立");
}

void SetTableItem(QTableWidget* table,
                  int row,
                  int column,
                  const QString& text) {
  QTableWidgetItem* item = new QTableWidgetItem(text);
  item->setFlags(item->flags() & ~Qt::ItemIsEditable);
  table->setItem(row, column, item);
}

void ShowInformation(QWidget* parent,
                             const QString& title,
                             const QString& text) {
  QMessageBox message_box(parent);
  message_box.setWindowTitle(title);
  message_box.setIcon(QMessageBox::Information);
  message_box.setText(text);

  QPushButton* ok_button =
      message_box.addButton(QString::fromUtf8("OK"),
                            QMessageBox::AcceptRole);
  message_box.setDefaultButton(ok_button);
  message_box.exec();
}

void ShowLongInformation(QWidget* parent,
                                 const QString& title,
                                 const QString& text) {
  QDialog dialog(parent);
  dialog.setWindowTitle(title);
  dialog.setModal(true);

  QVBoxLayout* root_layout = new QVBoxLayout(&dialog);

  QPlainTextEdit* text_view = new QPlainTextEdit(&dialog);
  text_view->setPlainText(text);
  text_view->setReadOnly(true);
  text_view->setFrameShape(QFrame::NoFrame);
  text_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  text_view->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  text_view->setLineWrapMode(QPlainTextEdit::WidgetWidth);
  root_layout->addWidget(text_view, 1);

  QDialogButtonBox* button_box =
      new QDialogButtonBox(QDialogButtonBox::Ok, &dialog);
  if (QPushButton* ok_button = button_box->button(QDialogButtonBox::Ok)) {
    ok_button->setText(QString::fromUtf8("OK"));
    ok_button->setDefault(true);
  }
  QObject::connect(button_box, &QDialogButtonBox::accepted,
                   &dialog, &QDialog::accept);
  root_layout->addWidget(button_box);

  int dialog_width = 960;
  int dialog_height = 720;
  QScreen* screen = parent != nullptr ? parent->screen() : nullptr;
  if (screen != nullptr) {
    const QRect available = screen->availableGeometry();
    constexpr int kScreenMargin = 64;
    dialog_width = std::min(
        dialog_width, std::max(1, available.width() - kScreenMargin));
    dialog_height = std::min(
        dialog_height, std::max(1, available.height() - kScreenMargin));
    dialog.setMaximumSize(
        std::max(1, available.width() - kScreenMargin),
        std::max(1, available.height() - kScreenMargin));
  }

  dialog.resize(dialog_width, dialog_height);
  if (screen != nullptr) {
    const QRect available = screen->availableGeometry();
    dialog.move(
        available.left() + (available.width() - dialog.width()) / 2,
        available.top() + (available.height() - dialog.height()) / 2);
  }
  dialog.exec();
}

void ShowCritical(QWidget* parent,
                          const QString& title,
                          const QString& text) {
  QMessageBox message_box(parent);
  message_box.setWindowTitle(title);
  message_box.setIcon(QMessageBox::Critical);
  message_box.setText(text);

  QPushButton* ok_button =
      message_box.addButton(QString::fromUtf8("OK"),
                            QMessageBox::AcceptRole);
  message_box.setDefaultButton(ok_button);
  message_box.exec();
}

#ifdef _WIN32
int RunPowerShellScript(const std::wstring& script) {
  const std::wstring parameters =
      L"-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -Command \"" +
      script + L"\"";

  SHELLEXECUTEINFOW execute_info = {};
  execute_info.cbSize = sizeof(execute_info);
  execute_info.fMask = SEE_MASK_NOCLOSEPROCESS;
  execute_info.lpVerb = L"open";
  execute_info.lpFile = L"powershell.exe";
  execute_info.lpParameters = parameters.c_str();
  execute_info.nShow = SW_HIDE;

  if (!::ShellExecuteExW(&execute_info) ||
      execute_info.hProcess == nullptr) {
    return -1;
  }

  ::WaitForSingleObject(execute_info.hProcess, INFINITE);

  DWORD exit_code = 1;
  if (!::GetExitCodeProcess(execute_info.hProcess, &exit_code)) {
    ::CloseHandle(execute_info.hProcess);
    return -1;
  }

  ::CloseHandle(execute_info.hProcess);
  return static_cast<int>(exit_code);
}

std::wstring BuildSetDefaultImeScript(const std::wstring& mozkey_input_tip) {
  return std::wstring(
             L"$ErrorActionPreference='Stop';"
             L"$path='HKCU:\\Software\\Mozkey\\DefaultImeOverrideBackup';"

             // Read the current Windows default input method override.
             L"$current=Get-WinDefaultInputMethodOverride;"
             L"$currentTip='';"
             L"if ($null -ne $current -and "
             L"    -not [string]::IsNullOrWhiteSpace($current.InputMethodTip)) {"
             L"  $currentTip=[string]$current.InputMethodTip;"
             L"};"
             L"$mozkeyInputTip='") +
         mozkey_input_tip +
         std::wstring(
             L"';"

             // Do not overwrite an active backup.  This preserves the
             // original restore point even if the user presses the button
             // multiple times.
             L"$backupActive=0;"
             L"if (Test-Path $path) {"
             L"  $backup=Get-ItemProperty -Path $path;"
             L"  if ($backup.BackupActive -eq 1) { $backupActive=1 }"
             L"};"

             L"$alreadyMozkey=($currentTip -eq $mozkeyInputTip);"
             L"$list=Get-WinUserLanguageList;"
             L"$ja=@($list | Where-Object { $_.LanguageTag -eq 'ja' });"
             L"if ($ja.Count -ne 1) { throw 'Expected one Japanese language'; };"
             L"$currentTips=@($ja[0].InputMethodTips);"
             L"$alreadyFirst=($currentTips.Count -gt 0 -and "
             L"  $currentTips[0] -ieq $mozkeyInputTip);"
             L"$needsBackup=(-not $alreadyMozkey -or -not $alreadyFirst);"
             // Reject a missing or duplicated target before creating a
             // historical restore point.
             L"$matchingTips=@($currentTips | Where-Object { $_ -ieq $mozkeyInputTip });"
             L"if ($matchingTips.Count -ne 1) {"
             L"  throw 'Mozkey InputTip missing/duplicate';"
             L"};"
             // Reject malformed active backups before any persistent change.
             L"if ($backupActive -eq 1) {"
             L"  if ($null -eq $backup.WasEmpty -or"
             L"      [string]::IsNullOrWhiteSpace($backup.JapaneseInputMethodTips)) {"
             L"    throw 'Incomplete active default IME restore point';"
             L"  };"
             L"  $wasEmpty=[int]$backup.WasEmpty;"
             L"  if (($wasEmpty -ne 0 -and $wasEmpty -ne 1) -or"
             L"      ($wasEmpty -eq 0 -and"
             L"       [string]::IsNullOrWhiteSpace($backup.InputTip)) -or"
             L"      ($wasEmpty -eq 1 -and"
             L"       -not [string]::IsNullOrWhiteSpace($backup.InputTip))) {"
             L"    throw 'Invalid active default IME restore point';"
             L"  };"
             L"};"
             // An inactive key may contain an interrupted older backup.
             // Never overwrite it without explicit user inspection.
             L"if ((Test-Path -LiteralPath $path) -and $backupActive -ne 1) {"
             L"  throw 'Incomplete default IME restore point exists';"
             L"};"

             // Keep the first restore point, but never skip repairing an
             // already-selected override: it may not match the active TSF.
             // Back up even if override=Mozkey when this operation
             // will change Japanese IME ordering.
             L"if ($backupActive -ne 1 -and $needsBackup) {"
             L"if (!(Test-Path $path)) {"
             L"  New-Item -Path $path -Force | Out-Null;"
             L"};"

             // Save the current Windows default input method override.
             L"if ([string]::IsNullOrWhiteSpace($currentTip)) {"
             L"  New-ItemProperty -Path $path -Name WasEmpty -PropertyType DWord "
             L"    -Value 1 -Force | Out-Null;"
             L"  Remove-ItemProperty -Path $path -Name InputTip "
             L"    -ErrorAction SilentlyContinue;"
             L"} else {"
             L"  New-ItemProperty -Path $path -Name WasEmpty -PropertyType DWord "
             L"    -Value 0 -Force | Out-Null;"
             L"  New-ItemProperty -Path $path -Name InputTip -PropertyType String "
             L"    -Value $currentTip -Force | Out-Null;"
             L"};"

             // Save the current ja InputMethodTips order because
             // Set-WinDefaultInputMethodOverride may reorder the list.
             L"$list=Get-WinUserLanguageList;"
             L"$ja=$list | Where-Object { $_.LanguageTag -eq 'ja' } | "
             L"  Select-Object -First 1;"
             L"if ($null -ne $ja) {"
             L"  $tips=@($ja.InputMethodTips) -join '|';"
             L"  New-ItemProperty -Path $path -Name JapaneseInputMethodTips "
             L"    -PropertyType String -Value $tips -Force | Out-Null;"
             L"};"

             L"New-ItemProperty -Path $path -Name BackupActive "
             L"  -PropertyType DWord -Value 1 -Force | Out-Null;"
             // This phase only stores the historical restore point.
             // Persistent changes happen in BuildFinalizeDefaultImeScript,
             // which can roll back its own in-memory pre-attempt snapshot.
             L"};");
}

// A single PowerShell process owns the persistent changes and can restore
// its pre-attempt state if any write or verification fails. In particular,
// the historical Restore-button snapshot is never used as a transaction.
std::wstring BuildFinalizeDefaultImeScript(
    const std::wstring& mozkey_input_tip) {
  return std::wstring(
             L"$ErrorActionPreference='Stop';"
             L"$target='") + mozkey_input_tip +
         std::wstring(
             L"';"
             L"$originalOverride=Get-WinDefaultInputMethodOverride;"
             L"$originalTip='';"
             L"if ($null -ne $originalOverride) {"
             L"  $originalTip=[string]$originalOverride.InputMethodTip;"
             L"};"
             L"$list=Get-WinUserLanguageList;"
             L"$ja=@($list | Where-Object { $_.LanguageTag -eq 'ja' });"
             L"if ($ja.Count -ne 1) { throw 'Expected one Japanese language'; };"
             L"$tips=@($ja[0].InputMethodTips);"
             L"$matchingTips=@($tips | Where-Object { $_ -ieq $target });"
             L"if ($matchingTips.Count -ne 1) {"
             L"  throw 'Mozkey InputTip missing/duplicate';"
             L"};"
             L"$expected=@($target) + @($tips | Where-Object { $_ -ine $target });"
             // Include other-language flags, not just their TIP sequences.
             L"function OtherState($langs) {"
             L"  return (@($langs | Where-Object { $_.LanguageTag -ne 'ja' } | "
             L"    ForEach-Object {"
             L"      $_.LanguageTag + ':' + [string]$_.Autocorrect + ':' + "
             L"      [string]$_.Handwriting + ':' + "
             L"      [string]$_.Spellchecking + ':' + "
             L"      (@($_.InputMethodTips) -join '|')"
             L"    }) -join ';;');"
             L"};"
             L"$otherBefore=OtherState $list;"
             L"$languageOrderBefore=@($list | ForEach-Object { $_.LanguageTag }) -join '|';"
             L"$jaFlagsBefore=([string]$ja[0].Autocorrect + ':' + "
             L"[string]$ja[0].Handwriting + ':' + "
             L"[string]$ja[0].Spellchecking);"
             L"try {"
             L"  if (($tips -join '|') -ine ($expected -join '|')) {"
             L"    $ja[0].InputMethodTips.Clear();"
             L"    foreach ($tip in $expected) {"
             L"      $ja[0].InputMethodTips.Add($tip) | Out-Null;"
             L"    };"
             L"    $defaultImeWriteStarted=$true;"
             L"    Set-WinUserLanguageList -LanguageList $list -Force;"
             L"  };"
             L"  $defaultImeWriteStarted=$true;"
             L"  Set-WinDefaultInputMethodOverride -InputTip $target;"
             L"  $verify=Get-WinDefaultInputMethodOverride;"
             L"  if ($null -eq $verify -or $verify.InputMethodTip -ine $target) {"
             L"    throw 'Override verification failed';"
             L"  };"
             L"  $after=Get-WinUserLanguageList;"
             L"  $afterJa=@($after | Where-Object { $_.LanguageTag -eq 'ja' });"
             L"  if ($afterJa.Count -ne 1 -or"
             L"      (@($afterJa[0].InputMethodTips) -join '|') -ine "
             L"      ($expected -join '|')) {"
             L"    throw 'Japanese IME order verification failed';"
             L"  };"
             L"  if ((OtherState $after) -cne $otherBefore -or"
             L"      (@($after | ForEach-Object { $_.LanguageTag }) -join '|')"
             L"      -cne $languageOrderBefore) {"
             L"    throw 'Other user languages changed';"
             L"  };"
             L"  $jaFlagsAfter=([string]$afterJa[0].Autocorrect + ':' + "
             L"    [string]$afterJa[0].Handwriting + ':' + "
             L"    [string]$afterJa[0].Spellchecking);"
             L"  if ($jaFlagsAfter -cne $jaFlagsBefore) {"
             L"    throw 'Japanese language flags changed';"
             L"  };"
             L"} catch {"
             L"  $failure=[string]$_.Exception.Message;"
             L"  try {"
             L"    $restore=Get-WinUserLanguageList;"
             L"    $restoreJa=@($restore | Where-Object { $_.LanguageTag -eq 'ja' });"
             L"    if ($restoreJa.Count -ne 1) {"
             L"      throw 'Cannot locate Japanese language for rollback';"
             L"    };"
             L"    $restoreFlags=([string]$restoreJa[0].Autocorrect + ':' + "
             L"      [string]$restoreJa[0].Handwriting + ':' + "
             L"      [string]$restoreJa[0].Spellchecking);"
             L"    if ((@($restoreJa[0].InputMethodTips) -join '|') -ine "
             L"        ($tips -join '|') -or"
             L"        (OtherState $restore) -cne $otherBefore -or"
             L"        (@($restore | ForEach-Object { $_.LanguageTag })"
             L"          -join '|') -cne $languageOrderBefore -or"
             L"        $restoreFlags -cne $jaFlagsBefore) {"
             // Use the pre-attempt language objects, not the mutated OS state.
             L"      $ja[0].InputMethodTips.Clear();"
             L"      foreach ($tip in $tips) {"
             L"        $ja[0].InputMethodTips.Add($tip) | Out-Null;"
             L"      };"
             L"      Set-WinUserLanguageList -LanguageList $list -Force;"
             L"    };"
             L"    if ([string]::IsNullOrWhiteSpace($originalTip)) {"
             L"      Set-WinDefaultInputMethodOverride;"
             L"    } else {"
             L"      Set-WinDefaultInputMethodOverride -InputTip $originalTip;"
             L"    };"
             L"    $backOverride=Get-WinDefaultInputMethodOverride;"
             L"    $backTip='';"
             L"    if ($null -ne $backOverride) {"
             L"      $backTip=[string]$backOverride.InputMethodTip;"
             L"    };"
             L"    if ($backTip -ine $originalTip) {"
             L"      throw 'Override rollback verification failed';"
             L"    };"
             L"    $back=Get-WinUserLanguageList;"
             L"    $backJa=@($back | Where-Object { $_.LanguageTag -eq 'ja' });"
             L"    if ($backJa.Count -ne 1 -or"
             L"        (@($backJa[0].InputMethodTips) -join '|') -ine"
             L"        ($tips -join '|') -or"
             L"        (OtherState $back) -cne $otherBefore -or"
             L"        (@($back | ForEach-Object { $_.LanguageTag }) -join '|')"
             L"          -cne $languageOrderBefore) {"
             L"      throw 'Language rollback verification failed';"
             L"    };"
             L"    $backFlags=([string]$backJa[0].Autocorrect + ':' + "
             L"      [string]$backJa[0].Handwriting + ':' + "
             L"      [string]$backJa[0].Spellchecking);"
             L"    if ($backFlags -cne $jaFlagsBefore) {"
             L"      throw 'Japanese flags rollback verification failed';"
             L"    };"
             L"  } catch {"
             L"    throw ('SET_FAILED_ROLLBACK_FAILED: ' + $failure +"
             L"           '; rollback: ' + $_.Exception.Message);"
             L"  };"
             L"  $defaultImeRollbackVerified=$true;"
             L"  throw ('SET_FAILED_ROLLBACK_VERIFIED: ' + $failure);"
             L"};");
}

// Keep backup creation and persistent settings in the same PowerShell
// invocation. A new restore point is discarded only if no persistent write
// occurred or a write failure's rollback was verified. Pre-existing points
// are never discarded here.
std::wstring BuildSafeSetDefaultImeScript(
    const std::wstring& mozkey_input_tip) {
  return std::wstring(
             L"$ErrorActionPreference='Stop';"
             L"$backupPath='HKCU:\\Software\\Mozkey\\DefaultImeOverrideBackup';"
             L"$backupExisted=Test-Path -LiteralPath $backupPath;"
             L"$defaultImeWriteStarted=$false;"
             L"$defaultImeRollbackVerified=$false;"
             L"try {") +
         BuildSetDefaultImeScript(mozkey_input_tip) +
         BuildFinalizeDefaultImeScript(mozkey_input_tip) +
         std::wstring(
             L"} catch {"
             L"  $failure=[string]$_.Exception.Message;"
             L"  if (-not $backupExisted -and"
             L"      (-not $defaultImeWriteStarted -or"
             L"       $defaultImeRollbackVerified) -and"
             L"      (Test-Path -LiteralPath $backupPath)) {"
             L"    try {"
             L"      Remove-Item -LiteralPath $backupPath -Recurse -Force"
             L"        -ErrorAction Stop;"
             L"    } catch {"
             L"      throw ('SET_BACKUP_CLEANUP_FAILED: ' + $failure +"
             L"        '; cleanup: ' + $_.Exception.Message);"
             L"    };"
             L"  };"
             L"  throw;"
             L"};");
}

std::wstring BuildRestoreDefaultImeScript() {
  // Preflight rejects malformed/stale restore points before any write.
  // The restore-point key is consumed only after all settings are verified.
  // If a write fails, restore the pre-attempt state instead of assuming the
  // historical backup is an appropriate transaction rollback target.
  return
      L"$ErrorActionPreference='Stop';"
      L"$path='HKCU:\\Software\\Mozkey\\DefaultImeOverrideBackup';"
      L"if (!(Test-Path -LiteralPath $path)) { exit 2; };"
      L"$backup=Get-ItemProperty -LiteralPath $path;"
      L"if ($backup.BackupActive -ne 1) { exit 2; };"
      L"if ($null -eq $backup.WasEmpty) { throw 'Invalid restore point: WasEmpty missing'; };"
      L"$wasEmpty=[int]$backup.WasEmpty;"
      L"if ($wasEmpty -ne 0 -and $wasEmpty -ne 1) { throw 'Invalid restore point: WasEmpty'; };"
      L"$savedOverride=[string]$backup.InputTip;"
      L"if ($wasEmpty -eq 0 -and [string]::IsNullOrWhiteSpace($savedOverride)) { throw 'Invalid restore point: missing override'; };"
      L"if ($wasEmpty -eq 1 -and -not [string]::IsNullOrWhiteSpace($savedOverride)) { throw 'Invalid restore point: unexpected override'; };"
      L"$savedString=[string]$backup.JapaneseInputMethodTips;"
      L"if ([string]::IsNullOrWhiteSpace($savedString)) { throw 'Invalid restore point: Japanese IME order missing'; };"
      L"$saved=@($savedString -split '\\|');"
      L"if (@($saved | Where-Object { [string]::IsNullOrWhiteSpace($_) }).Count -ne 0) { throw 'Invalid restore point: empty input tip'; };"
      L"if (@($saved | Sort-Object -Unique).Count -ne $saved.Count) { throw 'Invalid restore point: duplicate input tip'; };"
      L"$beforeOverride=Get-WinDefaultInputMethodOverride;"
      L"$beforeTip='';"
      L"if ($null -ne $beforeOverride) { $beforeTip=[string]$beforeOverride.InputMethodTip; };"
      L"$list=Get-WinUserLanguageList;"
      L"$ja=@($list | Where-Object { $_.LanguageTag -eq 'ja' });"
      L"if ($ja.Count -ne 1) { throw 'Restore requires exactly one Japanese language'; };"
      L"$beforeTips=@();"
      L"foreach ($tip in $ja[0].InputMethodTips) { $beforeTips += [string]$tip; };"
      L"if ($beforeTips.Count -ne $saved.Count -or (@($beforeTips | Sort-Object) -join '|') -ine (@($saved | Sort-Object) -join '|')) { throw 'Japanese IME set changed since backup; restore refused'; };"
      L"function LanguageState($languages) {"
      L"$records=@();"
      L"foreach ($language in $languages) {"
      L"$tips=@();"
      L"foreach ($tip in $language.InputMethodTips) { $tips += [string]$tip; };"
      L"$records += ([string]$language.LanguageTag + ':' + [string]$language.Autocorrect + ':' + [string]$language.Handwriting + ':' + [string]$language.Spellchecking + ':' + ($tips -join '|'));"
      L"};"
      L"return ($records -join ';;');"
      L"};"
      L"function ReadOverrideTip() {"
      L"$current=Get-WinDefaultInputMethodOverride;"
      L"if ($null -eq $current) { return ''; };"
      L"return [string]$current.InputMethodTip;"
      L"};"
      L"function BackupSignature($point) {"
      L"return ([string]$point.BackupActive + ':' + [string]$point.WasEmpty + ':' + [string]$point.InputTip + ':' + [string]$point.JapaneseInputMethodTips);"
      L"};"
      L"$backupSignature=BackupSignature $backup;"
      L"$beforeSignature=LanguageState $list;"
      L"$writeStarted=$false;"
      L"try {"
      L"if (($beforeTips -join '|') -ine ($saved -join '|')) {"
      L"$ja[0].InputMethodTips.Clear();"
      L"foreach ($tip in $saved) { $ja[0].InputMethodTips.Add($tip) | Out-Null; };"
      L"$writeStarted=$true;"
      L"Set-WinUserLanguageList -LanguageList $list -Force;"
      L"};"
      L"$expectedSignature=LanguageState $list;"
      L"$writeStarted=$true;"
      L"if ($wasEmpty -eq 1) { Set-WinDefaultInputMethodOverride; }"
      L"else { Set-WinDefaultInputMethodOverride -InputTip $savedOverride; };"
      L"$targetTip='';"
      L"if ($wasEmpty -eq 0) { $targetTip=$savedOverride; };"
      L"if ((ReadOverrideTip) -ine $targetTip) { throw 'Restore override verification failed'; };"
      L"if ((LanguageState (Get-WinUserLanguageList)) -cne $expectedSignature) { throw 'Restore language settings verification failed'; };"
      L"if (!(Test-Path -LiteralPath $path)) { throw 'Restore point disappeared'; };"
      L"if ((BackupSignature (Get-ItemProperty -LiteralPath $path)) -cne $backupSignature) { throw 'Restore point changed concurrently'; };"
      L"} catch {"
      L"$failure=[string]$_.Exception.Message;"
      L"if (-not $writeStarted) { throw ('RESTORE_PREFLIGHT_FAILED: ' + $failure); };"
      L"try {"
      L"$ja[0].InputMethodTips.Clear();"
      L"foreach ($tip in $beforeTips) { $ja[0].InputMethodTips.Add($tip) | Out-Null; };"
      L"if ((LanguageState (Get-WinUserLanguageList)) -cne $beforeSignature) { Set-WinUserLanguageList -LanguageList $list -Force; };"
      L"if ($beforeTip -eq '') { Set-WinDefaultInputMethodOverride; }"
      L"else { Set-WinDefaultInputMethodOverride -InputTip $beforeTip; };"
      L"if ((ReadOverrideTip) -ine $beforeTip -or (LanguageState (Get-WinUserLanguageList)) -cne $beforeSignature) { throw 'Rollback verification failed'; };"
      L"} catch {"
      L"throw ('RESTORE_FAILED_ROLLBACK_FAILED: ' + $failure + '; rollback: ' + $_.Exception.Message);"
      L"};"
      L"throw ('RESTORE_FAILED_ROLLBACK_VERIFIED: ' + $failure);"
      L"};"
      L"try { Remove-Item -LiteralPath $path -Recurse -Force -ErrorAction Stop; }"
      L"catch { exit 3; };";
}
#endif  // _WIN32

void ShowZenzFeedbackManagementDialog(QWidget* parent,
                                      const config::Config& current_config) {
  QDialog dialog(parent);
  // The lambdas below refer to local variables; none may run while the
  // dialog deletes its children at the end of this function.
  const DisconnectChildrenOnExit disconnect_on_exit(&dialog);
  dialog.setWindowTitle(UiText("Zenz Feedback Data", "Zenz フィードバック学習データの管理"));
  dialog.resize(760, 440);

  session::ZenzFeedbackStore store;

  session::ZenzFeedbackReusePolicy reuse_policy;
  reuse_policy.minimum_key_length_enabled =
      current_config.use_zenz_feedback_min_key_length();
  reuse_policy.minimum_key_length = std::clamp<uint32_t>(
      current_config.zenz_feedback_min_key_length(), 1, 20);
  reuse_policy.auto_block_policy.enabled =
      current_config.use_zenz_auto_block_rejected_correction();
  reuse_policy.auto_block_policy.minimum_reject_count =
      static_cast<int>(current_config.zenz_auto_block_reject_threshold());
  reuse_policy.auto_block_policy.minimum_reject_percentage =
      static_cast<int>(current_config.zenz_auto_block_minimum_reject_percentage());

  QVBoxLayout* root_layout = new QVBoxLayout(&dialog);

  QWidget* description_widget = new QWidget(&dialog);
  QHBoxLayout* description_layout = new QHBoxLayout(description_widget);
  description_layout->setContentsMargins(0, 0, 0, 0);
  description_layout->setSpacing(8);

  QLabel* description_label = new QLabel(
      UiText(
          "Shows which Zenz corrections you accepted, rejected or blocked. "
          "These records set the order of later candidates and decide what is "
          "blocked automatically. They are kept apart from the conversion "
          "history.",
          "Zenz 補正の採用・却下・手動ブロックの記録を管理します。"
          "記録は次回以降の候補順位や自動ブロックの判定に使われます。"
          "変換履歴とは別に保存されています。"),
      &dialog);
  description_label->setWordWrap(true);

  QPushButton* details_button =
      new QPushButton(UiText("Details…", "詳しく..."), &dialog);
  details_button->setObjectName(QStringLiteral("zenzFeedbackDetailsButton"));
  details_button->setFixedWidth(84);
  details_button->setToolTip(UiText(
      "Explains the status labels, when feedback is recorded, and how it differs from the conversion history", "状態ラベル、フィードバック学習の記録条件、通常の変換履歴との違いを表示します"));

  description_layout->addWidget(description_label, 1);
  description_layout->addWidget(details_button, 0, Qt::AlignTop);
  root_layout->addWidget(description_widget);

  QObject::connect(details_button, &QPushButton::clicked,
                   &dialog, [&]() {
                     ShowLongInformation(
                         &dialog, dialog.windowTitle(),
                         UiText(
                             "What this window shows\n"
                             "The Zenz corrections that passed the checks and the "
                             "acceptance rules: the whole reading, the corrected "
                             "candidate, the context class, and how often you "
                             "accepted or rejected it. While a correction is blocked "
                             "automatically, Zenz still makes it in the background, "
                             "and that hidden correction is also compared with what "
                             "you finally commit.\n\n"
                             "Feedback is kept per whole reading, not per word or "
                             "segment: each entry is one reading, one context class "
                             "and one correction. The text before the cursor is not "
                             "saved, only a context class such as empty, "
                             "japanese_only, mixed_japanese_ascii or sensitive_like, "
                             "from which the text cannot be recovered.\n\n"
                             "When a correction counts as accepted\n"
                             "When a Zenz correction is shown and you commit it as "
                             "it is (with Enter, or by typing a punctuation mark or "
                             "symbol that commits), it is held back first. It is "
                             "saved as accepted only if you do not undo it with "
                             "Backspace, Escape, Revert or Undo before you type more "
                             "text. It also counts as accepted when you go back to "
                             "the normal conversion and finally commit the same "
                             "text for the same reading, or when you commit the "
                             "same text as a hidden correction while it is blocked "
                             "automatically. A hidden match only updates the Zenz "
                             "feedback counts; nothing is added to the conversion "
                             "history.\n\n"
                             "When a correction counts as rejected\n"
                             "When a Zenz correction is shown, you go back to the "
                             "normal conversion (with Space or by moving through "
                             "the candidates) and finally commit something else, "
                             "the correction is saved as rejected. The same applies "
                             "to a hidden correction while it is blocked "
                             "automatically. A rejection does not remove any normal "
                             "candidate; it is a weak signal that lowers the "
                             "correction's rank and counts towards blocking it "
                             "automatically.\n\n"
                             "What is not recorded\n"
                             "Normal conversions without a shown or hidden Zenz "
                             "correction, choosing a normal candidate and "
                             "committing a normal conversion do not change these "
                             "scores. If you keep typing past a hidden correction's "
                             "reading, the longer reading is a new entry and the "
                             "old one is not counted. A correction is also not "
                             "counted when Zenz returned the same text as the "
                             "normal conversion, when the output checks or the "
                             "acceptance rules turned it down, or when the password "
                             "and privacy checks stopped it.\n\n"
                             "The status labels\n"
                             "Preferred: weighing acceptances and rejections, this "
                             "correction can be offered first or applied right away "
                             "from saved feedback.\n"
                             "Ranked lower: rejections lower this correction's "
                             "rank, but it is not blocked.\n"
                             "Mostly rejected: for the same reading, context class "
                             "and correction, you rejected it more often than you "
                             "accepted it. Even with auto-block off, it is then "
                             "neither offered first nor applied from saved "
                             "feedback. It is not a hard block: Zenz can still "
                             "return it, and no normal candidate is removed.\n"
                             "Blocked automatically: auto-block is on, and for the "
                             "same context class the number of rejections and the "
                             "reject rate are both at least the minimums you set. "
                             "The reject rate is rejections / (acceptances + "
                             "rejections). Nothing is stored as a permanent block: "
                             "the state is worked out from the current settings "
                             "and the counts, so it lifts by itself when more "
                             "hidden matches lower the rate.\n"
                             "Blocked by you: you blocked it in this window. To "
                             "unblock it, delete the entry; it can then be learned "
                             "again.\n"
                             "Neutral: there is not enough signal to prefer or "
                             "block it.\n\n"
                             "Short readings\n"
                             "By default, readings shorter than 7 characters are "
                             "still counted, but saved corrections are not "
                             "preferred, applied right away or blocked "
                             "automatically for them. A block you set yourself "
                             "works at any length. Which readings are too short "
                             "follows the current setting.\n\n"
                             "How this differs from the conversion history\n"
                             "When you commit a Zenz result, it can also be added "
                             "to the normal conversion history. When it is safe to "
                             "do so, it is matched to the segments of the live "
                             "conversion just before it and added much like a "
                             "normal conversion, with only the segments Zenz "
                             "actually changed counted as a strong choice.\n\n"
                             "So deleting feedback data here does not remove what "
                             "was already added to the conversion history. To clear "
                             "that, use Clear personalization data on the "
                             "Dictionary tab of the settings.",
                             "【この画面で扱うデータ】\n"
                             "検証と採用条件を通過した Zenz 補正について、読み全体、"
                             "補正後の候補、文脈クラス、採用・却下の回数を記録しています。"
                             "自動ブロック中も Zenz は裏で同じ補正を作り、その補正も"
                             "最終的に確定した内容と比べます。\n\n"
                             "記録は単語や文節ごとではなく、読み全体ごとです。"
                             "同じ読み・同じ文脈クラス・同じ補正結果の組み合わせを"
                             "1 件として数えます。カーソルより前の文字そのものは保存せず、"
                             "empty / japanese_only / mixed_japanese_ascii / "
                             "sensitive_like などの、元の文字に戻せない文脈クラスだけを"
                             "保存します。\n\n"
                             "【採用として記録されるとき】\n"
                             "表示された Zenz 補正を Enter や句読点・記号の単打確定などで"
                             "そのまま確定すると、まず保留されます。次に文字を入力する前に "
                             "Backspace / Escape / Revert / Undo などで取り消さなかった"
                             "場合だけ、採用として保存されます。"
                             "表示された Zenz 補正から通常の変換に戻したあと、最終的に"
                             "同じ読みを同じ内容で確定した場合や、自動ブロック中に裏で"
                             "作られた補正と同じ内容を確定した場合も、採用として記録します。"
                             "裏の補正との一致は Zenz の記録だけを更新し、変換履歴には"
                             "追加しません。\n\n"
                             "【却下として記録されるとき】\n"
                             "Zenz 補正が表示されたあと、Space や候補の移動などで通常の"
                             "変換に戻り、最終的に別の内容で確定すると、その補正は却下として"
                             "保存されます。自動ブロック中に裏で作られた補正と同じ読みを"
                             "別の内容で確定した場合も同じです。"
                             "却下は通常の候補を消すものではなく、補正の順位を下げ、"
                             "自動ブロックの判定に加わる弱い信号です。\n\n"
                             "【記録されない操作】\n"
                             "表示・裏のどちらの Zenz 補正もない通常の変換、通常の候補の"
                             "選択、通常の変換の確定は、ここの記録に影響しません。"
                             "裏の補正の読みよりも長く入力を続けた場合は、長い読みを別の"
                             "記録として扱い、前の補正は数えません。"
                             "Zenz が通常の変換と同じ結果を返した場合、出力の検証や採用条件で"
                             "見送られた場合、パスワード・プライバシーの確認で止められた"
                             "場合も、表示された補正としては数えません。\n\n"
                             "【状態ラベルの意味】\n"
                             "優先スコアあり: 採用と却下を重み付けした結果、この補正を"
                             "優先候補として出したり、保存済みの記録からすぐに適用したり"
                             "できる状態です。\n"
                             "却下スコアあり: 却下の記録によって順位が下がっていますが、"
                             "ブロックはされていません。\n"
                             "却下数優勢: 同じ読み・同じ文脈クラス・同じ補正結果で、"
                             "却下の回数が採用の回数を上回っています。自動ブロックが"
                             "オフでも、優先候補や保存済みの記録からの適用には使いません。"
                             "ただし完全なブロックではないため、Zenz が同じ補正を返すことは"
                             "あり、通常の候補が消えることもありません。\n"
                             "自動ブロック中: 自動ブロックがオンで、同じ文脈クラスの却下回数と"
                             "拒否割合がどちらも設定した最低値以上です。拒否割合は "
                             "却下 ÷ (採用 + 却下) で計算します。ブロックを固定で保存する"
                             "のではなく、現在の設定と記録からその都度判定するため、裏の"
                             "補正との一致が増えて割合が下がれば自動で解除されます。\n"
                             "手動ブロック中: この画面でブロックした状態です。解除するには"
                             "その記録を削除してください。削除後は再び学習されます。\n"
                             "中立: 優先にもブロックにも使うほどの信号がない状態です。\n\n"
                             "【短い読みの扱い】\n"
                             "既定では 7 文字未満の読みも採用・却下を数えますが、保存済みの"
                             "補正の優先・すぐの適用・自動ブロックには使いません。"
                             "手動ブロックは文字数に関係なく有効です。どの読みが短いかは"
                             "現在の設定で決まります。\n\n"
                             "【変換履歴との違い】\n"
                             "Zenz の結果を確定すると、条件によっては通常の変換履歴にも"
                             "追加されます。安全に判断できる場合は、直前のライブ変換の"
                             "文節に合わせて通常の変換に近い形で追加し、Zenz が実際に"
                             "直した文節だけを強い選択として扱います。\n\n"
                             "そのため、ここで記録を削除しても、すでに変換履歴に追加された"
                             "内容は消えません。変換履歴を消すには、設定の「辞書」タブにある"
                             "「学習履歴のクリア」を使ってください。"));
                   });

  QHBoxLayout* search_layout = new QHBoxLayout;
  QLabel* search_label = new QLabel(UiText("Search:", "検索:"), &dialog);
  QLineEdit* search_edit = new QLineEdit(&dialog);
  search_edit->setPlaceholderText(
      UiText("Filter by reading, candidate or context class", "読み、候補、文脈クラスで絞り込み"));
  search_layout->addWidget(search_label);
  search_layout->addWidget(search_edit);
  root_layout->addLayout(search_layout);

  QTableWidget* table = new QTableWidget(&dialog);
  table->setColumnCount(8);
  table->setHorizontalHeaderLabels(QStringList()
                                   << UiText("Reading", "読み")
                                   << UiText("Candidate", "候補")
                                   << UiText("Context class", "文脈クラス")
                                   << UiText("Accepted", "採用")
                                   << UiText("Rejected", "却下")
                                   << UiText("Reject rate", "拒否割合")
                                   << UiText("Status", "状態")
                                   << UiText("Feedback use", "記録の適用"));
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->horizontalHeader()->setStretchLastSection(true);
  root_layout->addWidget(table);

  QLabel* status_label = new QLabel(&dialog);
  root_layout->addWidget(status_label);

  QHBoxLayout* button_layout = new QHBoxLayout;
  QPushButton* import_button =
      new QPushButton(UiText("Import…", "インポート..."), &dialog);
  QPushButton* export_button =
      new QPushButton(UiText("Export…", "エクスポート..."), &dialog);
  QPushButton* block_button =
      new QPushButton(UiText("Block this correction", "この補正をブロック"), &dialog);
  block_button->setToolTip(UiText(
      "Makes the selected Zenz correction less likely to be used in corrections and candidate order", "選択した Zenz 補正を今後の補正や候補順位に使われにくくします"));
  QPushButton* delete_button =
      new QPushButton(UiText("Delete selected", "選択項目を削除"), &dialog);
  QPushButton* clear_button =
      new QPushButton(UiText("Delete all", "すべて削除"), &dialog);
  QDialogButtonBox* close_buttons =
      new QDialogButtonBox(QDialogButtonBox::Close, &dialog);

  if (QPushButton* close_button =
          close_buttons->button(QDialogButtonBox::Close)) {
    close_button->setText(UiText("Close", "閉じる"));
  }

  button_layout->addWidget(import_button);
  button_layout->addWidget(export_button);
  button_layout->addWidget(block_button);
  button_layout->addWidget(delete_button);
  button_layout->addWidget(clear_button);
  button_layout->addStretch();
  button_layout->addWidget(close_buttons);
  root_layout->addLayout(button_layout);

  auto selected_row_is_hard_rejected = [&]() -> bool {
    const int row = table->currentRow();
    if (row < 0) {
      return false;
    }
    QTableWidgetItem* reason_item = table->item(row, 6);
    if (reason_item == nullptr) {
      return false;
    }
    return reason_item->data(Qt::UserRole).toString() ==
           QStringLiteral("feedback_hard_rejected");
  };

  auto update_selection_buttons = [&]() {
    const bool has_selected_row = table->currentRow() >= 0;
    delete_button->setEnabled(has_selected_row);

    if (!has_selected_row) {
      block_button->setText(UiText("Block this correction", "この補正をブロック"));
      block_button->setEnabled(false);
      block_button->setToolTip(UiText(
          "Makes the selected Zenz correction less likely to be used in corrections and candidate order", "選択した Zenz 補正を今後の補正や候補順位に使われにくくします"));
      return;
    }

    if (selected_row_is_hard_rejected()) {
      block_button->setText(UiText("Blocked", "ブロック済み"));
      block_button->setEnabled(false);
      block_button->setToolTip(UiText(
          "This Zenz correction is already blocked. To unblock it, use "
          "Delete selected.",
          "この Zenz 補正はすでにブロックされています。"
          "解除する場合は「選択項目を削除」を使用します"));
      return;
    }

    block_button->setText(UiText("Block this correction", "この補正をブロック"));
    block_button->setEnabled(true);
    block_button->setToolTip(UiText(
        "Makes the selected Zenz correction less likely to be used in corrections and candidate order", "選択した Zenz 補正を今後の補正や候補順位に使われにくくします"));
  };

  auto reload_table = [&]() {
    const QString filter = search_edit->text();
    const std::vector<session::ZenzFeedbackEntry> entries =
        store.ListEntries(reuse_policy);

    table->setRowCount(0);

    int visible_count = 0;
    for (const session::ZenzFeedbackEntry& entry : entries) {
      const QString key = ToQString(entry.key);
      const QString value = ToQString(entry.value);
      const QString context_class = ToQString(entry.context_class);

      if (!filter.isEmpty() &&
          !key.contains(filter, Qt::CaseInsensitive) &&
          !value.contains(filter, Qt::CaseInsensitive) &&
          !context_class.contains(filter, Qt::CaseInsensitive)) {
        continue;
      }

      const int row = table->rowCount();
      table->insertRow(row);

      SetTableItem(table, row, 0, key);
      SetTableItem(table, row, 1, value);
      SetTableItem(table, row, 2, context_class);
      SetTableItem(table, row, 3, QString::number(entry.accepted_count));
      SetTableItem(table, row, 4, QString::number(entry.rejected_count));
      SetTableItem(
          table, row, 5,
          entry.hard_rejected
              ? QString::fromUtf8("-")
              : QString::fromUtf8("%1 %")
                    .arg(entry.auto_block_reject_percentage));
      QString feedback_status = FeedbackReasonLabel(entry.reason);
      if (entry.reuse_excluded && entry.auto_blocked) {
        feedback_status = UiText("Auto-block conditions met", "自動ブロック条件成立");
      }
      SetTableItem(table, row, 6, feedback_status);
      SetTableItem(
          table, row, 7,
          entry.hard_rejected
              ? UiText("Blocked by you", "手動ブロック有効")
              : entry.reuse_excluded
                    ? UiText("Not used (recorded only)", "対象外（記録のみ）")
                    : UiText("On", "有効"));
      if (entry.reuse_excluded) {
        table->item(row, 0)->setToolTip(UiText(
            "The reading is too short for automatic feedback. It is still recorded and counted.", "短い読みのため記録の自動適用の対象外です。記録と集計は続けます。"));
      }

      table->item(row, 0)->setData(Qt::UserRole, key);
      table->item(row, 1)->setData(Qt::UserRole, value);
      table->item(row, 2)->setData(Qt::UserRole, context_class);
      table->item(row, 6)->setData(Qt::UserRole, ToQString(entry.reason));

      ++visible_count;
    }

    table->resizeColumnsToContents();

    const QString auto_block_status =
        reuse_policy.auto_block_policy.enabled
            ? UiText(
                  " / auto-block at %1 or more rejections and %2 % or more", " / 自動ブロック条件 最低拒否 %1 回 / %2 %")
                  .arg(reuse_policy.auto_block_policy.minimum_reject_count)
                  .arg(reuse_policy.auto_block_policy.minimum_reject_percentage)
            : UiText(" / auto-block off", " / 自動ブロック オフ");
    const QString min_key_status =
        reuse_policy.minimum_key_length_enabled
            ? UiText(" / automatic feedback from %1 characters", " / 記録の自動適用 %1 文字以上")
                  .arg(reuse_policy.minimum_key_length)
            : UiText(" / no reading length limit", " / 読み文字数制限 オフ");
    status_label->setText(
        UiText("Showing %1 of %2%3%4", "表示 %1 件 / 全 %2 件%3%4")
            .arg(visible_count)
            .arg(static_cast<int>(entries.size()))
            .arg(auto_block_status)
            .arg(min_key_status));

    export_button->setEnabled(!entries.empty());
    clear_button->setEnabled(!entries.empty());
    update_selection_buttons();
  };

  QObject::connect(table, &QTableWidget::itemSelectionChanged,
                   &dialog, [&]() {
                     update_selection_buttons();
                   });

  QObject::connect(search_edit, &QLineEdit::textChanged,
                   &dialog, [&](const QString&) {
                     reload_table();
                   });

  QObject::connect(close_buttons, &QDialogButtonBox::rejected,
                   &dialog, &QDialog::reject);

  QObject::connect(export_button, &QPushButton::clicked,
                   &dialog, [&]() {
                     const QString path = QFileDialog::getSaveFileName(
                         &dialog,
                         UiText("Export Feedback Data", "フィードバック学習データをエクスポート"),
                         QStringLiteral("zenz_feedback.tsv"),
                         UiText(
                             "TSV files (*.tsv);;All files (*)", "TSV ファイル (*.tsv);;すべてのファイル (*)"));
                     if (path.isEmpty()) {
                       return;
                     }

                     if (!store.ExportToFile(path.toUtf8().toStdString())) {
                       ShowCritical(
                           &dialog, dialog.windowTitle(),
                           UiText(
                               "Could not export the feedback data.", "フィードバック学習データをエクスポートできませんでした。"));
                       return;
                     }

                     ShowInformation(
                         &dialog, dialog.windowTitle(),
                         UiText(
                             "The feedback data was exported.", "フィードバック学習データをエクスポートしました。"));
                   });

  QObject::connect(import_button, &QPushButton::clicked,
                   &dialog, [&]() {
                     const QString path = QFileDialog::getOpenFileName(
                         &dialog,
                         UiText("Import Feedback Data", "フィードバック学習データをインポート"),
                         QString(),
                         UiText(
                             "TSV files (*.tsv);;All files (*)", "TSV ファイル (*.tsv);;すべてのファイル (*)"));
                     if (path.isEmpty()) {
                       return;
                     }

                     QMessageBox message_box(&dialog);
                     message_box.setWindowTitle(dialog.windowTitle());
                     message_box.setIcon(QMessageBox::Question);
                     message_box.setText(
                         UiText("Import feedback data.", "フィードバック学習データをインポートします。"));
                     message_box.setInformativeText(
                         UiText(
                             "Add it to the feedback data you have?\n\n"
                             "Add: keep your data and add the file\n"
                             "Replace: delete your data, then import the file\n"
                             "Cancel: stop",
                             "既存のフィードバック学習データに追加しますか？\n\n"
                             "「追加」: 既存データに追加\n"
                             "「置き換え」: 既存データを削除してから取り込み\n"
                             "「キャンセル」: 中止"));

                     QPushButton* append_button =
                         message_box.addButton(UiText("Add", "追加"),
                                               QMessageBox::AcceptRole);
                     QPushButton* replace_button =
                         message_box.addButton(UiText("Replace", "置き換え"),
                                               QMessageBox::DestructiveRole);
                     QPushButton* cancel_button =
                         message_box.addButton(UiText("Cancel", "キャンセル"),
                                               QMessageBox::RejectRole);

                     message_box.setDefaultButton(append_button);
                     message_box.exec();

                     if (message_box.clickedButton() == cancel_button) {
                       return;
                     }

                     const session::ZenzFeedbackImportMode import_mode =
                         message_box.clickedButton() == replace_button
                             ? session::ZenzFeedbackImportMode::kReplace
                             : session::ZenzFeedbackImportMode::kAppend;

                     if (!store.ImportFromFile(path.toUtf8().toStdString(),
                                               import_mode)) {
                       ShowCritical(
                           &dialog, dialog.windowTitle(),
                           UiText(
                               "Could not import the feedback data.\n"
                               "The file is damaged or has lines that are not "
                               "supported.",
                               "フィードバック学習データをインポートできませんでした。\n"
                               "ファイル形式が壊れているか、未対応の行が含まれています。"));
                       return;
                     }

                     reload_table();

                     ShowInformation(
                         &dialog, dialog.windowTitle(),
                         UiText(
                             "The feedback data was imported.", "フィードバック学習データをインポートしました。"));
                   });

  QObject::connect(block_button, &QPushButton::clicked,
                   &dialog, [&]() {
                     const int row = table->currentRow();
                     if (row < 0 || selected_row_is_hard_rejected()) {
                       return;
                     }

                     QTableWidgetItem* key_item = table->item(row, 0);
                     QTableWidgetItem* value_item = table->item(row, 1);
                     QTableWidgetItem* context_item = table->item(row, 2);
                     if (key_item == nullptr ||
                         value_item == nullptr ||
                         context_item == nullptr) {
                       return;
                     }

                     const QString key =
                         key_item->data(Qt::UserRole).toString();
                     const QString value =
                         value_item->data(Qt::UserRole).toString();
                     const QString context_class =
                         context_item->data(Qt::UserRole).toString();

                     QMessageBox message_box(&dialog);
                     message_box.setWindowTitle(dialog.windowTitle());
                     message_box.setIcon(QMessageBox::Warning);
                     message_box.setText(
                         UiText("Block the selected Zenz correction?", "選択した Zenz 補正をブロックしますか？"));
                     message_box.setInformativeText(
                         UiText(
                             "This reading and candidate will rarely be used "
                             "for Zenz corrections or candidate order.\n\n"
                             "To unblock it, delete this entry; it can then be "
                             "learned again.\n\n"
                             "Reading: %1\nCandidate: %2\nContext class: %3",
                             "同じ読みと候補の組み合わせは、今後の Zenz 補正や"
                             "候補順位に使われにくくなります。\n\n"
                             "解除したい場合は、この学習エントリを削除してから"
                             "必要に応じて再学習してください。\n\n"
                             "読み: %1\n候補: %2\n文脈クラス: %3")
                             .arg(key, value, context_class));

                     QPushButton* block_confirm_button =
                         message_box.addButton(UiText("Block", "ブロック"),
                                               QMessageBox::DestructiveRole);
                     QPushButton* cancel_button =
                         message_box.addButton(UiText("Cancel", "キャンセル"),
                                               QMessageBox::RejectRole);

                     message_box.setDefaultButton(cancel_button);
                     message_box.exec();

                     if (message_box.clickedButton() != block_confirm_button) {
                       return;
                     }

                     if (!store.RecordManualBlock(
                             key.toUtf8().constData(),
                             context_class.toUtf8().constData(),
                             value.toUtf8().constData())) {
                       ShowCritical(
                           &dialog, dialog.windowTitle(),
                           UiText(
                               "Could not save the block for the Zenz correction.", "Zenz 補正のブロックを保存できませんでした。"));
                       return;
                     }

                     reload_table();

                     ShowInformation(
                         &dialog, dialog.windowTitle(),
                         UiText(
                             "The selected Zenz correction is blocked.", "選択した Zenz 補正をブロックしました。"));
                   });

  QObject::connect(delete_button, &QPushButton::clicked,
                   &dialog, [&]() {
                     const int row = table->currentRow();
                     if (row < 0) {
                       return;
                     }

                     QTableWidgetItem* key_item = table->item(row, 0);
                     QTableWidgetItem* value_item = table->item(row, 1);
                     QTableWidgetItem* context_item = table->item(row, 2);
                     if (key_item == nullptr ||
                         value_item == nullptr ||
                         context_item == nullptr) {
                       return;
                     }

                     const QString key =
                         key_item->data(Qt::UserRole).toString();
                     const QString value =
                         value_item->data(Qt::UserRole).toString();
                     const QString context_class =
                         context_item->data(Qt::UserRole).toString();

                     QMessageBox message_box(&dialog);
                     message_box.setWindowTitle(dialog.windowTitle());
                     message_box.setIcon(QMessageBox::Warning);
                     message_box.setText(
                         UiText("Delete the selected feedback entry?", "選択したフィードバック学習エントリを削除しますか？"));
                     message_box.setInformativeText(
                         UiText("Reading: %1\nCandidate: %2\nContext class: %3", "読み: %1\n候補: %2\n文脈クラス: %3")
                             .arg(key, value, context_class));

                     QPushButton* delete_confirm_button =
                         message_box.addButton(UiText("Delete", "削除"),
                                               QMessageBox::DestructiveRole);
                     QPushButton* cancel_button =
                         message_box.addButton(UiText("Cancel", "キャンセル"),
                                               QMessageBox::RejectRole);

                     message_box.setDefaultButton(cancel_button);
                     message_box.exec();

                     if (message_box.clickedButton() != delete_confirm_button) {
                       return;
                     }

                     if (!store.DeleteEntry(
                             key.toUtf8().constData(),
                             context_class.toUtf8().constData(),
                             value.toUtf8().constData())) {
                       ShowCritical(
                           &dialog, dialog.windowTitle(),
                           UiText(
                               "Could not delete the feedback entry.", "フィードバック学習エントリを削除できませんでした。"));
                       return;
                     }

                     reload_table();
                   });

  QObject::connect(clear_button, &QPushButton::clicked,
                   &dialog, [&]() {
                     QMessageBox message_box(&dialog);
                     message_box.setWindowTitle(dialog.windowTitle());
                     message_box.setIcon(QMessageBox::Warning);
                     message_box.setText(
                         UiText("Delete all feedback data?", "フィードバック学習データをすべて削除しますか？"));
                     message_box.setInformativeText(
                         UiText(
                             "This cannot be undone.\n"
                             "What was already added to the conversion history "
                             "is kept.",
                             "この操作は元に戻せません。\n"
                             "変換履歴に追加学習した内容は削除されません。"));

                     QPushButton* clear_confirm_button =
                         message_box.addButton(UiText("Delete all", "すべて削除"),
                                              QMessageBox::DestructiveRole);
                     QPushButton* cancel_button =
                         message_box.addButton(UiText("Cancel", "キャンセル"),
                                               QMessageBox::RejectRole);

                     message_box.setDefaultButton(cancel_button);
                     message_box.exec();

                     if (message_box.clickedButton() != clear_confirm_button) {
                       return;
                     }

                     if (!store.ClearAll()) {
                       ShowCritical(
                           &dialog, dialog.windowTitle(),
                           UiText(
                               "Could not delete the feedback data.", "フィードバック学習データを削除できませんでした。"));
                       return;
                     }

                     reload_table();
                   });

  reload_table();
  dialog.exec();
}

#ifdef _WIN32
void NotifyDisplayAttributeUpdate() {
  HRESULT coinit_result = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  const bool should_uninitialize =
      (coinit_result == S_OK || coinit_result == S_FALSE);

  if (SUCCEEDED(coinit_result) || coinit_result == RPC_E_CHANGED_MODE) {
    ITfDisplayAttributeMgr *display_attribute_mgr = nullptr;
    const HRESULT hr = ::CoCreateInstance(
        CLSID_TF_DisplayAttributeMgr, nullptr, CLSCTX_INPROC_SERVER,
        IID_ITfDisplayAttributeMgr,
        reinterpret_cast<void **>(&display_attribute_mgr));

    if (SUCCEEDED(hr) && display_attribute_mgr != nullptr) {
      display_attribute_mgr->OnUpdateInfo();
      display_attribute_mgr->Release();
    }
  }

  if (should_uninitialize) {
    ::CoUninitialize();
  }
}
#endif  // _WIN32

void SetComboboxForPreeditMethod(const config::Config &config,
                                 QComboBox *combobox) {
  int index = static_cast<int>(config.preedit_method());
#ifdef _WIN32
  if (config.use_keyboard_to_change_preedit_method()) {
    index += kPreeditMethodSize;
  }
#endif  // _WIN32
  combobox->setCurrentIndex(index);
}

void GetComboboxForPreeditMethod(const QComboBox *combobox,
                                 config::Config *config) {
  int index = combobox->currentIndex();
  if (index >= kPreeditMethodSize) {
    // |use_keyboard_to_change_preedit_method| should be true and
    // |index| should be adjusted to smaller than kPreeditMethodSize.
    config->set_preedit_method(
        static_cast<config::Config_PreeditMethod>(index - kPreeditMethodSize));
    config->set_use_keyboard_to_change_preedit_method(true);
  } else {
    config->set_preedit_method(
        static_cast<config::Config_PreeditMethod>(index));
    config->set_use_keyboard_to_change_preedit_method(false);
  }
}
#ifdef _WIN32

constexpr int kTsfProfileIconIndexDefault = 0;

// These values are TSF language profile icon indices in mozc_tip*.dll, not
// resource IDs.  With the current tip_resource.rc order, IDI_IMM32 is exposed
// as index 0, the black/white monochrome icons are indices 15 and 16, and the
// static high-contrast variant that preserves the black icon silhouette is
// expected at index 17.  Validate the built DLL whenever this list changes.
// Keep these values in sync with resource-order validation
// whenever the TIP icon resource list is changed.
constexpr int kTsfProfileIconIndexSimpleBlack = 15;
constexpr int kTsfProfileIconIndexSimpleWhite = 16;
constexpr int kTsfProfileIconIndexSimpleHighContrast = 17;

constexpr wchar_t kTsfProfileSubKey[] =
    L"SOFTWARE\\Microsoft\\CTF\\TIP\\"
    L"{10A67BC8-22FA-4A59-90DC-2546652C56BF}\\"
    L"LanguageProfile\\0x00000411\\"
    L"{186F700C-71CF-43FE-A00E-AACB1D9E6D3D}";

bool EndsWithCaseInsensitive(const std::wstring& text,
                             const std::wstring& suffix) {
  if (text.size() < suffix.size()) {
    return false;
  }
  return ::CompareStringOrdinal(
             text.c_str() + text.size() - suffix.size(),
             static_cast<int>(suffix.size()), suffix.c_str(),
             static_cast<int>(suffix.size()), TRUE) == CSTR_EQUAL;
}

int GetTsfProfileIconIndexForImeIconStyle(
    config::Config::WindowsImeIconStyle style) {
  switch (style) {
    case config::Config::WINDOWS_IME_ICON_MONOCHROME_BLACK:
      return kTsfProfileIconIndexSimpleBlack;
    case config::Config::WINDOWS_IME_ICON_MONOCHROME_WHITE:
      return kTsfProfileIconIndexSimpleWhite;
    case config::Config::WINDOWS_IME_ICON_MONOCHROME_HIGH_CONTRAST:
      return kTsfProfileIconIndexSimpleHighContrast;
    case config::Config::WINDOWS_IME_ICON_DEFAULT:
    default:
      return kTsfProfileIconIndexDefault;
  }
}

bool ReadTsfProfileIconState(std::wstring* icon_file,
                             DWORD* icon_index) {
  using RegGetValueWFunction = LSTATUS(WINAPI *)(HKEY, LPCWSTR, LPCWSTR,
                                                 DWORD, LPDWORD, PVOID,
                                                 LPDWORD);

  HMODULE advapi32 = ::LoadLibraryW(L"Advapi32.dll");
  if (advapi32 == nullptr) {
    return false;
  }

  const auto reg_get_value = reinterpret_cast<RegGetValueWFunction>(
      ::GetProcAddress(advapi32, "RegGetValueW"));
  if (reg_get_value == nullptr) {
    ::FreeLibrary(advapi32);
    return false;
  }

  DWORD current_icon_index = 0;
  DWORD icon_index_size = sizeof(current_icon_index);
  const LSTATUS icon_index_status = reg_get_value(
      HKEY_LOCAL_MACHINE, kTsfProfileSubKey, L"IconIndex",
      RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr,
      &current_icon_index, &icon_index_size);

  std::vector<wchar_t> icon_file_buffer(32768);
  DWORD icon_file_size = static_cast<DWORD>(
      icon_file_buffer.size() * sizeof(wchar_t));
  const LSTATUS icon_file_status = reg_get_value(
      HKEY_LOCAL_MACHINE, kTsfProfileSubKey, L"IconFile",
      RRF_RT_ANY | RRF_NOEXPAND | RRF_SUBKEY_WOW6464KEY, nullptr,
      icon_file_buffer.data(), &icon_file_size);

  ::FreeLibrary(advapi32);

  if (icon_index_status != ERROR_SUCCESS ||
      icon_file_status != ERROR_SUCCESS) {
    return false;
  }

  *icon_index = current_icon_index;
  *icon_file = icon_file_buffer.data();
  return true;
}

bool IsTsfProfileIconCurrent(config::Config::WindowsImeIconStyle style) {
  std::wstring icon_file;
  DWORD icon_index = 0;
  if (!ReadTsfProfileIconState(&icon_file, &icon_index)) {
    return false;
  }

  return icon_index ==
             static_cast<DWORD>(GetTsfProfileIconIndexForImeIconStyle(style)) &&
         EndsWithCaseInsensitive(icon_file, L"\\mozc_tip32.dll");
}

const wchar_t* GetTsfProfileIconStyleFlagValue(
    config::Config::WindowsImeIconStyle style) {
  switch (style) {
    case config::Config::WINDOWS_IME_ICON_MONOCHROME_BLACK:
      return L"monochrome_black";
    case config::Config::WINDOWS_IME_ICON_MONOCHROME_WHITE:
      return L"monochrome_white";
    case config::Config::WINDOWS_IME_ICON_MONOCHROME_HIGH_CONTRAST:
      return L"monochrome_high_contrast";
    case config::Config::WINDOWS_IME_ICON_DEFAULT:
    default:
      return L"default";
  }
}

std::wstring GetCurrentExecutablePath() {
  std::vector<wchar_t> buffer(MAX_PATH);
  for (;;) {
    const DWORD length = ::GetModuleFileNameW(
        nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0) {
      return std::wstring();
    }
    if (length < buffer.size() - 1) {
      return std::wstring(buffer.data(), length);
    }
    buffer.resize(buffer.size() * 2);
  }
}

std::wstring GetMozcToolExecutablePath() {
  const std::wstring current_executable = GetCurrentExecutablePath();
  if (current_executable.empty()) {
    return std::wstring();
  }

  constexpr wchar_t kMozcToolFileName[] = L"mozc_tool.exe";
  const size_t separator = current_executable.find_last_of(L"\\/");
  const std::wstring current_file_name =
      separator == std::wstring::npos
          ? current_executable
          : current_executable.substr(separator + 1);

  if (::CompareStringOrdinal(
          current_file_name.c_str(),
          static_cast<int>(current_file_name.size()),
          kMozcToolFileName,
          static_cast<int>(std::char_traits<wchar_t>::length(kMozcToolFileName)),
          TRUE) == CSTR_EQUAL) {
    return current_executable;
  }

  if (separator == std::wstring::npos) {
    LOG(ERROR) << "Cannot resolve mozc_tool.exe path from current executable";
    return std::wstring();
  }

  const std::wstring current_dir = current_executable.substr(0, separator);
  const std::wstring mozc_tool = current_dir + L"\\mozc_tool.exe";
  const DWORD attributes = ::GetFileAttributesW(mozc_tool.c_str());
  if (attributes != INVALID_FILE_ATTRIBUTES &&
      (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
    return mozc_tool;
  }

  LOG(ERROR) << "mozc_tool.exe is not found next to current executable";
  return std::wstring();
}

bool LaunchElevatedTsfProfileIconUpdate(
    config::Config::WindowsImeIconStyle style) {
  const std::wstring executable_path = GetMozcToolExecutablePath();
  if (executable_path.empty()) {
    return false;
  }

  const std::wstring parameters =
      L"--mode=tsf_profile_icon_style_update --windows_ime_icon_style=" +
      std::wstring(GetTsfProfileIconStyleFlagValue(style));

  SHELLEXECUTEINFOW execute_info = {};
  execute_info.cbSize = sizeof(execute_info);
  execute_info.fMask = SEE_MASK_NOCLOSEPROCESS;
  execute_info.lpVerb = L"runas";
  execute_info.lpFile = executable_path.c_str();
  execute_info.lpParameters = parameters.c_str();
  execute_info.nShow = SW_SHOWNORMAL;

  if (!::ShellExecuteExW(&execute_info) ||
      execute_info.hProcess == nullptr) {
    return false;
  }

  ::WaitForSingleObject(execute_info.hProcess, INFINITE);

  DWORD exit_code = 1;
  const bool got_exit_code =
      ::GetExitCodeProcess(execute_info.hProcess, &exit_code);
  ::CloseHandle(execute_info.hProcess);

  return got_exit_code && exit_code == 0;
}

bool ApplyTsfProfileIconStyle(config::Config::WindowsImeIconStyle style,
                              bool* refresh_succeeded) {
  if (refresh_succeeded != nullptr) {
    *refresh_succeeded = false;
  }

  if (!IsTsfProfileIconCurrent(style) &&
      !LaunchElevatedTsfProfileIconUpdate(style)) {
    return false;
  }

  const bool refreshed = RefreshTsfProfileIcon();
  if (refresh_succeeded != nullptr) {
    *refresh_succeeded = refreshed;
  }
  return true;
}

bool ActivateMozkeyTsfProfile(ITfInputProcessorProfileMgr* profile_mgr,
                             const CLSID& mozc_tip_guid,
                             const GUID& mozc_profile_guid,
                             DWORD sleep_msec) {
  if (profile_mgr == nullptr) {
    return false;
  }

  const HRESULT hr = profile_mgr->ActivateProfile(
      TF_PROFILETYPE_INPUTPROCESSOR, 0x0411, mozc_tip_guid,
      mozc_profile_guid, nullptr, TF_IPPMF_FORSESSION);
  ::Sleep(sleep_msec);
  return SUCCEEDED(hr);
}

bool RefreshTsfProfileIconViaInstalledInputProcessorProfile(
    ITfInputProcessorProfileMgr* profile_mgr,
    const CLSID& mozc_tip_guid,
    const GUID& mozc_profile_guid) {
  if (profile_mgr == nullptr) {
    return false;
  }

  IEnumTfInputProcessorProfiles* profiles = nullptr;
  const HRESULT enum_hr = profile_mgr->EnumProfiles(0x0411, &profiles);
  if (FAILED(enum_hr) || profiles == nullptr) {
    return false;
  }

  bool result = false;
  for (;;) {
    TF_INPUTPROCESSORPROFILE profile = {};
    ULONG fetched = 0;
    const HRESULT next_hr = profiles->Next(1, &profile, &fetched);
    if (next_hr != S_OK || fetched != 1) {
      break;
    }

    if (profile.dwProfileType != TF_PROFILETYPE_INPUTPROCESSOR ||
        profile.langid != 0x0411) {
      continue;
    }

    if (::IsEqualGUID(profile.clsid, mozc_tip_guid) &&
        ::IsEqualGUID(profile.guidProfile, mozc_profile_guid)) {
      continue;
    }

    const HRESULT other_hr = profile_mgr->ActivateProfile(
        TF_PROFILETYPE_INPUTPROCESSOR, profile.langid, profile.clsid,
        profile.guidProfile, nullptr, TF_IPPMF_FORSESSION);
    if (FAILED(other_hr)) {
      continue;
    }

    ::Sleep(700);
    if (ActivateMozkeyTsfProfile(profile_mgr, mozc_tip_guid,
                                 mozc_profile_guid, 500)) {
      result = true;
      break;
    }
  }

  profiles->Release();
  return result;
}

bool RefreshTsfProfileIconViaTemporaryKeyboardLayout(
    ITfInputProcessorProfileMgr* profile_mgr,
    const CLSID& mozc_tip_guid,
    const GUID& mozc_profile_guid) {
  if (profile_mgr == nullptr) {
    return false;
  }

  constexpr DWORD kLoadKeyboardFlags =
      KLF_SUBSTITUTE_OK | KLF_NOTELLSHELL;
  const HKL hkl = ::LoadKeyboardLayoutW(L"00000409", kLoadKeyboardFlags);

  CLSID null_clsid = CLSID_NULL;
  GUID null_guid = GUID_NULL;

  HRESULT keyboard_hr = E_FAIL;
  if (hkl != nullptr) {
    keyboard_hr = profile_mgr->ActivateProfile(
        TF_PROFILETYPE_KEYBOARDLAYOUT, 0x0409, null_clsid, null_guid,
        hkl, TF_IPPMF_FORSESSION);
  }

  ::Sleep(500);
  const bool mozc_activated = ActivateMozkeyTsfProfile(
      profile_mgr, mozc_tip_guid, mozc_profile_guid, 300);

  bool unloaded = true;
  if (hkl != nullptr) {
    unloaded = ::UnloadKeyboardLayout(hkl) != FALSE;
  }

  return SUCCEEDED(keyboard_hr) && mozc_activated && unloaded;
}

bool RefreshTsfProfileIcon() {
  HRESULT coinit_result = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  const bool should_uninitialize =
      (coinit_result == S_OK || coinit_result == S_FALSE);

  bool result = false;
  if (SUCCEEDED(coinit_result) || coinit_result == RPC_E_CHANGED_MODE) {
    ITfInputProcessorProfileMgr* profile_mgr = nullptr;
    const HRESULT create_hr = ::CoCreateInstance(
        CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
        IID_ITfInputProcessorProfileMgr,
        reinterpret_cast<void**>(&profile_mgr));

    if (SUCCEEDED(create_hr) && profile_mgr != nullptr) {
      CLSID mozc_tip_guid = {};
      GUID mozc_profile_guid = {};
      const HRESULT clsid_hr = ::CLSIDFromString(
          L"{10A67BC8-22FA-4A59-90DC-2546652C56BF}", &mozc_tip_guid);
      const HRESULT profile_guid_hr = ::CLSIDFromString(
          L"{186F700C-71CF-43FE-A00E-AACB1D9E6D3D}", &mozc_profile_guid);

      if (SUCCEEDED(clsid_hr) && SUCCEEDED(profile_guid_hr)) {
        result = RefreshTsfProfileIconViaInstalledInputProcessorProfile(
                     profile_mgr, mozc_tip_guid, mozc_profile_guid) ||
                 RefreshTsfProfileIconViaTemporaryKeyboardLayout(
                     profile_mgr, mozc_tip_guid, mozc_profile_guid);
      }

      profile_mgr->Release();
    }
  }

  if (should_uninitialize) {
    ::CoUninitialize();
  }

  return result;
}

#endif  // _WIN32
}  // namespace

void ConfigDialog::InitializeWindowsImeIconStyleControls() {
#ifndef _WIN32
  return;
#else   // _WIN32
  QWidget* group = new QWidget(widgetMisc);
  group->setObjectName(QStringLiteral("windowsImeIconStyleGroup"));
  group->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

  QVBoxLayout* group_layout = new QVBoxLayout(group);
  group_layout->setSpacing(0);
  group_layout->setContentsMargins(0, 0, 0, 0);

  QWidget* header = new QWidget(group);
  header->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

  QHBoxLayout* header_layout = new QHBoxLayout(header);
  header_layout->setSpacing(6);
  header_layout->setContentsMargins(9, 9, 9, 9);

  QLabel* title = new QLabel(TrConfigDialog("IME icon"), header);
  title->setObjectName(QStringLiteral("windowsImeIconStyleTitle"));
  header_layout->addWidget(title);

  QFrame* line = new QFrame(header);
  line->setObjectName(QStringLiteral("windowsImeIconStyleLine"));
  line->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Sunken);
  header_layout->addWidget(line);

  group_layout->addWidget(header);

  QWidget* body = new QWidget(group);
  body->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

  QGridLayout* body_layout = new QGridLayout(body);
  body_layout->setContentsMargins(24, 9, 24, 9);

  QLabel* label = new QLabel(TrConfigDialog("IME icon style"), body);
  label->setObjectName(QStringLiteral("windowsImeIconStyleLabel"));
  label->setMinimumHeight(24);

  QComboBox* combo = new QComboBox(body);
  combo->setObjectName(QStringLiteral("windowsImeIconStyleComboBox"));
  combo->setMinimumHeight(24);
  combo->setMinimumWidth(180);
  combo->setToolTip(TrConfigDialog(
      "Changes the IME icon shown next to the input mode indicator."));
  combo->addItem(TrConfigDialog("Default"),
                 static_cast<int>(
                     config::Config::WINDOWS_IME_ICON_DEFAULT));
  combo->addItem(
      TrConfigDialog("Monochrome (Light/Dark)"),
      static_cast<int>(
          config::Config::WINDOWS_IME_ICON_MONOCHROME_HIGH_CONTRAST));
  combo->addItem(TrConfigDialog("Monochrome (Black)"),
                 static_cast<int>(
                     config::Config::WINDOWS_IME_ICON_MONOCHROME_BLACK));
  combo->addItem(TrConfigDialog("Monochrome (White)"),
                 static_cast<int>(
                     config::Config::WINDOWS_IME_ICON_MONOCHROME_WHITE));

  body_layout->addWidget(label, 0, 0);
  body_layout->setColumnStretch(1, 1);
  body_layout->addWidget(combo, 0, 2);

  group_layout->addWidget(body);

  QLabel* note = new QLabel(
      TrConfigDialog("* Administrator approval may be required when applying "
                     "this setting. The taskbar and IME list icons may not "
                     "update immediately. If they do not update, restart "
                     "Windows."),
      group);
  note->setObjectName(QStringLiteral("windowsImeIconStyleNote"));
  note->setWordWrap(true);
  note->setContentsMargins(24, 0, 24, 9);
  group_layout->addWidget(note);

  const int insert_index = verticalLayout->indexOf(miscAdministrationWidget);
  verticalLayout->insertWidget(
      insert_index >= 0 ? insert_index : verticalLayout->count(), group);
#endif  // _WIN32
}

// TODO(taku)
// Actually ConvertFromProto and ConvertToProto are almost the same.
// The difference only SET_ and GET_. We would like to unify the twos.
namespace {
// Follow the Qt application's translation where provided. Existing .qm files
// predate this dynamically created section; Japanese OS users still receive a
// native Japanese fallback without forcing Japanese on English installations.
QString StatusUiText(const char* english, const char* japanese) {
  const QString translated = QCoreApplication::translate("ConfigDialog", english);
  if (translated != QString::fromUtf8(english)) return translated;
  return UiText(english, japanese);
}


#if !defined(_WIN32) && !defined(__APPLE__)
// A settings-only sample. Never changes the globally active renderer style or
// writes config: the independent candidate/suggestion styles are built from
// the currently displayed controls and painted directly into this widget.
QColor PreviewRGBA(const renderer::RendererStyle::RGBAColor& c) {
  return QColor(std::clamp(static_cast<int>(std::lround(c.r())), 0, 255),
                std::clamp(static_cast<int>(std::lround(c.g())), 0, 255),
                std::clamp(static_cast<int>(std::lround(c.b())), 0, 255));
}

// Keep color labels legible at GNOME font sizes without making the settings
// page wider than the display.  Reflow actual row widgets (not duplicate
// controls) so existing objectName, signal connections, and config state stay
// unchanged across one/two-column transitions.
class LinuxResponsivePaletteGrid final : public QWidget {
 public:
  explicit LinuxResponsivePaletteGrid(QWidget* parent) : QWidget(parent) {
    grid_ = new QGridLayout(this);
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setHorizontalSpacing(16);
    grid_->setVerticalSpacing(7);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
  }

  void AddColorRow(const QString& caption, QPushButton* button) {
    auto* row = new QWidget(this);
    auto* row_layout = new QHBoxLayout(row);
    row_layout->setContentsMargins(0, 0, 0, 0);
    row_layout->setSpacing(10);
    auto* label = new QLabel(caption, row);
    label->setWordWrap(false);
    label->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    button->setParent(row);
    button->setFixedSize(84, 30);
    row_layout->addWidget(label, 1);
    row_layout->addWidget(button, 0, Qt::AlignRight);
    minimum_column_width_ = std::max(
        minimum_column_width_,
        QFontMetrics(label->font()).horizontalAdvance(caption) + 84 + 10 + 8);
    rows_.push_back(row);
  }

  void Complete() { Reflow(1); }

  QSize minimumSizeHint() const override {
    QSize hint = QWidget::minimumSizeHint();
    // A two-column layout must never force the containing scroll area to
    // exceed its viewport.  The one-column width is always sufficient.
    hint.setWidth(std::min(hint.width(), minimum_column_width_));
    return hint;
  }

 protected:
  void resizeEvent(QResizeEvent* event) override {
    QWidget::resizeEvent(event);
    const int two_column_width = 2 * minimum_column_width_ + 16;
    Reflow(width() >= two_column_width ? 2 : 1);
  }

 private:
  void Reflow(int columns) {
    if (columns_ == columns) return;
    for (QWidget* row : rows_) grid_->removeWidget(row);
    for (size_t i = 0; i < rows_.size(); ++i) {
      grid_->addWidget(rows_[i], static_cast<int>(i) / columns,
                       static_cast<int>(i) % columns);
    }
    grid_->setColumnStretch(0, 1);
    grid_->setColumnStretch(1, columns == 2 ? 1 : 0);
    columns_ = columns;
    grid_->invalidate();
    updateGeometry();
  }

  QGridLayout* grid_ = nullptr;
  std::vector<QWidget*> rows_;
  int minimum_column_width_ = 0;
  int columns_ = 0;
};

class LinuxRendererAppearancePreview final : public QWidget {
 public:
  explicit LinuxRendererAppearancePreview(QWidget* parent) : QWidget(parent) {
    setFixedHeight(kFrameHeight + 2 * 28);  // Updated by Configure().
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAttribute(Qt::WA_TransparentForMouseEvents);
  }

  void Configure(
      const renderer::RendererStyle& style, int corner_radius,
      int opacity_percent, bool suggestion,
      const renderer::RendererStyleHandler::WindowShadowStyle& shadow) {
    style_.CopyFrom(style);
    radius_ = std::clamp(corner_radius,
                         static_cast<int>(renderer::kMinCandidateCornerRadius),
                         static_cast<int>(renderer::kMaxCandidateCornerRadius));
    opacity_ = std::clamp(
        opacity_percent, static_cast<int>(renderer::kMinCandidateOpacityPercent),
        static_cast<int>(renderer::kMaxCandidateOpacityPercent));
    suggestion_ = suggestion;
    shadow_ = shadow;
    const PreviewShadowMetrics metrics = ShadowMetrics();
    setFixedHeight(kFrameHeight + 2 * CandidateRowHeight() +
                   2 * metrics.margin_y);
    update();
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const PreviewShadowMetrics shadow_metrics = ShadowMetrics();
    const QRectF bounds(
        10 + shadow_metrics.margin_x, 8 + shadow_metrics.margin_y,
        std::max(0, width() - 20 - 2 * shadow_metrics.margin_x),
        std::max(0, height() - 16 - 2 * shadow_metrics.margin_y));
    if (bounds.width() < 30 || bounds.height() < 40) return;

    // The real Qt shadow is rasterized by QtWindowShadow. This embedded
    // preview uses a compact approximation, preserving direction, intensity
    // and the zero-size/zero-opacity behavior without opening a popup.
    if (shadow_metrics.spread > 0) {
      painter.setPen(Qt::NoPen);
      const QRectF shadow_bounds = bounds.translated(
          shadow_metrics.dx, shadow_metrics.dy);
      const double layer_opacity =
          std::clamp(shadow_.opacity_percent, 0u, 100u) /
          (100.0 * shadow_metrics.spread);
      for (int layer = shadow_metrics.spread; layer >= 1; --layer) {
        QColor shade(Qt::black);
        shade.setAlphaF(layer_opacity);
        painter.setBrush(shade);
        painter.drawRoundedRect(
            shadow_bounds.adjusted(-layer, -layer, layer, layer),
            radius_ + layer, radius_ + layer);
      }
    }

    const auto& text_style = style_.candidate_style();
    QColor background = PreviewRGBA(text_style.background_color());
    background.setAlpha((255 * opacity_) / 100);
    const QColor border = PreviewRGBA(style_.border_color());
    painter.setPen(QPen(border, 1));
    painter.setBrush(background);
    painter.drawRoundedRect(bounds, radius_, radius_);

    const QFont candidate_font = CandidateFont();
    const QFontMetrics metrics(candidate_font);
    const int row_height = CandidateRowHeight();
    const int start_y = static_cast<int>(bounds.top()) + 5;
    // Reserve a narrow strip for the renderer's page indicator.
    const int row_width = static_cast<int>(bounds.width()) - 19;
    if (start_y + 2 * row_height + 16 >= bounds.bottom()) return;

    const QColor foreground = PreviewRGBA(text_style.foreground_color());
    const QColor shortcut = PreviewRGBA(
        style_.shortcut_style().foreground_color());
    const QColor description = PreviewRGBA(
        style_.description_style().foreground_color());
    const QColor focused = PreviewRGBA(style_.focused_background_color());
    const QColor focused_border = PreviewRGBA(style_.focused_border_color());
    const QColor shortcut_background = PreviewRGBA(
        style_.shortcut_style().background_color());
    const QColor footer_text = PreviewRGBA(
        style_.footer_style().foreground_color());
    const QColor scrollbar_background = PreviewRGBA(
        style_.scrollbar_background_color());
    const QColor scrollbar_indicator = PreviewRGBA(
        style_.scrollbar_indicator_color());
    painter.setFont(candidate_font);
    const QStringList samples = suggestion_
        ? QStringList{QString::fromUtf8("こんにちは"),
                      QString::fromUtf8("今晩は")}
        : QStringList{QString::fromUtf8("今日は"),
                      QString::fromUtf8("きょうは")};
    for (int i = 0; i < samples.size(); ++i) {
      const int y = start_y + i * row_height;
      const QRect row(static_cast<int>(bounds.left()) + 5, y, row_width,
                      row_height);
      if (i == 0) {
        painter.fillRect(row, focused);
        painter.setPen(QPen(focused_border, 1));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(row.adjusted(0, 0, -1, -1));
      }
      painter.fillRect(QRect(row.left() + 4, row.top() + 3, 24,
                             std::max(0, row.height() - 6)),
                       shortcut_background);
      painter.setPen(shortcut);
      painter.drawText(QRect(row.left() + 6, row.top(), 22, row.height()),
                       Qt::AlignVCenter, QString::number(i + 1));
      const int description_width = row.width() >= 175 ? 50 : 0;
      painter.setPen(foreground);
      painter.drawText(QRect(row.left() + 31, row.top(),
                             std::max(0, row.width() - 42 - description_width),
                             row.height()),
                       Qt::AlignVCenter | Qt::TextSingleLine,
                       metrics.elidedText(samples.at(i), Qt::ElideRight,
                           std::max(0, row.width() - 42 - description_width)));
      if (description_width > 0) {
        painter.setPen(description);
        painter.drawText(QRect(row.right() - description_width, row.top(),
                               description_width, row.height()),
                         Qt::AlignVCenter | Qt::AlignRight,
                         QString::fromUtf8("説明"));
      }
    }
    const QRectF scrollbar_track(bounds.right() - 11, start_y, 5,
                                 2 * row_height);
    painter.fillRect(scrollbar_track, scrollbar_background);
    painter.fillRect(QRectF(scrollbar_track.left(), scrollbar_track.top(),
                            scrollbar_track.width(), row_height),
                     scrollbar_indicator);

    const int footer_y = start_y + 2 * row_height + 5;
    const QRectF footer_rect(bounds.left() + 1, footer_y,
                             bounds.width() - 2, 24);
    QLinearGradient footer_gradient(footer_rect.topLeft(),
                                    footer_rect.bottomLeft());
    footer_gradient.setColorAt(0.0, PreviewRGBA(style_.footer_top_color()));
    footer_gradient.setColorAt(1.0, PreviewRGBA(style_.footer_bottom_color()));
    painter.fillRect(footer_rect, footer_gradient);
    if (style_.footer_border_colors_size() > 0) {
      painter.setPen(PreviewRGBA(style_.footer_border_colors(0)));
      painter.drawLine(footer_rect.topLeft(), footer_rect.topRight());
    }
    painter.setPen(footer_text);
    painter.setFont(font());
    painter.drawText(footer_rect.adjusted(5, 0, -5, 0),
                     Qt::AlignVCenter | Qt::AlignRight,
                     QStringLiteral("1 / 5"));
  }

 private:
  struct PreviewShadowMetrics {
    int spread = 0;
    double dx = 0;
    double dy = 0;
    int margin_x = 0;
    int margin_y = 0;
  };

  PreviewShadowMetrics ShadowMetrics() const {
    PreviewShadowMetrics metrics;
    if (shadow_.size == 0 || shadow_.opacity_percent == 0) {
      return metrics;
    }
    // Compress large pixel distances for the embedded sample. The editable
    // values themselves are not scaled when written to the Config proto.
    metrics.spread = std::max(1, static_cast<int>(std::lround(
        24.0 * std::sqrt(std::min(shadow_.size, 96u) / 96.0))));
    const double distance =
        18.0 * std::sqrt(std::min(shadow_.distance, 96u) / 96.0);
    const double radians = (shadow_.angle_degrees % 360u) *
                           3.141592653589793 / 180.0;
    metrics.dx = std::cos(radians) * distance;
    metrics.dy = std::sin(radians) * distance;
    metrics.margin_x =
        static_cast<int>(std::ceil(metrics.spread + std::abs(metrics.dx) + 3));
    metrics.margin_y =
        static_cast<int>(std::ceil(metrics.spread + std::abs(metrics.dy) + 3));
    return metrics;
  }

  // paintEvent() uses the same row metrics as the layout calculation.
  // 58 = 8 (top outer) + 5 (row inset) + 5 (footer gap) +
  //      24 (footer) + 8 (inner bottom) + 8 (bottom outer).
  static constexpr int kFrameHeight = 58;
  QFont CandidateFont() const {
    const auto& text_style = style_.candidate_style();
    QFont candidate_font = font();
    if (!text_style.font_name().empty()) {
      candidate_font.setFamily(QString::fromStdString(text_style.font_name()));
    }
    if (text_style.font_size() > 0) {
      candidate_font.setPixelSize(std::max(1, static_cast<int>(
          std::lround(text_style.font_size()))));
    }
    candidate_font.setWeight(static_cast<QFont::Weight>(
        std::clamp(text_style.font_weight(), 100, 900)));
    return candidate_font;
  }
  int CandidateRowHeight() const {
    return std::clamp(QFontMetrics(CandidateFont()).height() + 10, 24, 40);
  }
  renderer::RendererStyle style_;
  int radius_ = 6;
  int opacity_ = 100;
  bool suggestion_ = false;
  renderer::RendererStyleHandler::WindowShadowStyle shadow_;
};

renderer::RendererStyle BuildLinuxAppearancePreviewStyle(
    const config::Config& config, bool suggestion,
    renderer::SystemColorTheme system_theme) {
  const auto candidate_theme = renderer::ResolveRendererWindowColorTheme(
      config.candidate_window_color_theme(), system_theme);
  const auto theme = suggestion
      ? renderer::ResolveDependentRendererWindowColorTheme(
            config.suggest_window_color_theme(), candidate_theme,
            system_theme)
      : candidate_theme;
  const bool follow = suggestion &&
      config.suggest_window_color_theme() ==
          config::Config::RENDERER_WINDOW_COLOR_FOLLOW_CANDIDATE;
  const auto& colors = suggestion && !follow
      ? config.suggest_window_custom_color_palette()
      : config.candidate_window_custom_color_palette();

  renderer::RendererStyle style;
  renderer::RendererStyleHandler::GetDefaultRendererStyle(&style);
  renderer::RendererStyleHandler::ApplyCandidateWindowTheme(
      theme == config::Config::RENDERER_WINDOW_COLOR_DARK, &style);
  if (theme == config::Config::RENDERER_WINDOW_COLOR_CUSTOM) {
    renderer::RendererStyleHandler::ApplyCandidateWindowCustomColors(
        colors.background_color(), colors.text_color(),
        colors.selected_background_color(), colors.selected_border_color(),
        colors.border_color(), colors.shortcut_text_color(),
        colors.shortcut_background_color(), colors.description_text_color(),
        colors.footer_text_color(), colors.footer_background_color(),
        colors.footer_border_color(), colors.scrollbar_background_color(),
        colors.scrollbar_indicator_color(), &style);
  }

  const std::string& legacy_font = config.candidate_ruby_font_name();
  const std::string font_name = suggestion
      ? (config.has_suggest_window_font_name()
             ? config.suggest_window_font_name() : legacy_font)
      : (config.has_candidate_window_font_name()
             ? config.candidate_window_font_name() : legacy_font);
  renderer::RendererStyleHandler::ApplyCandidateRubyFont(font_name, &style);
  style.mutable_candidate_style()->set_font_weight(static_cast<int>(
      suggestion ? config.suggest_window_font_weight()
                 : config.candidate_window_font_weight()));
  renderer::RendererStyleHandler::ApplyCandidateWindowSize(
      suggestion ? config.suggest_window_size_percent()
                 : config.candidate_window_size_percent(), &style);
  return style;
}
// Explicit refresh also covers a reload where color buttons change while
// theme, font and spin values stay identical (so no Qt change signals fire).
void RefreshLinuxAppearancePreviews(QObject* parent,
                                    const config::Config& config) {
  renderer::SystemColorTheme system_theme = renderer::GetSystemColorTheme();
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
  system_theme = QGuiApplication::styleHints()->colorScheme() ==
                         Qt::ColorScheme::Dark
                     ? renderer::SystemColorTheme::kDark
                     : renderer::SystemColorTheme::kLight;
#endif
  const auto refresh = [&](const char* name, bool suggestion) {
    auto* preview = static_cast<LinuxRendererAppearancePreview*>(
        parent->findChild<QWidget*>(QString::fromLatin1(name)));
    if (preview == nullptr) return;
    renderer::RendererStyleHandler::WindowShadowStyle shadow;
    shadow.size = suggestion ? config.suggest_window_shadow_size()
                             : config.candidate_window_shadow_size();
    shadow.opacity_percent = suggestion
        ? config.suggest_window_shadow_opacity_percent()
        : config.candidate_window_shadow_opacity_percent();
    shadow.angle_degrees = suggestion
        ? config.suggest_window_shadow_angle_degrees()
        : config.candidate_window_shadow_angle_degrees();
    shadow.distance = suggestion ? config.suggest_window_shadow_distance()
                                 : config.candidate_window_shadow_distance();
    preview->Configure(
        BuildLinuxAppearancePreviewStyle(config, suggestion, system_theme),
        static_cast<int>(suggestion
            ? config.suggest_window_custom_corner_radius()
            : config.candidate_window_custom_corner_radius()),
        static_cast<int>(suggestion
            ? config.suggest_window_opacity_percent()
            : config.candidate_window_opacity_percent()),
        suggestion, shadow);
  };
  refresh("linuxCandidateAppearancePreview", false);
  refresh("linuxSuggestionAppearancePreview", true);
}
#endif  // !defined(_WIN32) && !defined(__APPLE__)

// Presets own the entire style, except the enabled state.  Default font and
// automatic placement are intentional parts of each preset.
config::Config::ConversionStatusIndicatorStyle ConversionStatusPreset(int preset) {
  config::Config::ConversionStatusIndicatorStyle style;
  if (preset == 1) {
    style.set_shape(config::Config::CONVERSION_STATUS_CIRCLE);
    style.set_label(config::Config::CONVERSION_STATUS_COLOR_ONLY);
    style.set_height(14);
    style.set_opacity_percent(90);
    style.set_shadow_size(0);
    style.set_shadow_opacity_percent(0);
    style.set_shadow_distance(0);
  } else if (preset == 2) {
    // The proto default is now a rounded square with a symbol; this preset is
    // the wide capsule with the full label.
    style.set_shape(config::Config::CONVERSION_STATUS_PILL);
    style.set_label(config::Config::CONVERSION_STATUS_FULL_LABEL);
    style.set_width(84);
    style.set_height(27);
    style.set_font_size(13);
  }
  return style;
}

// Compare logical values, not SerializeAsString(): proto2 field presence is
// different for freshly created defaults and settings saved by the UI.
bool SameConversionStatusStyle(
    const config::Config::ConversionStatusIndicatorStyle& a,
    const config::Config::ConversionStatusIndicatorStyle& b) {
  return a.shape() == b.shape() && a.label() == b.label() &&
         a.placement() == b.placement() &&
         a.mozc_color() == b.mozc_color() &&
         a.zenz_pending_color() == b.zenz_pending_color() &&
         a.zenz_color() == b.zenz_color() &&
         a.reading_color() == b.reading_color() &&
         a.text_color() == b.text_color() &&
         a.border_color() == b.border_color() &&
         a.width() == b.width() && a.height() == b.height() &&
         a.font_size() == b.font_size() &&
         a.font_family() == b.font_family() &&
         a.corner_radius() == b.corner_radius() &&
         a.border_width() == b.border_width() &&
         a.opacity_percent() == b.opacity_percent() &&
         a.shadow_size() == b.shadow_size() &&
         a.shadow_opacity_percent() == b.shadow_opacity_percent() &&
         a.shadow_angle_degrees() == b.shadow_angle_degrees() &&
         a.shadow_distance() == b.shadow_distance() &&
         a.offset_x() == b.offset_x() && a.offset_y() == b.offset_y() &&
         a.gap() == b.gap();
}

class ConversionStatusPreviewWidget final : public QWidget {
 public:
  explicit ConversionStatusPreviewWidget(QWidget* parent) : QWidget(parent) {
    setFixedHeight(98);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAutoFillBackground(false);
  }
  void Configure(const config::Config::ConversionStatusIndicatorStyle& style) {
    style_.CopyFrom(style);
    update();
  }

 protected:
  void resizeEvent(QResizeEvent* event) override {
    QWidget::resizeEvent(event);
    const int desired = width() < 520 ? 166 : 98;
    if (height() != desired) setFixedHeight(desired);
  }
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor canvas = palette().color(QPalette::Base);
    QColor edge = palette().color(QPalette::Mid);
    edge.setAlpha(90);
    p.setPen(Qt::NoPen);
    p.setBrush(canvas);
    p.drawRoundedRect(QRectF(rect()), 9, 9);
    p.setPen(QPen(edge, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 9, 9);

    // Four independent status samples.  At narrow widths, flow into two rows.
    // Neither the host application's preedit nor ruby affects this preview.
    const int columns = width() < 520 ? 2 : 4;
    const int rows = 4 / columns;
    const double cell_width = (width() - 20.0) / columns;
    const double cell_height = (height() - 12.0) / rows;
    const QString labels[4] = {
        StatusUiText("Reading", "入力中"), StatusUiText("Dictionary", "辞書"),
        StatusUiText("Zenz processing", "Zenz 処理中"),
        StatusUiText("Zenz applied", "Zenz 適用済み")};
    // The words and symbols the indicator itself shows (ConversionStatusWindow).
    const QString words[4] = {UiText("Reading", "入力中"),
                              UiText("Dictionary", "辞書"),
                              QStringLiteral("Zenz…"), QStringLiteral("Zenz")};
    const QString symbols[4] = {QStringLiteral("あ"), UiText("D", "辞"),
                                QStringLiteral("…"), QStringLiteral("Z")};
    const uint32_t colors[4] = {
        style_.reading_color(), style_.mozc_color(),
        style_.zenz_pending_color(), style_.zenz_color()};
    const auto shape = style_.shape();
    const auto mode = shape == config::Config::CONVERSION_STATUS_CIRCLE &&
                              style_.label() == config::Config::CONVERSION_STATUS_FULL_LABEL
                          ? config::Config::CONVERSION_STATUS_SYMBOL : style_.label();
    QFont label_font = font();
    if (!style_.font_family().empty()) {
      label_font.setFamily(QString::fromStdString(style_.font_family()));
    }
    label_font.setPointSize(std::clamp(static_cast<int>(style_.font_size()), 8, 24));
    label_font.setWeight(QFont::Medium);
    const QFontMetrics metrics(label_font);
    const int h = std::clamp(static_cast<int>(style_.height()), 12, 100);
    const int stroke = std::clamp(static_cast<int>(style_.border_width()), 0, 5);
    const int rgb_text = static_cast<int>(style_.text_color());
    const QColor foreground((rgb_text >> 16) & 255, (rgb_text >> 8) & 255,
                            rgb_text & 255);
    const int shadow_size = std::clamp(static_cast<int>(style_.shadow_size()), 0, 15);
    const int shadow_alpha = std::clamp(static_cast<int>(style_.shadow_opacity_percent()), 0, 100);
    const double angle = style_.shadow_angle_degrees() * 3.141592653589793 / 180.0;
    const double distance = style_.shadow_distance();
    const QPointF shadow_shift(std::cos(angle) * distance,
                               std::sin(angle) * distance);
    for (int state = 0; state < 4; ++state) {
      const int col = state % columns;
      const int row = state / columns;
      const QRectF cell(10.0 + col * cell_width,
                        6.0 + row * cell_height, cell_width, cell_height);
      p.save();
      p.setClipRect(cell.adjusted(1, 1, -1, -1));
      QFont caption_font = font();
      caption_font.setPointSizeF(std::max(8.0, caption_font.pointSizeF() - 1.0));
      p.setFont(caption_font);
      p.setPen(palette().color(QPalette::Text));
      p.drawText(QRectF(cell.left() + 3, cell.top() + 2, cell.width() - 6, 18),
                 Qt::AlignHCenter | Qt::AlignVCenter, labels[state]);
      const QString title = mode == config::Config::CONVERSION_STATUS_COLOR_ONLY
          ? QString()
          : (mode == config::Config::CONVERSION_STATUS_SYMBOL ? symbols[state]
                                                              : words[state]);
      int w = std::clamp(static_cast<int>(style_.width()), 12, 240);
      if (shape == config::Config::CONVERSION_STATUS_CIRCLE) {
        w = h;
      } else if (!title.isEmpty()) {
        w = std::max(w, metrics.horizontalAdvance(title) + 28);
      }
      // Scale only when a user-selected chip exceeds its cell.  This keeps
      // four large custom labels visible instead of clipping them.
      const double zoom = std::min({1.0,
          (cell.width() - 14) / (w + shadow_size + std::abs(shadow_shift.x()) + 2.0),
          (cell.height() - 30) / (h + shadow_size + std::abs(shadow_shift.y()) + 2.0)});
      p.translate(cell.center().x(), cell.top() + cell.height() / 2 + 10);
      p.scale(std::max(0.1, zoom), std::max(0.1, zoom));
      QRectF chip(-w / 2.0, -h / 2.0, w, h);
      const int radius = shape == config::Config::CONVERSION_STATUS_CIRCLE ||
                                 shape == config::Config::CONVERSION_STATUS_PILL
          ? h / 2 : std::clamp(static_cast<int>(style_.corner_radius()), 0, h / 2);
      if (shadow_size > 0 && shadow_alpha > 0) {
        for (int i = shadow_size; i > 0; --i) {
          QColor shadow(0, 0, 0,
              std::clamp(shadow_alpha * (shadow_size - i + 1) /
                        (shadow_size * 2), 0, 80));
          p.setPen(Qt::NoPen);
          p.setBrush(shadow);
          p.drawRoundedRect(chip.adjusted(-i / 2.0, -i / 2.0,
                                          i / 2.0, i / 2.0).translated(shadow_shift),
                            radius + i / 2.0, radius + i / 2.0);
        }
      }
      p.save();
      p.setOpacity(std::clamp(style_.opacity_percent(), 20u, 100u) / 100.0);
      const uint32_t rgb = colors[state];
      const QColor base((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
      QLinearGradient gradient(chip.topLeft(), chip.bottomLeft());
      gradient.setColorAt(0, base.lighter(113));
      gradient.setColorAt(1, base);
      p.setBrush(gradient);
      if (stroke > 0) {
        const uint32_t border = style_.border_color();
        p.setPen(QPen(QColor((border >> 16) & 255, (border >> 8) & 255,
                             border & 255), stroke));
      } else {
        p.setPen(Qt::NoPen);
      }
      p.drawRoundedRect(chip, radius, radius);
      if (!title.isEmpty()) {
        QRectF label_rect = chip;
        if (shape != config::Config::CONVERSION_STATUS_CIRCLE &&
            mode == config::Config::CONVERSION_STATUS_FULL_LABEL) {
          p.setPen(Qt::NoPen);
          QColor dot = foreground;
          dot.setAlpha(215);
          p.setBrush(dot);
          p.drawEllipse(QPointF(chip.left() + 12, chip.center().y()), 2.5, 2.5);
          label_rect.adjust(17, 0, -3, 0);
        }
        p.setPen(foreground);
        p.setFont(label_font);
        p.drawText(label_rect, Qt::AlignCenter, title);
      }
      p.restore();
      p.restore();
    }
  }

 private:
  config::Config::ConversionStatusIndicatorStyle style_;
};
#ifdef _WIN32
// Keep the standard palette constants in one place: the live preview and
// "Load light/dark colors" actions must use exactly the same values.
// These are the palettes used by renderer/win32/indicator_window.cc.
struct ModeIndicatorPalette {
  uint32_t background;
  uint32_t border;
  uint32_t shadow;
  uint32_t text;
};

constexpr ModeIndicatorPalette kModeIndicatorLightPalettes[3] = {
    {0xf5f8fc, 0x5c7491, 0x788291, 0x1c2634},
    {0xebfcf8, 0x24968c, 0x69918a, 0x124e48},
    {0xf4f4ff, 0x626cd7, 0x78789b, 0x303469},
};
constexpr ModeIndicatorPalette kModeIndicatorDarkPalettes[3] = {
    {0x1e2634, 0x6082aa, 0x000000, 0xebf2fa},
    {0x14403d, 0x46beb4, 0x000000, 0xf5ffff},
    {0x2a2c46, 0x7e87f5, 0x000000, 0xf5f5ff},
};

// Read the editor controls directly so that the preview includes unsaved
// changes. The real overlay uses BalloonImage/GDI; this is a Qt approximation
// with the same theme colors, nominal geometry and mode labels.
class ModeIndicatorPreviewWidget final : public QWidget {
 public:
  ModeIndicatorPreviewWidget(QWidget* settings, QWidget* parent)
      : QWidget(parent), settings_(settings) {
    setFixedHeight(122);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAutoFillBackground(false);
  }

 protected:
  void resizeEvent(QResizeEvent* event) override {
    QWidget::resizeEvent(event);
    // Three labels and compact glyphs fit side by side above 310 logical px.
    // At 150% Windows scaling, a visually wide preview can be <450 logical px.
    const int desired = width() < 310 ? 224 : 122;
    if (height() != desired) setFixedHeight(desired);
  }

  void paintEvent(QPaintEvent*) override {
    const auto& defaults = GetDefaultModeIndicatorCustomStyle();
    auto spin = [this](const char* name, int fallback) {
      const auto* widget = settings_->findChild<QSpinBox*>(name);
      return widget != nullptr ? widget->value() : fallback;
    };
    auto color = [this](const char* name, uint32_t fallback) {
      return GetColorButtonRgb(settings_->findChild<QPushButton*>(name),
                               fallback);
    };
    const auto* theme_combo =
        settings_->findChild<QComboBox*>("modeIndicatorThemeComboBox");
    const int theme = theme_combo != nullptr
        ? theme_combo->currentData().toInt()
        : static_cast<int>(config::Config::WINDOWS_MODE_INDICATOR_THEME_SYSTEM);
    const bool custom = theme ==
        static_cast<int>(config::Config::WINDOWS_MODE_INDICATOR_THEME_CUSTOM);
    const bool dark = renderer::ResolveWindowsModeIndicatorTheme(
        static_cast<config::Config::WindowsModeIndicatorTheme>(theme),
        renderer::GetSystemColorTheme()) == renderer::SystemColorTheme::kDark;

    const ModeIndicatorPalette custom_colors[3] = {
        {color("modeIndicatorAsciiBackgroundColorButton", defaults.ascii_background_color()),
         color("modeIndicatorAsciiBorderColorButton", defaults.ascii_border_color()),
         color("modeIndicatorAsciiShadowColorButton", defaults.ascii_shadow_color()),
         color("modeIndicatorAsciiTextColorButton", defaults.ascii_text_color())},
        {color("modeIndicatorHiraganaBackgroundColorButton", defaults.hiragana_background_color()),
         color("modeIndicatorHiraganaBorderColorButton", defaults.hiragana_border_color()),
         color("modeIndicatorHiraganaShadowColorButton", defaults.hiragana_shadow_color()),
         color("modeIndicatorHiraganaTextColorButton", defaults.hiragana_text_color())},
        {color("modeIndicatorKatakanaBackgroundColorButton", defaults.katakana_background_color()),
         color("modeIndicatorKatakanaBorderColorButton", defaults.katakana_border_color()),
         color("modeIndicatorKatakanaShadowColorButton", defaults.katakana_shadow_color()),
         color("modeIndicatorKatakanaTextColorButton", defaults.katakana_text_color())},
    };
    const ModeIndicatorPalette* palettes = custom ? custom_colors
        : (dark ? kModeIndicatorDarkPalettes : kModeIndicatorLightPalettes);
    const int chip_width = custom
        ? spin("modeIndicatorWidthSpinBox", defaults.width()) : 36;
    const int chip_height = custom
        ? spin("modeIndicatorHeightSpinBox", defaults.height()) : 28;
    const int corner = custom
        ? spin("modeIndicatorCornerRadiusSpinBox", defaults.corner_radius()) : 8;
    const int label_size = custom
        ? spin("modeIndicatorLabelSizeSpinBox", defaults.label_size()) : 12;
    const int border = custom
        ? spin("modeIndicatorBorderThicknessSpinBox", defaults.border_thickness()) : 1;
    const int blur = custom
        ? spin("modeIndicatorShadowBlurSpinBox", defaults.shadow_blur()) : 4;
    const int opacity = custom
        ? spin("modeIndicatorShadowOpacitySpinBox", defaults.shadow_opacity_percent())
        : (dark ? 25 : 22);
    const int shadow_x = custom
        ? spin("modeIndicatorShadowOffsetXSpinBox", defaults.shadow_offset_x()) : 0;
    const int shadow_y = custom
        ? spin("modeIndicatorShadowOffsetYSpinBox", defaults.shadow_offset_y()) : 1;

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(palette().color(QPalette::Base));
    painter.drawRoundedRect(QRectF(rect()), 9, 9);
    QColor outline = palette().color(QPalette::Mid);
    outline.setAlpha(90);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(outline, 1));
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 9, 9);

    const bool narrow = width() < 310;
    const double cell_width = narrow ? width() - 20.0 : (width() - 20.0) / 3;
    const double cell_height = narrow ? (height() - 12.0) / 3 : height() - 12.0;
    const QString captions[3] = {
        StatusUiText("Alphanumeric", "英数"),
        StatusUiText("Hiragana", "ひらがな"),
        StatusUiText("Katakana", "カタカナ")};
    const QString glyphs[3] = {
        QStringLiteral("A"), QString::fromUtf8("あ"), QString::fromUtf8("ア")};
    QFont caption_font = font();
    caption_font.setPointSizeF(std::max(8.0, caption_font.pointSizeF() - 1.0));
    QFont glyph_font = font();
    glyph_font.setPointSize(std::clamp(label_size, 8, 32));

    for (int i = 0; i < 3; ++i) {
      const QRectF cell(10.0 + (narrow ? 0 : i) * cell_width,
                        6.0 + (narrow ? i : 0) * cell_height,
                        cell_width, cell_height);
      painter.save();
      painter.setClipRect(cell.adjusted(2, 2, -2, -2));
      painter.setFont(caption_font);
      painter.setPen(palette().color(QPalette::Text));
      painter.drawText(QRectF(cell.left(), cell.top() + 2,
                              cell.width(), 19),
                       Qt::AlignCenter, captions[i]);
      const double shadow_extent = blur * 2.0 +
          std::max(std::abs(shadow_x), std::abs(shadow_y));
      const double scale = std::clamp(std::min(
          (cell.width() - 18.0) / (chip_width + shadow_extent + 6.0),
          (cell.height() - 30.0) / (chip_height + shadow_extent + 6.0)),
          0.1, 1.0);
      painter.translate(cell.center().x(), cell.center().y() + 10);
      painter.scale(scale, scale);
      const QRectF chip(-chip_width / 2.0, -chip_height / 2.0,
                        chip_width, chip_height);
      const double radius = std::clamp(static_cast<double>(corner), 0.0,
                                       std::min(chip.width(), chip.height()) / 2.0);
      for (int spread = blur; spread > 0 && opacity > 0; --spread) {
        QColor shade = RgbHexToQColor(palettes[i].shadow);
        shade.setAlpha(std::clamp(opacity * (blur - spread + 1) * 255 /
                                  (blur * 100 * 2), 0, 255));
        painter.setPen(Qt::NoPen);
        painter.setBrush(shade);
        painter.drawRoundedRect(
            chip.adjusted(-spread, -spread, spread, spread)
                .translated(shadow_x, shadow_y),
            radius + spread, radius + spread);
      }
      painter.setBrush(RgbHexToQColor(palettes[i].background));
      painter.setPen(border > 0
                         ? QPen(RgbHexToQColor(palettes[i].border), border)
                         : QPen(Qt::NoPen));
      painter.drawRoundedRect(chip, radius, radius);
      painter.setPen(RgbHexToQColor(palettes[i].text));
      painter.setFont(glyph_font);
      painter.drawText(chip, Qt::AlignCenter | Qt::TextSingleLine, glyphs[i]);
      painter.restore();
    }
  }

 private:
  QWidget* settings_;
};
#endif  // _WIN32

// A settings-only approximation of the renderer output.  This never creates
// a renderer window or writes to ConfigHandler: it reads the unsaved Qt widgets.
class RendererWindowAppearancePreview final : public QWidget {
 public:
  enum class Kind { kCandidate, kSuggestion, kRuby };

  RendererWindowAppearancePreview(QWidget* settings, Kind kind, QWidget* parent)
      : QWidget(parent), settings_(settings), kind_(kind) {
    setFixedHeight(170);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  }

  void Refresh() {
    if (isVisible()) {
      repaint();
    } else {
      update();
    }
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor base = palette().color(QPalette::Base);
    QColor outline = palette().color(QPalette::Mid);
    outline.setAlpha(95);
    painter.setPen(Qt::NoPen);
    painter.setBrush(base);
    painter.drawRoundedRect(QRectF(rect()), 8, 8);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(outline, 1));
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5),
                            8, 8);

    auto get_value = [this](const QString& name, int fallback) {
      const QSpinBox* control = settings_->findChild<QSpinBox*>(name);
      return control ? control->value() : fallback;
    };
    auto get_theme = [this](const char* name) {
      return static_cast<config::Config::RendererWindowColorTheme>(
          GetComboCurrentData(FindComboBox(settings_, name),
                              config::Config::RENDERER_WINDOW_COLOR_AUTO));
    };

    const auto system_theme = renderer::GetSystemColorTheme();
    const auto candidate_theme = renderer::ResolveRendererWindowColorTheme(
        get_theme("candidateWindowColorThemeComboBox"), system_theme);
    const auto target_theme = kind_ == Kind::kCandidate
        ? candidate_theme
        : renderer::ResolveDependentRendererWindowColorTheme(
              get_theme(kind_ == Kind::kSuggestion
                            ? "suggestWindowColorThemeComboBox"
                            : "rubyWindowColorThemeComboBox"),
              candidate_theme, system_theme);
    const bool dark = target_theme ==
        config::Config::RENDERER_WINDOW_COLOR_DARK;
    const QString candidate_prefix = QStringLiteral("candidateWindow");
    const auto candidate_palette =
        candidate_theme == config::Config::RENDERER_WINDOW_COLOR_CUSTOM
            ? GetCandidatePaletteButtons(settings_, candidate_prefix,
                                         kLightCandidatePalette)
            : (candidate_theme == config::Config::RENDERER_WINDOW_COLOR_DARK
                   ? kDarkCandidatePalette : kLightCandidatePalette);

    const bool follows_candidate = kind_ != Kind::kCandidate &&
        get_theme(kind_ == Kind::kSuggestion
                      ? "suggestWindowColorThemeComboBox"
                      : "rubyWindowColorThemeComboBox") ==
            config::Config::RENDERER_WINDOW_COLOR_FOLLOW_CANDIDATE;
    CandidateWindowPaletteDefaults candidate_like =
        dark ? kDarkCandidatePalette : kLightCandidatePalette;
    if (kind_ == Kind::kCandidate || follows_candidate) {
      candidate_like = candidate_palette;
    } else if (target_theme == config::Config::RENDERER_WINDOW_COLOR_CUSTOM &&
               kind_ == Kind::kSuggestion) {
      candidate_like = GetCandidatePaletteButtons(
          settings_, QStringLiteral("suggestWindow"), kLightCandidatePalette);
    }
    RubyWindowPaletteDefaults ruby =
        dark ? kDarkRubyPalette : kLightRubyPalette;
    if (follows_candidate) {
      ruby = {candidate_palette.background_color,
              candidate_palette.text_color, candidate_palette.border_color};
    } else if (kind_ == Kind::kRuby &&
               target_theme == config::Config::RENDERER_WINDOW_COLOR_CUSTOM) {
      ruby = GetRubyPaletteButtons(settings_, QStringLiteral("rubyWindow"),
                                   kLightRubyPalette);
    }

    const QString prefix = kind_ == Kind::kCandidate
        ? QStringLiteral("candidateWindow")
        : (kind_ == Kind::kSuggestion
               ? QStringLiteral("suggestWindow")
               : QStringLiteral("rubyWindow"));
    const int size_percent = get_value(prefix + "SizePercentSpinBox", 100);
    const int corner = get_value(prefix + "CornerRadiusSpinBox",
                                 kind_ == Kind::kRuby ? 9 : 6);
    const int opacity = get_value(prefix + "OpacityPercentSpinBox",
                                  kind_ == Kind::kRuby ? 90 : 100);
    const int spread = get_value(prefix + "ShadowSizeSpinBox", 5);
    const int shadow_opacity = get_value(
        prefix + "ShadowOpacityPercentSpinBox", kind_ == Kind::kRuby ? 8 : 10);
    const int distance = get_value(prefix + "ShadowDistanceSpinBox",
                                   kind_ == Kind::kRuby ? 3 : 6);
    const int angle = get_value(prefix + "ShadowAngleDegreesSpinBox", 45);
    int font_weight = 400;
    if (const auto* combo = FindComboBox(
            settings_, (prefix + "FontWeightComboBox").toLatin1().constData())) {
      font_weight = GetComboCurrentData(combo, 400);
    }

    QFont text_font = font();
    const char* font_picker = kind_ == Kind::kCandidate
        ? "candidateRubyFontComboBox"
        : (kind_ == Kind::kSuggestion
               ? "suggestWindowFontNameComboBox"
               : "rubyWindowFontNameComboBox");
    if (const QComboBox* font_combo = FindComboBox(settings_, font_picker)) {
      const QString family = font_combo->currentData().toString();
      if (!family.isEmpty()) {
        text_font.setFamily(family);
      }
    }
    text_font.setWeight(static_cast<QFont::Weight>(
        std::clamp(font_weight, 100, 900)));
    const double size_factor = size_percent / 100.0;
    text_font.setPointSizeF(kind_ == Kind::kRuby
        ? std::clamp(13.0 * size_factor, 10.4, 26.0)
        : std::clamp(10.0 * size_factor, 8.0, 18.0));

    // The real Windows ruby window sizes itself to the measured reading text
    // plus horizontal/vertical padding, rather than using a fixed 225x60 box.
    // A short reading makes the representative live-conversion overlay clear.
    const QString ruby_reading = QStringLiteral("きょうは");
    const QString ruby_composition = QStringLiteral("今日は");
    const QFontMetricsF ruby_metrics(text_font);
    // Native ruby spacing uses 144 DPI as its design baseline. Qt measures
    // here in logical pixels, so normalize the spacing for the preview.
    const double ruby_dpi_factor =
        std::clamp(logicalDpiX() / 144.0, 0.5, 2.0);
    const double ruby_pad_x =
        get_value("rubyWindowHorizontalPaddingSpinBox", 14) *
        size_factor * ruby_dpi_factor;
    const double ruby_pad_y =
        get_value("rubyWindowVerticalPaddingSpinBox", 6) *
        size_factor * ruby_dpi_factor;
    const double target_width = kind_ == Kind::kRuby
        ? ruby_metrics.horizontalAdvance(ruby_reading) + 2 * ruby_pad_x
        : 275.0 * size_factor;
    const double target_height = kind_ == Kind::kRuby
        ? ruby_metrics.height() + 2 * ruby_pad_y
        : 105.0 * size_factor;
    const double available_width = std::max(80, width() - 58);
    const double scale = std::min({1.20, available_width / target_width,
                                   (kind_ == Kind::kRuby ? 100.0 : 130.0) /
                                       target_height});
    painter.save();
    painter.translate(width() / 2.0, height() / 2.0 + 6);
    painter.scale(scale, scale);
    const QRectF window(-target_width / 2, -target_height / 2,
                        target_width, target_height);
    const double radius = std::clamp<double>(corner, 0.0, 24.0);
    const double radians = angle * 3.141592653589793 / 180.0;
    const double dx = std::cos(radians) * distance;
    const double dy = std::sin(radians) * distance;
    // A lightweight approximate shadow, kept separate from production GDI.
    for (int i = std::min(spread, 16); i >= 1; --i) {
      QColor shade = Qt::black;
      shade.setAlpha(std::clamp(shadow_opacity * 255 /
                                    (100 * std::max(1, std::min(spread, 16))),
                                0, 255));
      painter.setPen(Qt::NoPen);
      painter.setBrush(shade);
      painter.drawRoundedRect(window.adjusted(-i, -i, i, i).translated(dx, dy),
                              radius + i, radius + i);
    }
    painter.setOpacity(opacity / 100.0);
    const QColor background = RgbHexToQColor(
        kind_ == Kind::kRuby ? ruby.background_color
                             : candidate_like.background_color);
    const QColor border = RgbHexToQColor(
        kind_ == Kind::kRuby ? ruby.border_color
                             : candidate_like.border_color);
    const QColor foreground = RgbHexToQColor(
        kind_ == Kind::kRuby ? ruby.text_color
                             : candidate_like.text_color);
    painter.setPen(QPen(border, 1));
    painter.setBrush(background);
    painter.drawRoundedRect(window, radius, radius);

    QPainterPath clip;
    clip.addRoundedRect(window.adjusted(1, 1, -1, -1), radius, radius);
    painter.setClipPath(clip);
    painter.setFont(text_font);
    if (kind_ == Kind::kRuby) {
      const QRectF ruby_text = window.adjusted(
          ruby_pad_x, ruby_pad_y, -ruby_pad_x, -ruby_pad_y);
      painter.setPen(foreground);
      painter.drawText(ruby_text, Qt::AlignCenter | Qt::TextSingleLine,
                       ruby_reading);
      painter.setClipping(false);
      painter.setOpacity(1.0);
      painter.setPen(palette().color(QPalette::Text));
      // The reading overlay floats above the composition text. The gap is
      // the configured distance from the real composition, not inner padding.
      const double gap = get_value("rubyWindowCompositionGapSpinBox", 4) *
                         size_factor * ruby_dpi_factor;
      QFont composition_font = font();
      composition_font.setPointSizeF(12.0);
      painter.setFont(composition_font);
      const QFontMetricsF composition_metrics(composition_font);
      painter.drawText(QRectF(window.center().x() -
                                  composition_metrics.horizontalAdvance(
                                      ruby_composition) / 2.0,
                              window.bottom() + gap,
                              composition_metrics.horizontalAdvance(
                                  ruby_composition),
                              composition_metrics.height()),
                       Qt::AlignCenter | Qt::TextSingleLine,
                       ruby_composition);
    } else {
      const QString candidates[] = {
          QStringLiteral("今日はいい天気です"),
          QStringLiteral("今日もいい天気です"),
          QStringLiteral("今日は良い天気")};
      const double row_height = std::max(19.0, (window.height() - 25) / 3.0);
      for (int i = 0; i < 3; ++i) {
        const QRectF row(window.left() + 5,
                         window.top() + 2 + row_height * i,
                         window.width() - 10, row_height);
        if (i == 0) {
          painter.setPen(QPen(RgbHexToQColor(
              candidate_like.selected_border_color), 1));
          painter.setBrush(RgbHexToQColor(
              candidate_like.selected_background_color));
          painter.drawRoundedRect(row, 3, 3);
        }
        const QRectF shortcut(row.left() + 2, row.top() + 3, 24, row.height() - 6);
        painter.fillRect(shortcut, RgbHexToQColor(
            candidate_like.shortcut_background_color));
        painter.setFont(text_font);
        painter.setPen(RgbHexToQColor(candidate_like.shortcut_text_color));
        painter.drawText(shortcut, Qt::AlignCenter,
                         QString::number(i + 1));
        painter.setPen(foreground);
        painter.drawText(row.adjusted(32, 0, -4, 0),
                         Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                         candidates[i]);
      }
      const QRectF footer(window.left() + 1, window.bottom() - 27,
                          window.width() - 2, 26);
      painter.fillRect(footer, RgbHexToQColor(
          candidate_like.footer_background_color));
      painter.setPen(QPen(RgbHexToQColor(
          candidate_like.footer_border_color), 1));
      painter.drawLine(footer.topLeft(), footer.topRight());
      painter.setPen(RgbHexToQColor(candidate_like.footer_text_color));
      QFont footer_font = text_font;
      footer_font.setPointSizeF(std::max(8.0, text_font.pointSizeF() - 1.0));
      painter.setFont(footer_font);
      painter.drawText(footer.adjusted(9, 0, -8, 0),
                       Qt::AlignVCenter | Qt::AlignRight,
                       kind_ == Kind::kCandidate
                           ? QStringLiteral("1 / 3")
                           : QStringLiteral("予測候補"));
      const QRectF track(window.right() - 8, window.top() + 4,
                         4, window.height() - 36);
      painter.fillRect(track, RgbHexToQColor(
          candidate_like.scrollbar_background_color));
      painter.fillRect(QRectF(track.left(), track.top(), 4, track.height() / 2),
                       RgbHexToQColor(candidate_like.scrollbar_indicator_color));
    }
    painter.restore();
    painter.setPen(palette().color(QPalette::Text));
    QFont label_font = font();
    label_font.setPointSizeF(std::max(8.0, label_font.pointSizeF() - 1));
    painter.setFont(label_font);
    painter.drawText(QRectF(12, 6, width() - 24, 19),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     StatusUiText("Preview (illustrative)", "プレビュー（表示例）"));
  }

 private:
  QWidget* settings_;
  Kind kind_;
};
}  // namespace

void ConfigDialog::UpdateConversionStatusPreview() {
  if (!conversion_status_preview_) return;
  config::Config config;
  ConvertRendererAppearanceToProto(&config);
  const auto& style = config.conversion_status_indicator_style();
  auto* preview = static_cast<ConversionStatusPreviewWidget*>(conversion_status_preview_);
  preview->Configure(style);
  if (QComboBox* preset = FindComboBox(this, "conversionStatusPresetComboBox")) {
    int matching = -1;  // Custom, including custom font and placement.
    for (int i = 0; i < 3; ++i) {
      if (SameConversionStatusStyle(style, ConversionStatusPreset(i))) {
        matching = i;
        break;
      }
    }
    const QSignalBlocker block(preset);
    SetComboCurrentData(preset, matching);
    if (QPushButton* apply =
            findChild<QPushButton*>("conversionStatusApplyPresetButton")) {
      apply->setEnabled(matching >= 0);
    }
  }
}

// The section at the top of the Appearance page: the preview of the candidate
// window with the settings that decide its look (theme, base colour, corner
// radius, opacity and the two display switches). The theme, corner radius and
// opacity are the existing controls of the candidate window, moved here; the
// base colour and the switches are new. Everything else (size, font, shadow,
// custom colours, suggestion and ruby windows) stays in the tabs below.
QWidget* ConfigDialog::CreateOshirukoAppearanceSection(QWidget* parent,
                                                       QComboBox* theme_combo,
                                                       QSpinBox* radius_spin,
                                                       QSpinBox* opacity_spin) {
  auto* section = new QWidget(parent);
  section->setObjectName(QStringLiteral("oshirukoAppearanceSection"));
  section->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  auto* root = new QVBoxLayout(section);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  // Header in the style of the other sections of this page.
  auto* header = new QWidget(section);
  auto* header_layout = new QHBoxLayout(header);
  header_layout->setContentsMargins(9, 9, 9, 9);
  header_layout->setSpacing(8);
  auto* title = new QLabel(
      tr("Candidate window look"), header);
  title->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
  auto* line = new QFrame(header);
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Sunken);
  line->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  header_layout->addWidget(title, 0, Qt::AlignVCenter);
  header_layout->addWidget(line, 1, Qt::AlignVCenter);
  root->addWidget(header);

  auto* body = new QWidget(section);
  auto* body_layout = new QVBoxLayout(body);
  body_layout->setContentsMargins(24, 0, 24, 9);
  body_layout->setSpacing(8);
  root->addWidget(body);

  auto* preview = new OshirukoWindowPreview(body);
  preview->setObjectName(QStringLiteral("candidateWindowAppearancePreview"));
  oshiruko_previews_.push_back(preview);
  body_layout->addWidget(preview);
  // AUTO follows the system theme, also while the dialog is open.
  if (QGuiApplication::styleHints() != nullptr) {
    QObject::connect(QGuiApplication::styleHints(),
                     &QStyleHints::colorSchemeChanged, this,
                     [this](Qt::ColorScheme) { RefreshOshirukoPreviews(); });
  }

  auto* form = new QGridLayout();
  form->setHorizontalSpacing(10);
  form->setVerticalSpacing(7);
  form->setColumnStretch(1, 1);
  body_layout->addLayout(form);
  int row = 0;

  // Theme: light, dark, follow macOS, or the custom palette.
  form->addWidget(new QLabel(tr("Theme"), body), row, 0);
  theme_combo->setParent(body);
  theme_combo->show();
  form->addWidget(theme_combo, row, 1, 1, 2);
  ++row;

  // Size of the conversion and suggestion windows and the usage panel.
  form->addWidget(new QLabel(tr("Size"), body), row, 0);
  auto* size = new QComboBox(body);
  size->setObjectName(QStringLiteral("oshirukoWindowSizeComboBox"));
  size->addItem(tr("Small"),
                static_cast<int>(config::Config::OSHIRUKO_WINDOW_SIZE_SMALL));
  size->addItem(tr("Medium"),
                static_cast<int>(config::Config::OSHIRUKO_WINDOW_SIZE_MEDIUM));
  size->addItem(tr("Large"),
                static_cast<int>(config::Config::OSHIRUKO_WINDOW_SIZE_LARGE));
  SetComboCurrentData(
      size, static_cast<int>(config::Config::OSHIRUKO_WINDOW_SIZE_MEDIUM));
  form->addWidget(size, row, 1, 1, 2);
  ++row;

  // Base colour: five seeds, each shown with its key colour.
  form->addWidget(new QLabel(tr("Base color"), body), row,
                  0);
  auto* seed = new QComboBox(body);
  seed->setObjectName(QStringLiteral("oshirukoThemeSeedComboBox"));
  struct SeedEntry {
    renderer::MaterialSeed seed;
    config::Config::OshirukoThemeSeed value;
    QString name;
  };
  const SeedEntry seeds[] = {
      {renderer::MaterialSeed::kGreen, config::Config::OSHIRUKO_SEED_GREEN,
       tr("Green")},
      {renderer::MaterialSeed::kTeal, config::Config::OSHIRUKO_SEED_TEAL,
       tr("Teal")},
      {renderer::MaterialSeed::kBlue, config::Config::OSHIRUKO_SEED_BLUE,
       tr("Blue")},
      {renderer::MaterialSeed::kPurple, config::Config::OSHIRUKO_SEED_PURPLE,
       tr("Purple")},
      {renderer::MaterialSeed::kOrange, config::Config::OSHIRUKO_SEED_ORANGE,
       tr("Orange")},
  };
  for (const SeedEntry& entry : seeds) {
    const uint32_t key = renderer::GetMaterialSeedKeyColor(entry.seed);
    QPixmap swatch(14, 14);
    swatch.fill(Qt::transparent);
    {
      QPainter painter(&swatch);
      painter.setRenderHint(QPainter::Antialiasing);
      painter.setPen(Qt::NoPen);
      painter.setBrush(QColor((key >> 16) & 0xff, (key >> 8) & 0xff, key & 0xff));
      painter.drawEllipse(QRectF(0.5, 0.5, 13, 13));
    }
    seed->addItem(QIcon(swatch), entry.name, static_cast<int>(entry.value));
  }
  seed->setMinimumHeight(24);
  form->addWidget(seed, row, 1, 1, 2);
  ++row;
  auto* custom_note = new QLabel(
      tr("With the Custom theme, the custom colors below are used "
                   "instead of the base color."),
      body);
  custom_note->setObjectName(QStringLiteral("oshirukoCustomThemeNote"));
  custom_note->setWordWrap(true);
  form->addWidget(custom_note, row, 1, 1, 2);
  ++row;

  // Corner radius and opacity: the existing spin boxes with a slider each.
  const auto add_slider_row = [&](const QString& label, QSpinBox* spin) {
    form->addWidget(new QLabel(label, body), row, 0);
    auto* slider = new QSlider(Qt::Horizontal, body);
    slider->setRange(spin->minimum(), spin->maximum());
    slider->setValue(spin->value());
    spin->setParent(body);
    spin->show();
    form->addWidget(slider, row, 1);
    form->addWidget(spin, row, 2);
    // Both ways, without feedback: the spin box stays the one source of truth.
    QObject::connect(slider, &QSlider::valueChanged, spin, &QSpinBox::setValue);
    QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), slider,
                     [slider](int value) {
                       const QSignalBlocker block(slider);
                       slider->setValue(value);
                     });
    ++row;
  };
  add_slider_row(tr("Corner radius"), radius_spin);
  add_slider_row(tr("Opacity"), opacity_spin);

  // The two display switches.
  auto* usage = new QCheckBox(
      tr("Show usage examples"), body);
  usage->setObjectName(QStringLiteral("oshirukoShowUsagePanelCheckBox"));
  usage->setChecked(true);
  form->addWidget(usage, row++, 1, 1, 2);
  auto* ai = new QCheckBox(
      tr("Label candidates chosen by AI"),
      body);
  ai->setObjectName(QStringLiteral("oshirukoShowAiLabelCheckBox"));
  ai->setChecked(true);
  form->addWidget(ai, row++, 1, 1, 2);

  QObject::connect(seed, QOverload<int>::of(&QComboBox::currentIndexChanged),
                   this, [this](int) {
                     UpdateRendererAppearanceControls();
                     EnableApplyButton();
                   });
  QObject::connect(size, QOverload<int>::of(&QComboBox::currentIndexChanged),
                   this, [this](int) {
                     RefreshOshirukoPreviews();
                     EnableApplyButton();
                   });
  for (QCheckBox* check : {usage, ai}) {
    QObject::connect(check, &QCheckBox::toggled, this, [this](bool) {
      RefreshOshirukoPreviews();
      EnableApplyButton();
    });
  }
  return section;
}

// Draws the previews from what the controls show now, with the renderer's own
// style builder. Nothing is saved and no renderer window is touched.
void ConfigDialog::RefreshOshirukoPreviews() {
  if (oshiruko_previews_.empty()) {
    return;
  }
  config::Config pending = base_config_;
  ConvertRendererAppearanceToProto(&pending);
  const renderer::SystemColorTheme system_theme = renderer::GetSystemColorTheme();
  for (QWidget* widget : oshiruko_previews_) {
    static_cast<OshirukoWindowPreview*>(widget)->SetLook(
        renderer::BuildCandidateWindowLook(pending, system_theme));
  }
}

void ConfigDialog::InitializeRendererAppearanceControls() {
  // The section title, reset button, and separator are shared by all
  // desktop platforms; the editor widgets below can remain renderer-specific.
  const auto create_appearance_header = [this](QWidget* parent) -> QWidget* {
    QWidget* section = new QWidget(parent);
    QHBoxLayout* section_layout = new QHBoxLayout(section);
    section_layout->setContentsMargins(9, 9, 9, 9);
    QLabel* section_label =
        new QLabel(tr("Candidate and ruby window appearance"),
                   section);
    QPushButton* reset_button = new QPushButton(tr("Reset"), section);
    reset_button->setObjectName(QStringLiteral("rendererAppearanceResetButton"));
    reset_button->setFixedWidth(64);
    reset_button->setMinimumHeight(24);
#if defined(__linux__)
    reset_button->setToolTip(StatusUiText(
        "Reset candidate and suggestion appearance (ruby is unavailable)",
        "候補とサジェストの外観を初期化します（ルビは未対応）"));
#else
    reset_button->setToolTip(tr(
        "Reset candidate and ruby window appearance to defaults"));
#endif  // __linux__
    QFrame* section_line = new QFrame(section);
    section_line->setFrameShape(QFrame::HLine);
    section_line->setFrameShadow(QFrame::Sunken);
    section_label->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    reset_button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    section_line->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    section_layout->setSpacing(0);
    section_layout->addWidget(section_label, 0, Qt::AlignVCenter);
    section_layout->addSpacing(8);
    section_layout->addWidget(reset_button, 0, Qt::AlignVCenter);
    section_layout->addSpacing(8);
    section_layout->addWidget(section_line, 1, Qt::AlignVCenter);
    QObject::connect(reset_button, SIGNAL(clicked()), this,
                     SLOT(ResetRendererAppearanceControls()));
    return section;
  };

#if !defined(_WIN32) && !defined(__APPLE__)
  // A single scroll area for the settings belongs INSIDE each platform tab.
  // Keeping the preview OUTSIDE that area makes it visible as colors/shadows
  // are edited and avoids nested scrolling with inputAppearanceScrollArea.
  // Ruby controls are omitted until a Linux ruby renderer actually exists.
  auto* linux_group = new QWidget(inputAppearanceTab);
  linux_group->setObjectName(QStringLiteral("linuxRendererAppearanceGroupBox"));
  auto* layout = new QVBoxLayout(linux_group);
  layout->setContentsMargins(8, 4, 8, 6);
  layout->setSpacing(6);
  layout->addWidget(create_appearance_header(linux_group));
  auto* linux_window_tabs = new QTabWidget(linux_group);
  linux_window_tabs->setObjectName(QStringLiteral("rendererWindowAppearanceTabs"));
  linux_window_tabs->setDocumentMode(true);
  auto* candidate_page = new QWidget(linux_window_tabs);
  candidate_page->setObjectName(QStringLiteral("candidateWindowAppearanceTab"));
  auto* suggestion_page = new QWidget(linux_window_tabs);
  suggestion_page->setObjectName(QStringLiteral("suggestWindowAppearanceTab"));
  struct LinuxAppearancePage {
    QFormLayout* appearance;
    QVBoxLayout* sections;
  };
  const auto make_page = [](QWidget* page, const char* scroll_name,
                            const char* preview_name) -> LinuxAppearancePage {
    auto* page_layout = new QVBoxLayout(page);
    page_layout->setContentsMargins(8, 6, 8, 6);
    page_layout->setSpacing(7);

    auto* preview_container = new QWidget(page);
    auto* preview_layout = new QVBoxLayout(preview_container);
    preview_layout->setContentsMargins(0, 0, 0, 0);
    preview_layout->setSpacing(3);
    auto* caption = new QLabel(
        StatusUiText("Live preview", "プレビュー"), preview_container);
    QFont caption_font = caption->font();
    caption_font.setBold(true);
    caption->setFont(caption_font);
    preview_layout->addWidget(caption);
    auto* preview = new LinuxRendererAppearancePreview(preview_container);
    preview->setObjectName(QString::fromLatin1(preview_name));
    preview_layout->addWidget(preview);
    page_layout->addWidget(preview_container, 0);

    auto* editor_scroll = new QScrollArea(page);
    editor_scroll->setObjectName(QString::fromLatin1(scroll_name));
    editor_scroll->setFrameShape(QFrame::NoFrame);
    editor_scroll->setWidgetResizable(true);
    editor_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    editor_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    auto* editor_contents = new QWidget(editor_scroll);
    auto* sections = new QVBoxLayout(editor_contents);
    sections->setContentsMargins(2, 9, 8, 12);
    sections->setSpacing(10);
    auto* appearance_box = new QGroupBox(
        StatusUiText("Appearance", "外観"), editor_contents);
    auto* form = new QFormLayout(appearance_box);
    form->setContentsMargins(10, 8, 10, 10);
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(10);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    sections->addWidget(appearance_box);
    editor_scroll->setWidget(editor_contents);
    page_layout->addWidget(editor_scroll, 1);
    return {form, sections};
  };
  const auto candidate_editor = make_page(
      candidate_page, "linuxCandidateAppearanceEditorScrollArea",
      "linuxCandidateAppearancePreview");
  const auto suggestion_editor = make_page(
      suggestion_page, "linuxSuggestionAppearanceEditorScrollArea",
      "linuxSuggestionAppearancePreview");
  QFormLayout* candidate_layout = candidate_editor.appearance;
  QFormLayout* suggestion_layout = suggestion_editor.appearance;
  linux_window_tabs->addTab(candidate_page,
                      StatusUiText("Candidate window", "候補ウィンドウ"));
  linux_window_tabs->addTab(suggestion_page,
                      StatusUiText("Suggestion window", "サジェストウィンドウ"));
  // Keep the third tab discoverable, as on Windows/macOS, but never expose
  // controls for a renderer that Linux Qt does not implement yet.
  auto* ruby_page = new QWidget(linux_window_tabs);
  ruby_page->setObjectName(QStringLiteral("rubyWindowAppearanceTab"));
  auto* ruby_layout = new QVBoxLayout(ruby_page);
  auto* ruby_notice = new QLabel(StatusUiText(
      "Ruby window rendering is not implemented in Linux Qt yet. "
      "This page has no editable settings.",
      "Linux版のQtレンダラーでは、ルビウィンドウはまだ未実装です。"
      "この画面では設定を変更できません。"), ruby_page);
  ruby_notice->setWordWrap(true);
  ruby_layout->addWidget(ruby_notice);
  ruby_layout->addStretch();
  linux_window_tabs->addTab(
      ruby_page, StatusUiText("Ruby window", "ルビウィンドウ"));
  layout->addWidget(linux_window_tabs, 1);

  const auto add_theme = [&](const char* object_name, bool follow_candidate) {
    auto* combo = new QComboBox(linux_group);
    combo->setObjectName(QString::fromLatin1(object_name));
    const auto add_item = [combo](const QString& label, int value) {
      combo->addItem(label, value);
    };
    add_item(StatusUiText("System theme", "システムに合わせる"),
             config::Config::RENDERER_WINDOW_COLOR_AUTO);
    add_item(StatusUiText("Light", "ライト"),
             config::Config::RENDERER_WINDOW_COLOR_LIGHT);
    add_item(StatusUiText("Dark", "ダーク"),
             config::Config::RENDERER_WINDOW_COLOR_DARK);
    if (follow_candidate) {
      add_item(StatusUiText("Follow candidate", "候補に合わせる"),
               config::Config::RENDERER_WINDOW_COLOR_FOLLOW_CANDIDATE);
    }
    add_item(StatusUiText("Custom colors", "カスタム配色"),
             config::Config::RENDERER_WINDOW_COLOR_CUSTOM);
    QObject::connect(combo, SIGNAL(currentIndexChanged(int)), this,
                     SLOT(EnableApplyButton()));
    QObject::connect(combo, SIGNAL(currentIndexChanged(int)), this,
                     SLOT(UpdateRendererAppearanceControls()));
    return combo;
  };
  candidate_layout->addRow(StatusUiText("Color theme", "配色テーマ"),
                 add_theme("candidateWindowColorThemeComboBox", false));
  suggestion_layout->addRow(StatusUiText("Color theme", "配色テーマ"),
                 add_theme("suggestWindowColorThemeComboBox", true));

  // RendererStyle already carries independent text settings. Expose them only
  // after the Qt renderer uses the selected font and scaled metrics.
  const auto add_size = [&](const char* object_name) {
    auto* spin = new QSpinBox(linux_group);
    spin->setObjectName(QString::fromLatin1(object_name));
    spin->setRange(80, 300);  // Matches renderer_style_config.cc clamps.
    spin->setSingleStep(10);
    spin->setSuffix(QStringLiteral(" %"));
    QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged),
                     this, [this](int) { EnableApplyButton(); });
    return spin;
  };
  candidate_layout->addRow(StatusUiText("Scale", "拡大率"),
                 add_size("candidateWindowSizePercentSpinBox"));
  suggestion_layout->addRow(StatusUiText("Scale", "拡大率"),
                 add_size("suggestWindowSizePercentSpinBox"));

  const auto add_font = [&](const char* object_name) {
    auto* combo = new QComboBox(linux_group);
    combo->setObjectName(QString::fromLatin1(object_name));
    InitializeCandidateRubyFontComboBox(combo);
    QObject::connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                     this, [this](int) { EnableApplyButton(); });
    return combo;
  };
  candidate_layout->addRow(StatusUiText("Font family", "フォント"),
                 add_font("linuxCandidateWindowFontComboBox"));
  suggestion_layout->addRow(StatusUiText("Font family", "フォント"),
                 add_font("linuxSuggestWindowFontComboBox"));

  const auto add_weight = [&](const char* object_name) {
    auto* combo = new QComboBox(linux_group);
    combo->setObjectName(QString::fromLatin1(object_name));
    InitializeRendererFontWeightComboBox(combo);
    QObject::connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                     this, [this](int) { EnableApplyButton(); });
    return combo;
  };
  candidate_layout->addRow(StatusUiText("Font weight", "フォントの太さ"),
                 add_weight("linuxCandidateWindowFontWeightComboBox"));
  suggestion_layout->addRow(StatusUiText("Font weight", "フォントの太さ"),
                 add_weight("linuxSuggestWindowFontWeightComboBox"));

  // Expose only effects handled by the current Qt renderer. Its translucent
  // shadow window is independent of the candidate's background opacity.
  const auto add_effect_spin = [&](const char* name, int low, int high,
                                   int value, const QString& suffix) {
    auto* spin = new QSpinBox(linux_group);
    spin->setObjectName(QString::fromLatin1(name));
    spin->setRange(low, high);
    spin->setValue(value);
    spin->setSuffix(suffix);
    QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged),
                     this, [this](int) { EnableApplyButton(); });
    return spin;
  };
  candidate_layout->addRow(StatusUiText("Corner radius", "角丸"),
                 add_effect_spin("candidateWindowCornerRadiusSpinBox",
                                 renderer::kMinCandidateCornerRadius,
                                 renderer::kMaxCandidateCornerRadius,
                                 renderer::kDefaultCandidateCornerRadius,
                                 QStringLiteral(" px")));
  suggestion_layout->addRow(StatusUiText("Corner radius", "角丸"),
                 add_effect_spin("suggestWindowCornerRadiusSpinBox",
                                 renderer::kMinCandidateCornerRadius,
                                 renderer::kMaxCandidateCornerRadius,
                                 renderer::kDefaultCandidateCornerRadius,
                                 QStringLiteral(" px")));
  candidate_layout->addRow(StatusUiText("Opacity", "不透明度"),
                 add_effect_spin("candidateWindowOpacityPercentSpinBox",
                                 renderer::kMinCandidateOpacityPercent,
                                 renderer::kMaxCandidateOpacityPercent, 100,
                                 QStringLiteral(" %")));
  suggestion_layout->addRow(StatusUiText("Opacity", "不透明度"),
                 add_effect_spin("suggestWindowOpacityPercentSpinBox",
                                 renderer::kMinCandidateOpacityPercent,
                                 renderer::kMaxCandidateOpacityPercent, 100,
                                 QStringLiteral(" %")));

  // The objectNames match the existing cross-platform shadow editor and the
  // persisted Config fields. Each tab edits only its own window type.
  const config::Config shadow_defaults;
  const auto add_shadow_controls = [&](QWidget* page, QVBoxLayout* sections,
                                       const QString& prefix, bool suggestion) {
    auto* shadow_group = new QGroupBox(
        StatusUiText("Shadow", "影"), page);
    auto* grid = new QGridLayout(shadow_group);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(7);
    const auto add_spin = [&](int row, const QString& label,
                              const QString& suffix, int maximum,
                              int default_value, const char* field) {
      auto* spin = new QSpinBox(shadow_group);
      spin->setObjectName(prefix + QString::fromLatin1(field));
      spin->setRange(0, maximum);
      spin->setSuffix(suffix);
      spin->setValue(default_value);
      grid->addWidget(new QLabel(label, shadow_group), row, 0);
      grid->addWidget(spin, row, 1);
      QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged),
                       this, [this](int) { EnableApplyButton(); });
      return spin;
    };
    const int default_size = static_cast<int>(suggestion
        ? shadow_defaults.suggest_window_shadow_size()
        : shadow_defaults.candidate_window_shadow_size());
    const int default_opacity = static_cast<int>(suggestion
        ? shadow_defaults.suggest_window_shadow_opacity_percent()
        : shadow_defaults.candidate_window_shadow_opacity_percent());
    const int default_angle = static_cast<int>(suggestion
        ? shadow_defaults.suggest_window_shadow_angle_degrees()
        : shadow_defaults.candidate_window_shadow_angle_degrees());
    const int default_distance = static_cast<int>(suggestion
        ? shadow_defaults.suggest_window_shadow_distance()
        : shadow_defaults.candidate_window_shadow_distance());
    add_spin(0, StatusUiText("Spread", "広がり"), QStringLiteral(" px"),
             96, default_size, "ShadowSizeSpinBox");
    add_spin(1, StatusUiText("Opacity", "濃さ"), QStringLiteral(" %"),
             100, default_opacity, "ShadowOpacityPercentSpinBox");
    QSpinBox* angle_spin = add_spin(
        2, StatusUiText("Angle", "角度"), QStringLiteral("°"),
        359, default_angle, "ShadowAngleDegreesSpinBox");
    QSpinBox* distance_spin = add_spin(
        3, StatusUiText("Distance", "距離"), QStringLiteral(" px"),
        96, default_distance, "ShadowDistanceSpinBox");

    auto* direction_pad = new QWidget(shadow_group);
    auto* direction_layout = new QGridLayout(direction_pad);
    direction_layout->setContentsMargins(0, 0, 0, 0);
    direction_layout->setSpacing(2);
    struct Direction { int row; int column; const char* symbol; int angle; };
    constexpr Direction kDirections[] = {
        {0, 0, "↖", 225}, {0, 1, "↑", 270}, {0, 2, "↗", 315},
        {1, 0, "←", 180}, {1, 1, "●", 0}, {1, 2, "→", 0},
        {2, 0, "↙", 135}, {2, 1, "↓", 90}, {2, 2, "↘", 45}};
    for (const Direction& direction : kDirections) {
      auto* button = new QPushButton(QString::fromUtf8(direction.symbol),
                                     direction_pad);
      button->setFixedSize(26, 26);
      button->setProperty("angleSpinBox", angle_spin->objectName());
      button->setProperty("distanceSpinBox", distance_spin->objectName());
      button->setProperty("angle", direction.angle);
      button->setProperty("defaultDistance", default_distance);
      button->setProperty("center", direction.row == 1 &&
                                    direction.column == 1);
      button->setToolTip(direction.row == 1 && direction.column == 1
          ? StatusUiText("Even shadow", "全方向に均等な影")
          : StatusUiText("Set shadow direction", "影の方向を設定"));
      direction_layout->addWidget(button, direction.row, direction.column);
      QObject::connect(button, &QPushButton::clicked, this,
                       &ConfigDialog::SelectRendererShadowDirectionPreset);
    }
    grid->addWidget(new QLabel(
        StatusUiText("Direction", "方向"), shadow_group), 4, 0);
    grid->addWidget(direction_pad, 4, 1, Qt::AlignLeft);
    QObject::connect(distance_spin, QOverload<int>::of(&QSpinBox::valueChanged),
                     this, [this](int) { UpdateRendererAppearanceControls(); });

    auto* reset = new QPushButton(
        StatusUiText("Reset shadow", "影を初期値に戻す"), shadow_group);
    reset->setObjectName(prefix + QStringLiteral("ShadowResetButton"));
    grid->addWidget(reset, 5, 0, 1, 2, Qt::AlignRight);
    QObject::connect(reset, &QPushButton::clicked, this,
                     [this, prefix, default_size, default_opacity,
                      default_angle, default_distance]() {
      const auto set = [this, &prefix](const char* field, int value) {
        if (auto* spin = findChild<QSpinBox*>(
                prefix + QString::fromLatin1(field))) {
          spin->setValue(value);
        }
      };
      set("ShadowSizeSpinBox", default_size);
      set("ShadowOpacityPercentSpinBox", default_opacity);
      set("ShadowAngleDegreesSpinBox", default_angle);
      set("ShadowDistanceSpinBox", default_distance);
    });
    sections->addWidget(shadow_group);
  };
  add_shadow_controls(candidate_page, candidate_editor.sections,
                      QStringLiteral("candidateWindow"), false);
  add_shadow_controls(suggestion_page, suggestion_editor.sections,
                      QStringLiteral("suggestWindow"), true);

  // 13 colors are already shared by the desktop Config proto and Qt renderer.
  // Use the existing cross-platform chip IDs and palette helpers, but keep
  // the palette of each Linux tab independent until Apply / OK.
  const auto add_palette_controls = [&](QWidget* page, QVBoxLayout* sections,
                                        const QString& prefix,
                                        bool can_copy_candidate) {
    auto* group = new QGroupBox(
        StatusUiText("Custom palette (13 colors)", "カスタム配色（13色）"), page);
    group->setObjectName(prefix + QStringLiteral("PaletteGroupBox"));
    auto* root = new QVBoxLayout(group);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(7);
    auto* grid = new LinuxResponsivePaletteGrid(group);
    grid->setObjectName(prefix + QStringLiteral("ResponsivePaletteGrid"));
    const QString labels[] = {
        StatusUiText("Background", "背景"),
        StatusUiText("Text", "文字"),
        StatusUiText("Selected background", "選択背景"),
        StatusUiText("Selected border", "選択枠"),
        StatusUiText("Border", "外枠"),
        StatusUiText("Shortcut text", "ショートカット文字"),
        StatusUiText("Shortcut background", "ショートカット背景"),
        StatusUiText("Description", "説明文"),
        StatusUiText("Footer text", "フッター文字"),
        StatusUiText("Footer background", "フッター背景"),
        StatusUiText("Footer border", "フッター境界"),
        StatusUiText("Scrollbar track", "スクロールバー背景"),
        StatusUiText("Scrollbar thumb", "スクロールバーつまみ"),
    };
    for (size_t i = 0; i < std::size(kCandidatePaletteButtonNames); ++i) {
      auto* button = new QPushButton(group);
      button->setObjectName(prefix +
                            QString::fromLatin1(kCandidatePaletteButtonNames[i]));
      grid->AddColorRow(labels[i], button);
      QObject::connect(button, &QPushButton::clicked, this,
                       &ConfigDialog::SelectRendererAppearanceColor);
    }
    grid->Complete();
    root->addWidget(grid);

    auto* presets = new QHBoxLayout();
    presets->setSpacing(6);
    const auto add_preset = [&](const QString& caption, const char* suffix,
                                 const auto& fill) {
      auto* button = new QPushButton(caption, group);
      button->setObjectName(prefix + QString::fromLatin1(suffix));
      QObject::connect(button, &QPushButton::clicked, this,
                       [fill]() { fill(); });
      presets->addWidget(button);
    };
    add_preset(StatusUiText("Light", "ライト配色"), "PaletteLightButton",
               [this, prefix]() {
      SetCandidatePaletteButtons(this, prefix, kLightCandidatePalette);
      EnableApplyButton();
    });
    add_preset(StatusUiText("Dark", "ダーク配色"), "PaletteDarkButton",
               [this, prefix]() {
      SetCandidatePaletteButtons(this, prefix, kDarkCandidatePalette);
      EnableApplyButton();
    });
    if (can_copy_candidate) {
      add_preset(StatusUiText("Copy candidate", "候補の配色をコピー"),
                 "PaletteCopyCandidateButton", [this, prefix]() {
        const auto candidate = GetCandidatePaletteButtons(
            this, QStringLiteral("candidateWindow"), kLightCandidatePalette);
        SetCandidatePaletteButtons(this, prefix, candidate);
        EnableApplyButton();
      });
    }
    root->addLayout(presets);
    SetCandidatePaletteButtons(this, prefix, kLightCandidatePalette);
    sections->addWidget(group);
  };
  add_palette_controls(candidate_page, candidate_editor.sections,
                       QStringLiteral("candidateWindow"), false);
  add_palette_controls(suggestion_page, suggestion_editor.sections,
                       QStringLiteral("suggestWindow"), true);
  candidate_editor.sections->addStretch();
  suggestion_editor.sections->addStretch();

  auto* description = new QLabel(
      StatusUiText("Edit candidate and suggestion palettes independently. "
                   "Changes are saved only on Apply or OK.",
                   "候補とサジェストの配色は個別に編集できます。保存は適用またはOKの操作時のみです。"),
      linux_group);
  description->setWordWrap(true);
  description->setContentsMargins(8, 1, 8, 0);
  layout->addWidget(description, 0);
  // The legacy appearance scroll area contains only hidden Windows TSF
  // controls on Linux; leave it untouched but hide it, and use the tab's
  // available space for the fixed-preview / scrolling-editor design.
  inputAppearanceScrollArea->hide();
  inputAppearanceTabLayout->addWidget(linux_group, 1);

  const auto update_previews = [this]() {
    config::Config pending = base_config_;
    ConvertRendererAppearanceToProto(&pending);
    RefreshLinuxAppearancePreviews(this, pending);
  };
  // QColorDialog is synchronous; these receivers were connected after the
  // color setter so they observe the newly selected value, not the old chip.
  for (const QString& prefix : {QStringLiteral("candidateWindow"),
                                QStringLiteral("suggestWindow")}) {
    for (const char* suffix : kCandidatePaletteButtonNames) {
      if (auto* button = FindButton(this, prefix + suffix)) {
        QObject::connect(button, &QPushButton::clicked, this,
                         [update_previews]() { update_previews(); });
      }
    }
    for (const char* suffix : {"PaletteLightButton", "PaletteDarkButton",
                               "PaletteCopyCandidateButton"}) {
      if (auto* button = FindButton(this, prefix + suffix)) {
        QObject::connect(button, &QPushButton::clicked, this,
                         [update_previews]() { update_previews(); });
      }
    }
  }
  for (const char* name : {
           "candidateWindowColorThemeComboBox",
           "suggestWindowColorThemeComboBox",
           "linuxCandidateWindowFontComboBox",
           "linuxSuggestWindowFontComboBox",
           "linuxCandidateWindowFontWeightComboBox",
           "linuxSuggestWindowFontWeightComboBox"}) {
    if (auto* combo = FindComboBox(this, name)) {
      QObject::connect(combo,
                       QOverload<int>::of(&QComboBox::currentIndexChanged),
                       this, [update_previews](int) { update_previews(); });
    }
  }
  for (const char* name : {
           "candidateWindowSizePercentSpinBox",
           "suggestWindowSizePercentSpinBox",
           "candidateWindowCornerRadiusSpinBox",
           "suggestWindowCornerRadiusSpinBox",
           "candidateWindowOpacityPercentSpinBox",
           "suggestWindowOpacityPercentSpinBox",
           "candidateWindowShadowSizeSpinBox",
           "candidateWindowShadowOpacityPercentSpinBox",
           "candidateWindowShadowAngleDegreesSpinBox",
           "candidateWindowShadowDistanceSpinBox",
           "suggestWindowShadowSizeSpinBox",
           "suggestWindowShadowOpacityPercentSpinBox",
           "suggestWindowShadowAngleDegreesSpinBox",
           "suggestWindowShadowDistanceSpinBox"}) {
    if (auto* spin = FindSpinBox(this, name)) {
      QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged),
                       this, [update_previews](int) { update_previews(); });
    }
  }
  update_previews();
  return;
#endif  // !defined(_WIN32) && !defined(__APPLE__)

  useDarkModeCandidateWindow->hide();
  candidateRubyFontLabel->hide();
  candidateRubyFontComboBox->hide();

  // A self-contained editor: it never depends on the ruby-visibility checkbox.
  auto* status_group = new QFrame(inputAppearanceScrollAreaWidgetContents);
  status_group->setObjectName(QStringLiteral("conversionStatusAppearanceGroupBox"));
  status_group->setFrameShape(QFrame::NoFrame);
  status_group->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  auto* status_root = new QVBoxLayout(status_group);
  status_root->setContentsMargins(0, 18, 0, 9);
  status_root->setSpacing(9);

  // Match the existing Input mode indicator section, including its header
  // baseline and horizontal separator instead of a one-off bold heading.
  auto* header_widget = new QWidget(status_group);
  auto* header = new QHBoxLayout(header_widget);
  header->setContentsMargins(9, 9, 9, 9);
  header->setSpacing(0);
  auto* status_heading = new QLabel(
      StatusUiText("Conversion status indicator", "変換状態インジケータ"),
      header_widget);
  status_heading->setObjectName(QStringLiteral("conversionStatusHeaderLabel"));
  header->addWidget(status_heading, 0, Qt::AlignVCenter);
  header->addSpacing(8);
  auto* header_line = new QFrame(header_widget);
  header_line->setObjectName(QStringLiteral("conversionStatusHeaderLine"));
  header_line->setFrameShape(QFrame::HLine);
  header_line->setFrameShadow(QFrame::Sunken);
  header->addWidget(header_line, 1, Qt::AlignVCenter);
  status_root->addWidget(header_widget);

  auto* enabled = new QCheckBox(
      StatusUiText("Show near composition", "未確定文字の近くに表示する"),
      status_group);
  enabled->setObjectName(QStringLiteral("conversionStatusEnabledCheckBox"));
  auto* enabled_row = new QWidget(status_group);
  auto* enabled_layout = new QHBoxLayout(enabled_row);
  enabled_layout->setContentsMargins(24, 0, 12, 0);
  enabled_layout->addWidget(enabled);
  status_root->addWidget(enabled_row);

  // The preview remains visible when the production overlay is disabled,
  // while the related appearance controls become unavailable for editing.
  auto* preview_section = new QFrame(status_group);
  auto* preview_layout = new QVBoxLayout(preview_section);
  preview_layout->setContentsMargins(16, 0, 16, 0);
  preview_layout->setSpacing(6);
  auto* preview_title = new QLabel(
      StatusUiText("Live preview", "プレビュー"), preview_section);
  preview_title->setContentsMargins(8, 0, 0, 0);
  preview_layout->addWidget(preview_title);
  auto* preview_widget = new ConversionStatusPreviewWidget(preview_section);
  preview_widget->setObjectName(QStringLiteral("conversionStatusLivePreview"));
  conversion_status_preview_ = preview_widget;
  preview_layout->addWidget(preview_widget);
  status_root->addWidget(preview_section);

  QComboBox* preset_combo = nullptr;
  QPushButton* preset_button = nullptr;
  auto make_section = [&](const QString& title, bool is_basic = false) -> QGridLayout* {
    auto* section = new QFrame(status_group);
    // The preview and visibility toggle stay usable; style edits do not.
    // The checked state is restored from config after this UI is constructed.
    section->setEnabled(enabled->isChecked());
    QObject::connect(enabled, &QCheckBox::toggled,
                     section, &QWidget::setEnabled);
    auto* layout = new QVBoxLayout(section);
    // Match the small gaps above the preedit color subsections.
    // Basic follows the preview directly; subsequent subsections get 8 px
    // more breathing room without enlarging their internal controls.
    layout->setContentsMargins(0, is_basic ? 2 : 10, 0, 0);
    layout->setSpacing(5);
    auto* section_header = new QHBoxLayout;
    section_header->setContentsMargins(24, 0, 16, 0);
    section_header->setSpacing(9);
    auto* name = new QLabel(title, section);
    section_header->addWidget(name);
    if (is_basic) {
      preset_combo = new QComboBox(section);
      preset_combo->setObjectName(QStringLiteral("conversionStatusPresetComboBox"));
      preset_combo->addItem(StatusUiText("Custom", "カスタム"), -1);
      preset_combo->addItem(StatusUiText("Standard", "標準"), 0);
      preset_combo->addItem(StatusUiText("Minimal", "ミニマル"), 1);
      preset_combo->addItem(StatusUiText("Detailed", "詳細"), 2);
      preset_combo->setMinimumWidth(114);
      preset_combo->setToolTip(StatusUiText("Select a preset, then apply it.",
                                            "プリセットを選び、適用ボタンを押してください。"));
      preset_button = new QPushButton(
          StatusUiText("Apply", "適用"), section);
      preset_button->setObjectName(QStringLiteral("conversionStatusApplyPresetButton"));
      preset_button->setEnabled(false);
      preset_button->setToolTip(StatusUiText("Apply only the indicator style preset.",
                                              "変換状態インジケータの外観だけを変更します。"));
      section_header->addWidget(
          new QLabel(StatusUiText("Preset", "プリセット"), section));
      section_header->addWidget(preset_combo);
      section_header->addWidget(preset_button);
      QObject::connect(preset_combo,
                       QOverload<int>::of(&QComboBox::currentIndexChanged),
                       preset_button, [preset_combo, preset_button](int) {
                         preset_button->setEnabled(preset_combo->currentData().toInt() >= 0);
                       });
    }
    section_header->addStretch();
    layout->addLayout(section_header);
    auto* grid = new QGridLayout;
    grid->setContentsMargins(24, 3, 16, 3);
    grid->setHorizontalSpacing(9);
    grid->setVerticalSpacing(7);
    layout->addLayout(grid);
    status_root->addWidget(section);
    return grid;
  };
  auto add_combo = [&](QGridLayout* grid, int row, int column,
                       const QString& label, const char* id) {
    auto* widget = new QComboBox(status_group);
    widget->setObjectName(QString::fromLatin1(id));
    widget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    grid->addWidget(new QLabel(label, status_group), row, column * 2);
    grid->addWidget(widget, row, column * 2 + 1);
    QObject::connect(widget, QOverload<int>::of(&QComboBox::currentIndexChanged),
                     this, [this](int) {
                       UpdateConversionStatusPreview();
                       EnableApplyButton();
                     });
    return widget;
  };
  auto add_spin = [&](QGridLayout* grid, int row, int column,
                      const QString& label, const char* id,
                      int min, int max, int def, const QString& suffix) {
    auto* spin = new QSpinBox(status_group);
    spin->setObjectName(QString::fromLatin1(id));
    spin->setRange(min, max);
    spin->setValue(def);
    spin->setSuffix(suffix);
    spin->setMinimumWidth(88);
    spin->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    grid->addWidget(new QLabel(label, status_group), row, column * 2);
    grid->addWidget(spin, row, column * 2 + 1);
    QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged),
                     this, [this](int) {
                       UpdateConversionStatusPreview();
                       EnableApplyButton();
                     });
    return spin;
  };

  auto* basic = make_section(StatusUiText("Basic", "基本"), true);
  auto* shape = add_combo(basic, 0, 0, StatusUiText("Shape", "形状"),
                          "conversionStatusShapeComboBox");
  shape->addItem(StatusUiText("Capsule", "カプセル"),
                 static_cast<int>(config::Config::CONVERSION_STATUS_PILL));
  shape->addItem(StatusUiText("Circle", "円形"),
                 static_cast<int>(config::Config::CONVERSION_STATUS_CIRCLE));
  shape->addItem(StatusUiText("Rounded rectangle", "角丸四角形"),
                 static_cast<int>(config::Config::CONVERSION_STATUS_ROUNDED_RECT));
  auto* label = add_combo(basic, 0, 1, StatusUiText("Label", "ラベル"),
                          "conversionStatusLabelComboBox");
  label->addItem(StatusUiText("Name", "名称を表示"),
                 static_cast<int>(config::Config::CONVERSION_STATUS_FULL_LABEL));
  label->addItem(StatusUiText("Symbol", "記号のみ"),
                 static_cast<int>(config::Config::CONVERSION_STATUS_SYMBOL));
  label->addItem(StatusUiText("Color only", "色のみ"),
                 static_cast<int>(config::Config::CONVERSION_STATUS_COLOR_ONLY));
  auto* placement = add_combo(basic, 1, 0,
                              StatusUiText("Position", "表示位置"),
                              "conversionStatusPlacementComboBox");
  placement->addItem(StatusUiText("Automatic", "自動（重なりを回避）"),
                     static_cast<int>(config::Config::CONVERSION_STATUS_AUTO));
  placement->addItem(StatusUiText("Beside ruby", "ルビの横"),
                     static_cast<int>(config::Config::CONVERSION_STATUS_RUBY_SIDE));
  placement->addItem(StatusUiText("Above ruby", "ルビの上"),
                     static_cast<int>(config::Config::CONVERSION_STATUS_RUBY_ABOVE));
  placement->addItem(StatusUiText("Above text", "未確定文字の上"),
                     static_cast<int>(config::Config::CONVERSION_STATUS_PREEDIT_ABOVE));
  placement->addItem(StatusUiText("Below text", "未確定文字の下"),
                     static_cast<int>(config::Config::CONVERSION_STATUS_PREEDIT_BELOW));
  placement->setToolTip(StatusUiText(
      "Fixed positions stay on the selected side. If no non-overlapping "
      "position exists, the indicator is hidden.",
      "位置を指定した場合、別の方向には移動しません。空きがなければ非表示になります。"));
  auto* status_font = add_combo(basic, 1, 1,
                                StatusUiText("Font", "フォント"),
                                "conversionStatusFontComboBox");
  status_font->clear();
  status_font->addItem(StatusUiText("System default", "既定（OS標準）"), QString());
  QFontDatabase font_database;
  for (const QString& family : font_database.families()) {
    if (!family.startsWith(QLatin1Char('@'))) {
      status_font->addItem(family, family);
    }
  }
  status_font->setToolTip(StatusUiText("Default uses the system font.",
                                      "既定ではOSの標準フォントを使用します。"));
  basic->setColumnStretch(1, 1);
  basic->setColumnStretch(3, 1);

  auto* colors = make_section(StatusUiText("Status colors", "状態別の色"));
  const struct { const char* english; const char* japanese;
                 const char* id; uint32_t rgb; } color_items[] = {
      {"Dictionary", "辞書", "conversionStatusMozcColorButton", 0x586b85},
      {"Zenz processing", "Zenz 処理中", "conversionStatusPendingColorButton", 0x847438},
      {"Zenz applied", "Zenz 適用済み", "conversionStatusZenzColorButton", 0x338d85},
      {"Reading", "入力中", "conversionStatusReadingColorButton", 0x747d8c},
      {"Text", "文字", "conversionStatusTextColorButton", 0xffffff},
      {"Border", "枠線", "conversionStatusBorderColorButton", 0x354357},
  };
  for (int i = 0; i < 6; ++i) {
    const int row = i / 2;
    const int col = (i % 2) * 2;
    auto* button = new QPushButton(status_group);
    button->setObjectName(QString::fromLatin1(color_items[i].id));
    button->setFixedWidth(96);
    button->setMinimumHeight(26);
    SetColorButton(button, color_items[i].rgb);
    colors->addWidget(new QLabel(StatusUiText(color_items[i].english,
                                              color_items[i].japanese),
                                 status_group), row, col);
    colors->addWidget(button, row, col + 1, Qt::AlignLeft);
    QObject::connect(button, SIGNAL(clicked()), this,
                     SLOT(SelectRendererAppearanceColor()));
  }
  colors->setColumnStretch(1, 1);
  colors->setColumnStretch(3, 1);

  auto* geometry = make_section(StatusUiText("Size and appearance", "サイズと外観"));
  add_spin(geometry, 0, 0, StatusUiText("Minimum width", "最小幅"),
           "conversionStatusWidthSpinBox", 12, 240, 58, QStringLiteral(" px"));
  add_spin(geometry, 0, 1, StatusUiText("Height", "高さ"),
           "conversionStatusHeightSpinBox", 12, 100, 24, QStringLiteral(" px"));
  add_spin(geometry, 1, 0, StatusUiText("Font size", "文字サイズ"),
           "conversionStatusFontSizeSpinBox", 8, 24, 12, QStringLiteral(" pt"));
  add_spin(geometry, 1, 1, StatusUiText("Opacity", "不透明度"),
           "conversionStatusOpacitySpinBox", 20, 100, 93, QStringLiteral(" %"));
  add_spin(geometry, 2, 0, StatusUiText("Corner radius", "角丸"),
           "conversionStatusCornerSpinBox", 0, 50, 7, QStringLiteral(" px"));
  add_spin(geometry, 2, 1, StatusUiText("Border width", "枠線の太さ"),
           "conversionStatusBorderWidthSpinBox", 0, 5, 0, QStringLiteral(" px"));
  geometry->setColumnStretch(1, 1);
  geometry->setColumnStretch(3, 1);

  auto* detail = make_section(StatusUiText("Shadow and placement", "影と位置の微調整"));
  add_spin(detail, 0, 0, StatusUiText("Shadow blur", "影のぼかし"),
           "conversionStatusShadowSizeSpinBox", 0, 24, 3, QStringLiteral(" px"));
  add_spin(detail, 0, 1, StatusUiText("Shadow opacity", "影の濃さ"),
           "conversionStatusShadowOpacitySpinBox", 0, 100, 12, QStringLiteral(" %"));
  add_spin(detail, 1, 0, StatusUiText("Shadow angle", "影の方向"),
           "conversionStatusShadowAngleSpinBox", 0, 359, 45, QStringLiteral(" °"));
  add_spin(detail, 1, 1, StatusUiText("Shadow distance", "影の距離"),
           "conversionStatusShadowDistanceSpinBox", 0, 24, 2, QStringLiteral(" px"));
  add_spin(detail, 2, 0, StatusUiText("Horizontal offset", "水平方向の補正"),
           "conversionStatusOffsetXSpinBox", -100, 100, 0, QStringLiteral(" px"));
  add_spin(detail, 2, 1, StatusUiText("Vertical offset", "垂直方向の補正"),
           "conversionStatusOffsetYSpinBox", -100, 100, 0, QStringLiteral(" px"));
  add_spin(detail, 3, 0, StatusUiText("Spacing", "文字との間隔"),
           "conversionStatusGapSpinBox", 0, 60, 5, QStringLiteral(" px"));
  detail->setColumnStretch(1, 1);
  detail->setColumnStretch(3, 1);

  inputAppearanceContentLayout->insertWidget(1, status_group);

  QObject::connect(enabled, &QCheckBox::toggled, this, [this](bool) {
    UpdateConversionStatusPreview();
    EnableApplyButton();
  });
  QObject::connect(preset_button, &QPushButton::clicked, this,
                   [this, preset_combo]() {
    const int preset = preset_combo->currentData().toInt();
    if (preset < 0 || preset > 2) return;
    const auto style = ConversionStatusPreset(preset);
    auto set_spin = [this](const char* id, int value) {
      if (QSpinBox* spin = FindSpinBox(this, id)) spin->setValue(value);
    };
    auto set_color = [this](const char* id, uint32_t rgb) {
      SetColorButton(findChild<QPushButton*>(id), rgb);
    };
    SetComboCurrentData(FindComboBox(this, "conversionStatusShapeComboBox"),
                        static_cast<int>(style.shape()));
    SetComboCurrentData(FindComboBox(this, "conversionStatusLabelComboBox"),
                        static_cast<int>(style.label()));
    SetComboCurrentData(FindComboBox(this, "conversionStatusPlacementComboBox"),
                        static_cast<int>(style.placement()));
    SetComboBoxCurrentFontNameOrAdd(
        FindComboBox(this, "conversionStatusFontComboBox"),
        QString::fromStdString(style.font_family()));
    set_spin("conversionStatusWidthSpinBox", style.width());
    set_spin("conversionStatusHeightSpinBox", style.height());
    set_spin("conversionStatusFontSizeSpinBox", style.font_size());
    set_spin("conversionStatusCornerSpinBox", style.corner_radius());
    set_spin("conversionStatusBorderWidthSpinBox", style.border_width());
    set_spin("conversionStatusOpacitySpinBox", style.opacity_percent());
    set_spin("conversionStatusShadowSizeSpinBox", style.shadow_size());
    set_spin("conversionStatusShadowOpacitySpinBox", style.shadow_opacity_percent());
    set_spin("conversionStatusShadowAngleSpinBox", style.shadow_angle_degrees());
    set_spin("conversionStatusShadowDistanceSpinBox", style.shadow_distance());
    set_spin("conversionStatusOffsetXSpinBox", style.offset_x());
    set_spin("conversionStatusOffsetYSpinBox", style.offset_y());
    set_spin("conversionStatusGapSpinBox", style.gap());
    set_color("conversionStatusMozcColorButton", style.mozc_color());
    set_color("conversionStatusPendingColorButton", style.zenz_pending_color());
    set_color("conversionStatusZenzColorButton", style.zenz_color());
    set_color("conversionStatusReadingColorButton", style.reading_color());
    set_color("conversionStatusTextColorButton", style.text_color());
    set_color("conversionStatusBorderColorButton", style.border_color());
    UpdateConversionStatusPreview();
    EnableApplyButton();
  });
  UpdateConversionStatusPreview();


#ifdef _WIN32
  // Keep the input-mode indicator controls together with renderer appearance.
  // The checkbox and theme combo are defined in the .ui file for config
  // serialization compatibility, then reparented here.
  QWidget* mode_indicator_group =
      new QWidget(inputAppearanceScrollAreaWidgetContents);
  mode_indicator_group->setObjectName(
      QStringLiteral("modeIndicatorAppearanceGroupBox"));
  mode_indicator_group->setSizePolicy(QSizePolicy::Preferred,
                                      QSizePolicy::Fixed);

  QVBoxLayout* mode_indicator_root_layout =
      new QVBoxLayout(mode_indicator_group);
  mode_indicator_root_layout->setContentsMargins(0, 0, 0, 0);
  mode_indicator_root_layout->setSpacing(0);

  QWidget* mode_indicator_section = new QWidget(mode_indicator_group);
  QHBoxLayout* mode_indicator_section_layout =
      new QHBoxLayout(mode_indicator_section);
  mode_indicator_section_layout->setContentsMargins(9, 9, 9, 9);
  QLabel* mode_indicator_section_label =
      new QLabel(tr("Input mode indicator"), mode_indicator_section);
  QPushButton* mode_indicator_reset_button =
      new QPushButton(tr("Reset"), mode_indicator_section);
  mode_indicator_reset_button->setObjectName(
      QStringLiteral("modeIndicatorAppearanceResetButton"));
  mode_indicator_reset_button->setFixedWidth(64);
  mode_indicator_reset_button->setMinimumHeight(24);
  QFrame* mode_indicator_section_line = new QFrame(mode_indicator_section);
  mode_indicator_section_line->setFrameShape(QFrame::HLine);
  mode_indicator_section_line->setFrameShadow(QFrame::Sunken);
  mode_indicator_section_label->setSizePolicy(QSizePolicy::Maximum,
                                               QSizePolicy::Preferred);
  mode_indicator_reset_button->setSizePolicy(QSizePolicy::Fixed,
                                              QSizePolicy::Fixed);
  mode_indicator_section_line->setSizePolicy(QSizePolicy::Expanding,
                                              QSizePolicy::Fixed);
  mode_indicator_section_layout->setSpacing(0);
  mode_indicator_section_layout->addWidget(mode_indicator_section_label, 0,
                                           Qt::AlignVCenter);
  mode_indicator_section_layout->addSpacing(8);
  mode_indicator_section_layout->addWidget(mode_indicator_reset_button, 0,
                                           Qt::AlignVCenter);
  mode_indicator_section_layout->addSpacing(8);
  mode_indicator_section_layout->addWidget(mode_indicator_section_line, 1,
                                           Qt::AlignVCenter);
  mode_indicator_root_layout->addWidget(mode_indicator_section);

  QWidget* mode_indicator_body = new QWidget(mode_indicator_group);
  mode_indicator_body->setSizePolicy(QSizePolicy::Preferred,
                                     QSizePolicy::Fixed);
  QGridLayout* mode_indicator_layout = new QGridLayout(mode_indicator_body);
  mode_indicator_layout->setContentsMargins(24, 9, 24, 9);
  mode_indicator_layout->setHorizontalSpacing(8);
  mode_indicator_layout->setVerticalSpacing(6);

  useModeIndicator->setParent(mode_indicator_body);
  useModeIndicator->show();
  mode_indicator_layout->addWidget(useModeIndicator, 0, 0, 1, 2);

  QLabel* mode_indicator_theme_label =
      new QLabel(tr("Theme"), mode_indicator_body);
  mode_indicator_theme_label->setMinimumHeight(24);
  modeIndicatorThemeComboBox->setParent(mode_indicator_body);
  modeIndicatorThemeComboBox->show();
  modeIndicatorThemeComboBox->setMinimumHeight(24);
  modeIndicatorThemeComboBox->setSizePolicy(QSizePolicy::Fixed,
                                             QSizePolicy::Fixed);
  mode_indicator_layout->addWidget(mode_indicator_theme_label, 1, 0);
  mode_indicator_layout->addWidget(modeIndicatorThemeComboBox, 1, 1, 1, 1,
                                   Qt::AlignRight);
  mode_indicator_layout->setColumnStretch(1, 1);

  // Keep the preview outside the custom-only controls so that Standard,
  // Dark, Light and disabled indicators can all be inspected without Apply.
  auto* mode_preview_section = new QWidget(mode_indicator_body);
  auto* mode_preview_layout = new QVBoxLayout(mode_preview_section);
  mode_preview_layout->setContentsMargins(8, 4, 8, 6);
  mode_preview_layout->setSpacing(5);
  auto* mode_preview_title = new QLabel(
      StatusUiText("Live preview", "プレビュー"), mode_preview_section);
  mode_preview_layout->addWidget(mode_preview_title);
  auto* mode_preview = new ModeIndicatorPreviewWidget(this, mode_preview_section);
  mode_preview->setObjectName(QStringLiteral("modeIndicatorLivePreview"));
  mode_preview_layout->addWidget(mode_preview);
  mode_indicator_layout->addWidget(mode_preview_section, 2, 0, 1, 2);

  // A combo box popup can defer a scheduled update() until the next input
  // event. Paint synchronously on selection so theme changes are immediate.
  QObject::connect(modeIndicatorThemeComboBox,
                   QOverload<int>::of(&QComboBox::currentIndexChanged),
                   mode_preview,
                   [mode_preview](int) { mode_preview->repaint(); });

  QGroupBox* mode_indicator_custom_box =
      new QGroupBox(tr("Custom design"), mode_indicator_body);
  mode_indicator_custom_box->setObjectName(
      QStringLiteral("modeIndicatorCustomGroupBox"));
  mode_indicator_custom_box->setSizePolicy(QSizePolicy::Preferred,
                                           QSizePolicy::Fixed);
  QVBoxLayout* mode_indicator_custom_layout =
      new QVBoxLayout(mode_indicator_custom_box);
  mode_indicator_custom_layout->setContentsMargins(8, 8, 8, 8);
  mode_indicator_custom_layout->setSpacing(8);

  // Load only the four colors for each displayed input-mode family. Geometry,
  // shadow strength and the selected CUSTOM theme are intentionally preserved.
  auto* palette_actions = new QHBoxLayout();
  palette_actions->setContentsMargins(0, 0, 0, 0);
  palette_actions->setSpacing(8);
  auto* load_light = new QPushButton(
      StatusUiText("Load light colors", "ライト配色を読み込む"),
      mode_indicator_custom_box);
  auto* load_dark = new QPushButton(
      StatusUiText("Load dark colors", "ダーク配色を読み込む"),
      mode_indicator_custom_box);
  load_light->setObjectName(QStringLiteral("modeIndicatorLoadLightColorsButton"));
  load_dark->setObjectName(QStringLiteral("modeIndicatorLoadDarkColorsButton"));
  const QString palette_tooltip = StatusUiText(
      "Replace the colors for all three modes, keeping size and shadow settings.",
      "英数・ひらがな・カタカナの配色のみ変更します。サイズや影の設定は維持します。");
  load_light->setToolTip(palette_tooltip);
  load_dark->setToolTip(palette_tooltip);
  palette_actions->addWidget(load_light);
  palette_actions->addWidget(load_dark);
  palette_actions->addStretch(1);
  mode_indicator_custom_layout->addLayout(palette_actions);

  auto load_mode_palette = [this, mode_preview](
      const ModeIndicatorPalette (&colors)[3]) {
    const char* const controls[3][4] = {
        {"modeIndicatorAsciiBackgroundColorButton",
         "modeIndicatorAsciiBorderColorButton",
         "modeIndicatorAsciiShadowColorButton",
         "modeIndicatorAsciiTextColorButton"},
        {"modeIndicatorHiraganaBackgroundColorButton",
         "modeIndicatorHiraganaBorderColorButton",
         "modeIndicatorHiraganaShadowColorButton",
         "modeIndicatorHiraganaTextColorButton"},
        {"modeIndicatorKatakanaBackgroundColorButton",
         "modeIndicatorKatakanaBorderColorButton",
         "modeIndicatorKatakanaShadowColorButton",
         "modeIndicatorKatakanaTextColorButton"},
    };
    for (int i = 0; i < 3; ++i) {
      const uint32_t values[4] = {
          colors[i].background, colors[i].border,
          colors[i].shadow, colors[i].text};
      for (int j = 0; j < 4; ++j) {
        SetColorButton(FindButton(this, QString::fromLatin1(controls[i][j])),
                       values[j]);
      }
    }
    mode_preview->repaint();
    EnableApplyButton();
  };
  QObject::connect(load_light, &QPushButton::clicked, this,
                   [load_mode_palette]() {
                     load_mode_palette(kModeIndicatorLightPalettes);
                   });
  QObject::connect(load_dark, &QPushButton::clicked, this,
                   [load_mode_palette]() {
                     load_mode_palette(kModeIndicatorDarkPalettes);
                   });

  QGridLayout* mode_indicator_color_layout = new QGridLayout();
  mode_indicator_color_layout->setHorizontalSpacing(8);
  mode_indicator_color_layout->setVerticalSpacing(6);
  mode_indicator_color_layout->addWidget(
      new QLabel(tr("Target"), mode_indicator_custom_box), 0, 0);
  mode_indicator_color_layout->addWidget(
      new QLabel(tr("Background"), mode_indicator_custom_box), 0, 1);
  mode_indicator_color_layout->addWidget(
      new QLabel(tr("Border"), mode_indicator_custom_box), 0, 2);
  mode_indicator_color_layout->addWidget(
      new QLabel(tr("Text"), mode_indicator_custom_box), 0, 3);
  mode_indicator_color_layout->addWidget(
      new QLabel(tr("Shadow"), mode_indicator_custom_box), 0, 4);

  auto add_mode_indicator_color_button =
      [&](int row, int column, const char* object_name,
          uint32_t default_color) {
        QPushButton* button = new QPushButton(mode_indicator_custom_box);
        button->setObjectName(QString::fromLatin1(object_name));
        button->setMinimumSize(78, 26);
        SetColorButton(button, default_color);
        mode_indicator_color_layout->addWidget(button, row, column);
        QObject::connect(button, SIGNAL(clicked()), this,
                         SLOT(SelectRendererAppearanceColor()));
      };

  mode_indicator_color_layout->addWidget(
      new QLabel(tr("Alphanumeric"), mode_indicator_custom_box), 1, 0);
  add_mode_indicator_color_button(
      1, 1, "modeIndicatorAsciiBackgroundColorButton",
      GetDefaultModeIndicatorCustomStyle().ascii_background_color());
  add_mode_indicator_color_button(
      1, 2, "modeIndicatorAsciiBorderColorButton",
      GetDefaultModeIndicatorCustomStyle().ascii_border_color());
  add_mode_indicator_color_button(
      1, 3, "modeIndicatorAsciiTextColorButton",
      GetDefaultModeIndicatorCustomStyle().ascii_text_color());
  add_mode_indicator_color_button(
      1, 4, "modeIndicatorAsciiShadowColorButton",
      GetDefaultModeIndicatorCustomStyle().ascii_shadow_color());

  mode_indicator_color_layout->addWidget(
      new QLabel(tr("Hiragana"), mode_indicator_custom_box), 2, 0);
  add_mode_indicator_color_button(
      2, 1, "modeIndicatorHiraganaBackgroundColorButton",
      GetDefaultModeIndicatorCustomStyle().hiragana_background_color());
  add_mode_indicator_color_button(
      2, 2, "modeIndicatorHiraganaBorderColorButton",
      GetDefaultModeIndicatorCustomStyle().hiragana_border_color());
  add_mode_indicator_color_button(
      2, 3, "modeIndicatorHiraganaTextColorButton",
      GetDefaultModeIndicatorCustomStyle().hiragana_text_color());
  add_mode_indicator_color_button(
      2, 4, "modeIndicatorHiraganaShadowColorButton",
      GetDefaultModeIndicatorCustomStyle().hiragana_shadow_color());

  mode_indicator_color_layout->addWidget(
      new QLabel(tr("Katakana"), mode_indicator_custom_box), 3, 0);
  add_mode_indicator_color_button(
      3, 1, "modeIndicatorKatakanaBackgroundColorButton",
      GetDefaultModeIndicatorCustomStyle().katakana_background_color());
  add_mode_indicator_color_button(
      3, 2, "modeIndicatorKatakanaBorderColorButton",
      GetDefaultModeIndicatorCustomStyle().katakana_border_color());
  add_mode_indicator_color_button(
      3, 3, "modeIndicatorKatakanaTextColorButton",
      GetDefaultModeIndicatorCustomStyle().katakana_text_color());
  add_mode_indicator_color_button(
      3, 4, "modeIndicatorKatakanaShadowColorButton",
      GetDefaultModeIndicatorCustomStyle().katakana_shadow_color());
  mode_indicator_custom_layout->addLayout(mode_indicator_color_layout);

  QGridLayout* mode_indicator_shape_layout = new QGridLayout();
  mode_indicator_shape_layout->setHorizontalSpacing(8);
  mode_indicator_shape_layout->setVerticalSpacing(6);

  auto add_mode_indicator_spin =
      [&](int row, int pair, const QString& label_text,
          const char* object_name, int minimum, int maximum, int value,
          const QString& suffix) {
        const int label_column = pair * 2;
        QLabel* label = new QLabel(label_text, mode_indicator_custom_box);
        QSpinBox* spin = new QSpinBox(mode_indicator_custom_box);
        spin->setObjectName(QString::fromLatin1(object_name));
        spin->setRange(minimum, maximum);
        spin->setValue(value);
        spin->setSuffix(suffix);
        spin->setMinimumWidth(84);
        spin->setMinimumHeight(24);
        mode_indicator_shape_layout->addWidget(label, row, label_column);
        mode_indicator_shape_layout->addWidget(spin, row, label_column + 1);
      };

  add_mode_indicator_spin(
      0, 0, tr("Width"), "modeIndicatorWidthSpinBox", 20, 96,
      static_cast<int>(GetDefaultModeIndicatorCustomStyle().width()),
      QStringLiteral(" px"));
  add_mode_indicator_spin(
      0, 1, tr("Height"), "modeIndicatorHeightSpinBox", 20, 96,
      static_cast<int>(GetDefaultModeIndicatorCustomStyle().height()),
      QStringLiteral(" px"));
  add_mode_indicator_spin(
      1, 0, tr("Corner radius"), "modeIndicatorCornerRadiusSpinBox", 0, 32,
      static_cast<int>(GetDefaultModeIndicatorCustomStyle().corner_radius()),
      QStringLiteral(" px"));
  add_mode_indicator_spin(
      1, 1, tr("Text size"), "modeIndicatorLabelSizeSpinBox", 8, 32,
      static_cast<int>(GetDefaultModeIndicatorCustomStyle().label_size()),
      QStringLiteral(" pt"));
  add_mode_indicator_spin(
      2, 0, tr("Border thickness"), "modeIndicatorBorderThicknessSpinBox", 0,
      6,
      static_cast<int>(
          GetDefaultModeIndicatorCustomStyle().border_thickness()),
      QStringLiteral(" px"));
  add_mode_indicator_spin(
      2, 1, tr("Shadow blur"), "modeIndicatorShadowBlurSpinBox", 0,
      kMaxModeIndicatorShadowBlur,
      static_cast<int>(GetDefaultModeIndicatorCustomStyle().shadow_blur()),
      QStringLiteral(" px"));
  add_mode_indicator_spin(
      3, 0, tr("Shadow opacity"), "modeIndicatorShadowOpacitySpinBox", 0, 100,
      static_cast<int>(
          GetDefaultModeIndicatorCustomStyle().shadow_opacity_percent()),
      QStringLiteral(" %"));
  add_mode_indicator_spin(
      3, 1, tr("Shadow X offset"), "modeIndicatorShadowOffsetXSpinBox", -24,
      24, GetDefaultModeIndicatorCustomStyle().shadow_offset_x(),
      QStringLiteral(" px"));
  add_mode_indicator_spin(
      4, 0, tr("Shadow Y offset"), "modeIndicatorShadowOffsetYSpinBox", -24,
      24, GetDefaultModeIndicatorCustomStyle().shadow_offset_y(),
      QStringLiteral(" px"));
  mode_indicator_shape_layout->setColumnStretch(1, 1);
  mode_indicator_shape_layout->setColumnStretch(3, 1);
  mode_indicator_custom_layout->addLayout(mode_indicator_shape_layout);

  // Spin changes update the preview immediately; no configuration is saved.
  for (QSpinBox* spin : mode_indicator_custom_box->findChildren<QSpinBox*>()) {
    QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged),
                     mode_preview, [mode_preview](int) { mode_preview->repaint(); });
  }

  mode_indicator_layout->addWidget(mode_indicator_custom_box, 3, 0, 1, 2);
  mode_indicator_root_layout->addWidget(mode_indicator_body);

  QObject::connect(
      mode_indicator_reset_button, &QPushButton::clicked, this, [this]() {
        const config::Config::WindowsModeIndicatorCustomStyle& defaults =
            GetDefaultModeIndicatorCustomStyle();

        auto reset_color = [this](const char* object_name, uint32_t rgb) {
          SetColorButton(
              FindButton(this, QString::fromLatin1(object_name)), rgb);
        };
        reset_color("modeIndicatorAsciiBackgroundColorButton",
                    defaults.ascii_background_color());
        reset_color("modeIndicatorAsciiBorderColorButton",
                    defaults.ascii_border_color());
        reset_color("modeIndicatorAsciiTextColorButton",
                    defaults.ascii_text_color());
        reset_color("modeIndicatorAsciiShadowColorButton",
                    defaults.ascii_shadow_color());
        reset_color("modeIndicatorHiraganaBackgroundColorButton",
                    defaults.hiragana_background_color());
        reset_color("modeIndicatorHiraganaBorderColorButton",
                    defaults.hiragana_border_color());
        reset_color("modeIndicatorHiraganaTextColorButton",
                    defaults.hiragana_text_color());
        reset_color("modeIndicatorHiraganaShadowColorButton",
                    defaults.hiragana_shadow_color());
        reset_color("modeIndicatorKatakanaBackgroundColorButton",
                    defaults.katakana_background_color());
        reset_color("modeIndicatorKatakanaBorderColorButton",
                    defaults.katakana_border_color());
        reset_color("modeIndicatorKatakanaTextColorButton",
                    defaults.katakana_text_color());
        reset_color("modeIndicatorKatakanaShadowColorButton",
                    defaults.katakana_shadow_color());

        auto reset_spin = [this](const char* object_name, int value) {
          if (QSpinBox* spin = FindSpinBox(this, object_name)) {
            spin->setValue(value);
          }
        };
        reset_spin("modeIndicatorWidthSpinBox",
                   static_cast<int>(defaults.width()));
        reset_spin("modeIndicatorHeightSpinBox",
                   static_cast<int>(defaults.height()));
        reset_spin("modeIndicatorCornerRadiusSpinBox",
                   static_cast<int>(defaults.corner_radius()));
        reset_spin("modeIndicatorLabelSizeSpinBox",
                   static_cast<int>(defaults.label_size()));
        reset_spin("modeIndicatorBorderThicknessSpinBox",
                   static_cast<int>(defaults.border_thickness()));
        reset_spin("modeIndicatorShadowBlurSpinBox",
                   static_cast<int>(defaults.shadow_blur()));
        reset_spin("modeIndicatorShadowOpacitySpinBox",
                   static_cast<int>(defaults.shadow_opacity_percent()));
        reset_spin("modeIndicatorShadowOffsetXSpinBox",
                   defaults.shadow_offset_x());
        reset_spin("modeIndicatorShadowOffsetYSpinBox",
                   defaults.shadow_offset_y());

        SetComboCurrentData(
            modeIndicatorThemeComboBox,
            static_cast<int>(
                config::Config::WINDOWS_MODE_INDICATOR_THEME_SYSTEM));
        UpdateRendererAppearanceControls();
        EnableApplyButton();
      });

  QObject::connect(modeIndicatorThemeComboBox,
                   SIGNAL(currentIndexChanged(int)), this,
                   SLOT(UpdateRendererAppearanceControls()));
  QObject::connect(useModeIndicator, SIGNAL(toggled(bool)), this,
                   SLOT(UpdateRendererAppearanceControls()));
#endif  // _WIN32

  QWidget* group = new QWidget(inputAppearanceScrollAreaWidgetContents);
  group->setObjectName(QStringLiteral("rendererAppearanceGroupBox"));
  group->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

  QVBoxLayout* root_layout = new QVBoxLayout(group);
  // Keep the renderer section in the same layout system as the static
  // Advanced-tab groups.  Use layout margins instead of a dialog-wide
  // stylesheet so native checkbox and frame rendering stays untouched.
  root_layout->setContentsMargins(0, 0, 0, 0);
  root_layout->setSpacing(0);

  root_layout->addWidget(create_appearance_header(group));

  QWidget* body = new QWidget(group);
  body->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  QVBoxLayout* body_layout = new QVBoxLayout(body);
  body_layout->setContentsMargins(24, 9, 24, 9);
  body_layout->setSpacing(6);
  root_layout->addWidget(body);

  // The pre-existing font picker is reused in the candidate tab; the other
  // two editors get independent pickers. Keep the original widget identity.
  candidateRubyFontComboBox->setParent(group);
  candidateRubyFontComboBox->setMinimumHeight(24);

  QGroupBox* font_weight_box = new QGroupBox(tr("Font weight"), group);
  font_weight_box->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  QGridLayout* font_weight_layout = new QGridLayout(font_weight_box);
  font_weight_layout->setContentsMargins(8, 8, 8, 8);
  font_weight_layout->setHorizontalSpacing(8);
  font_weight_layout->setVerticalSpacing(4);

  auto add_font_weight_row = [&](int row, const QString& label_text,
                                 const char* object_name) {
    QLabel* label = new QLabel(label_text, font_weight_box);
    label->setMinimumHeight(24);
    font_weight_layout->addWidget(label, row, 0);

    QComboBox* combo = new QComboBox(font_weight_box);
    combo->setObjectName(QString::fromLatin1(object_name));
    combo->setMinimumHeight(24);
    combo->setMinimumWidth(160);
    InitializeRendererFontWeightComboBox(combo);
    font_weight_layout->addWidget(combo, row, 1);
    font_weight_layout->setColumnStretch(0, 1);
    QObject::connect(combo, SIGNAL(currentIndexChanged(int)), this,
                     SLOT(EnableApplyButton()));
  };

  add_font_weight_row(0, tr("Candidate window"),
                      "candidateWindowFontWeightComboBox");
  add_font_weight_row(1, tr("Suggestion window"),
                      "suggestWindowFontWeightComboBox");
  add_font_weight_row(2, tr("Ruby window"),
                      "rubyWindowFontWeightComboBox");
  body_layout->addWidget(font_weight_box);

  QWidget* color_grid_widget = new QWidget(group);
  color_grid_widget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  QGridLayout* grid = new QGridLayout(color_grid_widget);
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setHorizontalSpacing(8);
  grid->setVerticalSpacing(2);
  body_layout->addWidget(color_grid_widget);

  auto add_color_theme_combo = [](QComboBox* combo, bool allow_follow) {
    if (allow_follow) {
      combo->addItem(
          tr("Follow candidate window"),
          static_cast<int>(
              config::Config::RENDERER_WINDOW_COLOR_FOLLOW_CANDIDATE));
    }
    combo->addItem(
        tr("Auto (follow system theme)"),
        static_cast<int>(config::Config::RENDERER_WINDOW_COLOR_AUTO));
    combo->addItem(
        tr("Light"),
        static_cast<int>(config::Config::RENDERER_WINDOW_COLOR_LIGHT));
    combo->addItem(
        tr("Dark"),
        static_cast<int>(config::Config::RENDERER_WINDOW_COLOR_DARK));
    combo->addItem(
        tr("Custom"),
        static_cast<int>(config::Config::RENDERER_WINDOW_COLOR_CUSTOM));
  };

  auto add_row = [&](int row, const QString& title, const char* color_name,
                     bool color_follow, const char* size_name,
                     const char* corner_name, const char* opacity_name,
                     int default_corner_radius, int default_opacity) {
    QLabel* title_label = new QLabel(title, group);
    title_label->setMinimumHeight(24);
    grid->addWidget(title_label, row, 0);

    QComboBox* color_combo = new QComboBox(group);
    color_combo->setObjectName(QString::fromLatin1(color_name));
    add_color_theme_combo(color_combo, color_follow);
    color_combo->setMinimumHeight(24);
    grid->addWidget(color_combo, row, 1);

    QSpinBox* size_spin = new QSpinBox(group);
    size_spin->setObjectName(QString::fromLatin1(size_name));
    size_spin->setRange(80, 300);
    size_spin->setSingleStep(1);
    size_spin->setSuffix(QStringLiteral(" %"));
    size_spin->setValue(100);
    size_spin->setMinimumHeight(24);
    grid->addWidget(size_spin, row, 2);

    QSpinBox* corner_spin = new QSpinBox(group);
    corner_spin->setObjectName(QString::fromLatin1(corner_name));
    corner_spin->setRange(0, 24);
    corner_spin->setSuffix(QStringLiteral(" px"));
    corner_spin->setValue(default_corner_radius);
    corner_spin->setMinimumHeight(24);
    grid->addWidget(corner_spin, row, 3);

    QSpinBox* opacity_spin = new QSpinBox(group);
    opacity_spin->setObjectName(QString::fromLatin1(opacity_name));
    opacity_spin->setRange(20, 100);
    opacity_spin->setSuffix(QStringLiteral(" %"));
    opacity_spin->setValue(default_opacity);
    opacity_spin->setMinimumHeight(24);
    grid->addWidget(opacity_spin, row, 4);

    QObject::connect(color_combo, SIGNAL(currentIndexChanged(int)), this,
                     SLOT(UpdateRendererAppearanceControls()));
    QObject::connect(color_combo, SIGNAL(currentIndexChanged(int)), this,
                     SLOT(EnableApplyButton()));
    QObject::connect(size_spin, SIGNAL(valueChanged(int)), this,
                     SLOT(EnableApplyButton()));
    QObject::connect(corner_spin, SIGNAL(valueChanged(int)), this,
                     SLOT(EnableApplyButton()));
    QObject::connect(opacity_spin, SIGNAL(valueChanged(int)), this,
                     SLOT(EnableApplyButton()));
  };

  grid->addWidget(new QLabel(tr("Target"), group), 0, 0);
  grid->addWidget(new QLabel(tr("Color"), group), 0, 1);
  grid->addWidget(new QLabel(tr("Size"), group), 0, 2);
  grid->addWidget(new QLabel(tr("Corner radius"), group), 0, 3);
  grid->addWidget(new QLabel(tr("Opacity"), group), 0, 4);

  add_row(1, tr("Candidate window"), "candidateWindowColorThemeComboBox",
          false, "candidateWindowSizePercentSpinBox",
          "candidateWindowCornerRadiusSpinBox",
          "candidateWindowOpacityPercentSpinBox",
          renderer::kDefaultCandidateCornerRadius, 100);
  add_row(2, tr("Suggestion window"), "suggestWindowColorThemeComboBox", true,
          "suggestWindowSizePercentSpinBox", "suggestWindowCornerRadiusSpinBox",
          "suggestWindowOpacityPercentSpinBox",
          renderer::kDefaultCandidateCornerRadius, 100);
  // The candidate and suggestion windows are limited like the renderer limits
  // them. The ruby window keeps 0-24 px and 20-100 %.
  for (const char* name : {"candidateWindowCornerRadiusSpinBox",
                           "suggestWindowCornerRadiusSpinBox"}) {
    FindSpinBox(this, name)->setRange(renderer::kMinCandidateCornerRadius,
                                      renderer::kMaxCandidateCornerRadius);
  }
  for (const char* name : {"candidateWindowOpacityPercentSpinBox",
                           "suggestWindowOpacityPercentSpinBox"}) {
    FindSpinBox(this, name)->setRange(renderer::kMinCandidateOpacityPercent,
                                      renderer::kMaxCandidateOpacityPercent);
  }
  add_row(3, tr("Ruby window"), "rubyWindowColorThemeComboBox", true,
          "rubyWindowSizePercentSpinBox", "rubyWindowCornerRadiusSpinBox",
          "rubyWindowOpacityPercentSpinBox", 9, 90);
  for (int row = 0; row <= 3; ++row) {
    grid->setRowMinimumHeight(row, 24);
    grid->setRowStretch(row, 0);
  }

  body_layout->addSpacing(12);

  QGroupBox* ruby_spacing_box =
      new QGroupBox(tr("Ruby window spacing and gap"), group);
  ruby_spacing_box->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  QGridLayout* ruby_spacing_layout = new QGridLayout(ruby_spacing_box);
  ruby_spacing_layout->setContentsMargins(8, 8, 8, 8);
  ruby_spacing_layout->setHorizontalSpacing(8);
  ruby_spacing_layout->setVerticalSpacing(6);

  auto add_ruby_spacing_spin = [&](int row, const QString& label_text,
                                   const QString& tooltip,
                                   const char* object_name, int maximum,
                                   int default_value) {
    QLabel* label = new QLabel(label_text, ruby_spacing_box);
    label->setToolTip(tooltip);
    ruby_spacing_layout->addWidget(label, row, 0);

    QSpinBox* spin = new QSpinBox(ruby_spacing_box);
    spin->setObjectName(QString::fromLatin1(object_name));
    spin->setRange(0, maximum);
    spin->setValue(default_value);
    spin->setMinimumHeight(24);
    spin->setMinimumWidth(72);
    spin->setToolTip(tooltip);
    ruby_spacing_layout->addWidget(spin, row, 1);
    QObject::connect(spin, SIGNAL(valueChanged(int)), this,
                     SLOT(EnableApplyButton()));
  };

  add_ruby_spacing_spin(
      0, tr("Horizontal padding"),
      tr("Space between the ruby text and the left and right window edges."),
      "rubyWindowHorizontalPaddingSpinBox", 40, 14);
  add_ruby_spacing_spin(
      1, tr("Vertical padding"),
      tr("Space between the ruby text and the top and bottom window edges."),
      "rubyWindowVerticalPaddingSpinBox", 24, 6);
  add_ruby_spacing_spin(
      2, tr("Distance from input text"),
      tr("Distance between the ruby window and the text being composed."),
      "rubyWindowCompositionGapSpinBox", 32, 4);
  ruby_spacing_layout->setColumnStretch(0, 1);
  body_layout->addWidget(ruby_spacing_box);

  body_layout->addSpacing(12);

  QWidget* shadow_grid_widget = new QWidget(group);
  shadow_grid_widget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  QGridLayout* shadow_grid = new QGridLayout(shadow_grid_widget);
  shadow_grid->setContentsMargins(0, 0, 0, 0);
  shadow_grid->setHorizontalSpacing(8);
  shadow_grid->setVerticalSpacing(6);
  body_layout->addWidget(shadow_grid_widget);

  auto add_shadow_spin = [&](int row, int column, const char* name, int min,
                             int max, const QString& suffix, int value) {
    QSpinBox* spin = new QSpinBox(group);
    spin->setObjectName(QString::fromLatin1(name));
    spin->setRange(min, max);
    spin->setSuffix(suffix);
    spin->setValue(value);
    spin->setMinimumHeight(24);
    spin->setMinimumWidth(58);
    shadow_grid->addWidget(spin, row, column);
    QObject::connect(spin, SIGNAL(valueChanged(int)), this,
                     SLOT(UpdateRendererAppearanceControls()));
    QObject::connect(spin, SIGNAL(valueChanged(int)), this,
                     SLOT(EnableApplyButton()));
    return spin;
  };

  auto add_direction_button = [&](QGridLayout* layout, int row, int column,
                                  const QString& text, const char* angle_name,
                                  const char* distance_name, int angle,
                                  int default_distance, bool center) {
    QPushButton* button = new QPushButton(text, group);
    button->setFixedSize(24, 24);
    button->setProperty("angleSpinBox", QString::fromLatin1(angle_name));
    button->setProperty("distanceSpinBox", QString::fromLatin1(distance_name));
    button->setProperty("angle", angle);
    button->setProperty("defaultDistance", default_distance);
    button->setProperty("center", center);
    button->setToolTip(center ? tr("Even shadow on all sides")
                              : tr("Set shadow direction"));
    layout->addWidget(button, row, column);
    QObject::connect(button, SIGNAL(clicked()), this,
                     SLOT(SelectRendererShadowDirectionPreset()));
  };

  auto add_direction_pad = [&](int row, int column, const char* angle_name,
                               const char* distance_name,
                               int default_distance) {
    QWidget* pad = new QWidget(group);
    QGridLayout* pad_layout = new QGridLayout(pad);
    pad_layout->setContentsMargins(0, 0, 0, 0);
    pad_layout->setHorizontalSpacing(1);
    pad_layout->setVerticalSpacing(1);
    add_direction_button(pad_layout, 0, 0, QStringLiteral("↖"), angle_name,
                         distance_name, 225, default_distance, false);
    add_direction_button(pad_layout, 0, 1, QStringLiteral("↑"), angle_name,
                         distance_name, 270, default_distance, false);
    add_direction_button(pad_layout, 0, 2, QStringLiteral("↗"), angle_name,
                         distance_name, 315, default_distance, false);
    add_direction_button(pad_layout, 1, 0, QStringLiteral("←"), angle_name,
                         distance_name, 180, default_distance, false);
    add_direction_button(pad_layout, 1, 1, QStringLiteral("●"), angle_name,
                         distance_name, 0, default_distance, true);
    add_direction_button(pad_layout, 1, 2, QStringLiteral("→"), angle_name,
                         distance_name, 0, default_distance, false);
    add_direction_button(pad_layout, 2, 0, QStringLiteral("↙"), angle_name,
                         distance_name, 135, default_distance, false);
    add_direction_button(pad_layout, 2, 1, QStringLiteral("↓"), angle_name,
                         distance_name, 90, default_distance, false);
    add_direction_button(pad_layout, 2, 2, QStringLiteral("↘"), angle_name,
                         distance_name, 45, default_distance, false);
    shadow_grid->addWidget(pad, row, column);
  };

  auto add_shadow_row = [&](int row, const QString& title, const char* size_name,
                            const char* opacity_name, const char* distance_name,
                            const char* angle_name, int default_size,
                            int default_opacity, int default_distance,
                            int default_angle) {
    shadow_grid->addWidget(new QLabel(title, group), row, 0);
    add_shadow_spin(row, 1, size_name, 0, 96, QStringLiteral(" px"),
                    default_size);
    add_shadow_spin(row, 2, opacity_name, 0, 100, QStringLiteral(" %"),
                    default_opacity);
    add_direction_pad(row, 3, angle_name, distance_name, default_distance);
    add_shadow_spin(row, 4, angle_name, 0, 359, QStringLiteral("°"),
                    default_angle);
    add_shadow_spin(row, 5, distance_name, 0, 96, QStringLiteral(" px"),
                    default_distance);
  };

  shadow_grid->addWidget(new QLabel(tr("Target"), group), 0, 0);
  shadow_grid->addWidget(new QLabel(tr("Shadow spread"), group), 0, 1);
  shadow_grid->addWidget(new QLabel(tr("Shadow opacity"), group), 0, 2);
  shadow_grid->addWidget(new QLabel(tr("Shadow direction"), group), 0, 3);
  shadow_grid->addWidget(new QLabel(tr("Shadow angle"), group), 0, 4);
  shadow_grid->addWidget(new QLabel(tr("Shadow distance"), group), 0, 5);
  add_shadow_row(1, tr("Candidate window"),
                 "candidateWindowShadowSizeSpinBox",
                 "candidateWindowShadowOpacityPercentSpinBox",
                 "candidateWindowShadowDistanceSpinBox",
                 "candidateWindowShadowAngleDegreesSpinBox", 5, 10, 6, 45);
  add_shadow_row(2, tr("Suggestion window"),
                 "suggestWindowShadowSizeSpinBox",
                 "suggestWindowShadowOpacityPercentSpinBox",
                 "suggestWindowShadowDistanceSpinBox",
                 "suggestWindowShadowAngleDegreesSpinBox", 5, 10, 6, 45);
  add_shadow_row(3, tr("Ruby window"),
                 "rubyWindowShadowSizeSpinBox",
                 "rubyWindowShadowOpacityPercentSpinBox",
                 "rubyWindowShadowDistanceSpinBox",
                 "rubyWindowShadowAngleDegreesSpinBox", 5, 8, 3, 45);

  auto add_palette_button = [&](QGridLayout* layout, int row, int col,
                                const QString& prefix, const char* suffix,
                                const QString& label) {
    QLabel* text = new QLabel(label, group);
    text->setMinimumHeight(26);
    text->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    // Keep two color entries per row without imposing the full label text
    // width as the minimum width of the entire nested editor. In compact
    // layouts a long label wraps rather than clipping its color swatch.
    text->setWordWrap(true);
    text->setMinimumWidth(0);
    text->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    QPushButton* button = new QPushButton(group);
    button->setObjectName(prefix + suffix);
    // A compact, predictable color chip leaves room for both label columns.
    // Seven-character #RRGGBB labels still remain visible.
    button->setFixedSize(76, 26);
    layout->addWidget(text, row, col * 2);
    layout->addWidget(button, row, col * 2 + 1);
    QObject::connect(button, SIGNAL(clicked()), this,
                     SLOT(SelectRendererAppearanceColor()));
    return button;
  };

  auto add_load_button = [&](QHBoxLayout* layout, const QString& text,
                             const QString& target, const char* slot) {
    QPushButton* button = new QPushButton(text, group);
    button->setProperty("target", target);
    button->setMinimumHeight(26);
    layout->addWidget(button);
    QObject::connect(button, SIGNAL(clicked()), this, slot);
  };

  auto add_candidate_palette_group = [&](const QString& title,
                                         const QString& prefix,
                                         bool allow_candidate_load) {
    QGroupBox* box = new QGroupBox(title, group);
    box->setObjectName(prefix + QStringLiteral("PaletteGroupBox"));
    box->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    QVBoxLayout* box_layout = new QVBoxLayout(box);
    box_layout->setContentsMargins(8, 8, 8, 8);
    box_layout->setSpacing(8);
    QGridLayout* palette_grid = new QGridLayout();
    palette_grid->setHorizontalSpacing(8);
    palette_grid->setVerticalSpacing(8);
    box_layout->addLayout(palette_grid);
    const QString labels[] = {
        tr("Background"),
        tr("Text"),
        tr("Selected background"),
        tr("Selected border"),
        tr("Border"),
        tr("Shortcut text"),
        tr("Shortcut background"),
        tr("Description"),
        tr("Footer text"),
        tr("Footer background"),
        tr("Footer border"),
        tr("Scrollbar background"),
        tr("Scrollbar thumb")};
    // Two color entries per row as in the original appearance editor.
    // Flexible, wrapping label columns protect the compact editor width.
    palette_grid->setHorizontalSpacing(6);
    for (size_t i = 0; i < std::size(kCandidatePaletteButtonNames); ++i) {
      add_palette_button(palette_grid, static_cast<int>(i / 2),
                         static_cast<int>(i % 2), prefix,
                         kCandidatePaletteButtonNames[i], labels[i]);
    }
    palette_grid->setColumnStretch(0, 1);
    palette_grid->setColumnStretch(2, 1);
    QHBoxLayout* load_layout = new QHBoxLayout();
    load_layout->setSpacing(6);
    add_load_button(load_layout, tr("Load light colors"), prefix,
                    SLOT(LoadRendererLightAppearance()));
    add_load_button(load_layout, tr("Load dark colors"), prefix,
                    SLOT(LoadRendererDarkAppearance()));
    if (allow_candidate_load) {
      add_load_button(load_layout, tr("Load candidate colors"), prefix,
                      SLOT(LoadRendererCandidateAppearance()));
    }
    load_layout->addStretch();
    box_layout->addLayout(load_layout);
    body_layout->addWidget(box);
  };

  auto add_ruby_palette_group = [&]() {
    const QString prefix = QStringLiteral("rubyWindow");
    QGroupBox* box = new QGroupBox(tr("Ruby window custom colors"), group);
    box->setObjectName(prefix + QStringLiteral("PaletteGroupBox"));
    box->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    QVBoxLayout* box_layout = new QVBoxLayout(box);
    box_layout->setContentsMargins(8, 8, 8, 8);
    box_layout->setSpacing(8);
    QGridLayout* palette_grid = new QGridLayout();
    palette_grid->setHorizontalSpacing(8);
    palette_grid->setVerticalSpacing(8);
    box_layout->addLayout(palette_grid);
    const QString labels[] = {tr("Background"), tr("Text"), tr("Border")};
    palette_grid->setHorizontalSpacing(5);
    // Ruby has only three colors; preserve the compact original one-row grid.
    for (size_t i = 0; i < std::size(kRubyPaletteButtonNames); ++i) {
      add_palette_button(palette_grid, 0, static_cast<int>(i), prefix,
                         kRubyPaletteButtonNames[i], labels[i]);
    }
    for (int column = 0; column < 6; column += 2) {
      palette_grid->setColumnStretch(column, 1);
    }
    QHBoxLayout* load_layout = new QHBoxLayout();
    load_layout->setSpacing(6);
    add_load_button(load_layout, tr("Load light colors"), prefix,
                    SLOT(LoadRendererLightAppearance()));
    add_load_button(load_layout, tr("Load dark colors"), prefix,
                    SLOT(LoadRendererDarkAppearance()));
    add_load_button(load_layout, tr("Load candidate colors"), prefix,
                    SLOT(LoadRendererCandidateAppearance()));
    load_layout->addStretch();
    box_layout->addLayout(load_layout);
    body_layout->addWidget(box);
  };

  add_candidate_palette_group(tr("Candidate window custom colors"),
                              QStringLiteral("candidateWindow"), false);
  add_candidate_palette_group(tr("Suggestion window custom colors"),
                              QStringLiteral("suggestWindow"), true);
  add_ruby_palette_group();

  // Reorganize the editor by window rather than by property type.  Keep the
  // original objectNames so Convert*Proto and reset handlers stay unchanged.
  auto* window_tabs = new QTabWidget(body);
  window_tabs->setObjectName(QStringLiteral("rendererWindowAppearanceTabs"));
  window_tabs->setDocumentMode(true);
  const char* prefixes[] = {"candidateWindow", "suggestWindow", "rubyWindow"};
  const QString titles[] = {
      StatusUiText("Candidate window", "候補ウィンドウ"),
      StatusUiText("Suggestion window", "サジェストウィンドウ"),
      StatusUiText("Ruby window", "ルビウィンドウ")};
  RendererWindowAppearancePreview* window_previews[3] = {};
  QComboBox* oshiruko_theme_combo = nullptr;
  QSpinBox* oshiruko_radius_spin = nullptr;
  QSpinBox* oshiruko_opacity_spin = nullptr;
  const auto move_from_grid = [](QGridLayout* from, int row, int column,
                                 QWidget* new_parent, QGridLayout* to,
                                 int new_row, int new_column) {
    QLayoutItem* entry = from != nullptr ? from->itemAtPosition(row, column)
                                         : nullptr;
    QWidget* widget = entry != nullptr ? entry->widget() : nullptr;
    CHECK(widget != nullptr) << "Missing renderer editor control";
    from->removeWidget(widget);
    widget->setParent(new_parent);
    to->addWidget(widget, new_row, new_column);
    widget->show();
  };

  for (int index = 0; index < 3; ++index) {
    const int source_row = index + 1;
    const QString prefix = QString::fromLatin1(prefixes[index]);
    auto* page = new QWidget(window_tabs);
    page->setObjectName(prefix + QStringLiteral("AppearanceTab"));
    auto* page_layout = new QVBoxLayout(page);
    // Match the tab page width: do not inset the entire preview and editor
    // another eight pixels inside the already-margined outer appearance tab.
    page_layout->setContentsMargins(0, 10, 0, 8);
    page_layout->setSpacing(9);

    // The candidate window is previewed at the top of the page, next to its
    // theme, corner radius and opacity; the suggestion window is drawn the
    // same way. The ruby window keeps its older approximation.
    if (index == 2) {
      auto* preview = new RendererWindowAppearancePreview(
          this, static_cast<RendererWindowAppearancePreview::Kind>(index),
          page);
      preview->setObjectName(prefix + QStringLiteral("AppearancePreview"));
      window_previews[index] = preview;
      page_layout->addWidget(preview);
    }

    // Only the controls scroll; the preview stays visible at the top of its
    // tab while editing the lower color and shadow settings.
    auto* editor_scroll = new QScrollArea(page);
    editor_scroll->setObjectName(prefix + QStringLiteral("AppearanceScroll"));
    editor_scroll->setWidgetResizable(true);
    // Keep the editor vertical-only; color labels are permitted to wrap,
    // avoiding a horizontal scrollbar at ordinary dialog widths.
    editor_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    editor_scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    editor_scroll->setFrameShape(QFrame::NoFrame);
    editor_scroll->setFixedHeight(425);
    auto* editor = new QWidget(editor_scroll);
    auto* editor_layout = new QVBoxLayout(editor);
    // Restore visual breathing room inside the scrolling editor while
    // preserving the full-width preview and tab page from v2.4.
    editor_layout->setContentsMargins(10, 7, 10, 12);
    editor_layout->setSpacing(12);

    auto* appearance_box = new QGroupBox(
        StatusUiText("Appearance", "外観"), editor);
    auto* appearance = new QGridLayout(appearance_box);
    appearance->setHorizontalSpacing(10);
    appearance->setVerticalSpacing(7);
    auto add_field = [&](int row, const QString& label, QGridLayout* source,
                         int source_column) {
      appearance->addWidget(new QLabel(label, appearance_box), row, 0);
      move_from_grid(source, source_row, source_column, appearance_box,
                     appearance, row, 1);
    };
    int field_row = 0;
    if (index == 0) {
      // The theme, corner radius and opacity of the candidate window are
      // edited in the section at the top of the page, with its preview.
      const auto take_from_grid = [&](int column) -> QWidget* {
        QLayoutItem* entry = grid->itemAtPosition(source_row, column);
        QWidget* widget = entry != nullptr ? entry->widget() : nullptr;
        CHECK(widget != nullptr) << "Missing renderer editor control";
        grid->removeWidget(widget);
        // The grid's widget is deleted below; keep the control alive until
        // the section at the top of the page takes it.
        widget->setParent(group);
        return widget;
      };
      oshiruko_theme_combo = static_cast<QComboBox*>(take_from_grid(1));
      oshiruko_radius_spin = static_cast<QSpinBox*>(take_from_grid(3));
      oshiruko_opacity_spin = static_cast<QSpinBox*>(take_from_grid(4));
    } else {
      add_field(field_row++, StatusUiText("Color theme", "配色テーマ"), grid, 1);
    }
    add_field(field_row++, StatusUiText("Scale", "拡大率"), grid, 2);
    if (index != 0) {
      add_field(field_row++, StatusUiText("Corner radius", "角丸"), grid, 3);
      add_field(field_row++, StatusUiText("Opacity", "不透明度"), grid, 4);
    }
    // Each window has its own font family. The candidate picker originates
    // in the existing .ui; the other two reuse the same font list builder.
    QComboBox* font_combo = nullptr;
    if (index == 0) {
      font_combo = candidateRubyFontComboBox;
      font_combo->setParent(appearance_box);
    } else {
      font_combo = new QComboBox(appearance_box);
      font_combo->setObjectName(QString::fromLatin1(
          index == 1 ? "suggestWindowFontNameComboBox"
                     : "rubyWindowFontNameComboBox"));
      InitializeCandidateRubyFontComboBox(font_combo);
      QObject::connect(font_combo,
                       QOverload<int>::of(&QComboBox::currentIndexChanged),
                       this, [this](int) { EnableApplyButton(); });
    }
    appearance->addWidget(
        new QLabel(StatusUiText("Font family", "フォント"), appearance_box),
        field_row, 0);
    appearance->addWidget(font_combo, field_row, 1);
    font_combo->show();
    ++field_row;
    appearance->addWidget(
        new QLabel(StatusUiText("Font weight", "フォントの太さ"),
                   appearance_box), field_row, 0);
    move_from_grid(font_weight_layout, index, 1, appearance_box,
                   appearance, field_row, 1);
    appearance->setColumnStretch(1, 1);
    editor_layout->addWidget(appearance_box);

    auto* shadow_box = new QGroupBox(StatusUiText("Shadow", "影"), editor);
    auto* shadow_layout = new QGridLayout(shadow_box);
    shadow_layout->setHorizontalSpacing(10);
    shadow_layout->setVerticalSpacing(6);
    // Compact two-pair layout: spread + opacity, then angle + distance.
    // Direction remains a separate 3x3 pad so it has enough room to operate.
    const auto add_shadow_field = [&](int row, int column,
                                      const QString& label,
                                      int original_column) {
      shadow_layout->addWidget(new QLabel(label, shadow_box), row, column);
      move_from_grid(shadow_grid, source_row, original_column,
                     shadow_box, shadow_layout, row, column + 1);
    };
    add_shadow_field(0, 0, StatusUiText("Spread", "広がり"), 1);
    add_shadow_field(0, 2, StatusUiText("Opacity", "濃さ"), 2);
    add_shadow_field(1, 0, StatusUiText("Angle", "角度"), 4);
    add_shadow_field(1, 2, StatusUiText("Distance", "距離"), 5);
    shadow_layout->addWidget(
        new QLabel(StatusUiText("Direction", "方向"), shadow_box), 2, 0);
    // Move the existing 3x3 direction pad intact.  Each button is 24x24
    // logical pixels with 1 px gaps; constrain its overall width so QGridLayout
    // cannot spread the button columns across the available editor width.
    QLayoutItem* pad_item = shadow_grid->itemAtPosition(source_row, 3);
    QWidget* direction_pad = pad_item != nullptr ? pad_item->widget() : nullptr;
    CHECK(direction_pad != nullptr) << "Missing direction pad";
    shadow_grid->removeWidget(direction_pad);
    direction_pad->setParent(shadow_box);
    direction_pad->setFixedSize(3 * 24 + 2, 3 * 24 + 2);
    shadow_layout->addWidget(direction_pad, 2, 1, 1, 3, Qt::AlignCenter);
    direction_pad->show();
    shadow_layout->setColumnStretch(1, 1);
    shadow_layout->setColumnStretch(3, 1);
    editor_layout->addWidget(shadow_box);

    if (index == 2) {
      body_layout->removeWidget(ruby_spacing_box);
      ruby_spacing_box->setParent(editor);
      editor_layout->addWidget(ruby_spacing_box);
      ruby_spacing_box->show();

      auto* placement_box = new QGroupBox(
          StatusUiText("Ruby placement", "ルビの表示位置"), editor);
      auto* placement_layout = new QGridLayout(placement_box);
      placement_layout->setHorizontalSpacing(9);
      placement_layout->setVerticalSpacing(7);
      auto* mode = new QComboBox(placement_box);
      mode->setObjectName(QStringLiteral("rubyWindowPlacementModeComboBox"));
      mode->addItem(StatusUiText("Follow input text", "入力文字に追従"),
                    static_cast<int>(config::Config::RUBY_WINDOW_FOLLOW_PREEDIT));
      mode->addItem(StatusUiText("Fixed on active screen", "入力中の画面に固定"),
                    static_cast<int>(config::Config::RUBY_WINDOW_FIXED_SCREEN));
      placement_layout->addWidget(
          new QLabel(StatusUiText("Display mode", "表示方式"), placement_box),
          0, 0);
      placement_layout->addWidget(mode, 0, 1, 1, 3);

      auto make_position_spin = [&](const char* object_name, int minimum,
                                    int maximum, int value,
                                    const QString& suffix) {
        auto* spin = new QSpinBox(placement_box);
        spin->setObjectName(QString::fromLatin1(object_name));
        spin->setRange(minimum, maximum);
        spin->setValue(value);
        spin->setSuffix(suffix);
        spin->setMinimumWidth(75);
        QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged),
                         this, [this](int) { EnableApplyButton(); });
        return spin;
      };
      auto* x = make_position_spin("rubyWindowFixedXPercentSpinBox",
                                   0, 100, 50, QStringLiteral(" %"));
      auto* y = make_position_spin("rubyWindowFixedYPercentSpinBox",
                                   0, 100, 50, QStringLiteral(" %"));
      auto* dx = make_position_spin("rubyWindowFixedOffsetXSpinBox",
                                    -400, 400, 0, QStringLiteral(" px"));
      auto* dy = make_position_spin("rubyWindowFixedOffsetYSpinBox",
                                    -400, 400, 0, QStringLiteral(" px"));
      auto* wrap_width = make_position_spin(
          "rubyWindowFixedWrapWidthPercentSpinBox", 40, 100, 90,
          QStringLiteral(" %"));
      wrap_width->setToolTip(StatusUiText(
          "Maximum ruby width relative to the active screen",
          "ルビの最大幅を画面幅の割合で指定します"));
      placement_layout->addWidget(
          new QLabel(StatusUiText("Horizontal center", "横方向の中心"),
                     placement_box), 1, 0);
      placement_layout->addWidget(x, 1, 1);
      placement_layout->addWidget(
          new QLabel(StatusUiText("Vertical center", "縦方向の中心"),
                     placement_box), 1, 2);
      placement_layout->addWidget(y, 1, 3);
      placement_layout->addWidget(
          new QLabel(StatusUiText("Horizontal offset", "横方向の微調整"),
                     placement_box), 2, 0);
      placement_layout->addWidget(dx, 2, 1);
      placement_layout->addWidget(
          new QLabel(StatusUiText("Vertical offset", "縦方向の微調整"),
                     placement_box), 2, 2);
      placement_layout->addWidget(dy, 2, 3);

      auto* presets = new QHBoxLayout();
      presets->addWidget(new QLabel(StatusUiText("Presets", "定位置"),
                                    placement_box));
      auto add_preset = [&](const QString& label, int px, int py) {
        auto* button = new QPushButton(label, placement_box);
        QObject::connect(button, &QPushButton::clicked, this,
                         [x, y, dx, dy, px, py]() {
                           x->setValue(px);
                           y->setValue(py);
                           dx->setValue(0);
                           dy->setValue(0);
                         });
        presets->addWidget(button);
        return button;
      };
      auto* upper = add_preset(StatusUiText("Upper center", "中央上"), 50, 20);
      auto* center = add_preset(StatusUiText("Center", "中央"), 50, 50);
      auto* lower = add_preset(StatusUiText("Lower center", "中央下"), 50, 70);
      placement_layout->addLayout(presets, 3, 0, 1, 4);
      placement_layout->addWidget(
          new QLabel(StatusUiText("Maximum ruby width",
                                "折り返し最大幅"), placement_box),
          4, 0, 1, 2);
      placement_layout->addWidget(wrap_width, 4, 2, 1, 2);
      QObject::connect(mode, QOverload<int>::of(&QComboBox::currentIndexChanged),
                       this, [this, mode, x, y, dx, dy, wrap_width,
                              upper, center, lower](int) {
                         const bool fixed = mode->currentData().toInt() ==
                             static_cast<int>(
                                 config::Config::RUBY_WINDOW_FIXED_SCREEN);
                         for (QWidget* widget : {static_cast<QWidget*>(x),
                                                 static_cast<QWidget*>(y),
                                                 static_cast<QWidget*>(dx),
                                                 static_cast<QWidget*>(dy),
                                                 static_cast<QWidget*>(upper),
                                                 static_cast<QWidget*>(center),
                                                 static_cast<QWidget*>(lower)}) {
                         widget->setEnabled(fixed);
                       }
#if defined(_WIN32) || defined(__APPLE__)
                       wrap_width->setEnabled(fixed);
#else
                       wrap_width->setEnabled(false);
#endif
                       EnableApplyButton();
                       });
      for (QWidget* widget : {static_cast<QWidget*>(x),
                              static_cast<QWidget*>(y),
                              static_cast<QWidget*>(dx),
                              static_cast<QWidget*>(dy),
                              static_cast<QWidget*>(wrap_width),
                              static_cast<QWidget*>(upper),
                              static_cast<QWidget*>(center),
                              static_cast<QWidget*>(lower)}) {
        widget->setEnabled(false);
      }
      editor_layout->addWidget(placement_box);
#if !defined(_WIN32) && !defined(__APPLE__)
      // Fixed ruby is not implemented by the Linux renderer.
      placement_box->hide();
#endif
    }

    auto* palette_group = findChild<QGroupBox*>(
        prefix + QStringLiteral("PaletteGroupBox"));
    CHECK(palette_group != nullptr) << "Missing renderer palette group";
    body_layout->removeWidget(palette_group);
    palette_group->setParent(editor);
    editor_layout->addWidget(palette_group);
    palette_group->show();
    editor_layout->addStretch();
    editor_scroll->setWidget(editor);
    page_layout->addWidget(editor_scroll);
    // The pages differ in height (only the ruby page has a preview): keep the
    // editor at the top of its page.
    page_layout->addStretch(1);
    if (index == 1) {
      // The suggestion window (shown while typing) is drawn with the
      // candidate window's look, so it has no settings of its own any more.
      // Its controls are kept, hidden, only so that loading a profile still
      // finds them; nothing reads or writes them (see
      // ConvertRendererAppearanceToProto).
      page->setParent(group);
      page->hide();
      continue;
    }
    window_tabs->addTab(page, titles[index]);
  }
  // The old table headers and row labels are deleted here; the moved editors
  // have new QWidget parents and remain accessible by their original names.
  body_layout->removeWidget(font_weight_box);
  delete font_weight_box;
  body_layout->removeWidget(color_grid_widget);
  delete color_grid_widget;
  body_layout->removeWidget(shadow_grid_widget);
  delete shadow_grid_widget;
  for (int i = body_layout->count() - 1; i >= 0; --i) {
    if (body_layout->itemAt(i)->spacerItem() != nullptr) {
      delete body_layout->takeAt(i);
    }
  }
  body_layout->addWidget(window_tabs);

  // The same refresh path handles direct edits and programmatic preset loads.
  // The dialog is the context, not |group|: the lambda reaches the dialog, so
  // ~ConfigDialog must be able to disconnect it (DisconnectChildrenFrom).
  // Slot connections already installed during control creation execute before
  // these connections, so preview colors reflect the final button value.
  const auto refresh_previews = [this, window_previews]() {
    for (auto* preview : window_previews) {
      if (preview != nullptr) preview->Refresh();
    }
    RefreshOshirukoPreviews();
  };
  for (auto* combo : group->findChildren<QComboBox*>()) {
    QObject::connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                     this, [refresh_previews](int) { refresh_previews(); });
  }
  for (auto* spin : group->findChildren<QSpinBox*>()) {
    QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged),
                     this, [refresh_previews](int) { refresh_previews(); });
  }
  for (auto* button : group->findChildren<QPushButton*>()) {
    QObject::connect(button, &QPushButton::clicked, this,
                     [refresh_previews]() { refresh_previews(); });
  }

  // Place candidate/suggestion/ruby first on the Appearance tab.
  // On Windows, keep the input-mode indicator next and the TSF preedit color
  // customization after both sections.
  const int preedit_index =
      inputAppearanceContentLayout->indexOf(preeditDisplayColorGroupBox);
  const int renderer_insert_index =
      preedit_index >= 0 ? preedit_index : inputAppearanceContentLayout->count();
  inputAppearanceContentLayout->insertWidget(renderer_insert_index, group);
  // The candidate window preview and its main settings come first.
  CHECK(oshiruko_theme_combo != nullptr && oshiruko_radius_spin != nullptr &&
        oshiruko_opacity_spin != nullptr);
  inputAppearanceContentLayout->insertWidget(
      0, CreateOshirukoAppearanceSection(
             inputAppearanceScrollAreaWidgetContents, oshiruko_theme_combo,
             oshiruko_radius_spin, oshiruko_opacity_spin));

#ifdef _WIN32
  const int mode_indicator_insert_index =
      inputAppearanceContentLayout->indexOf(group) + 1;
  inputAppearanceContentLayout->insertWidget(mode_indicator_insert_index,
                                          mode_indicator_group);
#endif  // _WIN32
}


void ConfigDialog::ConvertFromProto(const config::Config &config) {
  // Loading settings is not a user toggle. Resolve conflicting legacy values
  // explicitly, then refresh dependent controls after all values are loaded.
  const QSignalBlocker block_live_conversion(liveConversionCheckBox);
  const QSignalBlocker block_auto_conversion(useAutoConversion);
  const QSignalBlocker block_direct_commit(useDirectCommit);
  base_config_ = config;
  // tab1
  SetComboboxForPreeditMethod(config, inputModeComboBox);
  SET_COMBOBOX(punctuationsSettingComboBox, PunctuationMethod,
               punctuation_method);
  SET_COMBOBOX(symbolsSettingComboBox, SymbolMethod, symbol_method);
  SET_COMBOBOX(spaceCharacterFormComboBox, FundamentalCharacterForm,
               space_character_form);
  SET_COMBOBOX(selectionShortcutModeComboBox, SelectionShortcut,
               selection_shortcut);
  SET_COMBOBOX(numpadCharacterFormComboBox, NumpadCharacterForm,
               numpad_character_form);
  SET_COMBOBOX(keymapSettingComboBox, SessionKeymap, session_keymap);

  custom_keymap_table_ = config.custom_keymap_table();
  custom_roman_table_ = config.custom_roman_table();
  roman_table_preset_id_ = config.roman_table_preset_id();
  RefreshRomanPresetUi();

  // tab2
  SET_COMBOBOX(historyLearningLevelComboBox, HistoryLearningLevel,
               history_learning_level);
  // Invert only the UI. The persisted field and its default remain unchanged,
  // so existing user choices retain their semantics without a migration.
  deleteLearningOnCommitUndoCheckBox->setChecked(
      !config.preserve_learning_on_commit_undo());
  SET_CHECKBOX(singleKanjiConversionCheckBox, use_single_kanji_conversion);
  SET_CHECKBOX(symbolConversionCheckBox, use_symbol_conversion);
  SET_CHECKBOX(emoticonConversionCheckBox, use_emoticon_conversion);
  SET_CHECKBOX(dateConversionCheckBox, use_date_conversion);
  SET_CHECKBOX(emojiConversionCheckBox, use_emoji_conversion);
  SET_CHECKBOX(numberConversionCheckBox, use_number_conversion);
  SET_CHECKBOX(calculatorCheckBox, use_calculator);
  SET_CHECKBOX(t13nConversionCheckBox, use_t13n_conversion);
  SET_CHECKBOX(zipcodeConversionCheckBox, use_zip_code_conversion);
  SET_CHECKBOX(spellingCorrectionCheckBox, use_spelling_correction);
  external_dictionary_enabled_->setChecked(config.enable_external_dictionary());
  external_dictionary_sources_ = config::GetExternalDictionarySources(config);
  external_dictionary_summary_->setText(
      ExternalDictionarySummary(external_dictionary_sources_.size()));

  // InfoListConfig
  localUsageDictionaryCheckBox->setChecked(
      config.information_list_config().use_local_usage_dictionary());

  // tab3
  SET_CHECKBOX(autoSwitchCompositionMode, auto_switch_composition_mode);
  SET_CHECKBOX(enableEnglishExceptionsCheckBox,
               enable_english_input_exceptions);
  english_input_exceptions_.clear();
  for (const auto& entry : config.english_input_exceptions()) {
    english_input_exceptions_.push_back(entry);
  }

  liveConversionCheckBox->setChecked(config.use_live_conversion() &&
                                     !config.use_auto_conversion());
  SET_CHECKBOX(showCandidateWindowOnInitialConversionCheckBox,
               show_candidate_window_on_initial_conversion);

  const uint32_t live_conversion_delay_msec =
      config.has_live_conversion_delay_msec()
          ? config.live_conversion_delay_msec()
          : kDefaultLiveConversionDelayMsec;
  liveConversionDelaySpinBox->setValue(
      static_cast<int>(
          std::clamp(live_conversion_delay_msec,
                     0u,
                     kMaxLiveConversionDelayMsec)));

  const uint32_t live_conversion_min_key_length =
      config.has_live_conversion_min_key_length()
          ? config.live_conversion_min_key_length()
          : kDefaultLiveConversionMinKeyLength;
  liveConversionMinKeyLengthSpinBox->setValue(
      static_cast<int>(
          std::clamp(live_conversion_min_key_length,
                     kMinLiveConversionMinKeyLength,
                     kMaxLiveConversionMinKeyLength)));

  SET_CHECKBOX(showLiveConversionRubyWindow,
               show_live_conversion_ruby_window);

  SET_CHECKBOX(zenzLiveCorrectionCheckBox, use_zenz_live_correction);
  SET_CHECKBOX(zenzStrictReadingPreservationCheckBox,
               use_zenz_strict_reading_preservation);
  // Invert only the UI: the persisted field remains an opt-in for emoji changes.
  zenzSuppressEmojiChangesCheckBox->setChecked(
      !config.allow_zenz_emoji_changes());
  SET_CHECKBOX(zenzDeferLiveConversionDisplayCheckBox,
               defer_live_conversion_display_until_zenz_result);

  const uint32_t zenz_live_correction_delay_msec =
      config.has_zenz_live_correction_delay_msec()
          ? config.zenz_live_correction_delay_msec()
          : kDefaultZenzLiveCorrectionDelayMsec;
  zenzLiveCorrectionDelaySpinBox->setValue(
      static_cast<int>(
          std::clamp(zenz_live_correction_delay_msec,
                     0u,
                     kMaxZenzLiveCorrectionDelayMsec)));

  const uint32_t zenz_deferred_presentation_timeout_msec =
      config.has_zenz_deferred_presentation_timeout_msec()
          ? config.zenz_deferred_presentation_timeout_msec()
          : kDefaultZenzDeferredPresentationTimeoutMsec;
  zenzDeferredPresentationTimeoutSpinBox->setValue(
      static_cast<int>(
          std::clamp(zenz_deferred_presentation_timeout_msec,
                     kMinZenzDeferredPresentationTimeoutMsec,
                     kMaxZenzDeferredPresentationTimeoutMsec)));

  const uint32_t zenz_live_correction_min_key_length =
      config.has_zenz_live_correction_min_key_length()
          ? config.zenz_live_correction_min_key_length()
          : kDefaultZenzLiveCorrectionMinKeyLength;
  zenzLiveCorrectionMinKeyLengthSpinBox->setValue(
      static_cast<int>(
          std::clamp(zenz_live_correction_min_key_length,
                     kMinZenzLiveCorrectionMinKeyLength,
                     kMaxZenzLiveCorrectionMinKeyLength)));

  zenzLiveCorrectionProfileLineEdit->setText(
      ToQString(config.zenz_live_correction_profile()));
  zenzLiveCorrectionTopicLineEdit->setText(
      ToQString(config.zenz_live_correction_topic()));
  zenzLiveCorrectionStyleLineEdit->setText(
      ToQString(config.zenz_live_correction_style()));
  zenzLiveCorrectionSettingsLineEdit->setText(
      ToQString(config.zenz_live_correction_settings()));

  SET_CHECKBOX(zenzLiveCorrectionRightContextCheckBox,
               use_zenz_live_correction_right_context);
  const uint32_t zenz_live_correction_right_context_length =
      config.zenz_live_correction_right_context_length();
  zenzLiveCorrectionRightContextLengthSpinBox->setValue(
      static_cast<int>(
          std::clamp(zenz_live_correction_right_context_length,
                     0u,
                     kMaxZenzLiveCorrectionRightContextLength)));

  SelectZenzLiveCorrectionSetting(
      static_cast<int>(zenzLiveCorrectionCheckBox->isChecked()));

  SET_CHECKBOX(zenzFeedbackRecordingCheckBox, use_zenz_feedback_recording);
  SET_CHECKBOX(zenzFeedbackReuseCheckBox, use_zenz_feedback_reuse);
  SET_CHECKBOX(zenzMozcHistoryLearningCheckBox,
               use_zenz_mozc_history_learning);
  SET_CHECKBOX(zenzFeedbackMinKeyLengthCheckBox,
               use_zenz_feedback_min_key_length);
  zenzFeedbackMinKeyLengthSpinBox->setValue(static_cast<int>(
      std::clamp<uint32_t>(config.zenz_feedback_min_key_length(), 1, 20)));

  SET_CHECKBOX(zenzFeedbackAutoBlockCheckBox,
               use_zenz_auto_block_rejected_correction);
  const uint32_t zenz_auto_block_minimum_reject_count =
      config.has_zenz_auto_block_reject_threshold()
          ? config.zenz_auto_block_reject_threshold()
          : kDefaultZenzAutoBlockMinimumRejectCount;
  zenzFeedbackAutoBlockRejectThresholdSpinBox->setValue(
      static_cast<int>(
          std::clamp(zenz_auto_block_minimum_reject_count,
                     kMinZenzAutoBlockMinimumRejectCount,
                     kMaxZenzAutoBlockMinimumRejectCount)));
  const uint32_t zenz_auto_block_minimum_reject_percentage =
      config.has_zenz_auto_block_minimum_reject_percentage()
          ? config.zenz_auto_block_minimum_reject_percentage()
          : kDefaultZenzAutoBlockMinimumRejectPercentage;
  zenzFeedbackAutoBlockMinimumRejectPercentageSpinBox->setValue(
      static_cast<int>(
          std::clamp(zenz_auto_block_minimum_reject_percentage,
                     kMinZenzAutoBlockMinimumRejectPercentage,
                     kMaxZenzAutoBlockMinimumRejectPercentage)));
  SelectZenzFeedbackReuseSetting(
      static_cast<int>(zenzFeedbackReuseCheckBox->isChecked()));

  SET_CHECKBOX(useAutoConversion, use_auto_conversion);
  kutenCheckBox->setChecked(config.auto_conversion_key() &
                            config::Config::AUTO_CONVERSION_KUTEN);
  toutenCheckBox->setChecked(config.auto_conversion_key() &
                             config::Config::AUTO_CONVERSION_TOUTEN);
  questionMarkCheckBox->setChecked(
      config.auto_conversion_key() &
      config::Config::AUTO_CONVERSION_QUESTION_MARK);
  exclamationMarkCheckBox->setChecked(
      config.auto_conversion_key() &
      config::Config::AUTO_CONVERSION_EXCLAMATION_MARK);

  useDirectCommit->setChecked(config.use_direct_commit() &&
                              !config.use_auto_conversion());
  directCommitKutenCheckBox->setChecked(
      config.direct_commit_key() &
      config::Config::DIRECT_COMMIT_KUTEN);
  directCommitToutenCheckBox->setChecked(
      config.direct_commit_key() &
      config::Config::DIRECT_COMMIT_TOUTEN);
  directCommitQuestionMarkCheckBox->setChecked(
      config.direct_commit_key() &
      config::Config::DIRECT_COMMIT_QUESTION_MARK);
  directCommitExclamationMarkCheckBox->setChecked(
      config.direct_commit_key() &
      config::Config::DIRECT_COMMIT_EXCLAMATION_MARK);
  directCommitOpenParenthesisCheckBox->setChecked(
      config.direct_commit_key() &
      config::Config::DIRECT_COMMIT_OPEN_PARENTHESIS);
  directCommitCloseParenthesisCheckBox->setChecked(
      config.direct_commit_key() &
      config::Config::DIRECT_COMMIT_CLOSE_PARENTHESIS);
  directCommitOpenBracketCheckBox->setChecked(
      config.direct_commit_key() &
      config::Config::DIRECT_COMMIT_OPEN_BRACKET);
  directCommitCloseBracketCheckBox->setChecked(
      config.direct_commit_key() &
      config::Config::DIRECT_COMMIT_CLOSE_BRACKET);
  directCommitMiddleDotCheckBox->setChecked(
      config.direct_commit_key() &
      config::Config::DIRECT_COMMIT_MIDDLE_DOT);

  SET_COMBOBOX(shiftKeyModeSwitchComboBox, ShiftKeyModeSwitch,
               shift_key_mode_switch);

  SET_CHECKBOX(useJapaneseLayout, use_japanese_layout);

  SET_CHECKBOX(useModeIndicator, use_mode_indicator);
#ifdef _WIN32
  SetComboCurrentData(
      modeIndicatorThemeComboBox,
      static_cast<int>(config.windows_mode_indicator_theme()));

  const auto& mode_indicator_style =
      config.windows_mode_indicator_custom_style();
  struct ModeIndicatorColorSetting {
    const char* name;
    uint32_t value;
  };
  const ModeIndicatorColorSetting mode_indicator_colors[] = {
      {"modeIndicatorAsciiBackgroundColorButton",
       mode_indicator_style.ascii_background_color()},
      {"modeIndicatorAsciiBorderColorButton",
       mode_indicator_style.ascii_border_color()},
      {"modeIndicatorAsciiTextColorButton",
       mode_indicator_style.ascii_text_color()},
      {"modeIndicatorAsciiShadowColorButton",
       mode_indicator_style.ascii_shadow_color()},
      {"modeIndicatorHiraganaBackgroundColorButton",
       mode_indicator_style.hiragana_background_color()},
      {"modeIndicatorHiraganaBorderColorButton",
       mode_indicator_style.hiragana_border_color()},
      {"modeIndicatorHiraganaTextColorButton",
       mode_indicator_style.hiragana_text_color()},
      {"modeIndicatorHiraganaShadowColorButton",
       mode_indicator_style.hiragana_shadow_color()},
      {"modeIndicatorKatakanaBackgroundColorButton",
       mode_indicator_style.katakana_background_color()},
      {"modeIndicatorKatakanaBorderColorButton",
       mode_indicator_style.katakana_border_color()},
      {"modeIndicatorKatakanaTextColorButton",
       mode_indicator_style.katakana_text_color()},
      {"modeIndicatorKatakanaShadowColorButton",
       mode_indicator_style.katakana_shadow_color()},
  };
  for (const auto& color : mode_indicator_colors) {
    SetColorButton(
        FindButton(this, QString::fromLatin1(color.name)), color.value);
  }

  struct ModeIndicatorValueSetting {
    const char* name;
    int value;
  };
  const ModeIndicatorValueSetting mode_indicator_values[] = {
      {"modeIndicatorWidthSpinBox",
       static_cast<int>(mode_indicator_style.width())},
      {"modeIndicatorHeightSpinBox",
       static_cast<int>(mode_indicator_style.height())},
      {"modeIndicatorCornerRadiusSpinBox",
       static_cast<int>(mode_indicator_style.corner_radius())},
      {"modeIndicatorLabelSizeSpinBox",
       static_cast<int>(mode_indicator_style.label_size())},
      {"modeIndicatorBorderThicknessSpinBox",
       static_cast<int>(mode_indicator_style.border_thickness())},
      {"modeIndicatorShadowBlurSpinBox",
       static_cast<int>(mode_indicator_style.shadow_blur())},
      {"modeIndicatorShadowOpacitySpinBox",
       static_cast<int>(mode_indicator_style.shadow_opacity_percent())},
      {"modeIndicatorShadowOffsetXSpinBox",
       mode_indicator_style.shadow_offset_x()},
      {"modeIndicatorShadowOffsetYSpinBox",
       mode_indicator_style.shadow_offset_y()},
  };
  for (const auto& value : mode_indicator_values) {
    if (QSpinBox* spin = FindSpinBox(this, value.name)) {
      spin->setValue(value.value);
    }
  }
#endif  // _WIN32
  SetComboCurrentData(
      FindComboBox(this, "windowsImeIconStyleComboBox"),
      static_cast<int>(config.windows_ime_icon_style()));

  ConvertRendererAppearanceFromProto(config);
  ConvertEnglishFromProto(config);

  // New window-specific fonts inherit the original shared font if absent.
  // An explicitly saved empty value selects the system font independently.
  const std::string& legacy_font_name = config.candidate_ruby_font_name();
  SetComboBoxCurrentFontNameOrAdd(
      candidateRubyFontComboBox,
      QString::fromUtf8((config.has_candidate_window_font_name()
                             ? config.candidate_window_font_name()
                             : legacy_font_name).c_str()));
  if (QComboBox* combo = FindComboBox(this, "suggestWindowFontNameComboBox")) {
    SetComboBoxCurrentFontNameOrAdd(
        combo, QString::fromUtf8((config.has_suggest_window_font_name()
                                     ? config.suggest_window_font_name()
                                     : legacy_font_name).c_str()));
  }
  if (QComboBox* combo = FindComboBox(this, "rubyWindowFontNameComboBox")) {
    SetComboBoxCurrentFontNameOrAdd(
        combo, QString::fromUtf8((config.has_ruby_window_font_name()
                                     ? config.ruby_window_font_name()
                                     : legacy_font_name).c_str()));
  }

  SET_CHECKBOX(dimPendingRomanInputCheckBox, dim_pending_roman_input);
  const uint32_t pending_roman_dimness_percent =
      config.has_pending_roman_dimness_percent()
          ? config.pending_roman_dimness_percent()
          : kDefaultPendingRomanDimnessPercent;
  pendingRomanDimnessSpinBox->setValue(
      static_cast<int>(std::clamp(
          pending_roman_dimness_percent,
          kMinPendingRomanDimnessPercent,
          kMaxPendingRomanDimnessPercent)));

  SET_CHECKBOX(inputPreeditTextColorCheckBox, use_custom_preedit_text_color);
  SetColorButton(inputPreeditTextColorButton, config.preedit_text_color());
  inputPreeditTextColorButton->setEnabled(
      config.use_custom_preedit_text_color());

  SET_CHECKBOX(inputPreeditBackgroundColorCheckBox,
              use_custom_preedit_background_color);
  SetColorButton(inputPreeditBackgroundColorButton,
                config.preedit_background_color());
  inputPreeditBackgroundColorButton->setEnabled(
      config.use_custom_preedit_background_color());

  SET_CHECKBOX(inputPreeditUnderlineColorCheckBox,
              use_custom_preedit_underline_color);
  SetColorButton(inputPreeditUnderlineColorButton,
                config.preedit_underline_color());
  inputPreeditUnderlineColorButton->setEnabled(
      config.use_custom_preedit_underline_color());

  SET_CHECKBOX(targetPreeditTextColorCheckBox,
              use_custom_preedit_target_text_color);
  SetColorButton(targetPreeditTextColorButton,
                config.preedit_target_text_color());
  targetPreeditTextColorButton->setEnabled(
      config.use_custom_preedit_target_text_color());

  SET_CHECKBOX(targetPreeditBackgroundColorCheckBox,
              use_custom_preedit_target_background_color);
  SetColorButton(targetPreeditBackgroundColorButton,
                config.preedit_target_background_color());
  targetPreeditBackgroundColorButton->setEnabled(
      config.use_custom_preedit_target_background_color());

  SET_CHECKBOX(targetPreeditUnderlineColorCheckBox,
              use_custom_preedit_target_underline_color);
  SetColorButton(targetPreeditUnderlineColorButton,
                config.preedit_target_underline_color());
  targetPreeditUnderlineColorButton->setEnabled(
      config.use_custom_preedit_target_underline_color());

  SET_CHECKBOX(zenzPreeditTextColorCheckBox,
                use_custom_zenz_live_correction_text_color);
  SetColorButton(zenzPreeditTextColorButton,
                 config.zenz_live_correction_text_color());
  zenzPreeditTextColorButton->setEnabled(
      config.use_custom_zenz_live_correction_text_color());

  SET_CHECKBOX(zenzPreeditBackgroundColorCheckBox,
                use_custom_zenz_live_correction_background_color);
  SetColorButton(zenzPreeditBackgroundColorButton,
                 config.zenz_live_correction_background_color());
  zenzPreeditBackgroundColorButton->setEnabled(
      config.use_custom_zenz_live_correction_background_color());

  SET_CHECKBOX(zenzPreeditUnderlineColorCheckBox,
                use_custom_zenz_live_correction_underline_color);
  SetColorButton(zenzPreeditUnderlineColorButton,
                 config.zenz_live_correction_underline_color());
  zenzPreeditUnderlineColorButton->setEnabled(
      config.use_custom_zenz_live_correction_underline_color());

  // tab4
  SET_CHECKBOX(historySuggestCheckBox, use_history_suggest);
  SET_CHECKBOX(dictionarySuggestCheckBox, use_dictionary_suggest);
  SET_CHECKBOX(realtimeConversionCheckBox, use_realtime_conversion);

  suggestionsSizeSpinBox->setValue(
      std::clamp<int>(config.suggestions_size(), 1, 9));

  // tab5
  SET_CHECKBOX(incognitoModeCheckBox, incognito_mode);
  SET_CHECKBOX(presentationModeCheckBox, presentation_mode);

  // tab6
  SET_COMBOBOX(verboseLevelComboBox, int, verbose_level);
  SET_COMBOBOX(yenSignComboBox, YenSignCharacter, yen_sign_character);

  characterFormEditor->Load(config);
  loaded_character_form_rules_ = CharacterFormRulesShownBy(characterFormEditor);

#ifdef __APPLE__
  startupCheckBox->setChecked(MacUtil::CheckPrelauncherLoginItemStatus());
#endif  // __APPLE__
}

void ConfigDialog::ConvertToProto(config::Config *config) const {
  *config = base_config_;

  // tab1
  GetComboboxForPreeditMethod(inputModeComboBox, config);
  GET_COMBOBOX(punctuationsSettingComboBox, PunctuationMethod,
               punctuation_method);
  GET_COMBOBOX(symbolsSettingComboBox, SymbolMethod, symbol_method);
  GET_COMBOBOX(spaceCharacterFormComboBox, FundamentalCharacterForm,
               space_character_form);
  GET_COMBOBOX(selectionShortcutModeComboBox, SelectionShortcut,
               selection_shortcut);
  GET_COMBOBOX(numpadCharacterFormComboBox, NumpadCharacterForm,
               numpad_character_form);
  GET_COMBOBOX(keymapSettingComboBox, SessionKeymap, session_keymap);

  config->set_custom_keymap_table(custom_keymap_table_);

  config->clear_custom_roman_table();
  if (!custom_roman_table_.empty()) {
    config->set_custom_roman_table(custom_roman_table_);
  }
  config->clear_roman_table_preset_id();
  config->clear_roman_table_preset_snapshot_hash();
  if (!roman_table_preset_id_.empty() && !custom_roman_table_.empty()) {
    config->set_roman_table_preset_id(roman_table_preset_id_);
    config->set_roman_table_preset_snapshot_hash(
        CityFingerprint(custom_roman_table_));
  }

  // tab2
  GET_COMBOBOX(historyLearningLevelComboBox, HistoryLearningLevel,
               history_learning_level);
  // Keep the original protocol field; the checkbox expresses deletion.
  config->set_preserve_learning_on_commit_undo(
      !deleteLearningOnCommitUndoCheckBox->isChecked());
  GET_CHECKBOX(singleKanjiConversionCheckBox, use_single_kanji_conversion);
  GET_CHECKBOX(symbolConversionCheckBox, use_symbol_conversion);
  GET_CHECKBOX(emoticonConversionCheckBox, use_emoticon_conversion);
  GET_CHECKBOX(dateConversionCheckBox, use_date_conversion);
  GET_CHECKBOX(emojiConversionCheckBox, use_emoji_conversion);
  GET_CHECKBOX(numberConversionCheckBox, use_number_conversion);
  GET_CHECKBOX(calculatorCheckBox, use_calculator);
  GET_CHECKBOX(t13nConversionCheckBox, use_t13n_conversion);
  GET_CHECKBOX(zipcodeConversionCheckBox, use_zip_code_conversion);
  GET_CHECKBOX(spellingCorrectionCheckBox, use_spelling_correction);
  config->set_enable_external_dictionary(
      external_dictionary_enabled_->isChecked());
  config::SetExternalDictionarySources(external_dictionary_sources_, config);

  // InformationListConfig
  config->mutable_information_list_config()->set_use_local_usage_dictionary(
      localUsageDictionaryCheckBox->isChecked());

  // tab3
  GET_CHECKBOX(autoSwitchCompositionMode, auto_switch_composition_mode);
  GET_CHECKBOX(enableEnglishExceptionsCheckBox,
               enable_english_input_exceptions);
  config->clear_english_input_exceptions();
  for (const auto& entry : english_input_exceptions_) {
    *config->add_english_input_exceptions() = entry;
  }

  GET_CHECKBOX(liveConversionCheckBox, use_live_conversion);
  GET_CHECKBOX(showCandidateWindowOnInitialConversionCheckBox,
               show_candidate_window_on_initial_conversion);
  config->set_live_conversion_delay_msec(
      static_cast<uint32_t>(liveConversionDelaySpinBox->value()));
  config->set_live_conversion_min_key_length(
      static_cast<uint32_t>(liveConversionMinKeyLengthSpinBox->value()));
  GET_CHECKBOX(showLiveConversionRubyWindow,
               show_live_conversion_ruby_window);

  GET_CHECKBOX(zenzLiveCorrectionCheckBox, use_zenz_live_correction);
  GET_CHECKBOX(zenzStrictReadingPreservationCheckBox,
               use_zenz_strict_reading_preservation);
  config->set_allow_zenz_emoji_changes(
      !zenzSuppressEmojiChangesCheckBox->isChecked());
  GET_CHECKBOX(zenzDeferLiveConversionDisplayCheckBox,
               defer_live_conversion_display_until_zenz_result);
  config->set_zenz_live_correction_delay_msec(
      static_cast<uint32_t>(zenzLiveCorrectionDelaySpinBox->value()));
  config->set_zenz_deferred_presentation_timeout_msec(
      static_cast<uint32_t>(
          zenzDeferredPresentationTimeoutSpinBox->value()));
  config->set_zenz_live_correction_min_key_length(
      static_cast<uint32_t>(
          zenzLiveCorrectionMinKeyLengthSpinBox->value()));
  config->set_zenz_live_correction_profile(
      zenzLiveCorrectionProfileLineEdit->text().toUtf8().constData());
  config->set_zenz_live_correction_topic(
      zenzLiveCorrectionTopicLineEdit->text().toUtf8().constData());
  config->set_zenz_live_correction_style(
      zenzLiveCorrectionStyleLineEdit->text().toUtf8().constData());
  config->set_zenz_live_correction_settings(
      zenzLiveCorrectionSettingsLineEdit->text().toUtf8().constData());
  GET_CHECKBOX(zenzLiveCorrectionRightContextCheckBox,
               use_zenz_live_correction_right_context);
  config->set_zenz_live_correction_right_context_length(
      static_cast<uint32_t>(
          zenzLiveCorrectionRightContextLengthSpinBox->value()));

  GET_CHECKBOX(zenzFeedbackRecordingCheckBox, use_zenz_feedback_recording);
  GET_CHECKBOX(zenzFeedbackReuseCheckBox, use_zenz_feedback_reuse);
  GET_CHECKBOX(zenzMozcHistoryLearningCheckBox,
               use_zenz_mozc_history_learning);
  GET_CHECKBOX(zenzFeedbackMinKeyLengthCheckBox,
               use_zenz_feedback_min_key_length);
  config->set_zenz_feedback_min_key_length(
      static_cast<uint32_t>(zenzFeedbackMinKeyLengthSpinBox->value()));
  GET_CHECKBOX(zenzFeedbackAutoBlockCheckBox,
               use_zenz_auto_block_rejected_correction);
  config->set_zenz_auto_block_reject_threshold(
      static_cast<uint32_t>(
          zenzFeedbackAutoBlockRejectThresholdSpinBox->value()));
  config->set_zenz_auto_block_minimum_reject_percentage(
      static_cast<uint32_t>(
          zenzFeedbackAutoBlockMinimumRejectPercentageSpinBox->value()));

  GET_CHECKBOX(useAutoConversion, use_auto_conversion);
  GET_CHECKBOX(useDirectCommit, use_direct_commit);
  GET_CHECKBOX(useJapaneseLayout, use_japanese_layout);

  GET_CHECKBOX(useModeIndicator, use_mode_indicator);
#ifdef _WIN32
  config->set_windows_mode_indicator_theme(
      static_cast<config::Config::WindowsModeIndicatorTheme>(
          GetComboCurrentData(
              modeIndicatorThemeComboBox,
              static_cast<int>(
                  config::Config::WINDOWS_MODE_INDICATOR_THEME_SYSTEM))));

  auto* mode_indicator_style =
      config->mutable_windows_mode_indicator_custom_style();
  mode_indicator_style->set_ascii_background_color(
      GetColorButtonRgb(
          FindButton(this,
                     QStringLiteral("modeIndicatorAsciiBackgroundColorButton")),
          GetDefaultModeIndicatorCustomStyle().ascii_background_color()));
  mode_indicator_style->set_ascii_border_color(
      GetColorButtonRgb(
          FindButton(this,
                     QStringLiteral("modeIndicatorAsciiBorderColorButton")),
          GetDefaultModeIndicatorCustomStyle().ascii_border_color()));
  mode_indicator_style->set_ascii_text_color(
      GetColorButtonRgb(
          FindButton(this,
                     QStringLiteral("modeIndicatorAsciiTextColorButton")),
          GetDefaultModeIndicatorCustomStyle().ascii_text_color()));
  mode_indicator_style->set_ascii_shadow_color(
      GetColorButtonRgb(
          FindButton(this,
                     QStringLiteral("modeIndicatorAsciiShadowColorButton")),
          GetDefaultModeIndicatorCustomStyle().ascii_shadow_color()));

  mode_indicator_style->set_hiragana_background_color(
      GetColorButtonRgb(
          FindButton(
              this,
              QStringLiteral("modeIndicatorHiraganaBackgroundColorButton")),
          GetDefaultModeIndicatorCustomStyle().hiragana_background_color()));
  mode_indicator_style->set_hiragana_border_color(
      GetColorButtonRgb(
          FindButton(this,
                     QStringLiteral("modeIndicatorHiraganaBorderColorButton")),
          GetDefaultModeIndicatorCustomStyle().hiragana_border_color()));
  mode_indicator_style->set_hiragana_text_color(
      GetColorButtonRgb(
          FindButton(this,
                     QStringLiteral("modeIndicatorHiraganaTextColorButton")),
          GetDefaultModeIndicatorCustomStyle().hiragana_text_color()));
  mode_indicator_style->set_hiragana_shadow_color(
      GetColorButtonRgb(
          FindButton(this,
                     QStringLiteral("modeIndicatorHiraganaShadowColorButton")),
          GetDefaultModeIndicatorCustomStyle().hiragana_shadow_color()));

  mode_indicator_style->set_katakana_background_color(
      GetColorButtonRgb(
          FindButton(
              this,
              QStringLiteral("modeIndicatorKatakanaBackgroundColorButton")),
          GetDefaultModeIndicatorCustomStyle().katakana_background_color()));
  mode_indicator_style->set_katakana_border_color(
      GetColorButtonRgb(
          FindButton(this,
                     QStringLiteral("modeIndicatorKatakanaBorderColorButton")),
          GetDefaultModeIndicatorCustomStyle().katakana_border_color()));
  mode_indicator_style->set_katakana_text_color(
      GetColorButtonRgb(
          FindButton(this,
                     QStringLiteral("modeIndicatorKatakanaTextColorButton")),
          GetDefaultModeIndicatorCustomStyle().katakana_text_color()));
  mode_indicator_style->set_katakana_shadow_color(
      GetColorButtonRgb(
          FindButton(this,
                     QStringLiteral("modeIndicatorKatakanaShadowColorButton")),
          GetDefaultModeIndicatorCustomStyle().katakana_shadow_color()));

  const auto spin_value = [&](const char* name, int default_value) {
    const QSpinBox* spin = FindSpinBox(this, name);
    return spin != nullptr ? spin->value() : default_value;
  };
  const auto& default_mode_indicator_style =
      GetDefaultModeIndicatorCustomStyle();
  mode_indicator_style->set_width(static_cast<uint32_t>(spin_value(
      "modeIndicatorWidthSpinBox",
      static_cast<int>(default_mode_indicator_style.width()))));
  mode_indicator_style->set_height(static_cast<uint32_t>(spin_value(
      "modeIndicatorHeightSpinBox",
      static_cast<int>(default_mode_indicator_style.height()))));
  mode_indicator_style->set_corner_radius(static_cast<uint32_t>(spin_value(
      "modeIndicatorCornerRadiusSpinBox",
      static_cast<int>(default_mode_indicator_style.corner_radius()))));
  mode_indicator_style->set_label_size(static_cast<uint32_t>(spin_value(
      "modeIndicatorLabelSizeSpinBox",
      static_cast<int>(default_mode_indicator_style.label_size()))));
  mode_indicator_style->set_border_thickness(static_cast<uint32_t>(spin_value(
      "modeIndicatorBorderThicknessSpinBox",
      static_cast<int>(default_mode_indicator_style.border_thickness()))));
  mode_indicator_style->set_shadow_blur(static_cast<uint32_t>(spin_value(
      "modeIndicatorShadowBlurSpinBox",
      static_cast<int>(default_mode_indicator_style.shadow_blur()))));
  mode_indicator_style->set_shadow_opacity_percent(
      static_cast<uint32_t>(spin_value(
          "modeIndicatorShadowOpacitySpinBox",
          static_cast<int>(
              default_mode_indicator_style.shadow_opacity_percent()))));
  mode_indicator_style->set_shadow_offset_x(
      spin_value("modeIndicatorShadowOffsetXSpinBox",
                 default_mode_indicator_style.shadow_offset_x()));
  mode_indicator_style->set_shadow_offset_y(
      spin_value("modeIndicatorShadowOffsetYSpinBox",
                 default_mode_indicator_style.shadow_offset_y()));
#endif  // _WIN32
  if (const QComboBox* combo =
          FindComboBox(this, "windowsImeIconStyleComboBox")) {
    config->set_windows_ime_icon_style(
        static_cast<config::Config::WindowsImeIconStyle>(
            GetComboCurrentData(
                combo,
                static_cast<int>(
                    config::Config::WINDOWS_IME_ICON_DEFAULT))));
  }

  GET_CHECKBOX(dimPendingRomanInputCheckBox, dim_pending_roman_input);
  config->set_pending_roman_dimness_percent(
      static_cast<uint32_t>(pendingRomanDimnessSpinBox->value()));

  GET_CHECKBOX(inputPreeditTextColorCheckBox,
              use_custom_preedit_text_color);
  config->set_preedit_text_color(
      GetColorButtonRgb(inputPreeditTextColorButton,
                        kDefaultInputPreeditTextColor));

  GET_CHECKBOX(inputPreeditBackgroundColorCheckBox,
              use_custom_preedit_background_color);
  config->set_preedit_background_color(
      GetColorButtonRgb(inputPreeditBackgroundColorButton,
                        kDefaultInputPreeditBackgroundColor));

  GET_CHECKBOX(inputPreeditUnderlineColorCheckBox,
              use_custom_preedit_underline_color);
  config->set_preedit_underline_color(
      GetColorButtonRgb(inputPreeditUnderlineColorButton,
                        kDefaultInputPreeditUnderlineColor));

  GET_CHECKBOX(targetPreeditTextColorCheckBox,
              use_custom_preedit_target_text_color);
  config->set_preedit_target_text_color(
      GetColorButtonRgb(targetPreeditTextColorButton,
                        kDefaultTargetPreeditTextColor));

  GET_CHECKBOX(targetPreeditBackgroundColorCheckBox,
              use_custom_preedit_target_background_color);
  config->set_preedit_target_background_color(
      GetColorButtonRgb(targetPreeditBackgroundColorButton,
                        kDefaultTargetPreeditBackgroundColor));

  GET_CHECKBOX(targetPreeditUnderlineColorCheckBox,
              use_custom_preedit_target_underline_color);
  config->set_preedit_target_underline_color(
      GetColorButtonRgb(targetPreeditUnderlineColorButton,
                        kDefaultTargetPreeditUnderlineColor));

  GET_CHECKBOX(zenzPreeditTextColorCheckBox,
                use_custom_zenz_live_correction_text_color);
  config->set_zenz_live_correction_text_color(
      GetColorButtonRgb(zenzPreeditTextColorButton,
                        kDefaultZenzPreeditTextColor));

  GET_CHECKBOX(zenzPreeditBackgroundColorCheckBox,
                use_custom_zenz_live_correction_background_color);
  config->set_zenz_live_correction_background_color(
      GetColorButtonRgb(zenzPreeditBackgroundColorButton,
                        kDefaultZenzPreeditBackgroundColor));

  GET_CHECKBOX(zenzPreeditUnderlineColorCheckBox,
                use_custom_zenz_live_correction_underline_color);
  config->set_zenz_live_correction_underline_color(
      GetColorButtonRgb(zenzPreeditUnderlineColorButton,
                        kDefaultZenzPreeditUnderlineColor));

  uint32_t auto_conversion_key = 0;
  if (kutenCheckBox->isChecked()) {
    auto_conversion_key |= config::Config::AUTO_CONVERSION_KUTEN;
  }
  if (toutenCheckBox->isChecked()) {
    auto_conversion_key |= config::Config::AUTO_CONVERSION_TOUTEN;
  }
  if (questionMarkCheckBox->isChecked()) {
    auto_conversion_key |= config::Config::AUTO_CONVERSION_QUESTION_MARK;
  }
  if (exclamationMarkCheckBox->isChecked()) {
    auto_conversion_key |= config::Config::AUTO_CONVERSION_EXCLAMATION_MARK;
  }
  config->set_auto_conversion_key(auto_conversion_key);

  uint32_t direct_commit_key = 0;
  if (directCommitKutenCheckBox->isChecked()) {
    direct_commit_key |= config::Config::DIRECT_COMMIT_KUTEN;
  }
  if (directCommitToutenCheckBox->isChecked()) {
    direct_commit_key |= config::Config::DIRECT_COMMIT_TOUTEN;
  }
  if (directCommitQuestionMarkCheckBox->isChecked()) {
    direct_commit_key |= config::Config::DIRECT_COMMIT_QUESTION_MARK;
  }
  if (directCommitExclamationMarkCheckBox->isChecked()) {
    direct_commit_key |= config::Config::DIRECT_COMMIT_EXCLAMATION_MARK;
  }
  if (directCommitOpenParenthesisCheckBox->isChecked()) {
    direct_commit_key |= config::Config::DIRECT_COMMIT_OPEN_PARENTHESIS;
  }
  if (directCommitCloseParenthesisCheckBox->isChecked()) {
    direct_commit_key |= config::Config::DIRECT_COMMIT_CLOSE_PARENTHESIS;
  }
  if (directCommitOpenBracketCheckBox->isChecked()) {
    direct_commit_key |= config::Config::DIRECT_COMMIT_OPEN_BRACKET;
  }
  if (directCommitCloseBracketCheckBox->isChecked()) {
    direct_commit_key |= config::Config::DIRECT_COMMIT_CLOSE_BRACKET;
  }
  if (directCommitMiddleDotCheckBox->isChecked()) {
    direct_commit_key |= config::Config::DIRECT_COMMIT_MIDDLE_DOT;
  }
  config->set_direct_commit_key(direct_commit_key);

  GET_COMBOBOX(shiftKeyModeSwitchComboBox, ShiftKeyModeSwitch,
               shift_key_mode_switch);

  // tab4
  GET_CHECKBOX(historySuggestCheckBox, use_history_suggest);
  GET_CHECKBOX(dictionarySuggestCheckBox, use_dictionary_suggest);
  GET_CHECKBOX(realtimeConversionCheckBox, use_realtime_conversion);

  config->set_suggestions_size(
      static_cast<uint32_t>(suggestionsSizeSpinBox->value()));

  // tab5
  GET_CHECKBOX(incognitoModeCheckBox, incognito_mode);
  GET_CHECKBOX(presentationModeCheckBox, presentation_mode);

  // tab6
  config->set_verbose_level(verboseLevelComboBox->currentIndex());
  GET_COMBOBOX(yenSignComboBox, YenSignCharacter, yen_sign_character);

  characterFormEditor->Save(config);
  // A profile without rules shows the default rules; left as they are, they
  // are not written.
  if (base_config_.character_form_rules_size() == 0 &&
      CharacterFormRulesShownBy(characterFormEditor) ==
          loaded_character_form_rules_) {
    config->clear_character_form_rules();
  }

  KeepUntouchedFieldsAbsent(base_config_, config);

  // Written after the rule above, which only knows the stored fields: these
  // writers compare with what their controls showed, and a control can show a
  // value that comes from another field. A legacy dark-mode flag shows Dark
  // with no theme stored, and a legacy shared font shows that font with no
  // per-window font stored. Choosing Auto or the system font there must store
  // the default value, or the legacy field would win again.
  ConvertRendererAppearanceToProto(config);
  ConvertEnglishToProto(config);

  // Mutual exclusion: automatic conversion turns live conversion and direct
  // commit off. Only a value that changes what the converter does is
  // written, so OK on an unchanged profile stores nothing new (any field that
  // differs makes the whole profile, as the converter fills it, be written).
  // Live conversion is on when absent (a product default), so it is written
  // as off when it is not stored off. The key fields are left alone: they are
  // not read while their switch is off, and they keep the user's keys for
  // when it is turned on again. With automatic conversion off, direct commit
  // needs nothing: the automatic conversion fields are already off or absent.
  // Keep the Zenz live correction preference intact: it is only effective
  // when live conversion itself is enabled.
  if (config->use_auto_conversion()) {
    if (!config->has_use_live_conversion() || config->use_live_conversion()) {
      config->set_use_live_conversion(false);
    }
    if (config->use_direct_commit()) {
      config->set_use_direct_commit(false);
    }
  }
}

#undef SET_COMBOBOX
#undef SET_CHECKBOX
#undef GET_COMBOBOX
#undef GET_CHECKBOX


void ConfigDialog::ConvertRendererAppearanceFromProto(
    const config::Config &config) {
  // Base colour and the two display switches (all platforms that have them).
  if (QComboBox* seed = FindComboBox(this, "oshirukoThemeSeedComboBox")) {
    SetComboCurrentData(seed, static_cast<int>(config.oshiruko_theme_seed()));
  }
  if (QComboBox* size = FindComboBox(this, "oshirukoWindowSizeComboBox")) {
    SetComboCurrentData(size, static_cast<int>(config.oshiruko_window_size()));
  }
  if (QCheckBox* check =
          findChild<QCheckBox*>("oshirukoShowUsagePanelCheckBox")) {
    check->setChecked(config.oshiruko_show_usage_panel());
  }
  if (QCheckBox* check = findChild<QCheckBox*>("oshirukoShowAiLabelCheckBox")) {
    check->setChecked(config.oshiruko_show_ai_label());
  }
#if !defined(_WIN32) && !defined(__APPLE__)
  const int candidate_theme = config.has_candidate_window_color_theme()
      ? static_cast<int>(config.candidate_window_color_theme())
      : config.has_use_dark_mode_candidate_window()
            ? static_cast<int>(config.use_dark_mode_candidate_window()
                                   ? config::Config::RENDERER_WINDOW_COLOR_DARK
                                   : config::Config::RENDERER_WINDOW_COLOR_LIGHT)
            : static_cast<int>(config::Config::RENDERER_WINDOW_COLOR_AUTO);
  SetComboCurrentData(FindComboBox(this, "candidateWindowColorThemeComboBox"),
                      candidate_theme);
  SetComboCurrentData(FindComboBox(this, "suggestWindowColorThemeComboBox"),
                      static_cast<int>(config.suggest_window_color_theme()));
  if (QSpinBox* spin = FindSpinBox(this, "candidateWindowSizePercentSpinBox")) {
    spin->setValue(static_cast<int>(config.candidate_window_size_percent()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "suggestWindowSizePercentSpinBox")) {
    spin->setValue(static_cast<int>(config.suggest_window_size_percent()));
  }
  const std::string& legacy_font = config.candidate_ruby_font_name();
  SetComboBoxCurrentFontNameOrAdd(
      FindComboBox(this, "linuxCandidateWindowFontComboBox"),
      QString::fromStdString(config.has_candidate_window_font_name()
                               ? config.candidate_window_font_name()
                               : legacy_font));
  SetComboBoxCurrentFontNameOrAdd(
      FindComboBox(this, "linuxSuggestWindowFontComboBox"),
      QString::fromStdString(config.has_suggest_window_font_name()
                               ? config.suggest_window_font_name()
                               : legacy_font));
  SetComboCurrentData(
      FindComboBox(this, "linuxCandidateWindowFontWeightComboBox"),
      NormalizeRendererFontWeight(config.candidate_window_font_weight()));
  SetComboCurrentData(
      FindComboBox(this, "linuxSuggestWindowFontWeightComboBox"),
      NormalizeRendererFontWeight(config.suggest_window_font_weight()));
  if (QSpinBox* spin = FindSpinBox(this, "candidateWindowCornerRadiusSpinBox")) {
    spin->setValue(SpinValueOf(config.candidate_window_custom_corner_radius()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "suggestWindowCornerRadiusSpinBox")) {
    spin->setValue(SpinValueOf(config.suggest_window_custom_corner_radius()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "candidateWindowOpacityPercentSpinBox")) {
    spin->setValue(SpinValueOf(config.candidate_window_opacity_percent()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "suggestWindowOpacityPercentSpinBox")) {
    spin->setValue(SpinValueOf(config.suggest_window_opacity_percent()));
  }
  const auto load_shadow = [this](const char* name, uint32_t value) {
    if (QSpinBox* spin = FindSpinBox(this, name)) {
      spin->setValue(static_cast<int>(value));
    }
  };
  load_shadow("candidateWindowShadowSizeSpinBox",
              config.candidate_window_shadow_size());
  load_shadow("candidateWindowShadowOpacityPercentSpinBox",
              config.candidate_window_shadow_opacity_percent());
  load_shadow("candidateWindowShadowAngleDegreesSpinBox",
              config.candidate_window_shadow_angle_degrees() % 360u);
  load_shadow("candidateWindowShadowDistanceSpinBox",
              config.candidate_window_shadow_distance());
  load_shadow("suggestWindowShadowSizeSpinBox",
              config.suggest_window_shadow_size());
  load_shadow("suggestWindowShadowOpacityPercentSpinBox",
              config.suggest_window_shadow_opacity_percent());
  load_shadow("suggestWindowShadowAngleDegreesSpinBox",
              config.suggest_window_shadow_angle_degrees() % 360u);
  load_shadow("suggestWindowShadowDistanceSpinBox",
              config.suggest_window_shadow_distance());
  SetCandidatePaletteButtonsFromProto(
      this, QStringLiteral("candidateWindow"),
      config.candidate_window_custom_color_palette());
  SetCandidatePaletteButtonsFromProto(
      this, QStringLiteral("suggestWindow"),
      config.suggest_window_custom_color_palette());
  UpdateRendererAppearanceControls();
  RefreshLinuxAppearancePreviews(this, config);
  return;
#endif  // !defined(_WIN32) && !defined(__APPLE__)

  if (QCheckBox* check = findChild<QCheckBox*>("conversionStatusEnabledCheckBox"))
    check->setChecked(config.show_conversion_status_indicator());
  const auto& status = config.conversion_status_indicator_style();
  SetComboCurrentData(FindComboBox(this, "conversionStatusShapeComboBox"),
                      static_cast<int>(status.shape()));
  SetComboCurrentData(FindComboBox(this, "conversionStatusLabelComboBox"),
                      static_cast<int>(status.label()));
  SetComboCurrentData(FindComboBox(this, "conversionStatusPlacementComboBox"),
                      static_cast<int>(status.placement()));
  SetComboBoxCurrentFontNameOrAdd(
      FindComboBox(this, "conversionStatusFontComboBox"),
      QString::fromStdString(status.font_family()));
  if (QPushButton* button = findChild<QPushButton*>("conversionStatusMozcColorButton"))
    SetColorButton(button, status.mozc_color());
  if (QPushButton* button = findChild<QPushButton*>("conversionStatusPendingColorButton"))
    SetColorButton(button, status.zenz_pending_color());
  if (QPushButton* button = findChild<QPushButton*>("conversionStatusZenzColorButton"))
    SetColorButton(button, status.zenz_color());
  if (QPushButton* button = findChild<QPushButton*>("conversionStatusReadingColorButton"))
    SetColorButton(button, status.reading_color());
  if (QPushButton* button = findChild<QPushButton*>("conversionStatusTextColorButton"))
    SetColorButton(button, status.text_color());
  if (QPushButton* button = findChild<QPushButton*>("conversionStatusBorderColorButton"))
    SetColorButton(button, status.border_color());
  if (QSpinBox* spin = FindSpinBox(this, "conversionStatusWidthSpinBox"))
    spin->setValue(static_cast<int>(status.width()));
  if (QSpinBox* spin = FindSpinBox(this, "conversionStatusHeightSpinBox"))
    spin->setValue(static_cast<int>(status.height()));
  if (QSpinBox* spin = FindSpinBox(this, "conversionStatusFontSizeSpinBox"))
    spin->setValue(static_cast<int>(status.font_size()));
  if (QSpinBox* spin = FindSpinBox(this, "conversionStatusCornerSpinBox"))
    spin->setValue(static_cast<int>(status.corner_radius()));
  if (QSpinBox* spin = FindSpinBox(this, "conversionStatusBorderWidthSpinBox"))
    spin->setValue(static_cast<int>(status.border_width()));
  if (QSpinBox* spin = FindSpinBox(this, "conversionStatusOpacitySpinBox"))
    spin->setValue(static_cast<int>(status.opacity_percent()));
  if (QSpinBox* spin = FindSpinBox(this, "conversionStatusShadowSizeSpinBox"))
    spin->setValue(static_cast<int>(status.shadow_size()));
  if (QSpinBox* spin = FindSpinBox(this, "conversionStatusShadowOpacitySpinBox"))
    spin->setValue(static_cast<int>(status.shadow_opacity_percent()));
  if (QSpinBox* spin = FindSpinBox(this, "conversionStatusShadowAngleSpinBox"))
    spin->setValue(static_cast<int>(status.shadow_angle_degrees()));
  if (QSpinBox* spin = FindSpinBox(this, "conversionStatusShadowDistanceSpinBox"))
    spin->setValue(static_cast<int>(status.shadow_distance()));
  if (QSpinBox* spin = FindSpinBox(this, "conversionStatusOffsetXSpinBox"))
    spin->setValue(static_cast<int>(status.offset_x()));
  if (QSpinBox* spin = FindSpinBox(this, "conversionStatusOffsetYSpinBox"))
    spin->setValue(static_cast<int>(status.offset_y()));
  if (QSpinBox* spin = FindSpinBox(this, "conversionStatusGapSpinBox"))
    spin->setValue(static_cast<int>(status.gap()));
  UpdateConversionStatusPreview();

  const int candidate_color_theme =
      config.has_candidate_window_color_theme()
          ? static_cast<int>(config.candidate_window_color_theme())
      : config.has_use_dark_mode_candidate_window()
          ? static_cast<int>(config.use_dark_mode_candidate_window()
                                 ? config::Config::RENDERER_WINDOW_COLOR_DARK
                                 : config::Config::RENDERER_WINDOW_COLOR_LIGHT)
          : static_cast<int>(config::Config::RENDERER_WINDOW_COLOR_AUTO);
  SetComboCurrentData(FindComboBox(this, "candidateWindowColorThemeComboBox"),
                      candidate_color_theme);
  SetComboCurrentData(FindComboBox(this, "suggestWindowColorThemeComboBox"),
                      static_cast<int>(config.suggest_window_color_theme()));
  SetComboCurrentData(FindComboBox(this, "rubyWindowColorThemeComboBox"),
                      static_cast<int>(config.ruby_window_color_theme()));

  SetCandidatePaletteButtonsFromProto(
      this, QStringLiteral("candidateWindow"),
      config.candidate_window_custom_color_palette());
  SetCandidatePaletteButtonsFromProto(
      this, QStringLiteral("suggestWindow"),
      config.suggest_window_custom_color_palette());
  SetRubyPaletteButtonsFromProto(this, QStringLiteral("rubyWindow"),
                                 config.ruby_window_custom_color_palette());

  if (QSpinBox* spin = FindSpinBox(this, "candidateWindowSizePercentSpinBox")) {
    spin->setValue(static_cast<int>(
        config.has_candidate_window_size_percent()
            ? config.candidate_window_size_percent()
            : 100));
  }
  if (QSpinBox* spin = FindSpinBox(this, "suggestWindowSizePercentSpinBox")) {
    spin->setValue(static_cast<int>(
        config.has_suggest_window_size_percent()
            ? config.suggest_window_size_percent()
            : 100));
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowSizePercentSpinBox")) {
    spin->setValue(static_cast<int>(
        config.has_ruby_window_size_percent()
            ? config.ruby_window_size_percent()
            : 100));
  }

  SetComboCurrentData(
      FindComboBox(this, "candidateWindowFontWeightComboBox"),
      NormalizeRendererFontWeight(config.candidate_window_font_weight()));
  SetComboCurrentData(
      FindComboBox(this, "suggestWindowFontWeightComboBox"),
      NormalizeRendererFontWeight(config.suggest_window_font_weight()));
  SetComboCurrentData(
      FindComboBox(this, "rubyWindowFontWeightComboBox"),
      NormalizeRendererFontWeight(config.ruby_window_font_weight()));

  if (QSpinBox* spin = FindSpinBox(this, "candidateWindowCornerRadiusSpinBox")) {
    spin->setValue(SpinValueOf(config.candidate_window_custom_corner_radius()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "suggestWindowCornerRadiusSpinBox")) {
    spin->setValue(SpinValueOf(config.suggest_window_custom_corner_radius()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowCornerRadiusSpinBox")) {
    spin->setValue(SpinValueOf(config.ruby_window_custom_corner_radius()));
  }

  if (QSpinBox* spin = FindSpinBox(this, "candidateWindowOpacityPercentSpinBox")) {
    spin->setValue(SpinValueOf(config.candidate_window_opacity_percent()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "suggestWindowOpacityPercentSpinBox")) {
    spin->setValue(SpinValueOf(config.suggest_window_opacity_percent()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowOpacityPercentSpinBox")) {
    spin->setValue(SpinValueOf(config.ruby_window_opacity_percent()));
  }
  if (QSpinBox* spin =
          FindSpinBox(this, "rubyWindowHorizontalPaddingSpinBox")) {
    spin->setValue(static_cast<int>(config.ruby_window_horizontal_padding()));
  }
  if (QSpinBox* spin =
          FindSpinBox(this, "rubyWindowVerticalPaddingSpinBox")) {
    spin->setValue(static_cast<int>(config.ruby_window_vertical_padding()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowCompositionGapSpinBox")) {
    spin->setValue(static_cast<int>(config.ruby_window_composition_gap()));
  }
  SetComboCurrentData(FindComboBox(this, "rubyWindowPlacementModeComboBox"),
                      static_cast<int>(config.ruby_window_placement_mode()));
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowFixedXPercentSpinBox")) {
    spin->setValue(static_cast<int>(config.ruby_window_fixed_x_percent()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowFixedYPercentSpinBox")) {
    spin->setValue(static_cast<int>(config.ruby_window_fixed_y_percent()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowFixedOffsetXSpinBox")) {
    spin->setValue(config.ruby_window_fixed_offset_x());
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowFixedOffsetYSpinBox")) {
    spin->setValue(config.ruby_window_fixed_offset_y());
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowFixedWrapWidthPercentSpinBox")) {
    spin->setValue(static_cast<int>(
        config.ruby_window_fixed_wrap_width_percent()));
  }

  if (QSpinBox* spin = FindSpinBox(this, "candidateWindowShadowSizeSpinBox")) {
    spin->setValue(static_cast<int>(config.candidate_window_shadow_size()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "candidateWindowShadowOpacityPercentSpinBox")) {
    spin->setValue(static_cast<int>(config.candidate_window_shadow_opacity_percent()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "candidateWindowShadowAngleDegreesSpinBox")) {
    spin->setValue(static_cast<int>(config.candidate_window_shadow_angle_degrees() % 360));
  }
  if (QSpinBox* spin = FindSpinBox(this, "candidateWindowShadowDistanceSpinBox")) {
    spin->setValue(static_cast<int>(config.candidate_window_shadow_distance()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "suggestWindowShadowSizeSpinBox")) {
    spin->setValue(static_cast<int>(config.suggest_window_shadow_size()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "suggestWindowShadowOpacityPercentSpinBox")) {
    spin->setValue(static_cast<int>(config.suggest_window_shadow_opacity_percent()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "suggestWindowShadowAngleDegreesSpinBox")) {
    spin->setValue(static_cast<int>(config.suggest_window_shadow_angle_degrees() % 360));
  }
  if (QSpinBox* spin = FindSpinBox(this, "suggestWindowShadowDistanceSpinBox")) {
    spin->setValue(static_cast<int>(config.suggest_window_shadow_distance()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowShadowSizeSpinBox")) {
    spin->setValue(static_cast<int>(config.ruby_window_shadow_size()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowShadowOpacityPercentSpinBox")) {
    spin->setValue(static_cast<int>(config.ruby_window_shadow_opacity_percent()));
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowShadowAngleDegreesSpinBox")) {
    spin->setValue(static_cast<int>(config.ruby_window_shadow_angle_degrees() % 360));
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowShadowDistanceSpinBox")) {
    spin->setValue(static_cast<int>(config.ruby_window_shadow_distance()));
  }

  if (useDarkModeCandidateWindow != nullptr) {
    useDarkModeCandidateWindow->setChecked(
        candidate_color_theme ==
        static_cast<int>(config::Config::RENDERER_WINDOW_COLOR_DARK));
  }
  UpdateRendererAppearanceControls();
}

void ConfigDialog::ConvertRendererAppearanceToProto(
    config::Config *config) const {
  // A value is written only when the control shows something other than what
  // the stored value shows (see SaveSpinUnlessClamped), so a field that was
  // absent stays absent while the user does not touch its control, and an old
  // out-of-range value is kept.
  //
  // A spin box named |name| for a field of |config|. A shadow angle is stored
  // as is but shown modulo 360, so the caller passes it reduced.
  const auto save_spin = [this, config](const char* name, int64_t stored,
                                        auto setter) {
    SaveSpinUnlessClamped(FindSpinBox(this, name), stored,
                          [&](int v) { (config->*setter)(v); });
  };
  // A font weight combo box: the stored weight is shown rounded to the
  // nearest hundred.
  const auto save_weight = [this, config](const char* name, uint32_t stored,
                                          auto setter) {
    SaveComboUnlessShown(FindComboBox(this, name),
                         NormalizeRendererFontWeight(stored),
                         [&](int v) { (config->*setter)(v); });
  };
  if (const QComboBox* seed = FindComboBox(this, "oshirukoThemeSeedComboBox")) {
    const int value = GetComboCurrentData(
        seed, static_cast<int>(config->oshiruko_theme_seed()));
    if (value != static_cast<int>(config->oshiruko_theme_seed())) {
      config->set_oshiruko_theme_seed(
          static_cast<config::Config::OshirukoThemeSeed>(value));
    }
  }
  if (const QComboBox* size = FindComboBox(this, "oshirukoWindowSizeComboBox")) {
    const int value = GetComboCurrentData(
        size, static_cast<int>(config->oshiruko_window_size()));
    if (value != static_cast<int>(config->oshiruko_window_size())) {
      config->set_oshiruko_window_size(
          static_cast<config::Config::OshirukoWindowSize>(value));
    }
  }
  if (const QCheckBox* check =
          findChild<QCheckBox*>("oshirukoShowUsagePanelCheckBox")) {
    if (check->isChecked() != config->oshiruko_show_usage_panel()) {
      config->set_oshiruko_show_usage_panel(check->isChecked());
    }
  }
  if (const QCheckBox* check =
          findChild<QCheckBox*>("oshirukoShowAiLabelCheckBox")) {
    if (check->isChecked() != config->oshiruko_show_ai_label()) {
      config->set_oshiruko_show_ai_label(check->isChecked());
    }
  }
#if !defined(_WIN32) && !defined(__APPLE__)
  {
    const int candidate_theme = GetComboCurrentData(
        FindComboBox(this, "candidateWindowColorThemeComboBox"),
        config::Config::RENDERER_WINDOW_COLOR_AUTO);
    const int suggest_theme = GetComboCurrentData(
        FindComboBox(this, "suggestWindowColorThemeComboBox"),
        config::Config::RENDERER_WINDOW_COLOR_AUTO);
    SaveWindowThemes(candidate_theme, &suggest_theme, nullptr, config);
  }
  save_spin("candidateWindowSizePercentSpinBox",
            config->candidate_window_size_percent(),
            &config::Config::set_candidate_window_size_percent);
  save_spin("suggestWindowSizePercentSpinBox",
            config->suggest_window_size_percent(),
            &config::Config::set_suggest_window_size_percent);
  // A window without a font of its own shows the older shared font.
  const std::string& legacy_font = config->candidate_ruby_font_name();
  SaveFontUnlessShown(
      FindComboBox(this, "linuxCandidateWindowFontComboBox"),
      config->has_candidate_window_font_name()
          ? config->candidate_window_font_name()
          : legacy_font,
      [config](const std::string& v) {
        config->set_candidate_window_font_name(v);
      });
  SaveFontUnlessShown(
      FindComboBox(this, "linuxSuggestWindowFontComboBox"),
      config->has_suggest_window_font_name() ? config->suggest_window_font_name()
                                             : legacy_font,
      [config](const std::string& v) {
        config->set_suggest_window_font_name(v);
      });
  save_weight("linuxCandidateWindowFontWeightComboBox",
              config->candidate_window_font_weight(),
              &config::Config::set_candidate_window_font_weight);
  save_weight("linuxSuggestWindowFontWeightComboBox",
              config->suggest_window_font_weight(),
              &config::Config::set_suggest_window_font_weight);
  save_spin("candidateWindowCornerRadiusSpinBox",
            config->candidate_window_custom_corner_radius(),
            &config::Config::set_candidate_window_custom_corner_radius);
  save_spin("suggestWindowCornerRadiusSpinBox",
            config->suggest_window_custom_corner_radius(),
            &config::Config::set_suggest_window_custom_corner_radius);
  save_spin("candidateWindowOpacityPercentSpinBox",
            config->candidate_window_opacity_percent(),
            &config::Config::set_candidate_window_opacity_percent);
  save_spin("suggestWindowOpacityPercentSpinBox",
            config->suggest_window_opacity_percent(),
            &config::Config::set_suggest_window_opacity_percent);
  save_spin("candidateWindowShadowSizeSpinBox",
            config->candidate_window_shadow_size(),
            &config::Config::set_candidate_window_shadow_size);
  save_spin("candidateWindowShadowOpacityPercentSpinBox",
            config->candidate_window_shadow_opacity_percent(),
            &config::Config::set_candidate_window_shadow_opacity_percent);
  save_spin("candidateWindowShadowAngleDegreesSpinBox",
            config->candidate_window_shadow_angle_degrees() % 360u,
            &config::Config::set_candidate_window_shadow_angle_degrees);
  save_spin("candidateWindowShadowDistanceSpinBox",
            config->candidate_window_shadow_distance(),
            &config::Config::set_candidate_window_shadow_distance);
  save_spin("suggestWindowShadowSizeSpinBox",
            config->suggest_window_shadow_size(),
            &config::Config::set_suggest_window_shadow_size);
  save_spin("suggestWindowShadowOpacityPercentSpinBox",
            config->suggest_window_shadow_opacity_percent(),
            &config::Config::set_suggest_window_shadow_opacity_percent);
  save_spin("suggestWindowShadowAngleDegreesSpinBox",
            config->suggest_window_shadow_angle_degrees() % 360u,
            &config::Config::set_suggest_window_shadow_angle_degrees);
  save_spin("suggestWindowShadowDistanceSpinBox",
            config->suggest_window_shadow_distance(),
            &config::Config::set_suggest_window_shadow_distance);
  // Inspect the const field before calling mutable_*(): absent palettes must
  // remain absent when no color chip has been edited.
  const bool candidate_changed = !CandidatePaletteMatchesProto(
      GetCandidatePaletteButtons(this, QStringLiteral("candidateWindow"),
                                 kLightCandidatePalette),
      config->candidate_window_custom_color_palette());
  if (candidate_changed) {
    SaveCandidatePaletteToProto(
        this, QStringLiteral("candidateWindow"),
        config->mutable_candidate_window_custom_color_palette());
  }
  const bool suggestion_changed = !CandidatePaletteMatchesProto(
      GetCandidatePaletteButtons(this, QStringLiteral("suggestWindow"),
                                 kLightCandidatePalette),
      config->suggest_window_custom_color_palette());
  if (suggestion_changed) {
    SaveCandidatePaletteToProto(
        this, QStringLiteral("suggestWindow"),
        config->mutable_suggest_window_custom_color_palette());
  }
  return;
#endif  // !defined(_WIN32) && !defined(__APPLE__)

  // The candidate and ruby window fonts. A window without a font of its own
  // shows the older shared font; a saved empty name is the system font and is
  // its own value. The suggestion window is drawn with the candidate window's
  // look: none of the suggest_window_* fields is written here, so a profile
  // keeps whatever older versions stored in them.
  // (Linux has dedicated font selectors, above; the hidden legacy widgets are
  // not initialized there.)
  {
    const std::string& legacy_font = config->candidate_ruby_font_name();
    SaveFontUnlessShown(
        candidateRubyFontComboBox,
        config->has_candidate_window_font_name()
            ? config->candidate_window_font_name()
            : legacy_font,
        [config](const std::string& v) {
          config->set_candidate_window_font_name(v);
          // The historical shared field stays in step for older versions,
          // with the candidate font as its value.
          if (!v.empty()) {
            config->set_candidate_ruby_font_name(v);
          } else {
            config->clear_candidate_ruby_font_name();
          }
        });
    SaveFontUnlessShown(
        FindComboBox(this, "rubyWindowFontNameComboBox"),
        config->has_ruby_window_font_name() ? config->ruby_window_font_name()
                                            : config->candidate_ruby_font_name(),
        [config](const std::string& v) {
          config->set_ruby_window_font_name(v);
        });
  }

  if (const QCheckBox* check =
          findChild<QCheckBox*>("conversionStatusEnabledCheckBox")) {
    if (check->isChecked() != config->show_conversion_status_indicator()) {
      config->set_show_conversion_status_indicator(check->isChecked());
    }
  }
  // The indicator style as stored. It is only read here: the message is
  // created in |config| (by status()) when a field really changes, so an
  // absent style stays absent.
  const config::Config::ConversionStatusIndicatorStyle stored_status =
      config->conversion_status_indicator_style();
  const auto status = [config]() {
    return config->mutable_conversion_status_indicator_style();
  };
  using Status = config::Config::ConversionStatusIndicatorStyle;
  SaveComboUnlessShown(
      FindComboBox(this, "conversionStatusShapeComboBox"),
      static_cast<int>(stored_status.shape()), [&](int v) {
        status()->set_shape(
            static_cast<config::Config::ConversionStatusIndicatorShape>(v));
      });
  SaveComboUnlessShown(
      FindComboBox(this, "conversionStatusLabelComboBox"),
      static_cast<int>(stored_status.label()), [&](int v) {
        status()->set_label(
            static_cast<config::Config::ConversionStatusIndicatorLabel>(v));
      });
  SaveComboUnlessShown(
      FindComboBox(this, "conversionStatusPlacementComboBox"),
      static_cast<int>(stored_status.placement()), [&](int v) {
        status()->set_placement(
            static_cast<config::Config::ConversionStatusIndicatorPlacement>(
                v));
      });
  SaveFontUnlessShown(
      FindComboBox(this, "conversionStatusFontComboBox"),
      stored_status.font_family(),
      [&](const std::string& v) { status()->set_font_family(v); });
  // Saving used to write all five colours, so their presence said nothing. The
  // renderer uses them only when use_custom_colors is set, and that follows
  // the colours: on while one differs from the default, off again when all are
  // back at the defaults or after Reset. While none of the five was changed,
  // the stored switch stays as it is: opening the dialog and pressing OK does
  // not turn the custom colours on or off.
  bool status_colors_changed = false;
  const auto save_status_color = [&](const char* name, uint32_t stored,
                                     void (Status::*set)(uint32_t)) {
    SaveColorUnlessShown(findChild<QPushButton*>(name), stored,
                         [&](uint32_t v) {
                           (status()->*set)(v);
                           status_colors_changed = true;
                         });
  };
  save_status_color("conversionStatusMozcColorButton", stored_status.mozc_color(),
                    &Status::set_mozc_color);
  save_status_color("conversionStatusPendingColorButton",
                    stored_status.zenz_pending_color(),
                    &Status::set_zenz_pending_color);
  save_status_color("conversionStatusZenzColorButton", stored_status.zenz_color(),
                    &Status::set_zenz_color);
  save_status_color("conversionStatusReadingColorButton",
                    stored_status.reading_color(), &Status::set_reading_color);
  save_status_color("conversionStatusTextColorButton", stored_status.text_color(),
                    &Status::set_text_color);
  if (status_colors_changed) {
    renderer::UpdateUseCustomColors(status());
  }
  SaveColorUnlessShown(
      findChild<QPushButton*>("conversionStatusBorderColorButton"),
      stored_status.border_color(),
      [&](uint32_t v) { status()->set_border_color(v); });
  const auto save_status_spin = [&](const char* name, int64_t stored,
                                    auto set) {
    SaveSpinUnlessClamped(FindSpinBox(this, name), stored,
                          [&](int v) { (status()->*set)(v); });
  };
  save_status_spin("conversionStatusWidthSpinBox", stored_status.width(),
                   &Status::set_width);
  save_status_spin("conversionStatusHeightSpinBox", stored_status.height(),
                   &Status::set_height);
  save_status_spin("conversionStatusFontSizeSpinBox", stored_status.font_size(),
                   &Status::set_font_size);
  save_status_spin("conversionStatusCornerSpinBox", stored_status.corner_radius(),
                   &Status::set_corner_radius);
  save_status_spin("conversionStatusBorderWidthSpinBox",
                   stored_status.border_width(), &Status::set_border_width);
  save_status_spin("conversionStatusOpacitySpinBox",
                   stored_status.opacity_percent(), &Status::set_opacity_percent);
  save_status_spin("conversionStatusShadowSizeSpinBox",
                   stored_status.shadow_size(), &Status::set_shadow_size);
  save_status_spin("conversionStatusShadowOpacitySpinBox",
                   stored_status.shadow_opacity_percent(),
                   &Status::set_shadow_opacity_percent);
  save_status_spin("conversionStatusShadowAngleSpinBox",
                   stored_status.shadow_angle_degrees(),
                   &Status::set_shadow_angle_degrees);
  save_status_spin("conversionStatusShadowDistanceSpinBox",
                   stored_status.shadow_distance(), &Status::set_shadow_distance);
  save_status_spin("conversionStatusOffsetXSpinBox", stored_status.offset_x(),
                   &Status::set_offset_x);
  save_status_spin("conversionStatusOffsetYSpinBox", stored_status.offset_y(),
                   &Status::set_offset_y);
  save_status_spin("conversionStatusGapSpinBox", stored_status.gap(),
                   &Status::set_gap);

  {
    const int auto_theme =
        static_cast<int>(config::Config::RENDERER_WINDOW_COLOR_AUTO);
    const int candidate_theme = GetComboCurrentData(
        FindComboBox(this, "candidateWindowColorThemeComboBox"), auto_theme);
    const int ruby_theme = GetComboCurrentData(
        FindComboBox(this, "rubyWindowColorThemeComboBox"), auto_theme);
    SaveWindowThemes(candidate_theme, nullptr, &ruby_theme, config);
  }

  // An absent palette stays absent while its controls still show the stored
  // (default) colours.
  if (!CandidatePaletteMatchesProto(
          GetCandidatePaletteButtons(this, QStringLiteral("candidateWindow"),
                                     kLightCandidatePalette),
          config->candidate_window_custom_color_palette())) {
    SaveCandidatePaletteToProto(
        this, QStringLiteral("candidateWindow"),
        config->mutable_candidate_window_custom_color_palette());
  }
  if (!RubyPaletteMatchesProto(
          GetRubyPaletteButtons(this, QStringLiteral("rubyWindow"),
                                kLightRubyPalette),
          config->ruby_window_custom_color_palette())) {
    SaveRubyPaletteToProto(this, QStringLiteral("rubyWindow"),
                           config->mutable_ruby_window_custom_color_palette());
  }

  save_spin("candidateWindowSizePercentSpinBox",
            config->candidate_window_size_percent(),
            &config::Config::set_candidate_window_size_percent);
  save_spin("rubyWindowSizePercentSpinBox",
            config->ruby_window_size_percent(),
            &config::Config::set_ruby_window_size_percent);

  save_weight("candidateWindowFontWeightComboBox",
              config->candidate_window_font_weight(),
              &config::Config::set_candidate_window_font_weight);
  save_weight("rubyWindowFontWeightComboBox",
              config->ruby_window_font_weight(),
              &config::Config::set_ruby_window_font_weight);

  save_spin("candidateWindowCornerRadiusSpinBox",
            config->candidate_window_custom_corner_radius(),
            &config::Config::set_candidate_window_custom_corner_radius);
  save_spin("rubyWindowCornerRadiusSpinBox",
            config->ruby_window_custom_corner_radius(),
            &config::Config::set_ruby_window_custom_corner_radius);

  save_spin("candidateWindowOpacityPercentSpinBox",
            config->candidate_window_opacity_percent(),
            &config::Config::set_candidate_window_opacity_percent);
  save_spin("rubyWindowOpacityPercentSpinBox",
            config->ruby_window_opacity_percent(),
            &config::Config::set_ruby_window_opacity_percent);
  save_spin("rubyWindowHorizontalPaddingSpinBox",
            config->ruby_window_horizontal_padding(),
            &config::Config::set_ruby_window_horizontal_padding);
  save_spin("rubyWindowVerticalPaddingSpinBox",
            config->ruby_window_vertical_padding(),
            &config::Config::set_ruby_window_vertical_padding);
  save_spin("rubyWindowCompositionGapSpinBox",
            config->ruby_window_composition_gap(),
            &config::Config::set_ruby_window_composition_gap);
  SaveComboUnlessShown(
      FindComboBox(this, "rubyWindowPlacementModeComboBox"),
      static_cast<int>(config->ruby_window_placement_mode()), [config](int v) {
        config->set_ruby_window_placement_mode(
            static_cast<config::Config::RubyWindowPlacementMode>(v));
      });
  save_spin("rubyWindowFixedXPercentSpinBox",
            config->ruby_window_fixed_x_percent(),
            &config::Config::set_ruby_window_fixed_x_percent);
  save_spin("rubyWindowFixedYPercentSpinBox",
            config->ruby_window_fixed_y_percent(),
            &config::Config::set_ruby_window_fixed_y_percent);
  save_spin("rubyWindowFixedOffsetXSpinBox",
            config->ruby_window_fixed_offset_x(),
            &config::Config::set_ruby_window_fixed_offset_x);
  save_spin("rubyWindowFixedOffsetYSpinBox",
            config->ruby_window_fixed_offset_y(),
            &config::Config::set_ruby_window_fixed_offset_y);
  save_spin("rubyWindowFixedWrapWidthPercentSpinBox",
            config->ruby_window_fixed_wrap_width_percent(),
            &config::Config::set_ruby_window_fixed_wrap_width_percent);

  save_spin("candidateWindowShadowSizeSpinBox",
            config->candidate_window_shadow_size(),
            &config::Config::set_candidate_window_shadow_size);
  save_spin("candidateWindowShadowOpacityPercentSpinBox",
            config->candidate_window_shadow_opacity_percent(),
            &config::Config::set_candidate_window_shadow_opacity_percent);
  save_spin("candidateWindowShadowAngleDegreesSpinBox",
            config->candidate_window_shadow_angle_degrees() % 360u,
            &config::Config::set_candidate_window_shadow_angle_degrees);
  save_spin("candidateWindowShadowDistanceSpinBox",
            config->candidate_window_shadow_distance(),
            &config::Config::set_candidate_window_shadow_distance);
  save_spin("rubyWindowShadowSizeSpinBox", config->ruby_window_shadow_size(),
            &config::Config::set_ruby_window_shadow_size);
  save_spin("rubyWindowShadowOpacityPercentSpinBox",
            config->ruby_window_shadow_opacity_percent(),
            &config::Config::set_ruby_window_shadow_opacity_percent);
  save_spin("rubyWindowShadowAngleDegreesSpinBox",
            config->ruby_window_shadow_angle_degrees() % 360u,
            &config::Config::set_ruby_window_shadow_angle_degrees);
  save_spin("rubyWindowShadowDistanceSpinBox",
            config->ruby_window_shadow_distance(),
            &config::Config::set_ruby_window_shadow_distance);
}

void ConfigDialog::ResetRendererAppearanceControls() {
  SetComboCurrentData(FindComboBox(this, "candidateWindowColorThemeComboBox"),
                      static_cast<int>(
                          config::Config::RENDERER_WINDOW_COLOR_AUTO));
  SetComboCurrentData(FindComboBox(this, "suggestWindowColorThemeComboBox"),
                      static_cast<int>(
                          config::Config::RENDERER_WINDOW_COLOR_AUTO));
  SetComboCurrentData(FindComboBox(this, "rubyWindowColorThemeComboBox"),
                      static_cast<int>(
                          config::Config::RENDERER_WINDOW_COLOR_AUTO));

  SetCandidatePaletteButtons(this, QStringLiteral("candidateWindow"),
                             kLightCandidatePalette);
  SetCandidatePaletteButtons(this, QStringLiteral("suggestWindow"),
                             kLightCandidatePalette);
  SetRubyPaletteButtons(this, QStringLiteral("rubyWindow"), kLightRubyPalette);

  if (QSpinBox* spin = FindSpinBox(this, "candidateWindowSizePercentSpinBox")) {
    spin->setValue(100);
  }
  if (QSpinBox* spin = FindSpinBox(this, "suggestWindowSizePercentSpinBox")) {
    spin->setValue(100);
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowSizePercentSpinBox")) {
    spin->setValue(100);
  }

  SetComboCurrentData(FindComboBox(this, "candidateWindowFontWeightComboBox"),
                      kDefaultRendererFontWeight);
  SetComboCurrentData(FindComboBox(this, "suggestWindowFontWeightComboBox"),
                      kDefaultRendererFontWeight);
  SetComboCurrentData(FindComboBox(this, "rubyWindowFontWeightComboBox"),
                      kDefaultRendererFontWeight);

  if (QSpinBox* spin = FindSpinBox(this, "candidateWindowCornerRadiusSpinBox")) {
    spin->setValue(renderer::kDefaultCandidateCornerRadius);
  }
  if (QSpinBox* spin = FindSpinBox(this, "suggestWindowCornerRadiusSpinBox")) {
    spin->setValue(renderer::kDefaultCandidateCornerRadius);
  }
  if (QComboBox* combo = FindComboBox(this, "oshirukoThemeSeedComboBox")) {
    SetComboCurrentData(combo,
                        static_cast<int>(config::Config::OSHIRUKO_SEED_GREEN));
  }
  if (QComboBox* combo = FindComboBox(this, "oshirukoWindowSizeComboBox")) {
    SetComboCurrentData(
        combo, static_cast<int>(config::Config::OSHIRUKO_WINDOW_SIZE_MEDIUM));
  }
  if (QCheckBox* check = findChild<QCheckBox*>("oshirukoShowUsagePanelCheckBox")) {
    check->setChecked(true);
  }
  if (QCheckBox* check = findChild<QCheckBox*>("oshirukoShowAiLabelCheckBox")) {
    check->setChecked(true);
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowCornerRadiusSpinBox")) {
    spin->setValue(9);
  }

  if (QSpinBox* spin = FindSpinBox(this, "candidateWindowOpacityPercentSpinBox")) {
    spin->setValue(100);
  }
  if (QSpinBox* spin = FindSpinBox(this, "suggestWindowOpacityPercentSpinBox")) {
    spin->setValue(100);
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowOpacityPercentSpinBox")) {
    spin->setValue(90);
  }
  if (QSpinBox* spin =
          FindSpinBox(this, "rubyWindowHorizontalPaddingSpinBox")) {
    spin->setValue(14);
  }
  if (QSpinBox* spin =
          FindSpinBox(this, "rubyWindowVerticalPaddingSpinBox")) {
    spin->setValue(6);
  }
  if (QSpinBox* spin = FindSpinBox(this, "rubyWindowCompositionGapSpinBox")) {
    spin->setValue(4);
  }
  SetComboCurrentData(FindComboBox(this, "rubyWindowPlacementModeComboBox"),
                      static_cast<int>(config::Config::RUBY_WINDOW_FOLLOW_PREEDIT));
  const struct { const char* name; int value; } ruby_placement_defaults[] = {
      {"rubyWindowFixedXPercentSpinBox", 50},
      {"rubyWindowFixedYPercentSpinBox", 50},
      {"rubyWindowFixedOffsetXSpinBox", 0},
      {"rubyWindowFixedOffsetYSpinBox", 0},
      {"rubyWindowFixedWrapWidthPercentSpinBox", 90},
  };
  for (const auto& field : ruby_placement_defaults) {
    if (QSpinBox* spin = FindSpinBox(this, field.name)) {
      spin->setValue(field.value);
    }
  }

  // The shadows take the defaults of the Config fields, which is what a
  // profile without these fields shows.
  const config::Config& defaults = config::Config::default_instance();
  struct ShadowDefault {
    const char* size_name;
    const char* opacity_name;
    const char* angle_name;
    const char* distance_name;
    uint32_t size;
    uint32_t opacity;
    uint32_t angle;
    uint32_t distance;
  };
  const ShadowDefault shadow_defaults[] = {
      {"candidateWindowShadowSizeSpinBox",
       "candidateWindowShadowOpacityPercentSpinBox",
       "candidateWindowShadowAngleDegreesSpinBox",
       "candidateWindowShadowDistanceSpinBox",
       defaults.candidate_window_shadow_size(),
       defaults.candidate_window_shadow_opacity_percent(),
       defaults.candidate_window_shadow_angle_degrees(),
       defaults.candidate_window_shadow_distance()},
      {"suggestWindowShadowSizeSpinBox",
       "suggestWindowShadowOpacityPercentSpinBox",
       "suggestWindowShadowAngleDegreesSpinBox",
       "suggestWindowShadowDistanceSpinBox",
       defaults.suggest_window_shadow_size(),
       defaults.suggest_window_shadow_opacity_percent(),
       defaults.suggest_window_shadow_angle_degrees(),
       defaults.suggest_window_shadow_distance()},
      {"rubyWindowShadowSizeSpinBox", "rubyWindowShadowOpacityPercentSpinBox",
       "rubyWindowShadowAngleDegreesSpinBox", "rubyWindowShadowDistanceSpinBox",
       defaults.ruby_window_shadow_size(),
       defaults.ruby_window_shadow_opacity_percent(),
       defaults.ruby_window_shadow_angle_degrees(),
       defaults.ruby_window_shadow_distance()},
  };
  for (const ShadowDefault& shadow_default : shadow_defaults) {
    if (QSpinBox* spin = FindSpinBox(this, shadow_default.size_name)) {
      spin->setValue(static_cast<int>(shadow_default.size));
    }
    if (QSpinBox* spin = FindSpinBox(this, shadow_default.opacity_name)) {
      spin->setValue(static_cast<int>(shadow_default.opacity));
    }
    if (QSpinBox* spin = FindSpinBox(this, shadow_default.angle_name)) {
      spin->setValue(static_cast<int>(shadow_default.angle % 360u));
    }
    if (QSpinBox* spin = FindSpinBox(this, shadow_default.distance_name)) {
      spin->setValue(static_cast<int>(shadow_default.distance));
    }
  }

  SetComboBoxCurrentFontNameOrAdd(candidateRubyFontComboBox, QString());
  SetComboBoxCurrentFontNameOrAdd(
      FindComboBox(this, "suggestWindowFontNameComboBox"), QString());
  SetComboBoxCurrentFontNameOrAdd(
      FindComboBox(this, "rubyWindowFontNameComboBox"), QString());
#if !defined(_WIN32) && !defined(__APPLE__)
  // Linux uses dedicated font selectors, not the legacy desktop widgets.
  SetComboBoxCurrentFontNameOrAdd(
      FindComboBox(this, "linuxCandidateWindowFontComboBox"), QString());
  SetComboBoxCurrentFontNameOrAdd(
      FindComboBox(this, "linuxSuggestWindowFontComboBox"), QString());
  SetComboCurrentData(
      FindComboBox(this, "linuxCandidateWindowFontWeightComboBox"),
      kDefaultRendererFontWeight);
  SetComboCurrentData(
      FindComboBox(this, "linuxSuggestWindowFontWeightComboBox"),
      kDefaultRendererFontWeight);
#endif  // !defined(_WIN32) && !defined(__APPLE__)
  if (useDarkModeCandidateWindow != nullptr) {
    useDarkModeCandidateWindow->setChecked(false);
  }

  UpdateRendererAppearanceControls();
  EnableApplyButton();
}

void ConfigDialog::SelectRendererShadowDirectionPreset() {
  QPushButton* button = qobject_cast<QPushButton*>(sender());
  if (button == nullptr) {
    return;
  }

  const QByteArray angle_spin_name =
      button->property("angleSpinBox").toString().toLatin1();
  const QByteArray distance_spin_name =
      button->property("distanceSpinBox").toString().toLatin1();
  QSpinBox* angle_spin = FindSpinBox(this, angle_spin_name.constData());
  QSpinBox* distance_spin =
      FindSpinBox(this, distance_spin_name.constData());
  if (angle_spin == nullptr || distance_spin == nullptr) {
    return;
  }

  const bool center = button->property("center").toBool();
  if (center) {
    distance_spin->setValue(0);
  } else {
    angle_spin->setValue(button->property("angle").toInt());
    if (distance_spin->value() == 0) {
      distance_spin->setValue(button->property("defaultDistance").toInt());
    }
  }
  UpdateRendererAppearanceControls();
  EnableApplyButton();
}

void ConfigDialog::SelectRendererAppearanceColor() {
  QPushButton *button = qobject_cast<QPushButton *>(sender());
  if (button == nullptr) {
    return;
  }
  const uint32_t current_rgb = GetColorButtonRgb(button, 0x000000);
  const QColor selected_color = QColorDialog::getColor(
      RgbHexToQColor(current_rgb), this, tr("Choose window color"));
  if (!selected_color.isValid()) {
    return;
  }
  SetColorButton(button, QColorToRgbHex(selected_color));
  UpdateConversionStatusPreview();
  if (QWidget* preview = findChild<QWidget*>("modeIndicatorLivePreview")) {
    preview->repaint();
  }
  EnableApplyButton();
}

void ConfigDialog::LoadRendererLightAppearance() {
  QPushButton* button = qobject_cast<QPushButton*>(sender());
  if (button == nullptr) {
    return;
  }
  const QString target = button->property("target").toString();
  if (target == QStringLiteral("rubyWindow")) {
    SetRubyPaletteButtons(this, target, kLightRubyPalette);
  } else {
    SetCandidatePaletteButtons(this, target, kLightCandidatePalette);
  }
  EnableApplyButton();
}

void ConfigDialog::LoadRendererDarkAppearance() {
  QPushButton* button = qobject_cast<QPushButton*>(sender());
  if (button == nullptr) {
    return;
  }
  const QString target = button->property("target").toString();
  if (target == QStringLiteral("rubyWindow")) {
    SetRubyPaletteButtons(this, target, kDarkRubyPalette);
  } else {
    SetCandidatePaletteButtons(this, target, kDarkCandidatePalette);
  }
  EnableApplyButton();
}

void ConfigDialog::LoadRendererCandidateAppearance() {
  QPushButton* button = qobject_cast<QPushButton*>(sender());
  if (button == nullptr) {
    return;
  }
  const QString target = button->property("target").toString();
  const CandidateWindowPaletteDefaults candidate_palette =
      GetCandidatePaletteButtons(this, QStringLiteral("candidateWindow"),
                                 kLightCandidatePalette);
  if (target == QStringLiteral("rubyWindow")) {
    SetRubyPaletteButtons(
        this, target,
        {candidate_palette.background_color, candidate_palette.text_color,
         candidate_palette.border_color});
  } else {
    SetCandidatePaletteButtons(this, target, candidate_palette);
  }
  EnableApplyButton();
}

void ConfigDialog::UpdateRendererAppearanceControls() {
#ifdef _WIN32
  if (QWidget* custom_box =
          findChild<QWidget*>(QStringLiteral("modeIndicatorCustomGroupBox"))) {
    const int custom_theme =
        static_cast<int>(
            config::Config::WINDOWS_MODE_INDICATOR_THEME_CUSTOM);
    custom_box->setEnabled(
        useModeIndicator->isChecked() &&
        GetComboCurrentData(modeIndicatorThemeComboBox, custom_theme) ==
            custom_theme);
  }
#endif  // _WIN32

  auto enable_candidate_palette = [&](const QString& prefix, bool enabled) {
    if (QWidget* box = findChild<QWidget*>(prefix + QStringLiteral("PaletteGroupBox"))) {
      box->setEnabled(enabled);
    }
  };
  const int custom_color =
      static_cast<int>(config::Config::RENDERER_WINDOW_COLOR_CUSTOM);
  enable_candidate_palette(
      QStringLiteral("candidateWindow"),
      GetComboCurrentData(FindComboBox(this, "candidateWindowColorThemeComboBox"),
                          custom_color) == custom_color);
  enable_candidate_palette(
      QStringLiteral("suggestWindow"),
      GetComboCurrentData(FindComboBox(this, "suggestWindowColorThemeComboBox"),
                          custom_color) == custom_color);
  enable_candidate_palette(
      QStringLiteral("rubyWindow"),
      GetComboCurrentData(FindComboBox(this, "rubyWindowColorThemeComboBox"),
                          custom_color) == custom_color);

  auto update_shadow_angle_enabled = [&](const char* distance_name,
                                         const char* angle_name) {
    QSpinBox* distance_spin = FindSpinBox(this, distance_name);
    QSpinBox* angle_spin = FindSpinBox(this, angle_name);
    if (distance_spin == nullptr || angle_spin == nullptr) {
      return;
    }
    angle_spin->setEnabled(distance_spin->value() > 0);
  };
  update_shadow_angle_enabled("candidateWindowShadowDistanceSpinBox",
                              "candidateWindowShadowAngleDegreesSpinBox");
  update_shadow_angle_enabled("suggestWindowShadowDistanceSpinBox",
                              "suggestWindowShadowAngleDegreesSpinBox");
  update_shadow_angle_enabled("rubyWindowShadowDistanceSpinBox",
                              "rubyWindowShadowAngleDegreesSpinBox");
  // The base colour does not apply to the custom theme: its palette decides.
  const bool candidate_custom =
      GetComboCurrentData(FindComboBox(this, "candidateWindowColorThemeComboBox"),
                          custom_color) == custom_color;
  if (QComboBox* seed = FindComboBox(this, "oshirukoThemeSeedComboBox")) {
    seed->setEnabled(!candidate_custom);
  }
  if (QWidget* note = findChild<QWidget*>("oshirukoCustomThemeNote")) {
    note->setVisible(candidate_custom);
  }
  RefreshOshirukoPreviews();
  // QWidget has Q_OBJECT; the settings-only preview subclass does not.
  // Look up previews by their stable object names and schedule a repaint.
  constexpr const char* kPreviewNames[] = {
      "candidateWindowAppearancePreview",
      "suggestWindowAppearancePreview",
      "rubyWindowAppearancePreview"};
  for (const char* name : kPreviewNames) {
    if (QWidget* preview = findChild<QWidget*>(QString::fromLatin1(name))) {
      preview->update();
    }
  }
}

void ConfigDialog::SelectPreeditColor() {
  QPushButton *button = qobject_cast<QPushButton *>(sender());
  if (button == nullptr) {
    return;
  }

  const uint32_t current_rgb = GetColorButtonRgb(button, 0x000000);
  const QColor selected_color =
      QColorDialog::getColor(RgbHexToQColor(current_rgb), this,
                            UiText("Choose a Color for Composing Text", "未確定文字の色を選択"));

  if (!selected_color.isValid()) {
    return;
  }

  SetColorButton(button, QColorToRgbHex(selected_color));
  EnableApplyButton();
}

void ConfigDialog::clicked(QAbstractButton *button) {
  switch (configDialogButtonBox->buttonRole(button)) {
    case QDialogButtonBox::AcceptRole:
      if (Update()) {
        QWidget::close();
      }
      break;
    case QDialogButtonBox::ApplyRole:
      Update();
      break;
    case QDialogButtonBox::RejectRole:
      QWidget::close();
      break;
    default:
      break;
  }
}

void ConfigDialog::ClearUserHistory() {
  if (QMessageBox::Ok !=
      QMessageBox::question(
          this, windowTitle(),
          tr("This clears what the converter has learned from your "
             "conversions, including what it learned from accepted Zenz "
             "results. Input history and Zenz learning data are kept. To "
             "remove input history, use Suggest → Clear all history. To "
             "manage Zenz learning data, use Advanced → Zenz learning. Do "
             "you want to continue?") +
              QStringLiteral("\n\n") +
              tr("Words learned in English mode are cleared too."),
          QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel)) {
    return;
  }

  if (!client_->CheckVersionOrRestartServer() || !client_->ClearUserHistory()) {
    QMessageBox::critical(this, windowTitle(),
                          tr("The %1 converter is not running. Nothing was "
                             "cleared.")
                              .arg(GuiUtil::ProductName()));
  }
}

void ConfigDialog::ClearUserPrediction() {
  if (QMessageBox::Ok !=
      QMessageBox::question(
          this, windowTitle(), tr("Do you want to clear all history data?"),
          QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel)) {
    return;
  }

  if (!client_->CheckVersionOrRestartServer() ||
      !client_->ClearUserPrediction()) {
    QMessageBox::critical(
        this, windowTitle(),
        tr("The %1 converter is not running. Nothing was cleared.")
            .arg(GuiUtil::ProductName()));
  }
}

void ConfigDialog::ClearUnusedUserPrediction() {
  if (QMessageBox::Ok !=
      QMessageBox::question(
          this, windowTitle(), tr("Do you want to clear unused history data?"),
          QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel)) {
    return;
  }

  if (!client_->CheckVersionOrRestartServer() ||
      !client_->ClearUnusedUserPrediction()) {
    QMessageBox::critical(
        this, windowTitle(),
        tr("The %1 converter is not running. Nothing was cleared.")
            .arg(GuiUtil::ProductName()));
  }
}

void ConfigDialog::EditZenzFeedback() {
  // The dialog shows the auto-block and reading-length rules: those on the
  // page now, also before Apply, not those loaded when the settings opened.
  config::Config current;
  ConvertToProto(&current);
  ShowZenzFeedbackManagementDialog(this, current);
}

void ConfigDialog::EditUserDictionary() {
  if (!client_->LaunchTool("dictionary_tool", "")) {
    LOG(ERROR) << "Failed to launch dictionary_tool";
    QMessageBox::warning(this, windowTitle(),
                         tr("Could not open the user dictionary tool."));
  }
}

void ConfigDialog::InspectDictionaryCosts() {
#if defined(_WIN32) || (defined(__APPLE__) && TARGET_OS_OSX)
  // Launch only. No config mutation, server start, or dictionary write.
  // QueryRunningMozkey() runs in the tool only after explicit user search.
  if (!client_->LaunchTool("dictionary_cost_inspector", "")) {
    QMessageBox::warning(
        this, windowTitle(),
        tr("Could not open the dictionary cost inspector."));
  }
#endif
}

void ConfigDialog::EditKeymap() {
  std::string current_keymap_table = "";
  const QString keymap_name = keymapSettingComboBox->currentText();
  const std::map<QString, config::Config::SessionKeymap>::const_iterator itr =
      keymapname_sessionkeymap_map_.find(keymap_name);
  if (itr != keymapname_sessionkeymap_map_.end()) {
    // Load from predefined mapping file.
    const char *keymap_file =
        keymap::KeyMapManager::GetKeyMapFileName(itr->second);
    std::unique_ptr<std::istream> ifs(
        ConfigFileStream::LegacyOpen(keymap_file));
    CHECK(ifs.get() != nullptr);  // should never happen
    std::stringstream buffer;
    buffer << ifs->rdbuf();
    current_keymap_table = buffer.str();
  } else {
    current_keymap_table = custom_keymap_table_;
  }
  std::string output;
  if (gui::KeyMapEditorDialog::Show(this, current_keymap_table, &output)) {
    custom_keymap_table_ = output;
    // set keymapSettingComboBox to "Custom keymap"
    keymapSettingComboBox->setCurrentIndex(0);
    EnableApplyButton();
  }
}

namespace {
using EnglishEntry = config::Config::EnglishInputException;
using EnglishRules = composer::EnglishInputExceptions;

// The settings table is hosted by its own QDialog, outside the parent
// ConfigDialog's event filter.  Leave wheel input to the table's scroll area
// instead of silently switching AUTO_ASCII / CANDIDATE_ONLY.
class EnglishBehaviorComboBox final : public QComboBox {
 public:
  using QComboBox::QComboBox;

 protected:
  void wheelEvent(QWheelEvent* event) override { event->ignore(); }
};

// Qt::UserRole is the currently managed ID (empty for a custom row).  Keep
// the original system specification separately so that reverting an edit
// within this dialog can restore the system-managed state without ever
// adopting an unrelated custom/imported row automatically.
constexpr int kEnglishOriginalPresetRole = Qt::UserRole + 1;

bool SameEnglishRuleContent(const EnglishEntry& a, const EnglishEntry& b) {
  return a.input() == b.input() && a.preferred() == b.preferred() &&
         a.behavior() == b.behavior() && a.enabled() == b.enabled();
}

// A scroll area for wrapped text: as tall as its text at its width when the
// window has room, and scrolled when it does not, so the text never runs into
// what is below it (a wrapped label alone is squeezed then).
class WrappedTextScrollArea : public QScrollArea {
 public:
  using QScrollArea::QScrollArea;

  QSize sizeHint() const override {
    const int text_height =
        widget() != nullptr
            ? widget()->heightForWidth(std::max(1, viewport()->width()))
            : 0;
    return QSize(QScrollArea::sizeHint().width(),
                 std::max(text_height, 0) + 2 * frameWidth());
  }
  QSize minimumSizeHint() const override {
    return QSize(QScrollArea::minimumSizeHint().width(),
                 fontMetrics().lineSpacing() * 3 + 2 * frameWidth());
  }

 protected:
  void resizeEvent(QResizeEvent* event) override {
    QScrollArea::resizeEvent(event);
    if (event->oldSize().width() != event->size().width()) {
      updateGeometry();  // The text height depends on the width.
    }
  }
};

void ShowEnglishExceptionsInfo(QWidget* parent) {
  QDialog info(parent);
  info.setWindowTitle(UiText("About the English Spelling Dictionary", "英字表記辞書について"));
  auto* layout = new QVBoxLayout(&info);
  // The explanation scrolls on its own when the window is too short for it.
  auto* text = new QWidget;
  auto* text_layout = new QVBoxLayout(text);
  // A little room under the last line, so it does not touch the prompt.
  text_layout->setContentsMargins(0, 0, 0, 6);
  auto* guidance = new QLabel(UiText(
      "The Oshiruko English spelling dictionary links certain key sequences "
      "typed in romaji to an English spelling you choose.\n\n"
      "It does not tell English from Japanese romaji by itself. Entries can "
      "clash with names, everyday Japanese or your own romaji table.\n\n"
      "Automatic puts your spelling first; Candidate only offers it as a "
      "candidate. For short abbreviations and words that can be the start of "
      "Japanese input, Candidate only is the safer choice.\n\n"
      "If updating the suggested words is off, new versions neither add nor "
      "remove suggested words, and suggested words you edited or deleted are "
      "not brought back.\n\n"
      "More entries are not always better. Entries that clash with Japanese "
      "romaji or your own input rules can cause wrong conversions. Add mostly "
      "words from the fields you write about.\n\n"
      "TSV files are UTF-8 with four columns: input, preferred, mode, "
      "enabled. JSON files need schema_version=1 and a rules array. Imported "
      "rules are all treated as your own (Custom).",
      "Oshiruko の英字表記辞書は、ローマ字入力中の特定の打鍵列を、"
      "ユーザーが指定した英字表記に結びつける機能です。\n\n"
      "英語と日本語のローマ字入力を完全に自動判別する機能ではありません。"
      "人名、一般的な日本語、独自のローマ字テーブルとの衝突もあり得ます。\n\n"
      "［自動英字化］は指定表記を優先し、［候補のみ］は候補として提示します。"
      "短い略語や日本語の途中入力になり得る単語では［候補のみ］が無難です。\n\n"
      "推奨語彙の自動更新をオフにすると、バージョン更新時に管理語彙は"
      "自動で増減しません。編集・削除したシステム語彙も勝手に元へ戻しません。\n\n"
      "英語表記は多く登録すればよいわけではありません。"
      "日本語のローマ字入力や独自の入力ルールと衝突すると、誤変換が増える"
      "可能性があります。普段よく使う分野の単語を中心に登録してください。\n\n"
      "TSV は UTF-8、4列の input / preferred / mode / enabled。"
      "JSON は schema_version=1 と rules 配列を指定します。"
      "インポートした規則はすべてカスタム語として管理します。"), &info);
  guidance->setWordWrap(true);
  guidance->setTextInteractionFlags(Qt::TextSelectableByMouse);
  text_layout->addWidget(guidance);
  auto* ai_intro = new QLabel(UiText(
      "To add many English spellings from your own field at once, you can "
      "have an AI assistant write the dictionary file. Copy the prompt "
      "below, change the field, and check the rules it writes before you "
      "import them.",
      "自分がよく使う分野の英語表記をまとめて登録したい場合は、"
      "AI に辞書ファイルを作らせることもできます。"
      "次のプロンプトをコピーして対象分野を変更し、生成された規則を"
      "確認してからインポートしてください。"), &info);
  ai_intro->setWordWrap(true);
  text_layout->addWidget(ai_intro);
  auto* text_area = new WrappedTextScrollArea(&info);
  text_area->setFrameShape(QFrame::NoFrame);
  text_area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  text_area->setWidgetResizable(true);
  text_area->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
  text_area->setWidget(text);
  layout->addWidget(text_area);
  auto* prompt = new QPlainTextEdit(&info);
  prompt->setReadOnly(true);
  prompt->setPlainText(UiText(R"MOZKEYAI(
Write a TSV file that can be imported into the Oshiruko English spelling dictionary.
The input method cannot tell Japanese romaji from English spelling by itself.
Words that are short abbreviations or that can be the start of Japanese input must use candidate.
UTF-8 TSV. The first line has these four columns, separated by real tabs:
input	preferred	mode	enabled
- input: lowercase ASCII letters a-z, 2 to 64 characters. No duplicates.
- preferred: printable ASCII without spaces, 1 to 128 characters.
- mode: auto or candidate. If unsure, candidate.
- enabled: true or false.
- Check the correct spelling of every input and word. Do not make anything up.
- Output only the TSV, with no Markdown code block and no explanation.
- At most 4096 rows.
Examples (separate lines):
github	GitHub	auto	true
ios	iOS	candidate	true
Field: [replace with the field you write about, e.g. medicine, statistics, software development]
Only the words that are needed, about 30 to 100. Do not add words just to reach a number.
Leave out words that clash strongly with Japanese romaji, and use candidate for words you are unsure about.
)MOZKEYAI",
                              R"MOZKEYAI(
Oshiruko の英字表記辞書にインポートできる TSV ファイルを作成してください。
日本語のローマ字入力と英語表記の完全な自動判定はできません。
短い略語・日本語入力の途中と衝突する語は必ず candidate としてください。
UTF-8 TSV、先頭行は次の4列を実際のタブで区切ってください。
input	preferred	mode	enabled
- input: 小文字 ASCII 英字 a-z、2～64文字。重複禁止。
- preferred: 空白を含まない印字可能 ASCII、1～128文字。
- mode: auto または candidate。迷えば candidate。
- enabled: true または false。
- 入力と表記は正式な綴りを確認し、捏造しない。
- Markdown のコードブロックや説明は付けず TSV のみを出力。
- 4096件以下。
例（別々の行です）:
github	GitHub	auto	true
ios	iOS	candidate	true
対象分野: 【普段よく使う分野に書き換える。例：医学、統計、ソフトウェア開発】
必要な語だけを30～100語程度。数合わせで増やさない。
日本語のローマ字入力との衝突が大きい語は登録せず、迷う語は candidate にする。
)MOZKEYAI"));
  // Convert the human-readable escape sequences in the example into tabs.
  prompt->setPlainText(prompt->toPlainText().replace(
      QStringLiteral("\\t"), QStringLiteral("\t")));
  // The prompt takes the room the explanation leaves.
  layout->addWidget(prompt, 1);
  auto* controls = new QDialogButtonBox(QDialogButtonBox::Close, &info);
  auto* copy_prompt = controls->addButton(
      UiText("Copy Prompt for an AI Assistant", "AI用プロンプトをコピー"), QDialogButtonBox::ActionRole);
  QObject::connect(copy_prompt, &QPushButton::clicked, &info,
                   [prompt]() {
    if (auto* clipboard = QGuiApplication::clipboard()) {
      clipboard->setText(prompt->toPlainText());
    }
  });
  QObject::connect(controls, &QDialogButtonBox::rejected,
                   &info, &QDialog::reject);
  layout->addWidget(controls);
  // Open tall enough for all of the explanation and a few lines of the
  // prompt, within the screen.
  constexpr int kWidth = 780;
  const QMargins margins = layout->contentsMargins();
  const int spacing = std::max(layout->spacing(), 6);
  const int prompt_height = prompt->fontMetrics().lineSpacing() * 6 +
                            2 * prompt->frameWidth() + 8;
  int height = margins.top() + margins.bottom() +
               text->heightForWidth(kWidth - margins.left() - margins.right()) +
               prompt_height + controls->sizeHint().height() + spacing * 2;
  height = std::max(height, 610);
  if (const QScreen* screen = parent != nullptr
                                  ? parent->screen()
                                  : QGuiApplication::primaryScreen()) {
    height = std::min(height, screen->availableGeometry().height() * 9 / 10);
  }
  info.resize(kWidth, height);
  info.exec();
}

// Conservative, editable presets for new profiles and explicit import into
// existing profiles. Avoid common romaji syllables and sentence-like strings.

QString EnglishRuleOriginText(bool from_suggested_words) {
  return from_suggested_words ? UiText("Suggested", "システム")
                              : UiText("Custom", "カスタム");
}

void UpdateEnglishRowManagement(QTableWidget* table, int row) {
  if (row < 0 || row >= table->rowCount()) return;
  auto* input = table->item(row, 0);
  auto* origin = table->item(row, 4);
  if (!input || !origin) return;
  const QVariantMap original =
      input->data(kEnglishOriginalPresetRole).toMap();
  const QString original_id = original.value(QStringLiteral("id")).toString();
  if (original_id.isEmpty()) return;  // Never adopt ordinary custom rows.
  const auto* preferred = table->item(row, 1);
  const auto* enabled = table->item(row, 3);
  const auto* mode = qobject_cast<QComboBox*>(table->cellWidget(row, 2));
  if (!preferred || !enabled || !mode) return;

  // A user may edit a field and then undo it, even after a table sort.
  const bool matches_original =
      input->text() == original.value(QStringLiteral("input")).toString() &&
      preferred->text() == original.value(QStringLiteral("preferred")).toString() &&
      mode->currentIndex() == original.value(QStringLiteral("mode")).toInt() &&
      (enabled->checkState() == Qt::Checked) ==
          original.value(QStringLiteral("enabled")).toBool();
  bool matches_catalog = false;
  for (const auto& preset :
       config::ConfigHandler::RecommendedEnglishInputExceptions()) {
    if (preset.system_preset_id() != original_id.toStdString()) continue;
    matches_catalog =
        input->text().toStdString() == preset.input() &&
        preferred->text().toStdString() == preset.preferred() &&
        (mode->currentIndex() == 1) ==
            (preset.behavior() == EnglishEntry::CANDIDATE_ONLY) &&
        (enabled->checkState() == Qt::Checked) == preset.enabled();
    break;
  }
  const bool managed = matches_original || matches_catalog;
  const QSignalBlocker blocker(table);
  input->setData(Qt::UserRole, managed ? original_id : QString());
  origin->setText(EnglishRuleOriginText(managed));
}

void InsertEnglishExceptionRow(QTableWidget* table, const EnglishEntry& rule,
                               int row) {
  table->insertRow(row);
  auto* input_item = new QTableWidgetItem(QString::fromStdString(rule.input()));
  input_item->setData(Qt::UserRole,
                      QString::fromStdString(rule.system_preset_id()));
  if (!rule.system_preset_id().empty()) {
    QVariantMap original;
    original.insert(QStringLiteral("id"),
                    QString::fromStdString(rule.system_preset_id()));
    original.insert(QStringLiteral("input"),
                    QString::fromStdString(rule.input()));
    original.insert(QStringLiteral("preferred"),
                    QString::fromStdString(rule.preferred()));
    original.insert(QStringLiteral("mode"),
                    rule.behavior() == EnglishEntry::CANDIDATE_ONLY ? 1 : 0);
    original.insert(QStringLiteral("enabled"), rule.enabled());
    input_item->setData(kEnglishOriginalPresetRole, original);
  }
  table->setItem(row, 0, input_item);
  table->setItem(row, 1,
                 new QTableWidgetItem(QString::fromStdString(rule.preferred())));
  auto* mode = new EnglishBehaviorComboBox(table);
  mode->addItem(UiText("Automatic", "自動英字化"));
  mode->addItem(UiText("Candidate only", "候補のみ"));
  mode->setCurrentIndex(rule.behavior() == EnglishEntry::CANDIDATE_ONLY ? 1 : 0);
  table->setCellWidget(row, 2, mode);
  QObject::connect(mode, QOverload<int>::of(&QComboBox::currentIndexChanged),
                   table, [table, mode](int) {
    for (int i = 0; i < table->rowCount(); ++i) {
      if (table->cellWidget(i, 2) == mode) {
        UpdateEnglishRowManagement(table, i);
        break;
      }
    }
  });
  auto* enabled = new QTableWidgetItem();
  enabled->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable |
                    Qt::ItemIsUserCheckable);
  enabled->setCheckState(rule.enabled() ? Qt::Checked : Qt::Unchecked);
  table->setItem(row, 3, enabled);
  auto* origin = new QTableWidgetItem(EnglishRuleOriginText(
      rule.has_system_preset_id() && !rule.system_preset_id().empty()));
  origin->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
  table->setItem(row, 4, origin);
}

void AddEnglishExceptionRow(QTableWidget* table, const EnglishEntry& rule) {
  InsertEnglishExceptionRow(table, rule, table->rowCount());
}

// Keep incomplete edits intact when sorting the view. Validation belongs to
// ReadEnglishExceptionRows, at import/export and dialog acceptance only.
struct EnglishTableRowState {
  QString input;
  QString preferred;
  int behavior = 0;
  bool enabled = true;
  QString system_preset_id;
  QVariantMap original_system_preset;
};

std::vector<EnglishTableRowState> CaptureEnglishTableRows(
    QTableWidget* table) {
  std::vector<EnglishTableRowState> rows;
  rows.reserve(table->rowCount());
  for (int row = 0; row < table->rowCount(); ++row) {
    const auto* input = table->item(row, 0);
    const auto* preferred = table->item(row, 1);
    const auto* enabled = table->item(row, 3);
    auto* mode = qobject_cast<QComboBox*>(table->cellWidget(row, 2));
    EnglishTableRowState state;
    if (input) {
      state.input = input->text();
      state.system_preset_id = input->data(Qt::UserRole).toString();
      state.original_system_preset =
          input->data(kEnglishOriginalPresetRole).toMap();
    }
    if (preferred) state.preferred = preferred->text();
    if (mode) state.behavior = mode->currentIndex();
    if (enabled) state.enabled = enabled->checkState() == Qt::Checked;
    rows.push_back(std::move(state));
  }
  return rows;
}

void RestoreEnglishTableRows(QTableWidget* table,
                             const std::vector<EnglishTableRowState>& rows) {
  QSignalBlocker blocker(table);
  table->setRowCount(0);
  for (const auto& state : rows) {
    EnglishEntry rule;
    rule.set_input(state.input.toStdString());
    rule.set_preferred(state.preferred.toStdString());
    rule.set_behavior(state.behavior == 1 ? EnglishEntry::CANDIDATE_ONLY
                                         : EnglishEntry::AUTO_ASCII);
    rule.set_enabled(state.enabled);
    if (!state.system_preset_id.isEmpty()) {
      rule.set_system_preset_id(state.system_preset_id.toStdString());
    }
    AddEnglishExceptionRow(table, rule);
    if (auto* input = table->item(table->rowCount() - 1, 0)) {
      input->setData(kEnglishOriginalPresetRole,
                     state.original_system_preset);
    }
  }
}

std::vector<int> SelectedVisibleEnglishRows(QTableWidget* table) {
  std::vector<int> rows;
  for (const QModelIndex& index : table->selectionModel()->selectedRows()) {
    if (!table->isRowHidden(index.row())) rows.push_back(index.row());
  }
  std::sort(rows.rbegin(), rows.rend());
  rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
  return rows;
}

bool ReadEnglishExceptionRows(QTableWidget* table,
                              std::vector<EnglishEntry>* out,
                              QString* error) {
  out->clear();
  std::map<std::string, int> seen;
  if (table->rowCount() > 4096) {
    *error = UiText("You can add up to 4,096 entries.", "登録数の上限は4096件です。");
    return false;
  }
  for (int row = 0; row < table->rowCount(); ++row) {
    const auto* input = table->item(row, 0);
    const auto* preferred = table->item(row, 1);
    const auto* enabled = table->item(row, 3);
    auto* mode = qobject_cast<QComboBox*>(table->cellWidget(row, 2));
    if (!input || !preferred || !enabled || !mode) {
      *error = UiText("Row %1 is incomplete.", "行%1の内容が不完全です。").arg(row + 1);
      return false;
    }
    EnglishEntry rule;
    rule.set_input(input->text().trimmed().toStdString());
    rule.set_preferred(preferred->text().trimmed().toStdString());
    rule.set_behavior(mode->currentIndex() == 1
                          ? EnglishEntry::CANDIDATE_ONLY
                          : EnglishEntry::AUTO_ASCII);
    rule.set_enabled(enabled->checkState() == Qt::Checked);
    const QString preset_id = input->data(Qt::UserRole).toString();
    if (!preset_id.isEmpty()) {
      rule.set_system_preset_id(preset_id.toStdString());
    }
    if (!EnglishRules::IsValidEntry(rule)) {
      *error = UiText(
          "Row %1 is not valid. Keys must be 2 to 64 lowercase letters a-z, and the spelling 1 to 128 ASCII characters without spaces.", "行%1が無効です。入力は小文字a-zの2～64文字、表記は空白を含まないASCIIの1～128文字です。")
                   .arg(row + 1);
      return false;
    }
    if (!seen.emplace(rule.input(), row).second) {
      *error = UiText("The keys “%1” are listed twice.", "入力「%1」が重複しています。")
                   .arg(QString::fromStdString(rule.input()));
      return false;
    }
    out->push_back(std::move(rule));
  }
  return true;
}

bool LoadEnglishExceptionFile(const QByteArray& bytes, bool json,
                              std::vector<EnglishEntry>* out,
                              QString* error) {
  out->clear();
  if (bytes.size() > 2 * 1024 * 1024) {
    *error = UiText("The file is larger than 2 MiB.", "ファイルが2MiBを超えています。");
    return false;
  }
  if (json) {
    QJsonParseError parse_error;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parse_error);
    if (parse_error.error != QJsonParseError::NoError || !doc.isObject()) {
      *error = UiText("The JSON is not valid.", "JSON形式に誤りがあります。");
      return false;
    }
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("schema_version")).toInt(-1) != 1 ||
        !root.value(QStringLiteral("rules")).isArray()) {
      *error = UiText("This JSON schema is not supported.", "未対応のJSONスキーマです。");
      return false;
    }
    const QJsonArray rules = root.value(QStringLiteral("rules")).toArray();
    for (const QJsonValue value : rules) {
      if (!value.isObject()) {
        *error = UiText("Every item in the JSON rules must be an object.", "JSONのrulesにはオブジェクトのみ指定できます。");
        return false;
      }
      const QJsonObject obj = value.toObject();
      if (!obj.value(QStringLiteral("input")).isString() ||
          !obj.value(QStringLiteral("preferred")).isString() ||
          !obj.value(QStringLiteral("mode")).isString() ||
          !obj.value(QStringLiteral("enabled")).isBool()) {
        *error = UiText("The JSON is missing a required field.", "JSONに必須項目がありません。");
        return false;
      }
      const QString mode = obj.value(QStringLiteral("mode")).toString();
      if (mode != QStringLiteral("auto") &&
          mode != QStringLiteral("candidate")) {
        *error = UiText("Unknown mode.", "不明な動作モードです。");
        return false;
      }
      EnglishEntry rule;
      rule.set_input(obj.value(QStringLiteral("input")).toString().toStdString());
      rule.set_preferred(obj.value(QStringLiteral("preferred")).toString().toStdString());
      rule.set_behavior(mode == QStringLiteral("candidate")
                            ? EnglishEntry::CANDIDATE_ONLY
                            : EnglishEntry::AUTO_ASCII);
      rule.set_enabled(obj.value(QStringLiteral("enabled")).toBool());
      out->push_back(std::move(rule));
    }
  } else {
    QString text = QString::fromUtf8(bytes);
    if (text.startsWith(QChar(0xfeff))) text.remove(0, 1);
    const QStringList lines = text.split(QChar('\n'));
    if (lines.isEmpty() || lines.first().trimmed() !=
          QStringLiteral("input\tpreferred\tmode\tenabled")) {
      *error = UiText("The first TSV line must be input / preferred / mode / enabled.", "TSVの先頭行は input / preferred / mode / enabled です。");
      return false;
    }
    for (int i = 1; i < lines.size(); ++i) {
      const QString line = lines.at(i).endsWith(QChar('\r'))
                               ? lines.at(i).left(lines.at(i).size() - 1)
                               : lines.at(i);
      if (line.isEmpty()) continue;
      const QStringList fields = line.split(QChar('\t'));
      if (fields.size() != 4 ||
          (fields[2] != QStringLiteral("auto") &&
           fields[2] != QStringLiteral("candidate")) ||
          (fields[3] != QStringLiteral("true") &&
           fields[3] != QStringLiteral("false"))) {
        *error = UiText("Line %1 of the TSV file is not valid.", "TSVの%1行目が不正です。").arg(i + 1);
        return false;
      }
      EnglishEntry rule;
      rule.set_input(fields[0].toStdString());
      rule.set_preferred(fields[1].toStdString());
      rule.set_behavior(fields[2] == QStringLiteral("auto")
                            ? EnglishEntry::AUTO_ASCII
                            : EnglishEntry::CANDIDATE_ONLY);
      rule.set_enabled(fields[3] == QStringLiteral("true"));
      out->push_back(std::move(rule));
    }
  }
  std::map<std::string, bool> seen;
  if (out->size() > 4096) {
    *error = UiText("You can add up to 4,096 entries.", "登録数の上限は4096件です。");
    return false;
  }
  for (const auto& rule : *out) {
    if (!EnglishRules::IsValidEntry(rule) ||
        !seen.emplace(rule.input(), true).second) {
      *error = UiText("Not valid or listed twice: %1", "無効または重複した登録があります: %1")
                   .arg(QString::fromStdString(rule.input()));
      return false;
    }
  }
  return true;
}

QByteArray ExportEnglishExceptionFile(const std::vector<EnglishEntry>& rows,
                                      bool json) {
  if (json) {
    QJsonArray array;
    for (const auto& rule : rows) {
      QJsonObject item;
      item.insert(QStringLiteral("input"),
                  QString::fromStdString(rule.input()));
      item.insert(QStringLiteral("preferred"),
                  QString::fromStdString(rule.preferred()));
      item.insert(QStringLiteral("mode"),
                  rule.behavior() == EnglishEntry::CANDIDATE_ONLY
                      ? QStringLiteral("candidate") : QStringLiteral("auto"));
      item.insert(QStringLiteral("enabled"), rule.enabled());
      array.append(item);
    }
    QJsonObject root;
    root.insert(QStringLiteral("schema_version"), 1);
    root.insert(QStringLiteral("rules"), array);
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
  }
  QByteArray bytes("input\tpreferred\tmode\tenabled\n");
  for (const auto& rule : rows) {
    bytes.append(QByteArray::fromStdString(rule.input()) + '\t' +
                 QByteArray::fromStdString(rule.preferred()) + '\t' +
                 (rule.behavior() == EnglishEntry::CANDIDATE_ONLY
                      ? "candidate" : "auto") + '\t' +
                 (rule.enabled() ? "true" : "false") + '\n');
  }
  return bytes;
}
}  // namespace

void ConfigDialog::EditEnglishInputExceptions() {
  QDialog dialog(this);
  // The lambdas below refer to local variables; none may run while the
  // dialog deletes its children at the end of this function.
  const DisconnectChildrenOnExit disconnect_on_exit(&dialog);
  dialog.setWindowTitle(UiText("English Spelling Dictionary", "英字表記辞書の管理"));
  dialog.resize(880, 550);
  auto* layout = new QVBoxLayout(&dialog);
  auto* explanation = new QLabel(
#ifdef __APPLE__
      UiText("Choose the spelling to use for a key sequence typed in lowercase. "
             "New rows are Automatic; if more letters can follow to make "
             "another word, choose Candidate only. Select several rows with "
             "⌘ or Shift, and click a column heading to sort.",
             "登録した小文字の打鍵列に対して優先表記を指定します。"
             "新規追加は［自動英字化］です。"
             "後続の英字で別の単語になる場合は［候補のみ］も選べます。"
             "⌘ / Shift で複数行選択、列見出しで並び替えができます。"),
#else
      UiText("Choose the spelling to use for a key sequence typed in lowercase. "
             "New rows are Automatic; if more letters can follow to make "
             "another word, choose Candidate only. Select several rows with "
             "Ctrl or Shift, and click a column heading to sort.",
             "登録した小文字の打鍵列に対して優先表記を指定します。"
             "新規追加は［自動英字化］です。"
             "後続の英字で別の単語になる場合は［候補のみ］も選べます。"
             "Ctrl / Shift で複数行選択、列見出しで並び替えができます。"),
#endif
      &dialog);
  explanation->setWordWrap(true);
  layout->addWidget(explanation);
  auto* help_row = new QHBoxLayout();
  auto* save_hint = new QLabel(
      UiText("To save, click Apply in the Settings window.", "設定を保存するには親画面で［適用］を押してください。"),
      &dialog);
  help_row->addWidget(save_hint, 1);
  auto* details = new QPushButton(UiText("Details", "詳しく"), &dialog);
  details->setObjectName(QStringLiteral("englishDictionaryDetailsButton"));
  help_row->addWidget(details);
  layout->addLayout(help_row);
  QObject::connect(details, &QPushButton::clicked, &dialog,
                   [&dialog]() { ShowEnglishExceptionsInfo(&dialog); });
  auto* table = new QTableWidget(0, 5, &dialog);
  table->setHorizontalHeaderLabels({UiText("Keys", "入力"),
                                    UiText("Spelling", "優先表記"),
                                    UiText("Mode", "動作"),
                                    UiText("On", "有効"),
                                    UiText("Source", "管理区分")});
  table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::ExtendedSelection);
  table->setContextMenuPolicy(Qt::CustomContextMenu);
  for (const auto& entry : english_input_exceptions_) {
    AddEnglishExceptionRow(table, entry);
  }
  auto* search_row = new QHBoxLayout();
  auto* search = new QLineEdit(&dialog);
  search->setPlaceholderText(
      UiText("Search keys and spellings (not case-sensitive)", "入力・優先表記を検索（大文字小文字を区別しません）"));
  search->setClearButtonEnabled(true);
  search_row->addWidget(search);
  auto* search_count = new QLabel(&dialog);
  search_row->addWidget(search_count);
  layout->addLayout(search_row);
  layout->addWidget(table);
  auto* auto_update = new QCheckBox(
      UiText("Update the suggested words with new versions", "推奨語彙をバージョン更新時に自動更新する"), &dialog);
  auto_update->setChecked(base_config_.auto_update_english_presets());
  auto_update->setToolTip(UiText(
      "Only rows from the suggested list are updated. Rules you changed or deleted are not restored.", "システム管理行のみを更新します。自分で変更・削除した規則は復元しません。"));
  layout->addWidget(auto_update);
  auto* buttons = new QHBoxLayout();
  auto* add = new QPushButton(UiText("Add", "追加"), &dialog);
  auto* recommended = new QPushButton(
      UiText("Add suggested words", "推奨語彙を追加"), &dialog);
  auto* reset_system = new QPushButton(
      UiText("Restore suggested words", "推奨語彙を初期状態に戻す"), &dialog);
  auto* reset_all = new QPushButton(
      UiText("Reset the whole dictionary", "英字表記辞書を完全に初期化"), &dialog);
  auto* remove = new QPushButton(UiText("Delete selected rows", "選択行を削除"), &dialog);
#ifdef __APPLE__
  remove->setToolTip(UiText(
      "Select several rows with ⌘ or Shift, or all rows with ⌘A.",
      "⌘ / Shift で複数行を選択できます。⌘A で全行選択できます。"));
#else
  remove->setToolTip(UiText(
      "Select several rows with Ctrl or Shift, or all rows with Ctrl+A.",
      "Ctrl / Shift で複数行を選択できます。Ctrl+A で全行選択できます。"));
#endif
  auto* import_button = new QPushButton(UiText("Import", "インポート"), &dialog);
  auto* export_button = new QPushButton(UiText("Export", "エクスポート"), &dialog);
  for (auto* button : {add, recommended, remove, import_button,
                       export_button}) {
    buttons->addWidget(button);
  }
  layout->addLayout(buttons);
  auto* reset_row = new QHBoxLayout();
  reset_row->addWidget(reset_system);
  reset_row->addWidget(reset_all);
  reset_row->addStretch();
  layout->addLayout(reset_row);
  bool fully_reset = false;
  bool reset_presets = false;
  auto* confirm = new QDialogButtonBox(QDialogButtonBox::Ok |
                                        QDialogButtonBox::Cancel, &dialog);
  layout->addWidget(confirm);

  // Search only hides rows. It never removes them from export or saving.
  const auto refresh_search = [table, search, search_count]() {
    const QString query = search->text().trimmed();
    int visible = 0;
    for (int row = 0; row < table->rowCount(); ++row) {
      const auto* input = table->item(row, 0);
      const auto* preferred = table->item(row, 1);
      const bool match = query.isEmpty() ||
          (input && input->text().contains(query, Qt::CaseInsensitive)) ||
          (preferred &&
           preferred->text().contains(query, Qt::CaseInsensitive));
      table->setRowHidden(row, !match);
      if (match) ++visible;
    }
    search_count->setText(UiText("%1 of %2", "%1 / %2 件")
                              .arg(visible).arg(table->rowCount()));
  };
  QObject::connect(search, &QLineEdit::textChanged, &dialog,
                   [table, refresh_search](const QString&) {
    table->clearSelection();
    refresh_search();
  });
  QObject::connect(table, &QTableWidget::itemChanged, &dialog,
                   [table, refresh_search](QTableWidgetItem* changed) {
    if (changed && changed->column() != 4) {
      UpdateEnglishRowManagement(table, changed->row());
    }
    refresh_search();
  });

  // Sort by clicking any column heading. Snapshot and recreate complete rows
  // so embedded mode combo boxes remain paired with their text/checkbox data.
  table->horizontalHeader()->setSectionsClickable(true);
  table->horizontalHeader()->setSortIndicatorShown(true);
  table->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
  int sorted_column = -1;
  Qt::SortOrder sorted_order = Qt::AscendingOrder;
  QObject::connect(table->horizontalHeader(), &QHeaderView::sectionClicked,
                   &dialog, [table, refresh_search, &sorted_column,
                             &sorted_order](int column) {
    if (column < 0 || column > 4) return;
    if (sorted_column == column) {
      sorted_order = sorted_order == Qt::AscendingOrder
                         ? Qt::DescendingOrder : Qt::AscendingOrder;
    } else {
      sorted_order = Qt::AscendingOrder;
    }
    sorted_column = column;
    auto rows = CaptureEnglishTableRows(table);
    std::stable_sort(rows.begin(), rows.end(),
                     [column, &sorted_order](const EnglishTableRowState& a,
                                             const EnglishTableRowState& b) {
      int result = 0;
      switch (column) {
        case 0:
          result = QString::compare(a.input, b.input, Qt::CaseInsensitive);
          break;
        case 1:
          result = QString::compare(a.preferred, b.preferred,
                                    Qt::CaseInsensitive);
          break;
        case 2:
          result = a.behavior - b.behavior;
          break;
        case 3:
          result = static_cast<int>(a.enabled) -
                   static_cast<int>(b.enabled);
          break;
        default:
          result = QString::compare(
              EnglishRuleOriginText(!a.system_preset_id.isEmpty()),
              EnglishRuleOriginText(!b.system_preset_id.isEmpty()));
          break;
      }
      return sorted_order == Qt::AscendingOrder ? result < 0 : result > 0;
    });
    RestoreEnglishTableRows(table, rows);
    table->horizontalHeader()->setSortIndicator(column, sorted_order);
    refresh_search();
  });

  const auto insert_row = [table, search, refresh_search,
                           &sorted_column, &dialog](int at) {
    if (table->rowCount() >= 4096) {
      QMessageBox::warning(&dialog, dialog.windowTitle(),
                           UiText("You can add up to 4,096 entries.", "登録数の上限は4096件です。"));
      return;
    }
    EnglishEntry row;
    row.set_input("example");
    row.set_preferred("Example");
    row.set_behavior(EnglishEntry::AUTO_ASCII);
    InsertEnglishExceptionRow(table, row, at);
    // Insertions at an arbitrary position invalidate the displayed sort.
    sorted_column = -1;
    table->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    if (!search->text().isEmpty()) search->clear();
    refresh_search();
    table->setCurrentCell(at, 0);
    table->editItem(table->item(at, 0));
  };
  QObject::connect(add, &QPushButton::clicked, &dialog,
                   [table, insert_row]() { insert_row(table->rowCount()); });
  QObject::connect(recommended, &QPushButton::clicked, &dialog,
                   [table, search, refresh_search, &dialog]() {
    // Do not replace user-defined spellings, modes, or disabled rows.
    // Commit the additions to the outer dialog only after its OK button.
    std::vector<EnglishEntry> existing;
    QString error;
    if (!ReadEnglishExceptionRows(table, &existing, &error)) {
      QMessageBox::warning(&dialog, dialog.windowTitle(), error);
      return;
    }
    int appended = 0;
    for (const auto& preset : config::ConfigHandler::RecommendedEnglishInputExceptions()) {
      if (std::any_of(existing.begin(), existing.end(),
                      [&preset](const EnglishEntry& old) {
                        return old.input() == preset.input();
                      })) {
        continue;
      }
      if (table->rowCount() >= 4096) break;
      AddEnglishExceptionRow(table, preset);
      existing.push_back(preset);
      ++appended;
    }
    if (!search->text().isEmpty()) search->clear();
    refresh_search();
    QMessageBox::information(&dialog, dialog.windowTitle(),
                             UiText("Added %1 suggested words.", "推奨語彙を%1件追加しました。")
                                 .arg(appended));
  });
  // A reset is intentionally explicit; the outer dialog's Apply button is
  // still required before any configuration is persisted.
  const auto replace_rows = [table, search, refresh_search](
      const std::vector<EnglishEntry>& rows) {
    const QSignalBlocker blocker(table);
    table->setRowCount(0);
    for (const auto& row : rows) AddEnglishExceptionRow(table, row);
    search->clear();
    refresh_search();
  };
  QObject::connect(reset_system, &QPushButton::clicked, &dialog,
                   [table, replace_rows, &dialog, &reset_presets]() {
    if (QMessageBox::question(&dialog, dialog.windowTitle(),
        UiText("Restore the suggested words to the current defaults? Your "
               "own rows are kept.",
               "システム推奨語彙を現在の標準状態に戻します。"
               "カスタム行は維持します。続行しますか？"),
        QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
    std::vector<EnglishEntry> existing;
    QString error;
    if (!ReadEnglishExceptionRows(table, &existing, &error)) {
      QMessageBox::warning(&dialog, dialog.windowTitle(), error);
      return;
    }
    std::vector<EnglishEntry> kept;
    std::map<std::string, bool> keys;
    for (const auto& row : existing) {
      if (!row.has_system_preset_id() || row.system_preset_id().empty()) {
        kept.push_back(row);
        keys[row.input()] = true;
      }
    }
    for (const auto& row :
         config::ConfigHandler::RecommendedEnglishInputExceptions()) {
      if (keys.emplace(row.input(), true).second) kept.push_back(row);
    }
    replace_rows(kept);
    reset_presets = true;
  });
  QObject::connect(reset_all, &QPushButton::clicked, &dialog,
                   [replace_rows, auto_update, &dialog, &fully_reset]() {
    if (QMessageBox::question(&dialog, dialog.windowTitle(),
        UiText("Delete all rows, including your own, and reset the English "
               "spelling dictionary? Export it first if you want to keep it.",
               "カスタム行もすべて削除し、英字表記辞書を初期状態に戻します。"
               "必要に応じて先にエクスポートしてください。続行しますか？"),
        QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
    replace_rows(config::ConfigHandler::RecommendedEnglishInputExceptions());
    auto_update->setChecked(true);
    fully_reset = true;
  });
  const auto remove_selected = [table, refresh_search, &dialog]() {
    const auto rows = SelectedVisibleEnglishRows(table);
    if (rows.empty()) return;
    if (rows.size() > 1 && QMessageBox::question(
            &dialog, dialog.windowTitle(),
            UiText("Delete the %1 selected rows?", "選択した%1行を削除しますか？")
                .arg(static_cast<int>(rows.size())),
            QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
      return;
    }
    {
      QSignalBlocker blocker(table);
      // Descending indices prevent shifts from deleting the wrong rows.
      for (int row : rows) table->removeRow(row);
    }
    refresh_search();
  };
  QObject::connect(table, &QWidget::customContextMenuRequested, &dialog,
                   [table, insert_row, remove_selected](const QPoint& pos) {
    const int row = table->rowAt(pos.y());
    QMenu menu(table);
    if (row < 0) {
      QAction* append = menu.addAction(UiText("Add at the end", "末尾に追加"));
      if (menu.exec(table->viewport()->mapToGlobal(pos)) == append) {
        insert_row(table->rowCount());
      }
      return;
    }
    auto chosen_rows = SelectedVisibleEnglishRows(table);
    if (std::find(chosen_rows.begin(), chosen_rows.end(), row) ==
        chosen_rows.end()) {
      table->clearSelection();
      table->selectRow(row);
      chosen_rows = SelectedVisibleEnglishRows(table);
    }
    QAction* above = menu.addAction(UiText("Add above this row", "この行の上に追加"));
    QAction* below = menu.addAction(UiText("Add below this row", "この行の下に追加"));
    menu.addSeparator();
    QAction* erase = menu.addAction(
        chosen_rows.size() > 1
            ? UiText("Delete %1 selected rows", "選択した%1行を削除")
                  .arg(static_cast<int>(chosen_rows.size()))
            : UiText("Delete this row", "この行を削除"));
    QAction* chosen = menu.exec(table->viewport()->mapToGlobal(pos));
    if (chosen == above) {
      insert_row(row);
    } else if (chosen == below) {
      insert_row(row + 1);
    } else if (chosen == erase) {
      remove_selected();
    }
  });
  QObject::connect(remove, &QPushButton::clicked, &dialog, remove_selected);
  QObject::connect(import_button, &QPushButton::clicked, &dialog,
                   [&dialog, table, search, refresh_search]() {
    const QString path = QFileDialog::getOpenFileName(
        &dialog, UiText("Import Rules", "例外規則をインポート"), {},
        QStringLiteral("JSON (*.json);;TSV (*.tsv)"));
    if (path.isEmpty()) return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 2 * 1024 * 1024) {
      QMessageBox::warning(&dialog, dialog.windowTitle(),
                           UiText("The file cannot be opened or is too large.", "ファイルを開けないかサイズが大きすぎます。"));
      return;
    }
    std::vector<EnglishEntry> incoming;
    QString error;
    if (!LoadEnglishExceptionFile(file.readAll(),
                                  path.endsWith(QStringLiteral(".json"),
                                                Qt::CaseInsensitive),
                                  &incoming, &error)) {
      QMessageBox::warning(&dialog, dialog.windowTitle(), error);
      return;
    }
    const auto choice = QMessageBox::question(
        &dialog, dialog.windowTitle(),
        UiText("Yes: update rows with the same keys and add the others.\n"
               "No: replace all rows.",
               "［はい］は入力列が同じ登録を更新し、その他を追加します。"
               "［いいえ］は全件置換します。"),
        QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
    if (choice == QMessageBox::Cancel) return;
    std::vector<EnglishEntry> merged;
    if (choice == QMessageBox::Yes) {
      if (!ReadEnglishExceptionRows(table, &merged, &error)) {
        QMessageBox::warning(&dialog, dialog.windowTitle(), error);
        return;
      }
      for (const auto& entry : incoming) {
        auto it = std::find_if(merged.begin(), merged.end(),
            [&entry](const EnglishEntry& old) {
              return old.input() == entry.input();
            });
        if (it != merged.end()) *it = entry;
        else merged.push_back(entry);
      }
    } else {
      merged = std::move(incoming);
    }
    if (merged.size() > 4096) {
      QMessageBox::warning(&dialog, dialog.windowTitle(),
                           UiText("You can add up to 4,096 entries.", "登録数の上限は4096件です。"));
      return;
    }
    {
      QSignalBlocker blocker(table);
      table->setRowCount(0);
      for (const auto& entry : merged) AddEnglishExceptionRow(table, entry);
    }
    if (!search->text().isEmpty()) search->clear();
    refresh_search();
  });
  QObject::connect(export_button, &QPushButton::clicked, &dialog,
                   [&dialog, table]() {
    std::vector<EnglishEntry> entries;
    QString error;
    if (!ReadEnglishExceptionRows(table, &entries, &error)) {
      QMessageBox::warning(&dialog, dialog.windowTitle(), error);
      return;
    }
    const QString path = QFileDialog::getSaveFileName(
        &dialog, UiText("Export Rules", "例外規則をエクスポート"),
        QStringLiteral("english_exceptions.tsv"),
        QStringLiteral("TSV (*.tsv);;JSON (*.json)"));
    if (path.isEmpty()) return;
    const bool json = path.endsWith(QStringLiteral(".json"),
                                    Qt::CaseInsensitive);
    QSaveFile file(path);
    const QByteArray bytes = ExportEnglishExceptionFile(entries, json);
    if (!file.open(QIODevice::WriteOnly) ||
        file.write(bytes) != bytes.size() || !file.commit()) {
      file.cancelWriting();
      QMessageBox::warning(&dialog, dialog.windowTitle(),
                           UiText("Could not write the file.", "書き込みに失敗しました。"));
    }
  });
  QObject::connect(confirm, &QDialogButtonBox::rejected,
                   &dialog, &QDialog::reject);
  QObject::connect(confirm, &QDialogButtonBox::accepted, &dialog,
                   [this, table, auto_update, &fully_reset, &reset_presets,
                    &dialog]() {
    std::vector<EnglishEntry> entries;
    QString error;
    if (!ReadEnglishExceptionRows(table, &entries, &error)) {
      QMessageBox::warning(&dialog, dialog.windowTitle(), error);
      return;
    }
    std::map<std::string, EnglishEntry> originals;
    for (const auto& old : english_input_exceptions_) {
      if (!old.system_preset_id().empty()) {
        originals[old.system_preset_id()] = old;
      }
    }
    std::set<std::string> kept_ids;
    for (auto& row : entries) {
      const std::string id = row.system_preset_id();
      if (id.empty()) continue;
      const auto it = originals.find(id);
      bool matches_catalog = false;
      for (const auto& preset :
           config::ConfigHandler::RecommendedEnglishInputExceptions()) {
        if (preset.system_preset_id() != id) continue;
        matches_catalog = SameEnglishRuleContent(row, preset);
        break;
      }
      const bool matches_original =
          it != originals.end() && SameEnglishRuleContent(row, it->second);
      if (!matches_original && !matches_catalog) {
        row.clear_system_preset_id();
        continue;
      }
      kept_ids.insert(id);
    }
    std::set<std::string> suppressed(
        base_config_.suppressed_english_preset_ids().begin(),
        base_config_.suppressed_english_preset_ids().end());
    if (fully_reset) suppressed.clear();
    if (!fully_reset && !reset_presets) {
      std::set<std::string> remaining_inputs;
      for (const auto& row : entries) remaining_inputs.insert(row.input());
      std::set<std::string> official_ids;
      for (const auto& preset :
           config::ConfigHandler::RecommendedEnglishInputExceptions()) {
        official_ids.insert(preset.system_preset_id());
      }
      for (const auto& old : english_input_exceptions_) {
        if (old.system_preset_id().empty() &&
            remaining_inputs.count(old.input()) == 0 &&
            official_ids.count(old.input()) != 0) {
          suppressed.insert(old.input());
        }
      }
    }
    if (reset_presets) {
      for (const auto& preset :
           config::ConfigHandler::RecommendedEnglishInputExceptions()) {
        suppressed.erase(preset.system_preset_id());
      }
    }
    for (const auto& [id, old] : originals) {
      if (kept_ids.find(id) == kept_ids.end() && !reset_presets &&
          !fully_reset) {
        suppressed.insert(id);
      }
    }
    // Explicitly restored managed rows override old tombstones.
    for (const auto& id : kept_ids) suppressed.erase(id);
    base_config_.clear_suppressed_english_preset_ids();
    for (const auto& id : suppressed) {
      base_config_.add_suppressed_english_preset_ids(id);
    }
    base_config_.set_auto_update_english_presets(auto_update->isChecked());
    if (fully_reset) enableEnglishExceptionsCheckBox->setChecked(true);
    english_input_exceptions_ = std::move(entries);
    dialog.accept();
    EnableApplyButton();
  });
  refresh_search();
  dialog.exec();
}

void ConfigDialog::RefreshRomanPresetUi() {
  QSignalBlocker block(romanTablePresetComboBox);
  romanTablePresetComboBox->clear();
  romanTablePresetComboBox->addItem(tr("Standard"), QStringLiteral("default"));
  romanTablePresetComboBox->addItem(QStringLiteral("Simplified-AZIK"),
                                   QStringLiteral("simplified_azik"));
  romanTablePresetComboBox->addItem(UiText("Shingetsu", "新月配列"),
                                   QStringLiteral("shingetsu"));
  romanTablePresetComboBox->addItem(UiText("Seoto", "せおと配列"),
                                   QStringLiteral("seoto"));
  romanTablePresetComboBox->addItem(UiText("Seoto Plus", "せおと配列 Plus"),
                                   QStringLiteral("seoto_plus"));
  romanTablePresetComboBox->insertSeparator(romanTablePresetComboBox->count());
  romanTablePresetComboBox->addItem(tr("Custom"), QStringLiteral("custom"));
  if (base_config_.user_roman_table_presets_size() != 0) {
    romanTablePresetComboBox->insertSeparator(romanTablePresetComboBox->count());
  }
  for (const auto &entry : base_config_.user_roman_table_presets()) {
    romanTablePresetComboBox->addItem(QString::fromStdString(entry.name()),
                                     QString::fromStdString("user:" + entry.id()));
  }
  const QString selected = roman_table_preset_id_.empty()
      ? (custom_roman_table_.empty() ? QStringLiteral("default")
                                     : QStringLiteral("custom"))
      : QString::fromStdString(roman_table_preset_id_);
  const int index = romanTablePresetComboBox->findData(selected);
  romanTablePresetComboBox->setCurrentIndex(index >= 0 ? index :
                            romanTablePresetComboBox->findData(QStringLiteral("custom")));

}

void ConfigDialog::SelectRomanPreset(int index) {
  if (index < 0) return;
  const QString selected = romanTablePresetComboBox->itemData(index).toString();
  if (selected == QStringLiteral("custom") && !roman_table_preset_id_.empty()) {
    roman_table_preset_id_.clear();  // Detach, retaining the current snapshot.
  } else if (selected == QStringLiteral("default")) {
    if (roman_table_preset_id_.empty() && custom_roman_table_.empty()) return;
    if (roman_table_preset_id_.empty() && !custom_roman_table_.empty() &&
        QMessageBox::Cancel == QMessageBox::question(
            this, windowTitle(), tr("Replace your custom romaji rules?"),
            QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel)) {
      RefreshRomanPresetUi();
      return;
    }
    roman_table_preset_id_.clear();
    custom_roman_table_.clear();
  } else if (selected != QStringLiteral("custom")) {
    const std::string id = selected.toStdString();
    if (roman_table_preset_id_ == id) return;
    const absl::string_view next =
        config::ResolveRomanTablePreset(base_config_, id);
    if (next.empty()) {
      QMessageBox::warning(this, windowTitle(), tr("Preset is unavailable."));
      RefreshRomanPresetUi();
      return;
    }
    if (roman_table_preset_id_.empty() && !custom_roman_table_.empty() &&
        QMessageBox::Cancel == QMessageBox::question(
            this, windowTitle(), tr("Replace your custom romaji rules?"),
            QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel)) {
      RefreshRomanPresetUi();
      return;
    }
    roman_table_preset_id_ = id;
    custom_roman_table_.assign(next.data(), next.size());
  } else {
    RefreshRomanPresetUi();
    return;
  }
  RefreshRomanPresetUi();
  EnableApplyButton();
}

void ConfigDialog::EditRomanTable() {
  std::string output;
  std::string preset_id;
  // Personal preset edits are staged inside the modal editor.  Cancel leaves
  // both the input rules and personal library completely unchanged.
  config::Config staged_library = base_config_;
  if (gui::RomanTableEditorDialog::Show(
          this, custom_roman_table_, roman_table_preset_id_, &staged_library,
          &output, &preset_id)) {
    base_config_.mutable_user_roman_table_presets()->CopyFrom(
        staged_library.user_roman_table_presets());
    custom_roman_table_ = output;
    roman_table_preset_id_ = preset_id;
    RefreshRomanPresetUi();
    EnableApplyButton();
  }
}

void ConfigDialog::SelectInputModeSetting(int index) {
  // Enable Roman-table-specific controls only for Roman input.
  const bool roman_input = (index == 0 || index == 2);
  editRomanTableButton->setEnabled(roman_input);
  romanTablePresetComboBox->setEnabled(roman_input);
  dimPendingRomanInputCheckBox->setEnabled(roman_input);

  const bool dimness_enabled =
      roman_input && dimPendingRomanInputCheckBox->isChecked();
  pendingRomanDimnessLabel->setEnabled(dimness_enabled);
  pendingRomanDimnessSpinBox->setEnabled(dimness_enabled);
}

void ConfigDialog::SelectLiveConversionSetting(int state) {
  const bool enabled = static_cast<bool>(state);

  if (enabled && useAutoConversion->isChecked()) {
    useAutoConversion->setChecked(false);
  }

  liveConversionDelayLabel->setEnabled(enabled);
  liveConversionDelaySpinBox->setEnabled(enabled);
  liveConversionMinKeyLengthLabel->setEnabled(enabled);
  liveConversionMinKeyLengthSpinBox->setEnabled(enabled);
  showLiveConversionRubyWindow->setEnabled(enabled);
  showCandidateWindowOnInitialConversionCheckBox->setEnabled(!enabled);

  zenzLiveCorrectionCheckBox->setEnabled(enabled);
  SelectZenzLiveCorrectionSetting(
      enabled ? static_cast<int>(zenzLiveCorrectionCheckBox->isChecked()) : 0);
}

void ConfigDialog::SelectZenzLiveCorrectionSetting(int state) {
  const bool enabled =
      liveConversionCheckBox->isChecked() && static_cast<bool>(state);

  zenzLiveCorrectionDelayLabel->setEnabled(enabled);
  zenzLiveCorrectionDelaySpinBox->setEnabled(enabled);
  zenzDeferLiveConversionDisplayCheckBox->setEnabled(enabled);
  SelectZenzDeferredPresentationSetting(
      enabled ? static_cast<int>(
                    zenzDeferLiveConversionDisplayCheckBox->isChecked())
              : 0);
  zenzLiveCorrectionMinKeyLengthLabel->setEnabled(enabled);
  zenzLiveCorrectionMinKeyLengthSpinBox->setEnabled(enabled);
  // Condition fields and right context are shared by automatic and explicit
  // manual Zenz correction.  Keep them editable with live conversion off.
  SelectZenzRightContextSetting(
      static_cast<int>(zenzLiveCorrectionRightContextCheckBox->isChecked()));
  // Recording, automatic reuse, and external Mozc history learning are
  // independent preferences. Keep their controls available even when live
  // correction is disabled: the feedback candidate rewriter also operates
  // on normal conversion, and turning live correction back on must not
  // silently change any of the three persisted choices.
}

void ConfigDialog::SelectZenzDeferredPresentationSetting(int state) {
  const bool enabled =
      liveConversionCheckBox->isChecked() &&
      zenzLiveCorrectionCheckBox->isChecked() &&
      static_cast<bool>(state);

  zenzDeferredPresentationTimeoutLabel->setEnabled(enabled);
  zenzDeferredPresentationTimeoutSpinBox->setEnabled(enabled);
}

void ConfigDialog::SelectZenzFeedbackReuseSetting(int state) {
  const bool enabled = static_cast<bool>(state);

  zenzFeedbackAutoBlockCheckBox->setEnabled(enabled);
  zenzFeedbackMinKeyLengthCheckBox->setEnabled(enabled);
  const bool min_key_enabled =
      enabled && zenzFeedbackMinKeyLengthCheckBox->isChecked();
  zenzFeedbackMinKeyLengthLabel->setEnabled(min_key_enabled);
  zenzFeedbackMinKeyLengthSpinBox->setEnabled(min_key_enabled);

  SelectZenzFeedbackAutoBlockSetting(
      enabled ? static_cast<int>(
                    zenzFeedbackAutoBlockCheckBox->isChecked())
              : 0);
}

void ConfigDialog::SelectZenzFeedbackAutoBlockSetting(int state) {
  const bool enabled =
      zenzFeedbackReuseCheckBox->isChecked() && static_cast<bool>(state);

  zenzFeedbackAutoBlockRejectThresholdLabel->setEnabled(enabled);
  zenzFeedbackAutoBlockRejectThresholdSpinBox->setEnabled(enabled);
  zenzFeedbackAutoBlockMinimumRejectPercentageLabel->setEnabled(enabled);
  zenzFeedbackAutoBlockMinimumRejectPercentageSpinBox->setEnabled(enabled);
}

void ConfigDialog::SelectZenzRightContextSetting(int state) {
  const bool enabled = static_cast<bool>(state);

  zenzLiveCorrectionRightContextLengthLabel->setEnabled(enabled);
  zenzLiveCorrectionRightContextLengthSpinBox->setEnabled(enabled);
}

void ConfigDialog::SelectAutoConversionSetting(int state) {
  const bool enabled = static_cast<bool>(state);

  kutenCheckBox->setEnabled(enabled);
  toutenCheckBox->setEnabled(enabled);
  questionMarkCheckBox->setEnabled(enabled);
  exclamationMarkCheckBox->setEnabled(enabled);

  if (enabled && liveConversionCheckBox->isChecked()) {
    liveConversionCheckBox->setChecked(false);
  }
  if (enabled && useDirectCommit->isChecked()) {
    useDirectCommit->setChecked(false);
  }
}

void ConfigDialog::SelectDirectCommitSetting(int state) {
  const bool enabled = static_cast<bool>(state);

  directCommitKutenCheckBox->setEnabled(enabled);
  directCommitToutenCheckBox->setEnabled(enabled);
  directCommitQuestionMarkCheckBox->setEnabled(enabled);
  directCommitExclamationMarkCheckBox->setEnabled(enabled);
  directCommitOpenParenthesisCheckBox->setEnabled(enabled);
  directCommitCloseParenthesisCheckBox->setEnabled(enabled);
  directCommitOpenBracketCheckBox->setEnabled(enabled);
  directCommitCloseBracketCheckBox->setEnabled(enabled);
  directCommitMiddleDotCheckBox->setEnabled(enabled);

  if (enabled && useAutoConversion->isChecked()) {
    useAutoConversion->setChecked(false);
  }
}

void ConfigDialog::SelectSuggestionSetting(int state) {
  if (historySuggestCheckBox->isChecked() ||
      dictionarySuggestCheckBox->isChecked() ||
      realtimeConversionCheckBox->isChecked()) {
    presentationModeCheckBox->setEnabled(true);
  } else {
    presentationModeCheckBox->setEnabled(false);
  }
}

void ConfigDialog::ResetToDefaults() {
  const QString message =
      tr("When you reset %1 settings, any changes "
         "you've made will be reverted to the default settings. "
         "Do you want to reset settings? "
         "The following items are not reset with this operation.\n"
         " - Personalization data\n"
         " - Input history\n"
         " - Administrator settings")
          .arg(GuiUtil::ProductName());
  if (QMessageBox::Ok ==
      QMessageBox::question(this, windowTitle(), message,
                            QMessageBox::Ok | QMessageBox::Cancel,
                            QMessageBox::Cancel)) {
    // TODO(taku): remove the dependency to config::ConfigHandler
    // nice to have GET_DEFAULT_CONFIG command
    const bool was_suppressed = suppress_apply_button_update_;
    suppress_apply_button_update_ = true;
    config::Config defaults = config::ConfigHandler::GetProductDefaultConfig();
    for (const auto &item : base_config_.user_roman_table_presets()) {
      *defaults.add_user_roman_table_presets() = item;
    }
    ConvertFromProto(defaults);
    UpdateDependentControls();
    suppress_apply_button_update_ = was_suppressed;
    EnableApplyButton();
  }
}

void ConfigDialog::LaunchAdministrationDialog() {
#ifdef _WIN32
  client_->LaunchTool("administration_dialog", "");
#endif  // _WIN32
}

void ConfigDialog::SetMozkeyAsDefaultIme() {
#ifdef _WIN32
  const std::wstring mozkey_input_tip = mozc::win32::ImeUtil::GetInputTip();
  if (mozkey_input_tip.empty()) {
    QMessageBox::critical(
        this, windowTitle(),
        tr("Failed to get %1 InputTip.").arg(GuiUtil::ProductName()));
    return;
  }

  const QMessageBox::StandardButton result = QMessageBox::question(
      this, windowTitle(),
      tr("Set %1 as the Windows default IME?\n\n"
         "The current Windows default IME override will be saved so it can "
         "be restored later.")
          .arg(GuiUtil::ProductName()),
      QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

  if (result != QMessageBox::Yes) {
    return;
  }

  // Validate current-session activation before writing any restore point.
  // This may change the active TSF profile, but not the persistent override.
  if (!mozc::win32::ImeUtil::Activate()) {
    QMessageBox::critical(
        this, windowTitle(),
        tr("Failed to activate %1 in the current session. "
           "No Windows default-input settings were changed.")
            .arg(GuiUtil::ProductName()));
    return;
  }

  // Save the historical restore point and apply/verify the persistent
  // settings in one PowerShell process. Do not call ImeUtil::SetDefault:
  // its native default changes are not covered by our restore point.
  const int persist_exit_code =
      RunPowerShellScript(BuildSafeSetDefaultImeScript(mozkey_input_tip));
  if (persist_exit_code != 0) {
    QMessageBox::critical(
        this, windowTitle(),
        tr("Failed to set %1 as the Windows default IME. "
           "Persistent changes were rolled back where possible. "
           "A restore point may remain; inspect your input settings "
           "before trying again.")
            .arg(GuiUtil::ProductName()));
    return;
  }

  // The default override and language order are already verified. A TSF
  // activation failure now is a session warning, not a persistent failure.
  if (!mozc::win32::ImeUtil::Activate()) {
    QMessageBox::warning(
        this, windowTitle(),
        tr("%1 was saved as the Windows default IME, but the current "
           "session could not be activated. Sign out or restart Windows "
           "for the change to take effect.")
            .arg(GuiUtil::ProductName()));
    return;
  }

  QMessageBox::information(
      this, windowTitle(),
      tr("%1 has been set as the Windows default IME.")
          .arg(GuiUtil::ProductName()));
#endif  // _WIN32
}

void ConfigDialog::RestorePreviousDefaultImeSetting() {
#ifdef _WIN32
  const QMessageBox::StandardButton result = QMessageBox::question(
      this, windowTitle(),
      tr("Restore the previous Windows default IME setting?"),
      QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

  if (result != QMessageBox::Yes) {
    return;
  }

  const int exit_code = RunPowerShellScript(BuildRestoreDefaultImeScript());

  if (exit_code == 0) {
    QMessageBox::information(
        this, windowTitle(),
        tr("The previous Windows default IME setting has been restored."
           "\nThe active input method may require a sign-out or restart to update."));
  } else if (exit_code == 2) {
    QMessageBox::warning(
        this, windowTitle(),
        tr("No previous Windows default IME setting has been saved."));
  } else if (exit_code == 3) {
    QMessageBox::warning(
        this, windowTitle(),
        tr("The previous Windows default IME settings were restored and verified,"
           " but the saved restore point could not be cleared."));
  } else {
    QMessageBox::critical(
        this, windowTitle(),
        tr("Failed to restore the previous Windows default IME setting."
           " The saved restore point has not been intentionally consumed."
           " Some settings may have changed."));
  }
#endif  // _WIN32
}

void ConfigDialog::UpdateDependentControls() {
#ifdef _WIN32
  modeIndicatorThemeComboBox->setEnabled(useModeIndicator->isChecked());
#endif  // _WIN32
  UpdateRendererAppearanceControls();
  UpdateEnglishControls();
  SelectInputModeSetting(inputModeComboBox->currentIndex());
  SelectLiveConversionSetting(
      static_cast<int>(liveConversionCheckBox->isChecked()));
  SelectAutoConversionSetting(static_cast<int>(useAutoConversion->isChecked()));
  SelectDirectCommitSetting(static_cast<int>(useDirectCommit->isChecked()));
  SelectSuggestionSetting(
      static_cast<int>(historySuggestCheckBox->isChecked() ||
                       dictionarySuggestCheckBox->isChecked() ||
                       realtimeConversionCheckBox->isChecked()));
}

void ConfigDialog::RecordCurrentStateAsApplied() {
  ConvertToProto(&last_applied_config_);

#ifdef _WIN32
  initial_ime_hot_key_disabled_ = IMEHotKeyDisabledCheckBox->isChecked();
#endif  // _WIN32

#ifdef __APPLE__
  initial_startup_enabled_ = startupCheckBox->isChecked();
#endif  // __APPLE__
}

bool ConfigDialog::IsModified() const {
  config::Config current_config;
  ConvertToProto(&current_config);

  if (current_config.SerializeAsString() !=
      last_applied_config_.SerializeAsString()) {
    return true;
  }

#ifdef _WIN32
  if (!IsTsfProfileIconCurrent(current_config.windows_ime_icon_style())) {
    return true;
  }

  if (IMEHotKeyDisabledCheckBox->isChecked() !=
      initial_ime_hot_key_disabled_) {
    return true;
  }
#endif  // _WIN32

#ifdef __APPLE__
  if (startupCheckBox->isChecked() != initial_startup_enabled_) {
    return true;
  }
#endif  // __APPLE__

  return false;
}

void ConfigDialog::EnableApplyButton() {
  if (suppress_apply_button_update_) {
    return;
  }

  configDialogButtonBox->button(QDialogButtonBox::Apply)
      ->setEnabled(IsModified());
}

void ConfigDialog::FitPagesToTheirContents() {
  // A QScrollArea does not pass on the minimum width of its contents, so a
  // page wider than the dialog got a horizontal scroll bar and its right
  // column was cut off (the Advanced page in English). Each page's scroll
  // area asks for its contents' width plus a vertical scroll bar; the tab
  // widget then makes the dialog wide enough for the widest page.
  for (int i = 0; i < configDialogTabWidget->count(); ++i) {
    QWidget *page = configDialogTabWidget->widget(i);
    for (QScrollArea *area : page->findChildren<QScrollArea *>(
             QString(), Qt::FindDirectChildrenOnly)) {
#if defined(__linux__)
      // Linux sizes its larger appearance editor itself (below).
      if (area == inputAppearanceScrollArea) continue;
#endif  // __linux__
      QWidget *contents = area->widget();
      if (contents == nullptr) continue;
      // The layouts keep the sizes their widgets had before the style gave
      // them their final fonts (with cocoa, the English Advanced page
      // measured 341 px instead of 660). Ask every widget again first.
      for (QWidget *child : contents->findChildren<QWidget *>()) {
        child->updateGeometry();
      }
      if (QLayout *layout = contents->layout()) {
        layout->invalidate();
        layout->activate();
      }
      const int content_width = std::max(contents->minimumSizeHint().width(),
                                         contents->minimumWidth());
      if (content_width <= 0) continue;
      // The style's scroll bar extent can be smaller than the bar the area
      // really shows (14 against 18 px with Fusion); take the larger.
      const int scrollbar_width = std::max(
          area->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, area),
          area->verticalScrollBar()->sizeHint().width());
      area->setMinimumWidth(content_width + scrollbar_width +
                            2 * area->frameWidth());
    }
  }
}

void ConfigDialog::showEvent(QShowEvent *event) {
  // Sizes are final only now: the style and the fonts of the platform are
  // applied when the dialog is polished.
  ensurePolished();
  FitPagesToTheirContents();
  if (QLayout *dialog_layout = layout()) {
    dialog_layout->activate();
  }
  QDialog::showEvent(event);
}

void ConfigDialog::changeEvent(QEvent* event) {
  QDialog::changeEvent(event);
  if (event->type() == QEvent::PaletteChange ||
      event->type() == QEvent::ApplicationPaletteChange) {
    RefreshOshirukoPreviews();
  }
}

bool ConfigDialog::eventFilter(QObject *obj, QEvent *event) {
  if (event->type() == QEvent::Wheel) {
    QWidget *widget = qobject_cast<QWidget *>(obj);
    if (widget != nullptr && IsWheelProtectedControl(widget) &&
        isAncestorOf(widget)) {
      // This filter is installed on the whole application, so it also sees the
      // events it sends itself. The flag makes sure one gesture is forwarded
      // once; a control reached while forwarding just keeps its value.
      if (!forwarding_wheel_event_) {
        forwarding_wheel_event_ = true;
        ForwardWheelEventToScrollArea(widget,
                                      static_cast<QWheelEvent *>(event));
        forwarding_wheel_event_ = false;
      }
      return true;
    }
  }

  if (event->type() == QEvent::MouseButtonRelease &&
      obj == incognitoModeMessage) {
    const auto *mouse = static_cast<QMouseEvent *>(event);
    if (mouse->button() == Qt::LeftButton &&
        incognitoModeMessage->rect().contains(mouse->position().toPoint()) &&
        incognitoModeCheckBox->isEnabled()) {
      incognitoModeCheckBox->toggle();
    }
  }
  return QObject::eventFilter(obj, event);
}

}  // namespace gui
}  // namespace mozc

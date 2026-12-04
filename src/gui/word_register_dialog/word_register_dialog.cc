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

#include "gui/word_register_dialog/word_register_dialog.h"

#include <QMessageBox>
#include <QtGui>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "absl/log/check.h"
#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/time/time.h"
#include "base/const.h"
#include "client/client.h"
#include "data_manager/pos_list_provider.h"
#include "dictionary/user_dictionary_storage.h"
#include "dictionary/user_dictionary_util.h"
#include "dictionary/user_pos.h"
#include "gui/base/util.h"
#include "protocol/user_dictionary_storage.pb.h"

#if defined(__ANDROID__) || defined(__wasm__)
#error "This platform is not supported."
#endif  // __ANDROID__ || __wasm__

#ifdef _WIN32
// clang-format off
#include <windows.h>
#include <imm.h>
// clang-format on

#include <memory>

#include "base/win32/wide_char.h"
#endif  // _WIN32

namespace mozc {
namespace gui {

using mozc::UserDictionaryStorage;
using mozc::user_dictionary::UserDictionary;

namespace {
constexpr absl::Duration kSessionTimeout = absl::Milliseconds(100000);
constexpr int kMaxEditLength = 100;
constexpr int kMaxReverseConversionLength = 30;

QString GetEnv(const char* envname) {
#if defined(_WIN32)
  const std::wstring wenvname = mozc::win32::Utf8ToWide(envname);
  const DWORD buffer_size =
      ::GetEnvironmentVariable(wenvname.c_str(), nullptr, 0);
  if (buffer_size == 0) {
    return QLatin1String("");
  }
  auto buffer = std::make_unique<wchar_t[]>(buffer_size);
  const DWORD num_copied =
      ::GetEnvironmentVariable(wenvname.c_str(), buffer.get(), buffer_size);
  if (num_copied > 0) {
    // The size of wchar_t can be 2 or 4.
    if (sizeof(wchar_t) == sizeof(ushort)) {
      // On Windows the size of wchar_t is 2.
      return QString::fromUtf16(reinterpret_cast<const ushort*>(buffer.get()));
    } else {
      // This is a fallback just in case.
      return QString::fromUcs4(reinterpret_cast<const uint*>(buffer.get()));
    }
  }
  return QLatin1String("");
#endif  // _WIN32
#if defined(__APPLE__) || defined(__linux__)
  return QString::fromUtf8(::getenv(envname));
#endif  // __APPLE__ or __linux__
  // TODO(team): Support other platforms.
  return QLatin1String("");
}
}  // namespace

WordRegisterDialog::WordRegisterDialog()
    : is_available_(true),
      storage_(std::make_unique<UserDictionaryStorage>()),
      client_(client::ClientFactory::NewClient()),
      window_title_(GuiUtil::ProductName()) {
  setupUi(this);
  setWindowFlags(Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint |
                 Qt::WindowStaysOnTopHint);
  setWindowModality(Qt::NonModal);

  ReadinglineEdit->setMaxLength(kMaxEditLength);
  WordlineEdit->setMaxLength(kMaxEditLength);

  if (!SetDefaultEntryFromEnvironmentVariable()) {
#ifdef _WIN32
    // On Windows, try to use clipboard as a fallback.
    SetDefaultEntryFromClipboard();
#endif  // _WIN32
  }

  client_->set_timeout(kSessionTimeout);

  if (const absl::Status loaded = storage_->Load(); !loaded.ok()) {
    LOG(WARNING) << "UserDictionaryStorage::Load() failed: " << loaded;
    // Damaged or unreadable, not just missing (first use): what is in memory
    // may be only part of the file. It is not shown, and never saved over
    // the file: OK reads the file again first and keeps the word if that
    // fails too.
    if (!absl::IsNotFound(loaded)) {
      ForgetFailedLoad();
      needs_reload_ = true;
    }
  }

  if (!storage_->Lock()) {
    QMessageBox::information(
        this, window_title_,
        tr("Close dictionary tool before using word register dialog."));
    is_available_ = false;
    return;
  }
  locked_ = true;

  // Initialize ComboBox
  const std::vector<std::string> pos_set = pos_list_provider_.GetPosList();
  CHECK(!pos_set.empty());

  for (const std::string& pos : pos_set) {
    CHECK(!pos.empty());
    PartOfSpeechcomboBox->addItem(QString::fromUtf8(pos.c_str()));
  }
  // Set the default POS to "名詞" indexed with 1.
  PartOfSpeechcomboBox->setCurrentIndex(
      pos_list_provider_.GetPosListDefaultIndex());
  DCHECK(PartOfSpeechcomboBox->currentText() == "名詞")
      << "The default POS is not 名詞";

  if (load_failed_) {
    // One item without data, so OK reads the file again and asks for a
    // dictionary of the file once it can be read.
    DictionarycomboBox->addItem(tr("(could not be read)"));
    MarkPlaceholder(0);
  } else {
    // Create new dictionary if empty: on first use, or when the file holds
    // no dictionary (the dictionary tool saves that when the last one is
    // deleted; it is also what a file emptied by damage looks like).
    if (storage_->dictionaries_size() == 0) {
      const QString name = tr("User Dictionary 1");
      if (!storage_->CreateDictionary(name.toStdString()).ok()) {
        LOG(ERROR) << "Failed to create a new dictionary.";
        is_available_ = false;
        return;
      }
      empty_file_note_ = storage_->Exists().ok();
    }
    FillDictionaryList();
  }

  connect(WordlineEdit, SIGNAL(textChanged(const QString&)), this,
          SLOT(LineEditChanged(const QString&)));
  connect(ReadinglineEdit, SIGNAL(textChanged(const QString&)), this,
          SLOT(LineEditChanged(const QString&)));
  connect(WordlineEdit, SIGNAL(editingFinished()), this,
          SLOT(CompleteReading()));
  connect(WordRegisterDialogbuttonBox, SIGNAL(clicked(QAbstractButton*)), this,
          SLOT(Clicked(QAbstractButton*)));
  connect(LaunchDictionaryToolpushButton, SIGNAL(clicked()), this,
          SLOT(LaunchDictionaryTool()));
  // OK needs a chosen dictionary (none is chosen after the chosen one was
  // deleted in another window).
  connect(DictionarycomboBox, &QComboBox::currentIndexChanged, this, [this] {
    UpdateDictionaryStyle();
    UpdateUIStatus();
  });
  UpdateDictionaryStyle();

  if (!WordlineEdit->text().isEmpty()) {
    ReadinglineEdit->setFocus(Qt::OtherFocusReason);
    if (!ReadinglineEdit->text().isEmpty()) {
      ReadinglineEdit->selectAll();
    }
  }

  UpdateUIStatus();
  GuiUtil::ReplaceWidgetLabels(this);

  // Turn on IME
  EnableIME();
}

WordRegisterDialog::~WordRegisterDialog() = default;

bool WordRegisterDialog::IsAvailable() const { return is_available_; }

void WordRegisterDialog::LineEditChanged(const QString& str) {
  UpdateUIStatus();
}

void WordRegisterDialog::CompleteReading() {
  if (ReadinglineEdit->text().isEmpty()) {
    ReadinglineEdit->setText(GetReading(WordlineEdit->text()));
    ReadinglineEdit->selectAll();
  }
  UpdateUIStatus();
}

void WordRegisterDialog::UpdateUIStatus() {
  const bool enabled = !ReadinglineEdit->text().isEmpty() &&
                       !WordlineEdit->text().isEmpty() &&
                       DictionarycomboBox->currentIndex() >= 0;

  QAbstractButton* button =
      WordRegisterDialogbuttonBox->button(QDialogButtonBox::Ok);
  if (button != nullptr) {
    button->setEnabled(enabled);
  }
}

void WordRegisterDialog::Clicked(QAbstractButton* button) {
  switch (WordRegisterDialogbuttonBox->buttonRole(button)) {
    case QDialogButtonBox::AcceptRole: {
      const ErrorCode result = SaveEntry();
      switch (result) {
        case EMPTY_KEY:
        case EMPTY_VALUE:
          LOG(FATAL) << "key/value is empty. This case will never occur.";
          return;
        case INVALID_KEY:
          QMessageBox::warning(this, window_title_,
                               tr("Reading part contains invalid characters."));
          return;
        case INVALID_VALUE:
          QMessageBox::warning(this, window_title_,
                               tr("Word part contains invalid characters."));
          return;
        case FATAL_ERROR:
          // Keep the dialog and the typed word: OK can be pressed again.
          QMessageBox::warning(
              this, window_title_,
              tr("An unexpected error occurred, so the word is not saved "
                 "yet. It is still here: check the part of speech and the "
                 "dictionary, then press OK again."));
          return;
        case SAVE_FAILURE:
          // Keep the dialog and the typed word: OK can be pressed again.
          QMessageBox::warning(this, window_title_,
                               tr("Failed to update user dictionary."));
          return;
        case DICTIONARY_IN_USE:
          // Keep the dialog and the typed word: OK can be pressed again.
          QMessageBox::warning(this, window_title_, WordNotSavedYetMessage());
          return;
        case DICTIONARY_UNREADABLE:
        case DICTIONARY_GONE:
        case DICTIONARY_FILE_REMOVED:
        case DICTIONARY_AMBIGUOUS:
          QMessageBox::warning(this, window_title_,
                               ReloadProblemMessage(result));
          return;
        case SAVED_BUT_TOO_BIG:
          // The word is saved; say that the file is getting too big.
          QMessageBox::warning(this, window_title_, TooBigMessage());
          break;
        case SAVE_SUCCESS:
          break;
        default:
          return;
      }
      if (empty_file_note_ &&
          (result == SAVE_SUCCESS || result == SAVED_BUT_TOO_BIG)) {
        empty_file_note_ = false;
        QMessageBox::information(this, window_title_, EmptyFileMessage());
      }
      QDialog::accept();
      break;
    }
    default:
      QDialog::reject();
      break;
  }
}

WordRegisterDialog::ErrorCode WordRegisterDialog::SaveEntry() {
  const std::string key = ReadinglineEdit->text().toStdString();
  const std::string value = WordlineEdit->text().toStdString();
  UserDictionary::PosType pos = dictionary::UserPos::ToPosType(
      PartOfSpeechcomboBox->currentText().toStdString());

  if (key.empty()) {
    return EMPTY_KEY;
  }

  if (value.empty()) {
    return EMPTY_VALUE;
  }

  if (!user_dictionary::IsValidReading(key)) {
    return INVALID_KEY;
  }

  if (!UserDictionary::PosType_IsValid(pos)) {
    LOG(ERROR) << "POS is invalid";
    return FATAL_ERROR;
  }

  // The dictionary was let go for the dictionary tool and could not be taken
  // back then: take it now, with what another window may have saved meanwhile.
  if (!locked_) {
    if (!storage_->Lock()) {
      return DICTIONARY_IN_USE;
    }
    locked_ = true;
  }
  if (needs_reload_) {
    if (const ErrorCode reloaded = ReloadDictionaries();
        reloaded != SAVE_SUCCESS) {
      return reloaded;
    }
  }

  const int index = DictionarycomboBox->currentIndex();
  if (index < 0) {
    // None chosen since the chosen one was deleted: ask again.
    return DICTIONARY_GONE;
  }
  if (index >= storage_->dictionaries_size()) {
    LOG(ERROR) << "index is out of range";
    return FATAL_ERROR;
  }

  UserDictionary* dic = storage_->GetProto().mutable_dictionaries(index);
  CHECK(dic);

  // The item holds the id; the text may be a placeholder, and the name may
  // not survive a round trip through QString (not UTF-8).
  const QVariant id = DictionarycomboBox->currentData(kIdRole);
  if (!id.isValid() || dic->id() != id.toULongLong()) {
    LOG(ERROR) << "Inconsistent dictionary name";
    return FATAL_ERROR;
  }

  UserDictionary::Entry* entry = dic->add_entries();
  CHECK(entry);
  entry->set_key(key);
  entry->set_value(value);
  entry->set_pos(pos);

  ErrorCode saved = SAVE_SUCCESS;
  if (absl::Status s = storage_->Save(); absl::IsResourceExhausted(s)) {
    // Save() returns this only after the file was written and renamed into
    // place: the word is saved, but the file is over the size warning limit.
    LOG(WARNING) << "Saved, but the dictionary is large: " << s;
    saved = SAVED_BUT_TOO_BIG;
  } else if (!s.ok()) {
    LOG(ERROR) << "Cannot save dictionary: " << s;
    // The dialog stays open; a second OK must not add the word twice.
    dic->mutable_entries()->RemoveLast();
    // What is on disk may have changed meanwhile (a file put back after it
    // was removed): read it again before the next save, never save over it.
    needs_reload_ = true;
    return SAVE_FAILURE;
  }

  if (!client_->PingServer()) {
    LOG(WARNING) << "Server is not running. Do nothing";
    return saved;
  }

#ifndef __APPLE__
  // Update server version if need be.
  if (!client_->CheckVersionOrRestartServer()) {
    LOG(ERROR) << "CheckVersionOrRestartServer failed";
    return saved;
  }
#endif  // __APPLE__

  if (!client_->Reload()) {
    LOG(ERROR) << "Reload command failed";
    return saved;
  }

  return saved;
}

WordRegisterDialog::ErrorCode WordRegisterDialog::ReloadDictionaries() {
  // The placeholder shown while the file could not be read is an item
  // without an id; with none chosen there is no item at all.
  const bool placeholder =
      DictionarycomboBox->currentIndex() >= 0 &&
      !DictionarycomboBox->currentData(kIdRole).isValid();
  const QVariant chosen_id = DictionarycomboBox->currentData(kIdRole);
  const QByteArray chosen_name =
      DictionarycomboBox->currentData(kNameRole).toByteArray();
  const QString chosen_text = DictionarycomboBox->currentText();
  const absl::Status s = storage_->Load();
  if (!s.ok() && !absl::IsNotFound(s)) {
    LOG(WARNING) << "UserDictionaryStorage::Load() failed: " << s;
    // What is in memory may be only part of the file: never save it over the
    // file. Let go, so the dictionary tool can open it; the next OK takes it
    // and reads it again.
    ForgetFailedLoad();
    storage_->UnLock();
    locked_ = false;
    return DICTIONARY_UNREADABLE;
  }
  needs_reload_ = false;
  // Only what this read found counts for the "was empty" note.
  empty_file_note_ = false;
  if (absl::IsNotFound(s) && load_failed_) {
    // The file could not be read and is now gone. Nothing of it is in memory
    // (ForgetFailedLoad), so the word goes into a new dictionary, once the
    // owner was told and pressed OK again.
    load_failed_ = false;
    const QString name = tr("User Dictionary 1");
    if (!storage_->CreateDictionary(name.toStdString()).ok()) {
      LOG(ERROR) << "Failed to create a new dictionary.";
      needs_reload_ = true;
      return DICTIONARY_UNREADABLE;
    }
    FillDictionaryList();
    DictionarycomboBox->setCurrentIndex(0);
    UpdateUIStatus();
    // The next OK reads again: a file put back meanwhile is never saved over.
    needs_reload_ = true;
    made_up_dictionary_ = true;
    return DICTIONARY_FILE_REMOVED;
  }
  // A missing file after a good read is not an error: nothing on disk can be
  // lost, and what is in memory is kept.
  load_failed_ = false;
  // The new dictionary made after the file was removed is not in a file that
  // is back now.
  const bool made_up = made_up_dictionary_ && s.ok();
  made_up_dictionary_ = made_up_dictionary_ && !s.ok();
  if (storage_->dictionaries_size() == 0) {
    // Another window deleted every dictionary: as when the dialog opens.
    const QString name = tr("User Dictionary 1");
    if (!storage_->CreateDictionary(name.toStdString()).ok()) {
      LOG(ERROR) << "Failed to create a new dictionary.";
      needs_reload_ = true;
      return DICTIONARY_UNREADABLE;
    }
    empty_file_note_ = s.ok();
  }
  FillDictionaryList();
  const int found = placeholder || made_up || !chosen_id.isValid()
                        ? kNoDictionary
                        : FindDictionary(chosen_id, chosen_name);
  const int index = found < 0 ? -1 : found;
  // None is chosen if the chosen one is gone or cannot be told apart: OK
  // stays off until one is.
  DictionarycomboBox->setCurrentIndex(index);
  UpdateDictionaryStyle();
  UpdateUIStatus();
  if (found == kAmbiguousDictionary) {
    gone_dictionary_ = chosen_text;
    return DICTIONARY_AMBIGUOUS;
  }
  if (index < 0 && (placeholder || made_up)) {
    // It was never a dictionary of the file: no name to report.
    gone_dictionary_.clear();
    return DICTIONARY_GONE;
  }
  if (index < 0 && chosen_id.isValid()) {
    gone_dictionary_ = chosen_text;
    return DICTIONARY_GONE;
  }
  return SAVE_SUCCESS;
}

void WordRegisterDialog::FillDictionaryList() {
  const QSignalBlocker blocker(DictionarycomboBox);
  DictionarycomboBox->clear();
  for (const auto& dictionary : storage_->GetProto().dictionaries()) {
    const QString name = QString::fromStdString(dictionary.name());
    // A name of only spaces, or none, would be a blank row.
    const bool unnamed = name.trimmed().isEmpty();
    const int index = DictionarycomboBox->count();
    DictionarycomboBox->addItem(unnamed ? tr("(no name)") : name);
    DictionarycomboBox->setItemData(
        index, QVariant::fromValue<qulonglong>(dictionary.id()), kIdRole);
    DictionarycomboBox->setItemData(
        index, QByteArray::fromStdString(dictionary.name()), kNameRole);
    if (unnamed) {
      MarkPlaceholder(index);
    } else {
      // Upright even when the list opens with a placeholder chosen (the
      // closed box, whose font the list takes, is italic then).
      QFont upright;
      upright.setItalic(false);
      DictionarycomboBox->setItemData(index, upright, Qt::FontRole);
    }
  }
}

void WordRegisterDialog::MarkPlaceholder(const int index) {
  QFont font;
  font.setItalic(true);
  DictionarycomboBox->setItemData(index, true, kPlaceholderRole);
  DictionarycomboBox->setItemData(index, font, Qt::FontRole);
  DictionarycomboBox->setItemData(
      index, DictionarycomboBox->palette().brush(QPalette::PlaceholderText),
      Qt::ForegroundRole);
}

void WordRegisterDialog::UpdateDictionaryStyle() {
  if (!DictionarycomboBox->currentData(kPlaceholderRole).toBool()) {
    // Inherit again, so the window's light or dark colours apply.
    DictionarycomboBox->setFont(QFont());
    DictionarycomboBox->setPalette(QPalette());
    return;
  }
  QFont font;
  font.setItalic(true);
  DictionarycomboBox->setFont(font);
  const QBrush grey =
      DictionarycomboBox->palette().brush(QPalette::PlaceholderText);
  QPalette palette;
  palette.setBrush(QPalette::ButtonText, grey);
  palette.setBrush(QPalette::Text, grey);
  DictionarycomboBox->setPalette(palette);
}

int WordRegisterDialog::FindDictionary(const QVariant& id,
                                       const QByteArray& name) const {
  int by_id = kNoDictionary;
  int by_name = kNoDictionary;
  for (int i = 0; i < DictionarycomboBox->count(); ++i) {
    if (DictionarycomboBox->itemData(i, kIdRole) == id) {
      by_id = by_id == kNoDictionary ? i : kAmbiguousDictionary;
    }
    if (DictionarycomboBox->itemData(i, kNameRole).toByteArray() == name) {
      by_name = by_name == kNoDictionary ? i : kAmbiguousDictionary;
    }
  }
  if (by_id >= 0) {
    return by_id;
  }
  // No dictionary has the id (new ids were made up at this read), or more
  // than one has it: the name decides, if only one has it.
  if (by_name >= 0) {
    return by_name;
  }
  return by_id == kAmbiguousDictionary ? kAmbiguousDictionary : by_name;
}

void WordRegisterDialog::ForgetFailedLoad() {
  storage_->GetProto().Clear();
  load_failed_ = true;
}

QString WordRegisterDialog::ReloadProblemMessage(const ErrorCode code) const {
  if (code == DICTIONARY_AMBIGUOUS) {
    return tr("More than one dictionary now matches \"%1\", so the word is "
              "not saved yet: choose a dictionary, then press OK again.")
        .arg(gone_dictionary_);
  }
  if (code == DICTIONARY_FILE_REMOVED) {
    return tr("The user dictionary file was removed. The word is not saved "
              "yet: it will go into a new dictionary, \"%1\". Press OK again "
              "to save it.")
        .arg(tr("User Dictionary 1"));
  }
  if (code == DICTIONARY_GONE && gone_dictionary_.isEmpty()) {
    return tr("The user dictionary can be read again. The word is not saved "
              "yet: choose a dictionary, then press OK again.");
  }
  if (code == DICTIONARY_GONE) {
    return tr("The dictionary \"%1\" was deleted or renamed in another "
              "window. The word is not saved yet: choose a dictionary, then "
              "press OK again.")
        .arg(gone_dictionary_);
  }
  return tr("The user dictionary could not be read, so the word is not saved "
            "yet and the file is left as it is. Check the dictionary with "
            "\"Edit user dictionary\", then press OK again.");
}

QString WordRegisterDialog::TooBigMessage() const {
  return tr("The word is saved, but the user dictionary is now larger than "
            "256 MB. Remove words you no longer need with \"Edit user "
            "dictionary\".");
}

QString WordRegisterDialog::EmptyFileMessage() const {
  return tr("The user dictionary was empty, so a new dictionary, \"%1\", "
            "was made. The word is saved in it.")
      .arg(tr("User Dictionary 1"));
}

QString WordRegisterDialog::WordNotSavedYetMessage() const {
  return tr("Another window is using the user dictionary. The word is not "
            "saved yet: close that window, then press OK again.");
}

void WordRegisterDialog::LaunchDictionaryTool() {
  storage_->UnLock();
  locked_ = false;
  needs_reload_ = true;
  if (!client_->LaunchTool("dictionary_tool", "")) {
    LOG(ERROR) << "Failed to launch dictionary_tool";
    // Take the dictionary back, with what another window may have saved
    // while it was let go. If another window holds it now, or the file cannot
    // be read, the dialog stays open with the typed word and OK tries again.
    QString message = tr("Could not open \"Edit user dictionary\".");
    locked_ = storage_->Lock();
    if (!locked_) {
      message += QStringLiteral("\n") + WordNotSavedYetMessage();
    } else if (const ErrorCode reloaded = ReloadDictionaries();
               reloaded != SAVE_SUCCESS) {
      message += QStringLiteral("\n") + ReloadProblemMessage(reloaded);
    }
    QMessageBox::warning(this, window_title_, message);
    return;
  }
  QWidget::close();
}

QString WordRegisterDialog::GetReading(const QString& str) {
  if (str.isEmpty()) {
    LOG(ERROR) << "given string is empty";
    return QLatin1String("");
  }

  if (str.size() >= kMaxReverseConversionLength) {
    LOG(ERROR) << "too long input";
    return QLatin1String("");
  }

  commands::Output output;
  {
    commands::KeyEvent key;
    key.set_special_key(commands::KeyEvent::ON);
    if (!client_->SendKey(key, &output)) {
      LOG(ERROR) << "SendKey failed";
      return QLatin1String("");
    }

    commands::SessionCommand command;
    command.set_type(commands::SessionCommand::CONVERT_REVERSE);
    command.set_text(str.toStdString());

    if (!client_->SendCommand(command, &output)) {
      LOG(ERROR) << "SendCommand failed";
      return QLatin1String("");
    }

    commands::Output dummy_output;
    command.set_type(commands::SessionCommand::REVERT);
    client_->SendCommand(command, &dummy_output);
  }

  if (!output.has_preedit()) {
    LOG(ERROR) << "No preedit";
    return QLatin1String("");
  }

  std::string key;
  for (const commands::Preedit::Segment& segment : output.preedit().segment()) {
    if (!segment.has_key()) {
      LOG(ERROR) << "No segment";
      return QLatin1String("");
    }
    key.append(segment.key());
  }

  if (key.empty() || !user_dictionary::IsValidReading(key)) {
    LOG(WARNING) << "containing invalid characters";
    return QLatin1String("");
  }

  return QString::fromUtf8(key.c_str());
}

// Get default value from Clipboard
void WordRegisterDialog::SetDefaultEntryFromClipboard() {
  if (QApplication::clipboard() == nullptr) {
    return;
  }
  CopyCurrentSelectionToClipboard();
  const QString value = TrimValue(QApplication::clipboard()->text());
  WordlineEdit->setText(value);
  ReadinglineEdit->setText(GetReading(value));
}

void WordRegisterDialog::CopyCurrentSelectionToClipboard() {
#ifdef _WIN32
  const HWND foreground_window = ::GetForegroundWindow();
  if (foreground_window == nullptr) {
    LOG(ERROR) << "GetForegroundWindow() failed: " << ::GetLastError();
    return;
  }

  const DWORD thread_id =
      ::GetWindowThreadProcessId(foreground_window, nullptr);

  if (!::AttachThreadInput(::GetCurrentThreadId(), thread_id, TRUE)) {
    LOG(ERROR) << "AttachThreadInput failed: " << ::GetLastError();
    return;
  }

  const HWND focus_window = ::GetFocus();

  ::AttachThreadInput(::GetCurrentThreadId(), thread_id, FALSE);

  if (focus_window == nullptr || !::IsWindow(focus_window)) {
    LOG(WARNING) << "No focus window";
    return;
  }

  constexpr DWORD kSendMessageTimeout = 10 * 1000;  // 10sec.
  const LRESULT send_result = ::SendMessageTimeout(
      focus_window, WM_COPY, 0, 0, SMTO_NORMAL, kSendMessageTimeout, nullptr);
  if (send_result == 0) {
    LOG(ERROR) << "SendMessageTimeout() failed: " << ::GetLastError();
  }
#endif  // _WIN32
}

bool WordRegisterDialog::SetDefaultEntryFromEnvironmentVariable() {
  const QString entry = TrimValue(GetEnv(mozc::kWordRegisterEnvironmentName));
  if (entry.isEmpty()) {
    return false;
  }
  WordlineEdit->setText(entry);

  QString reading_string =
      TrimValue(GetEnv(mozc::kWordRegisterEnvironmentReadingName));
  if (reading_string.isEmpty()) {
    reading_string = GetReading(entry);
  }
  ReadinglineEdit->setText(reading_string);

  return true;
}

QString WordRegisterDialog::TrimValue(const QString& str) const {
  return str.trimmed()
      .replace(QLatin1Char('\r'), QLatin1String(""))
      .replace(QLatin1Char('\n'), QLatin1String(""));
}

void WordRegisterDialog::EnableIME() {
#ifdef _WIN32
  // TODO(taku): implement it for other platform.
  HIMC himc = ::ImmGetContext(reinterpret_cast<HWND>(winId()));
  if (himc != nullptr) {
    ::ImmSetOpenStatus(himc, TRUE);
  }
#endif  // _WIN32
}
}  // namespace gui
}  // namespace mozc

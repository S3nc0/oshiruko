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

#ifndef MOZC_GUI_WORD_REGISTER_DIALOG_WORD_REGISTER_DIALOG_H_
#define MOZC_GUI_WORD_REGISTER_DIALOG_WORD_REGISTER_DIALOG_H_

#include <QDialog>
#include <QString>
#include <QtGui>
#include <memory>

#include "data_manager/pos_list_provider.h"
#include "dictionary/user_dictionary_storage.h"
#include "gui/word_register_dialog/ui_word_register_dialog.h"

namespace mozc {

namespace client {
class ClientInterface;
}  // namespace client

namespace gui {
class WordRegisterDialog : public QDialog, private Ui::WordRegisterDialog {
  Q_OBJECT;

 public:
  WordRegisterDialog();
  ~WordRegisterDialog() override;

  bool IsAvailable() const;

 protected slots:
  void Clicked(QAbstractButton* button);
  void LineEditChanged(const QString& str);
  void CompleteReading();
  void LaunchDictionaryTool();

 private:
  enum ErrorCode {
    SAVE_SUCCESS,
    SAVE_FAILURE,
    INVALID_KEY,
    INVALID_VALUE,
    EMPTY_KEY,
    EMPTY_VALUE,
    FATAL_ERROR,
    // Another window holds the user dictionary; nothing was saved.
    DICTIONARY_IN_USE,
    // The user dictionary could not be read again after it was taken back;
    // nothing was saved, so the file is left as it is.
    DICTIONARY_UNREADABLE,
    // The chosen dictionary was deleted or renamed in another window, or none
    // is chosen; nothing was saved.
    DICTIONARY_GONE,
    // Saved, but the file is over the size warning limit (256 MB).
    SAVED_BUT_TOO_BIG,
    // The file was removed after it could not be read: a new dictionary is
    // chosen for the word, and nothing was saved yet.
    DICTIONARY_FILE_REMOVED,
    // More than one dictionary matches the chosen one (the same id, or the
    // same name in a file without ids); none is chosen, nothing was saved.
    DICTIONARY_AMBIGUOUS
  };

  ErrorCode SaveEntry();

  // Reads the user dictionary again after taking it back, refills the
  // Dictionary list and selects the chosen dictionary by name. Returns
  // SAVE_SUCCESS, DICTIONARY_UNREADABLE (the dictionary is let go again, so
  // nothing can save over the file), DICTIONARY_GONE (no dictionary is
  // selected, which turns OK off until one is chosen, and gone_dictionary_
  // holds the old name), DICTIONARY_AMBIGUOUS (likewise) or
  // DICTIONARY_FILE_REMOVED.
  ErrorCode ReloadDictionaries();

  // Item data of the Dictionary list: the dictionary id, the name as stored
  // (bytes, maybe not UTF-8), and whether the text is a placeholder instead of
  // a stored name.
  static constexpr int kIdRole = Qt::UserRole;
  static constexpr int kNameRole = Qt::UserRole + 1;
  static constexpr int kPlaceholderRole = Qt::UserRole + 2;

  // Fills the Dictionary list from storage_. The text shown for an empty name
  // is a placeholder; the name on disk is not changed.
  void FillDictionaryList();

  // Shows item `index` of the Dictionary list as a placeholder: italic and
  // grey, so it cannot be taken for a dictionary name.
  void MarkPlaceholder(int index);

  // Shows the closed Dictionary list like its current item.
  void UpdateDictionaryStyle();

  // The item of the only dictionary with `id`, or, when no or more than one
  // dictionary has it (a file without ids gets new ones at each read; a
  // damaged or edited file may repeat one), of the only dictionary named
  // `name`. kNoDictionary if none matches, kAmbiguousDictionary if more than
  // one does.
  static constexpr int kNoDictionary = -1;
  static constexpr int kAmbiguousDictionary = -2;
  int FindDictionary(const QVariant& id, const QByteArray& name) const;

  // Forgets what a failed Load() left in memory: it may be only part of the
  // file, so it is never shown or saved.
  void ForgetFailedLoad();

  // The message for DICTIONARY_UNREADABLE, DICTIONARY_GONE or
  // DICTIONARY_FILE_REMOVED or DICTIONARY_AMBIGUOUS.
  QString ReloadProblemMessage(ErrorCode code) const;

  // Says, after the save, that the file held no dictionary and that
  // "User Dictionary 1" was made for the word.
  QString EmptyFileMessage() const;

  // The message for SAVED_BUT_TOO_BIG.
  QString TooBigMessage() const;

  // Says that the typed word is not saved because another window holds the
  // user dictionary, and what to do.
  QString WordNotSavedYetMessage() const;

  void UpdateUIStatus();

  // Copy the current selected text on the foreground window
  // to clipboard. This method should be invoked before
  // the word register form is activated.
  // Seems that both ATOK and MS-IME use a clipboard to
  // copy the selected text to the word register dialog.
  // Clipboard seems to be the most robust mechanism to know
  // the selected text. It works on almost all applications.
  // TODO(all): Mac version is not available.
  void CopyCurrentSelectionToClipboard();

  // Load text from clipboard.
  void SetDefaultEntryFromClipboard();

  // Load text from environment variable.  Currently this method is
  // tested only on Mac OSX and Windows.
  // Return false if source environment variable is not found.
  bool SetDefaultEntryFromEnvironmentVariable();

  // Return reading of value with reverse conversion feature.
  QString GetReading(const QString& str);

  // remove "\n" "\r" from |value|.
  // remove whitespace from the start and the end.
  QString TrimValue(const QString& str) const;

  // turn on IME.
  // When the dialog is shown, it is better to turn on IME.
  void EnableIME();

  bool is_available_;
  // Whether this dialog holds the lock of the user dictionary. It lets go
  // while the dictionary tool is launched.
  bool locked_ = false;
  // Whether the dictionary was let go since it was last read: it must be read
  // again before the word is added, since another window may have changed it.
  bool needs_reload_ = false;
  // The chosen dictionary that a reload did not find.
  QString gone_dictionary_;
  // Whether the last Load() failed (not just a missing file). What it read
  // was cleared; if the file is then gone, the word goes into a new
  // dictionary only after the owner was told.
  bool load_failed_ = false;
  // Whether "User Dictionary 1" was made because the file held no
  // dictionary when it was last read: said once, after the save.
  bool empty_file_note_ = false;
  // Whether the chosen dictionary was made after the file was removed: if
  // the file is back at the next read, it is not a dictionary of the file.
  bool made_up_dictionary_ = false;
  std::unique_ptr<UserDictionaryStorage> storage_;
  std::unique_ptr<client::ClientInterface> client_;
  QString window_title_;
  const PosListProvider pos_list_provider_;
};

}  // namespace gui
}  // namespace mozc

#endif  // MOZC_GUI_WORD_REGISTER_DIALOG_WORD_REGISTER_DIALOG_H_

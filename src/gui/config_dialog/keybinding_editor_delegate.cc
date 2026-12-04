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

#include "gui/config_dialog/keybinding_editor_delegate.h"

#include <QPointer>
#include <QPushButton>
#include <QtGui>

#include "absl/log/check.h"
#include "gui/config_dialog/keybinding_editor.h"

namespace mozc {
namespace gui {

// The button that opens the key dialog inside the table cell. The dialog is a
// child of the button, so Qt's parent-child tree is its only owner: it goes
// away with the button, and a QPointer reads null if something else deletes
// it first.
class KeyBindingEditorTriggerButton : public QPushButton {
 public:
  explicit KeyBindingEditorTriggerButton(QWidget *parent)
      : QPushButton(parent), editor_(new KeyBindingEditor(this, this)) {
    editor_->setModal(true);  // create a modal dialog
    setFocusProxy(editor_.data());
    connect(this, SIGNAL(clicked()), editor_.data(), SLOT(show()));
  }

  // Null when the dialog has been deleted.
  KeyBindingEditor *mutable_editor() { return editor_.data(); }

 private:
  QPointer<KeyBindingEditor> editor_;
};

namespace {

// The button of the key dialog that sent the signal, or null when the slot
// was not called by a key dialog that still belongs to a button.
KeyBindingEditorTriggerButton *TriggerButtonOfSender(QObject *sender) {
  KeyBindingEditor *editor = qobject_cast<KeyBindingEditor *>(sender);
  if (editor == nullptr) {
    return nullptr;
  }
  return static_cast<KeyBindingEditorTriggerButton *>(
      editor->mutable_trigger_parent());
}

}  // namespace

KeyBindingEditorDelegate::KeyBindingEditorDelegate(QObject *parent)
    : QItemDelegate(parent) {}

QWidget *KeyBindingEditorDelegate::createEditor(
    QWidget *parent, const QStyleOptionViewItem &option,
    const QModelIndex &index) const {
  KeyBindingEditorTriggerButton *button =
      new KeyBindingEditorTriggerButton(parent);
  CHECK(button);
  KeyBindingEditor *editor = button->mutable_editor();
  CHECK(editor);
  connect(editor, SIGNAL(accepted()), this, SLOT(CommitAndCloseEditor()));
  connect(editor, SIGNAL(rejected()), this, SLOT(CloseEditor()));
  return button;
}

void KeyBindingEditorDelegate::setEditorData(QWidget *editor,
                                             const QModelIndex &index) const {
  const QString str = index.model()->data(index, Qt::EditRole).toString();
  KeyBindingEditorTriggerButton *button =
      static_cast<KeyBindingEditorTriggerButton *>(editor);
  if (button == nullptr) {
    return;
  }
  button->setText(str);
  if (KeyBindingEditor *key_editor = button->mutable_editor()) {
    key_editor->SetBinding(str);
  }
}

void KeyBindingEditorDelegate::setModelData(QWidget *editor,
                                            QAbstractItemModel *model,
                                            const QModelIndex &index) const {
  KeyBindingEditorTriggerButton *button =
      static_cast<KeyBindingEditorTriggerButton *>(editor);
  if (model == nullptr || button == nullptr) {
    return;
  }
  KeyBindingEditor *key_editor = button->mutable_editor();
  if (key_editor == nullptr) {
    return;
  }
  model->setData(index, key_editor->GetBinding(), Qt::EditRole);
}

void KeyBindingEditorDelegate::updateEditorGeometry(
    QWidget *editor, const QStyleOptionViewItem &option,
    const QModelIndex &index) const {
  if (editor == nullptr) {
    return;
  }
  editor->setGeometry(option.rect);
}

void KeyBindingEditorDelegate::CommitAndCloseEditor() {
  KeyBindingEditorTriggerButton *button = TriggerButtonOfSender(sender());
  if (button == nullptr) {
    return;
  }
  emit commitData(button);
  emit closeEditor(button);
}

void KeyBindingEditorDelegate::CloseEditor() {
  KeyBindingEditorTriggerButton *button = TriggerButtonOfSender(sender());
  if (button == nullptr) {
    return;
  }
  emit closeEditor(button);
}
}  // namespace gui
}  // namespace mozc

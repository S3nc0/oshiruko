// Copyright 2010-2021, Google Inc.
// All rights reserved.

#include "gui/config_dialog/command_sequence_delegate.h"

#include <QAbstractItemModel>
#include <QKeyEvent>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QMouseEvent>
#include <QWidget>

#include "gui/config_dialog/command_sequence_editor_dialog.h"

namespace mozc {
namespace gui {

CommandSequenceDelegate::CommandSequenceDelegate(QObject* parent)
    : QItemDelegate(parent) {}

void CommandSequenceDelegate::SetCommandList(
    const QStringList& raw_commands,
    const QHash<QString, QString>& raw_to_display) {
  raw_commands_ = raw_commands;
  raw_to_display_ = raw_to_display;
}

QWidget* CommandSequenceDelegate::createEditor(
    QWidget* parent,
    const QStyleOptionViewItem& option,
    const QModelIndex& index) const {
  Q_UNUSED(option);

  OpenCommandSequenceEditor(
      parent, const_cast<QAbstractItemModel*>(index.model()), index);
  return nullptr;
}

bool CommandSequenceDelegate::editorEvent(
    QEvent* event, QAbstractItemModel* model,
    const QStyleOptionViewItem& option, const QModelIndex& index) {
  if (event == nullptr || model == nullptr || !index.isValid()) {
    return false;
  }

  switch (event->type()) {
    // A single click only selects the cell: the dialog opens on a double
    // click or from the keyboard (below), and at most once for each of them.
    case QEvent::MouseButtonDblClick:
      return OpenCommandSequenceEditor(
          const_cast<QWidget*>(option.widget), model, index);

    case QEvent::KeyPress: {
      QKeyEvent* key_event = static_cast<QKeyEvent*>(event);
      switch (key_event->key()) {
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Space:
        case Qt::Key_F2:
          return OpenCommandSequenceEditor(
              const_cast<QWidget*>(option.widget), model, index);
        default:
          break;
      }
      break;
    }

    default:
      break;
  }

  return QItemDelegate::editorEvent(event, model, option, index);
}

bool CommandSequenceDelegate::OpenCommandSequenceEditor(
    QWidget* parent, QAbstractItemModel* model,
    const QModelIndex& index) const {
  if (model == nullptr || !index.isValid()) {
    return false;
  }

  // Only one dialog at a time: a second event that arrives while the dialog
  // runs its own event loop must not open another.
  if (dialog_open_) {
    return true;
  }

  // The dialog runs a nested event loop, and the model can change in it (a
  // row removed, the table sorted by the command column). Keep the cell by a
  // persistent index and the model by a guarded pointer.
  const QPersistentModelIndex persistent_index(index);
  const QPointer<QAbstractItemModel> guarded_model(model);

  QString raw_sequence = index.data(Qt::UserRole).toString();
  if (raw_sequence.isEmpty()) {
    raw_sequence = index.data(Qt::EditRole).toString();
  }

  CommandSequenceEditorDialog dialog(raw_commands_, raw_to_display_, parent);
  dialog.SetCommandSequence(raw_sequence);

  dialog_open_ = true;
  const int result = dialog.exec();
  dialog_open_ = false;
  if (result != QDialog::Accepted) {
    return true;
  }
  if (guarded_model.isNull() || !persistent_index.isValid()) {
    // The cell is gone: there is nothing to store the sequence in.
    return true;
  }

  const QString new_raw_sequence = dialog.command_sequence();
  const QString new_display_text = dialog.display_text();

  guarded_model->setData(persistent_index, new_display_text, Qt::EditRole);
  guarded_model->setData(persistent_index, new_raw_sequence, Qt::UserRole);
  return true;
}

}  // namespace gui
}  // namespace mozc

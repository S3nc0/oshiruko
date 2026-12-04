// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

// Tests of the item delegates of the keymap editor and the Fullwidth/Halfwidth
// table. They run in the binary of config_dialog_appearance_test (one offscreen
// QApplication for all tests), drive the widgets with Qt-level events and
// direct calls, and never post native key events.

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QImage>
#include <QEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QObject>
#include <QPointer>
#include <QPushButton>
#include <QString>
#include <QStringList>
#include <QTableWidget>
#include <QTimer>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>

#include "gui/config_dialog/command_sequence_editor_dialog.h"
#include "gui/config_dialog/keybinding_editor.h"
#include "gui/config_dialog/keybinding_editor_delegate.h"
#include "gui/config_dialog/keymap_editor.h"
#include "testing/gunit.h"

namespace mozc {
namespace gui {
namespace {

// Qt messages (warnings) printed while a test runs.
QStringList* g_messages = nullptr;

void RecordMessage(QtMsgType, const QMessageLogContext&, const QString& text) {
  if (g_messages != nullptr) {
    g_messages->append(text);
  }
}

// Closes the command sequence dialogs that a nested event loop opens, and
// counts them. |on_open| runs while a dialog is open; it may change the
// dialog and the model, and then accepts or rejects the dialog.
class DialogWatcher : public QObject {
 public:
  using Action = std::function<void(CommandSequenceEditorDialog*)>;

  explicit DialogWatcher(Action on_open) : on_open_(std::move(on_open)) {
    timer_.setInterval(5);
    connect(&timer_, &QTimer::timeout, this, &DialogWatcher::Poll);
    timer_.start();
  }
  int opened() const { return opened_; }

 private:
  void Poll() {
    for (QWidget* widget : QApplication::topLevelWidgets()) {
      auto* dialog = qobject_cast<CommandSequenceEditorDialog*>(widget);
      if (dialog == nullptr || !dialog->isVisible() || dialog == last_) {
        continue;
      }
      last_ = dialog;
      ++opened_;
      if (on_open_) {
        on_open_(dialog);
      } else {
        dialog->reject();
      }
    }
  }

  Action on_open_;
  QTimer timer_;
  int opened_ = 0;
  QPointer<CommandSequenceEditorDialog> last_;
};

class EditorDelegatesTest : public ::testing::Test {
 protected:
  void SetUp() override {
    messages_.clear();
    g_messages = &messages_;
    previous_handler_ = qInstallMessageHandler(RecordMessage);

    editor_ = std::make_unique<KeyMapEditorDialog>(nullptr);
    ASSERT_TRUE(editor_->LoadFromString(
        "status\tkey\tcommand\n"
        "Composition\tCtrl a\tMoveCursorToBeginning\n"
        "Composition\tCtrl e\tMoveCursorToEnd\n"
        "Conversion\tCtrl n\tSegmentFocusRight\n"));
    table_ = editor_->findChild<QTableWidget*>("editorTableWidget");
    ASSERT_NE(nullptr, table_);
    editor_->resize(700, 400);
    editor_->show();
    QApplication::processEvents();
    ASSERT_EQ(3, table_->rowCount());
  }

  void TearDown() override {
    editor_.reset();
    qInstallMessageHandler(previous_handler_);
    g_messages = nullptr;
  }

  QPoint CenterOf(int row, int column) const {
    return table_->visualRect(table_->model()->index(row, column)).center();
  }

  void SendMouse(QEvent::Type type, const QPoint& pos) {
    const bool pressed =
        type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick;
    QMouseEvent event(type, QPointF(pos), QPointF(table_->viewport()->mapToGlobal(pos)),
                      Qt::LeftButton, pressed ? Qt::LeftButton : Qt::NoButton,
                      Qt::NoModifier);
    QApplication::sendEvent(table_->viewport(), &event);
  }

  void Click(int row, int column) {
    const QPoint pos = CenterOf(row, column);
    SendMouse(QEvent::MouseButtonPress, pos);
    SendMouse(QEvent::MouseButtonRelease, pos);
  }

  void DoubleClick(int row, int column) {
    const QPoint pos = CenterOf(row, column);
    SendMouse(QEvent::MouseButtonPress, pos);
    SendMouse(QEvent::MouseButtonRelease, pos);
    SendMouse(QEvent::MouseButtonDblClick, pos);
    SendMouse(QEvent::MouseButtonRelease, pos);
  }

  void PressKey(QWidget* widget, int key) {
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
    QApplication::sendEvent(widget, &press);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
    QApplication::sendEvent(widget, &release);
  }

  bool HasMessage(const QString& part) const {
    for (const QString& message : messages_) {
      if (message.contains(part)) {
        return true;
      }
    }
    return false;
  }

  QStringList messages_;
  QtMessageHandler previous_handler_ = nullptr;
  std::unique_ptr<KeyMapEditorDialog> editor_;
  QTableWidget* table_ = nullptr;
};

// ---------------------------------------------------------------------------
// BUG-06: ComboBoxDelegate

TEST_F(EditorDelegatesTest, ADropdownEditIsCommittedAndClosed) {
  QTableWidgetItem* item = table_->item(0, 0);
  ASSERT_NE(nullptr, item);
  const QString before = item->text();
  table_->setCurrentItem(item);
  table_->editItem(item);

  const QModelIndex index = table_->model()->index(0, 0);
  auto* combo = qobject_cast<QComboBox*>(table_->indexWidget(index));
  ASSERT_NE(nullptr, combo) << "the Mode cell did not open a dropdown";
  EXPECT_FALSE(HasMessage("No such signal"));

  // Choose another entry the way the user does: the arrow key on the
  // dropdown, which emits QComboBox::activated.
  combo->setFocus();
  const int target = combo->currentIndex() == 0 ? 1 : 0;
  while (combo->currentIndex() != target) {
    PressKey(combo, target == 0 ? Qt::Key_Up : Qt::Key_Down);
  }
  QApplication::processEvents();

  EXPECT_EQ(nullptr, table_->indexWidget(index))
      << "the dropdown stays open after a choice";
  EXPECT_NE(before, table_->item(0, 0)->text()) << "the choice is not stored";
  EXPECT_FALSE(HasMessage("No such signal"));
  EXPECT_FALSE(HasMessage("editing failed"));
}

TEST_F(EditorDelegatesTest, OpeningADropdownDoesNotCommitByItself) {
  QTableWidgetItem* item = table_->item(1, 0);
  const QString before = item->text();
  table_->setCurrentItem(item);
  table_->editItem(item);
  QApplication::processEvents();

  const QModelIndex index = table_->model()->index(1, 0);
  EXPECT_NE(nullptr, table_->indexWidget(index))
      << "filling the dropdown must not close it";
  EXPECT_EQ(before, table_->item(1, 0)->text());
}

// ---------------------------------------------------------------------------
// BUG-11: CommandSequenceDelegate

TEST_F(EditorDelegatesTest, ASingleClickOnTheCommandOnlySelects) {
  DialogWatcher watcher(nullptr);
  Click(0, 2);
  QApplication::processEvents();

  EXPECT_EQ(0, watcher.opened()) << "a click opened the command dialog";
  EXPECT_EQ(0, table_->currentRow());
}

TEST_F(EditorDelegatesTest, ADoubleClickOpensTheCommandDialogOnce) {
  DialogWatcher watcher(nullptr);
  DoubleClick(1, 2);
  QApplication::processEvents();

  EXPECT_EQ(1, watcher.opened());
}

TEST_F(EditorDelegatesTest, TheEditedRowIsFoundAgainAfterTheModelChanged) {
  QTableWidgetItem* edited = table_->item(1, 2);
  ASSERT_NE(nullptr, edited);
  const QString other_before = table_->item(2, 2)->data(Qt::UserRole).toString();

  // While the dialog is open, the row above is removed: a plain QModelIndex
  // of row 1 now names another row.
  DialogWatcher watcher([this](CommandSequenceEditorDialog* dialog) {
    table_->removeRow(0);
    dialog->SetCommandSequence("Backspace");
    dialog->accept();
  });
  DoubleClick(1, 2);
  QApplication::processEvents();

  ASSERT_EQ(1, watcher.opened());
  EXPECT_EQ("Backspace", edited->data(Qt::UserRole).toString())
      << "the edit did not reach the row that was edited";
  // The row that moved up to the place of the old index is not touched.
  EXPECT_EQ(other_before, table_->item(1, 2)->data(Qt::UserRole).toString());
}

TEST_F(EditorDelegatesTest, TheEditedRowIsFoundAgainAfterTheTableWasSorted) {
  table_->sortByColumn(2, Qt::AscendingOrder);
  QApplication::processEvents();
  // MoveCursorToBeginning, MoveCursorToEnd, SegmentFocusRight sort in this
  // order; a new text "Zzz" moves the edited row to the end.
  QTableWidgetItem* edited = table_->item(0, 2);
  const QString first_raw = edited->data(Qt::UserRole).toString();
  const QString second_raw = table_->item(1, 2)->data(Qt::UserRole).toString();
  const QString third_raw = table_->item(2, 2)->data(Qt::UserRole).toString();

  DialogWatcher watcher([](CommandSequenceEditorDialog* dialog) {
    dialog->SetCommandSequence("SegmentFocusRight|SegmentFocusRight");
    dialog->accept();
  });
  DoubleClick(0, 2);
  QApplication::processEvents();

  ASSERT_EQ(1, watcher.opened());
  EXPECT_EQ("SegmentFocusRight|SegmentFocusRight",
            edited->data(Qt::UserRole).toString());
  // The other two rows keep their own commands.
  QStringList raws;
  for (int row = 0; row < table_->rowCount(); ++row) {
    raws << table_->item(row, 2)->data(Qt::UserRole).toString();
  }
  EXPECT_TRUE(raws.contains(second_raw)) << raws.join(",").toStdString();
  EXPECT_TRUE(raws.contains(third_raw)) << raws.join(",").toStdString();
  EXPECT_FALSE(raws.contains(first_raw)) << raws.join(",").toStdString();
}

// ---------------------------------------------------------------------------
// BUG-04: KeyBindingEditorDelegate and its trigger button

TEST_F(EditorDelegatesTest, TheKeyEditorSlotsSurviveACallWithoutTheEditor) {
  KeyBindingEditorDelegate delegate;
  // A slot called directly has no sender(): it must do nothing.
  EXPECT_TRUE(QMetaObject::invokeMethod(&delegate, "CommitAndCloseEditor",
                                        Qt::DirectConnection));
  EXPECT_TRUE(QMetaObject::invokeMethod(&delegate, "CloseEditor",
                                        Qt::DirectConnection));
}

TEST_F(EditorDelegatesTest, TheKeyEditorDialogIsOwnedOnce) {
  QTableWidgetItem* item = table_->item(0, 1);
  table_->setCurrentItem(item);
  table_->editItem(item);
  const QModelIndex index = table_->model()->index(0, 1);
  QWidget* button = table_->indexWidget(index);
  ASSERT_NE(nullptr, button) << "the Key cell did not open an editor";
  auto* dialog = table_->viewport()->findChild<KeyBindingEditor*>();
  ASSERT_NE(nullptr, dialog);

  // Something other than the button deletes the key dialog first (the
  // dialog is also a child of the viewport). The button must cope: before the
  // fix its unique_ptr deletes the dialog a second time.
  delete dialog;
  editor_.reset();  // destroys the table, the button and what is left
  SUCCEED();
}

TEST_F(EditorDelegatesTest, TheKeyEditorStoresTheNewBinding) {
  QTableWidgetItem* item = table_->item(0, 1);
  table_->setCurrentItem(item);
  table_->editItem(item);
  const QModelIndex index = table_->model()->index(0, 1);
  QWidget* button = table_->indexWidget(index);
  ASSERT_NE(nullptr, button);
  auto* dialog = table_->viewport()->findChild<KeyBindingEditor*>();
  ASSERT_NE(nullptr, dialog);

  dialog->SetBinding("Ctrl x");
  dialog->accept();
  QApplication::processEvents();

  EXPECT_EQ("Ctrl x", table_->item(0, 1)->text().toStdString());
  EXPECT_EQ(nullptr, table_->indexWidget(index)) << "the editor stays open";
}

TEST_F(EditorDelegatesTest, CancellingTheKeyEditorClosesItAndKeepsTheBinding) {
  QTableWidgetItem* item = table_->item(0, 1);
  const QString before = item->text();
  table_->setCurrentItem(item);
  table_->editItem(item);
  const QModelIndex index = table_->model()->index(0, 1);
  ASSERT_NE(nullptr, table_->indexWidget(index));
  auto* dialog = table_->viewport()->findChild<KeyBindingEditor*>();
  ASSERT_NE(nullptr, dialog);

  dialog->reject();
  QApplication::processEvents();

  EXPECT_EQ(before, table_->item(0, 1)->text());
  EXPECT_EQ(nullptr, table_->indexWidget(index));
  // Closing the table now must not touch the dialog again.
  editor_.reset();
  SUCCEED();
}

// With OSHIRUKO_SNAPSHOT_DIR set, draws the editors to PNG files for a look by
// eye (the dropdown before and after a choice, the key dialog, the command
// dialog opened by a double click).
TEST_F(EditorDelegatesTest, Snapshots) {
  const char* dir = getenv("OSHIRUKO_SNAPSHOT_DIR");
  if (dir == nullptr || *dir == '\0') {
    GTEST_SKIP() << "OSHIRUKO_SNAPSHOT_DIR is not set";
  }
  QDir().mkpath(QString::fromUtf8(dir));
  const auto save = [&](QWidget* widget, const char* name) {
    QApplication::processEvents();
    const QString file =
        QStringLiteral("%1/%2.png").arg(QString::fromUtf8(dir)).arg(name);
    EXPECT_TRUE(widget->grab().save(file)) << file.toStdString();
  };

  save(editor_.get(), "keymap-1-start");
  Click(0, 2);
  save(editor_.get(), "keymap-2-after-click-on-command");

  QTableWidgetItem* mode = table_->item(1, 0);
  table_->setCurrentItem(mode);
  table_->editItem(mode);
  save(editor_.get(), "keymap-3-mode-dropdown-open");
  auto* combo = qobject_cast<QComboBox*>(
      table_->indexWidget(table_->model()->index(1, 0)));
  ASSERT_NE(nullptr, combo);
  combo->setFocus();
  PressKey(combo, Qt::Key_Down);
  QApplication::processEvents();
  save(editor_.get(), "keymap-4-mode-after-choice");

  DialogWatcher watcher([&](CommandSequenceEditorDialog* dialog) {
    save(dialog, "keymap-5-command-dialog");
    dialog->reject();
  });
  DoubleClick(2, 2);
  EXPECT_EQ(1, watcher.opened());

  QTableWidgetItem* key = table_->item(0, 1);
  table_->setCurrentItem(key);
  table_->editItem(key);
  save(editor_.get(), "keymap-6-key-cell-editor");
  auto* key_dialog = table_->viewport()->findChild<KeyBindingEditor*>();
  ASSERT_NE(nullptr, key_dialog);
  key_dialog->show();
  save(key_dialog, "keymap-7-key-dialog");
  key_dialog->SetBinding("Ctrl x");
  key_dialog->accept();
  save(editor_.get(), "keymap-8-key-after-ok");
}

}  // namespace
}  // namespace gui
}  // namespace mozc

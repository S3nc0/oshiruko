// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

// Closing a dialog safely while one of its editors is still open.
//
// Qt destroys a dialog in this order: the destructors of the dialog's own
// classes, then ~QWidget, which deletes the child widgets, and only then
// ~QObject, which removes the connections to the dialog. A child that emits a
// signal while it is deleted (an item editor that still has focus commits its
// text, so the list emits itemChanged) therefore still reaches the slots and
// lambdas of a dialog whose members are already gone, or lambdas that refer
// to local variables of a function that has returned.
//
// DisconnectChildrenFrom() removes every connection from the dialog's children
// to the dialog (slots, and lambdas whose context object is the dialog). Call
// it in the destructor of a dialog class, or keep a DisconnectChildrenOnExit
// next to a dialog that lives on the stack, declared right after it.

#ifndef MOZC_GUI_CONFIG_DIALOG_DIALOG_TEARDOWN_H_
#define MOZC_GUI_CONFIG_DIALOG_DIALOG_TEARDOWN_H_

#include <QObject>

namespace mozc {
namespace gui {

inline void DisconnectChildrenFrom(QObject* receiver) {
  if (receiver == nullptr) {
    return;
  }
  for (QObject* child : receiver->findChildren<QObject*>()) {
    QObject::disconnect(child, nullptr, receiver, nullptr);
  }
}

// Disconnects the children of a dialog from it when the scope ends. Declared
// right after a dialog on the stack, it runs after every local variable that
// was declared later is gone and before the dialog deletes its children.
class DisconnectChildrenOnExit {
 public:
  explicit DisconnectChildrenOnExit(QObject* receiver) : receiver_(receiver) {}
  DisconnectChildrenOnExit(const DisconnectChildrenOnExit&) = delete;
  DisconnectChildrenOnExit& operator=(const DisconnectChildrenOnExit&) = delete;
  ~DisconnectChildrenOnExit() { DisconnectChildrenFrom(receiver_); }

 private:
  QObject* receiver_;
};

}  // namespace gui
}  // namespace mozc

#endif  // MOZC_GUI_CONFIG_DIALOG_DIALOG_TEARDOWN_H_

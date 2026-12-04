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

#include "gui/dictionary_tool/find_dialog.h"

#include <QApplication>
#include <QColor>
#include <QEvent>
#include <QMessageBox>
#include <QPalette>
#include <QTableWidget>
#include <QtGui>
#include <algorithm>
#include <cmath>

#include "absl/log/check.h"
#include "absl/log/log.h"
#include "gui/base/util.h"

namespace mozc {
namespace gui {
namespace {

double LinearChannel(double c) {
  return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double RelativeLuminance(const QColor &color) {
  return 0.2126 * LinearChannel(color.redF()) +
         0.7152 * LinearChannel(color.greenF()) +
         0.0722 * LinearChannel(color.blueF());
}

double ContrastRatio(const QColor &a, const QColor &b) {
  const double l1 = RelativeLuminance(a);
  const double l2 = RelativeLuminance(b);
  return (std::max(l1, l2) + 0.05) / (std::min(l1, l2) + 0.05);
}

}  // namespace

FindDialog::FindDialog(QWidget *parent, QTableWidget *table)
    : QDialog(parent, Qt::WindowTitleHint | Qt::WindowSystemMenuHint),
      table_(table),
      highlight_active_(false),
      applying_highlight_(false) {
  setupUi(this);
  setModal(false);

  connect(QuerylineEdit, SIGNAL(textChanged(const QString &)), this,
          SLOT(LineEditChanged(const QString &)));
  connect(FindForwardpushButton, SIGNAL(clicked()), this, SLOT(FindForward()));
  connect(FindBackwardpushButton, SIGNAL(clicked()), this,
          SLOT(FindBackward()));
  connect(CancelpushButton, SIGNAL(clicked()), this, SLOT(close()));
  if (table_ != nullptr && table_->model() != nullptr) {
    connect(table_->model(), &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex &top_left,
                   const QModelIndex &bottom_right) {
              if (!last_index_.isValid()) {
                return;
              }
              if (last_index_.row() >= top_left.row() &&
                  last_index_.row() <= bottom_right.row() &&
                  last_index_.column() >= top_left.column() &&
                  last_index_.column() <= bottom_right.column()) {
                last_index_ = QPersistentModelIndex();
              }
            });
  }
  GuiUtil::ReplaceWidgetLabels(this);
}

void FindDialog::LineEditChanged(const QString &str) {
  last_index_ = QPersistentModelIndex();
  UpdateUIStatus();
}

void FindDialog::changeEvent(QEvent *event) {
  QDialog::changeEvent(event);
  if (event != nullptr &&
      (event->type() == QEvent::PaletteChange ||
       event->type() == QEvent::ApplicationPaletteChange ||
       event->type() == QEvent::ThemeChange) &&
      highlight_active_) {
    ApplyMatchHighlightStyle();
  }
}

void FindDialog::showEvent(QShowEvent *event) {
  QuerylineEdit->setFocus(Qt::OtherFocusReason);
  if (!QuerylineEdit->text().isEmpty()) {
    QuerylineEdit->selectAll();
  }
  FindForwardpushButton->setDefault(true);
  last_index_ = QPersistentModelIndex();
  UpdateUIStatus();
}

void FindDialog::closeEvent(QCloseEvent *event) {
  highlight_active_ = false;
  if (table_ != nullptr) {
    table_->setStyleSheet(QString());
  }
  last_index_ = QPersistentModelIndex();
}

void FindDialog::UpdateUIStatus() {
  const bool enabled = !QuerylineEdit->text().isEmpty();
  FindForwardpushButton->setEnabled(enabled);
  FindBackwardpushButton->setEnabled(enabled);
}

bool FindDialog::Match(const QString &query, int row, int column) {
  if (table_ == nullptr) {
    return false;
  }
  if (last_index_.isValid() && last_index_.row() == row &&
      last_index_.column() == column) {
    return false;
  }
  QTableWidgetItem *item = table_->item(row, column);
  if (item == nullptr) {
    return false;
  }
  const QString &value = item->text();
  return value.contains(query, Qt::CaseInsensitive);
}

void FindDialog::ApplyMatchHighlightStyle() {
  if (table_ == nullptr || applying_highlight_) {
    return;
  }
  applying_highlight_ = true;
  const QPalette base_palette =
      qApp != nullptr ? qApp->palette(table_) : table_->palette();
  const QColor bg = base_palette.color(QPalette::Active, QPalette::Highlight);
  QColor fg = base_palette.color(QPalette::Active, QPalette::HighlightedText);
  if (ContrastRatio(bg, fg) < 4.5) {
    const QColor white(Qt::white);
    const QColor black(Qt::black);
    fg = ContrastRatio(bg, white) >= ContrastRatio(bg, black) ? white : black;
  }
  const QString sheet =
      QStringLiteral("selection-background-color: %1; selection-color: %2;")
          .arg(bg.name(), fg.name());
  if (table_->styleSheet() != sheet) {
    table_->setStyleSheet(sheet);
  }
  applying_highlight_ = false;
}

void FindDialog::FindForward() {
  FindForwardpushButton->setDefault(true);
  Find(FORWARD);
}

void FindDialog::FindBackward() {
  FindBackwardpushButton->setDefault(true);
  Find(BACKWARD);
}

void FindDialog::Find(FindDialog::Direction direction) {
  const QString &query = QuerylineEdit->text();
  int matched_column = -1;
  int matched_row = -1;

  if (table_ != nullptr && table_->rowCount() > 0 && table_->columnCount() > 0) {
    const int max_column = std::min(table_->columnCount(), 2) - 1;
    int start_row = 0;
    int start_column = 0;
    if (direction == BACKWARD && table_->currentRow() < 0) {
      start_row = table_->rowCount() - 1;
      start_column = max_column;
    } else {
      start_row = std::clamp(table_->currentRow(), 0, table_->rowCount() - 1);
      start_column = std::clamp(table_->currentColumn(), 0, max_column);
    }

    switch (direction) {
      case FORWARD:
        for (int row = start_row; row < table_->rowCount(); ++row) {
          for (int column = start_column; column <= max_column; ++column) {
            start_column = 0;
            if (Match(query, row, column)) {
              matched_row = row;
              matched_column = column;
              goto FOUND;
            }
          }
        }
        break;
      case BACKWARD:
        for (int row = start_row; row >= 0; --row) {
          for (int column = start_column; column >= 0; --column) {
            start_column = max_column;
            if (Match(query, row, column)) {
              matched_row = row;
              matched_column = column;
              goto FOUND;
            }
          }
        }
        break;
      default:
        LOG(FATAL) << "Unknown direction: " << static_cast<int>(direction);
    }
  }

FOUND:

  if (matched_row >= 0 && matched_column >= 0) {
    QTableWidgetItem *item = table_->item(matched_row, matched_column);
    DCHECK(item);
    last_index_ = QPersistentModelIndex(
        table_->model()->index(matched_row, matched_column));
    highlight_active_ = true;
    ApplyMatchHighlightStyle();
    table_->setCurrentItem(item);
    table_->scrollToItem(item);
  } else {
    last_index_ = QPersistentModelIndex();
    QMessageBox::information(this, this->windowTitle(),
                             tr("Cannot find pattern %1").arg(query));
  }
}
}  // namespace gui
}  // namespace mozc

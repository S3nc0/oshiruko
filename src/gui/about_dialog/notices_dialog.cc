// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

#include "gui/about_dialog/notices_dialog.h"

#include <QColor>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QPalette>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFormat>
#include <QTextFrame>
#include <QTextTable>
#include <QTextTableFormat>
#include <QVBoxLayout>
#include <string>
#include <utility>
#include <vector>

#include "base/file_util.h"
#include "base/system_util.h"

#ifdef __APPLE__
#include "base/mac/mac_util.h"
#endif  // __APPLE__

namespace mozc {
namespace gui {
namespace {

// The notices are a few hundred kilobytes; refuse anything far larger so a
// wrong file can never stall the window.
constexpr qint64 kMaxNoticesBytes = 8 * 1024 * 1024;

QString Translate(const char *text) {
  return QCoreApplication::translate("AboutDialog", text);
}

// With collapsed borders Qt draws the grid from each cell's own border, so
// both the table and every cell get the same thin solid line.
void StyleTablesIn(QTextFrame *frame, const QColor &border) {
  for (QTextFrame *child : frame->childFrames()) {
    if (auto *table = qobject_cast<QTextTable *>(child)) {
      QTextTableFormat format = table->format();
      format.setBorder(1);
      format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
      format.setBorderBrush(border);
      format.setBorderCollapse(true);
      format.setCellSpacing(0);
      format.setCellPadding(4);
      table->setFormat(format);
      for (int row = 0; row < table->rows(); ++row) {
        for (int column = 0; column < table->columns(); ++column) {
          QTextTableCell cell = table->cellAt(row, column);
          if (cell.row() != row || cell.column() != column) {
            continue;  // Covered by a merged cell.
          }
          QTextTableCellFormat cell_format =
              cell.format().toTableCellFormat();
          cell_format.setBorder(1);
          cell_format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
          cell_format.setBorderBrush(border);
          cell.setFormat(cell_format);
        }
      }
    }
    StyleTablesIn(child, border);
  }
}

// Code blocks hold licence texts and long quotes. Let them wrap like the
// rest, so the window never needs a horizontal scroll bar.
void WrapCodeBlocks(QTextDocument *document) {
  QTextCursor cursor(document);
  cursor.beginEditBlock();
  for (QTextBlock block = document->begin(); block.isValid();
       block = block.next()) {
    if (block.blockFormat().nonBreakableLines()) {
      QTextBlockFormat format;
      format.setNonBreakableLines(false);
      cursor.setPosition(block.position());
      cursor.mergeBlockFormat(format);
    }
  }
  cursor.endEditBlock();
}

}  // namespace

QString HeadingAnchor(const QString &heading) {
  QString anchor;
  for (const QChar c : heading.toLower()) {
    if (c.isLetterOrNumber() || c == u'-' || c == u'_') {
      anchor.append(c);
    } else if (c == u' ') {
      anchor.append(u'-');
    }
  }
  return anchor;
}

std::vector<std::string> NoticesFileCandidates(
    const std::string &resources_dir, const std::string &document_dir) {
  std::vector<std::string> candidates;
  if (!resources_dir.empty()) {
    candidates.push_back(FileUtil::JoinPath(resources_dir, kNoticesFileName));
    // AboutDialog.app/Contents/Resources -> Mozc.app/Contents/Resources.
    const QString enclosing = QDir::cleanPath(
        QString::fromStdString(resources_dir) + QStringLiteral("/../../.."));
    candidates.push_back(
        FileUtil::JoinPath(enclosing.toStdString(), kNoticesFileName));
  }
  if (!document_dir.empty()) {
    candidates.push_back(FileUtil::JoinPath(document_dir, kNoticesFileName));
  }
  return candidates;
}

std::vector<std::string> DefaultNoticesFileCandidates() {
  std::string resources_dir;
#ifdef __APPLE__
  resources_dir = MacUtil::GetResourcesDirectory();
#endif  // __APPLE__
  return NoticesFileCandidates(resources_dir,
                               SystemUtil::GetDocumentDirectory());
}

NoticesDialog::NoticesDialog(const std::vector<std::string> &candidates,
                             QWidget *parent)
    : QDialog(parent) {
  setObjectName(QStringLiteral("NoticesDialog"));
  setWindowTitle(Translate("Licences and third-party notices"));
  setWindowFlags(Qt::Dialog | Qt::WindowCloseButtonHint |
                 Qt::WindowMaximizeButtonHint);
  resize(760, 560);

  view_ = new QTextBrowser(this);
  view_->setObjectName(QStringLiteral("notices_view"));
  view_->setReadOnly(true);
  // Links never load anything into the view; OpenLink decides what a click
  // does, so relative links such as docs/release_licences.md cannot turn the
  // window into an empty page.
  view_->setOpenLinks(false);
  view_->setOpenExternalLinks(false);
  connect(view_, &QTextBrowser::anchorClicked, this,
          [this](const QUrl &url) { OpenLink(url); });

  QString text;
  for (const std::string &candidate : candidates) {
    QFile file(QString::fromStdString(candidate));
    if (file.size() <= 0 || file.size() > kMaxNoticesBytes ||
        !file.open(QIODevice::ReadOnly)) {
      continue;
    }
    const QByteArray bytes = file.readAll();
    if (bytes.isEmpty()) {
      continue;
    }
    text = QString::fromUtf8(bytes);
    shown_path_ = QDir::cleanPath(QString::fromStdString(candidate));
    found_ = true;
    break;
  }
  if (!found_) {
    text = Translate(
               "The licence notices file (%1) could not be read from this "
               "installation. The same notices are in the source repository: "
               "https://github.com/S3nc0/oshiruko/blob/main/"
               "THIRD_PARTY_NOTICES.md")
               .arg(QLatin1String(kNoticesFileName));
  }
  QElapsedTimer timer;
  timer.start();
  if (found_) {
    view_->setMarkdown(text);
    WrapCodeBlocks(view_->document());
    StyleTables();
  } else {
    view_->setPlainText(text);
  }
  load_ms_ = timer.elapsed();
  view_->moveCursor(QTextCursor::Start);

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  buttons->button(QDialogButtonBox::Close)->setText(Translate("Close"));
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

  auto *layout = new QVBoxLayout(this);
  layout->addWidget(view_);
  layout->addWidget(buttons);
}

QString NoticesDialog::text() const { return view_->toPlainText(); }

bool NoticesDialog::OpenLink(const QUrl &url) {
  const QString scheme = url.scheme().toLower();
  if (scheme == QLatin1String("http") || scheme == QLatin1String("https")) {
    if (!link_handler_) {
      return false;
    }
    link_handler_(url.toString());
    return true;
  }
  if (!scheme.isEmpty() || !url.path().isEmpty() || !url.hasFragment()) {
    // Relative files, mailto: and anything else: nothing to open here.
    return false;
  }
  const QString fragment = url.fragment();
  for (QTextBlock block = view_->document()->begin(); block.isValid();
       block = block.next()) {
    if (block.blockFormat().headingLevel() > 0 &&
        HeadingAnchor(block.text()) == fragment) {
      QTextCursor cursor(block);
      view_->setTextCursor(cursor);
      // Put the heading at the top instead of just making it visible.
      view_->verticalScrollBar()->setValue(
          view_->verticalScrollBar()->maximum());
      view_->ensureCursorVisible();
      return true;
    }
  }
  return false;
}

void NoticesDialog::changeEvent(QEvent *event) {
  QDialog::changeEvent(event);
  if (event->type() == QEvent::PaletteChange && view_ != nullptr) {
    StyleTables();
  }
}

void NoticesDialog::StyleTables() {
  if (!found_) {
    return;
  }
  // Between the text and the background, so the grid is clearly visible in
  // light and dark without competing with the text.
  const QPalette palette = view_->palette();
  const QColor text = palette.color(QPalette::Text);
  const QColor base = palette.color(QPalette::Base);
  const QColor border((text.red() * 3 + base.red() * 2) / 5,
                      (text.green() * 3 + base.green() * 2) / 5,
                      (text.blue() * 3 + base.blue() * 2) / 5);
  StyleTablesIn(view_->document()->rootFrame(), border);
}

}  // namespace gui
}  // namespace mozc

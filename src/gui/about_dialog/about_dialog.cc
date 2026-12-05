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

#include "gui/about_dialog/about_dialog.h"

#include <QApplication>
#include <QColor>
#include <QEvent>
#include <QLayout>
#include <QPalette>
#include <QtGui>
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

#include "base/file_util.h"
#include "base/process.h"
#include "base/run_level.h"
#include "base/system_util.h"
#include "base/version.h"
#include "gui/about_dialog/notices_dialog.h"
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

QColor AccessibleLinkColor(const QPalette &palette, const QColor &bg) {
  const QColor link = palette.color(QPalette::Link);
  if (ContrastRatio(link, bg) >= 4.5) {
    return link;
  }
  const bool dark_bg = RelativeLuminance(bg) < 0.25;
  return dark_bg ? QColor(0x6c, 0xb6, 0xff) : QColor(0x00, 0x57, 0xd8);
}

QString ApplyLinkStyle(const QString &html, const QColor &link_color,
                       const QString &font_family) {
  const QString style =
      QStringLiteral(
          "<head><style>body { font-family: \"%1\", sans-serif; } "
          "a { color: %2; text-decoration: underline; }</style></head>")
          .arg(font_family.toHtmlEscaped(), link_color.name());
  QString styled = html;
  const int pos = styled.indexOf(QStringLiteral("<html>"), 0,
                                 Qt::CaseInsensitive);
  if (pos >= 0) {
    styled.insert(pos + 6, style);
  }
  return styled;
}

void defaultLinkActivated(const QString &str) {
  QByteArray utf8 = str.toUtf8();
  Process::OpenBrowser(std::string(utf8.data(), utf8.length()));
}

inline void Replace(QString &str, const char pattern[], const char repl[]) {
  str.replace(QLatin1String(pattern), QLatin1String(repl));
}

inline void Replace(QString &str, const char pattern[], const QString &repl) {
  str.replace(QLatin1String(pattern), repl);
}

QString ReplaceString(const QString &str) {
  QString replaced(str);
  Replace(replaced, "[ProductName]", GuiUtil::ProductName());

#ifdef GOOGLE_JAPANESE_INPUT_BUILD
  Replace(replaced, "[ProductUrl]", "https://www.google.co.jp/ime/");
  Replace(replaced, "[ForumUrl]",
          "https://support.google.com/gboard/community?hl=ja");
  Replace(replaced, "[ForumName]", QObject::tr("product forum"));
#else  // GOOGLE_JAPANESE_INPUT_BUILD
  Replace(replaced, "[ProductUrl]", "https://github.com/S3nc0/oshiruko");
  // Credit the upstream project. Oshiruko problems do not belong in its issues.
  Replace(replaced, "[ForumUrl]", "https://github.com/koyasi777/mozkey");
  Replace(replaced, "[ForumName]", QLatin1String("Mozkey"));
#endif  // GOOGLE_JAPANESE_INPUT_BUILD

  const std::string credit_filepath =
      FileUtil::JoinPath(SystemUtil::GetDocumentDirectory(), "credits_en.html");
  Replace(replaced, "credits_en.html", credit_filepath.c_str());

  return replaced;
}
}  // namespace

AboutDialog::AboutDialog(QWidget *parent)
    : QDialog(parent), callback_(nullptr) {
  setupUi(this);
  setWindowFlags(Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint);
  setWindowModality(Qt::NonModal);
#ifdef GOOGLE_JAPANESE_INPUT_BUILD
  const std::string version_info = "(" + Version::GetMozcVersion() + ")";
#else  // GOOGLE_JAPANESE_INPUT_BUILD
  const std::string version_info = Version::GetMozkeyReleaseVersion();
#endif  // GOOGLE_JAPANESE_INPUT_BUILD
  version_label->setText(QLatin1String(version_info.c_str()));
  GuiUtil::ReplaceWidgetLabels(this);

  // change font size for product name
  QFont font = label->font();
#ifdef _WIN32
  font.setPointSize(22);
#endif  // _WIN32

#ifdef __APPLE__
  font.setPointSize(26);
#endif  // __APPLE__

  label->setFont(font);

  terms_html_template_ = ReplaceString(label_terms->text());
  credits_html_template_ = ReplaceString(label_credits->text());
  qt_html_template_ = ReplaceString(label_qt->text());

  ApplyThemePalette();
  FitTextArea();
  if (qApp != nullptr) {
    qApp->installEventFilter(this);
  }

  product_image_ =
      std::make_unique<QImage>(QLatin1String(":/product_logo.png"));
}

AboutDialog::~AboutDialog() = default;

void AboutDialog::ShowNotices() {
  if (notices_dialog_ == nullptr) {
    notices_dialog_ =
        std::make_unique<NoticesDialog>(DefaultNoticesFileCandidates(), this);
    // Web links in the notices go the same way as the About window's own
    // links (not as root, through the callback or the browser).
    notices_dialog_->set_link_handler(
        [this](const QString &link) { linkActivated(link); });
  }
  notices_dialog_->show();
  notices_dialog_->raise();
  notices_dialog_->activateWindow();
}

void AboutDialog::FitTextArea() {
  QLayout *text_layout = gridLayoutWidget_2->layout();
  if (text_layout == nullptr) {
    return;
  }
  text_layout->activate();
  const int text_width = gridLayoutWidget_2->width();
  const int needed = text_layout->hasHeightForWidth()
                         ? text_layout->heightForWidth(text_width)
                         : text_layout->sizeHint().height();
  const int text_height = std::max(needed, gridLayoutWidget_2->height());
  gridLayoutWidget_2->resize(text_width, text_height);
  // The OK button sits under the text, as in the .ui file.
  constexpr int kGap = 2;
  constexpr int kBottomMargin = 10;
  const int button_y = std::max(
      pushButton->y(), gridLayoutWidget_2->y() + text_height + kGap);
  pushButton->move(pushButton->x(), button_y);
  const int window_height = std::max(
      height(),
      color_frame->y() + button_y + pushButton->height() + kBottomMargin);
  color_frame->resize(color_frame->width(),
                      std::max(color_frame->height(),
                               window_height - color_frame->y() + 1));
  setFixedSize(width(), window_height);
}

void AboutDialog::ApplyThemePalette() {
  if (applying_palette_) {
    return;
  }
  applying_palette_ = true;

  const QPalette base = qApp != nullptr ? qApp->palette() : QPalette();

  QPalette window_palette = base;
  window_palette.setColor(QPalette::Window, base.color(QPalette::Base));
  window_palette.setColor(QPalette::WindowText, base.color(QPalette::Text));
  setPalette(window_palette);
  setAutoFillBackground(true);

  QPalette frame_palette = base;
  const QColor frame_bg = base.color(QPalette::Window);
  frame_palette.setColor(QPalette::Window, frame_bg);
  frame_palette.setColor(QPalette::WindowText,
                         base.color(QPalette::WindowText));
  color_frame->setPalette(frame_palette);
  color_frame->setAutoFillBackground(true);

  const QColor link_color = AccessibleLinkColor(base, frame_bg);
  const QString font_family = label_6->font().family();
  label_credits->setText(
      ApplyLinkStyle(credits_html_template_, link_color, font_family));
  label_terms->setText(
      ApplyLinkStyle(terms_html_template_, link_color, font_family));
  label_qt->setText(
      ApplyLinkStyle(qt_html_template_, link_color, font_family));

  applying_palette_ = false;
}

void AboutDialog::changeEvent(QEvent *event) {
  QDialog::changeEvent(event);
  if (event != nullptr &&
      (event->type() == QEvent::PaletteChange ||
       event->type() == QEvent::ApplicationPaletteChange ||
       event->type() == QEvent::ThemeChange)) {
    ApplyThemePalette();
  }
}

bool AboutDialog::eventFilter(QObject *obj, QEvent *event) {
  if (obj == qApp && event != nullptr &&
      (event->type() == QEvent::ApplicationPaletteChange ||
       event->type() == QEvent::ThemeChange)) {
    ApplyThemePalette();
  }
  return QDialog::eventFilter(obj, event);
}

void AboutDialog::paintEvent(QPaintEvent *event) {
  // draw product logo
  QPainter painter(this);
  const QRect image_rect = product_image_->rect();
  // allow clipping on right / bottom borders
  const QRect draw_rect(std::max(5, width() - image_rect.width() - 15),
                        std::max(0, color_frame->y() - image_rect.height()),
                        image_rect.width(), image_rect.height());
  painter.drawImage(draw_rect, *product_image_);
}

void AboutDialog::SetLinkCallback(LinkCallbackInterface *callback) {
  callback_ = callback;
}

void AboutDialog::linkActivated(const QString &link) {
  // The notices are a local file shown in this process; nothing is opened
  // outside it, so this does not depend on the run level.
  if (link == QLatin1String(kNoticesLink)) {
    ShowNotices();
    return;
  }
  // we don't activate the link if about dialog is running as root
  if (!RunLevel::IsValidClientRunLevel()) {
    return;
  }
  if (callback_ != nullptr) {
    callback_->linkActivated(link);
  } else {
    defaultLinkActivated(link);
  }
}

}  // namespace gui
}  // namespace mozc

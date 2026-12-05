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

// A dialog widget for "About Mozc" info.

#ifndef MOZC_GUI_ABOUT_DIALOG_ABOUT_DIALOG_H_
#define MOZC_GUI_ABOUT_DIALOG_ABOUT_DIALOG_H_

#include <QDialog>
#include <QString>
#include <memory>

#include "gui/about_dialog/ui_about_dialog.h"

class QEvent;
class QImage;

namespace mozc {
namespace gui {

class NoticesDialog;

class LinkCallbackInterface {
 public:
  virtual ~LinkCallbackInterface() {}
  virtual void linkActivated(const QString &str) = 0;
};

class AboutDialog : public QDialog, private Ui::AboutDialog {
  Q_OBJECT;

 public:
  explicit AboutDialog(QWidget *parent = nullptr);
  ~AboutDialog() override;
  void SetLinkCallback(LinkCallbackInterface *callback);

  void paintEvent(QPaintEvent *event) override;

 protected:
  void changeEvent(QEvent *event) override;
  bool eventFilter(QObject *obj, QEvent *event) override;

 public slots:
  void linkActivated(const QString &link);

 private:
  void ApplyThemePalette();
  // Grows the text area and the window so that the wrapped copyright and Qt
  // lines fit in any language and font.
  void FitTextArea();
  void ShowNotices();

  LinkCallbackInterface *callback_;
  std::unique_ptr<QImage> product_image_;
  std::unique_ptr<NoticesDialog> notices_dialog_;
  QString credits_html_template_;
  QString qt_html_template_;
  QString terms_html_template_;
  bool applying_palette_ = false;
};

}  // namespace gui
}  // namespace mozc

#endif  // MOZC_GUI_ABOUT_DIALOG_ABOUT_DIALOG_H_

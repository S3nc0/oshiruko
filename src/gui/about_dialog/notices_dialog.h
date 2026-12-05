// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

// A read-only window that shows THIRD_PARTY_NOTICES.md, the licence notices
// the package carries, rendered from its Markdown (headings, tables, code
// blocks). It is shown inside the About dialog's process, so it works without
// a browser or a Markdown viewer. Links inside the file never load another
// file: "#..." links scroll to the heading, http(s) links are handed to the
// link handler (the About dialog's opener) and other links do nothing.

#ifndef MOZC_GUI_ABOUT_DIALOG_NOTICES_DIALOG_H_
#define MOZC_GUI_ABOUT_DIALOG_NOTICES_DIALOG_H_

#include <QDialog>
#include <QString>
#include <QUrl>
#include <functional>
#include <string>
#include <vector>

class QEvent;
class QTextBrowser;

namespace mozc {
namespace gui {

// Link target used in the About dialog for the notices window.
inline constexpr char kNoticesLink[] = "oshiruko:notices";
// File name of the notices inside the app bundle's Contents/Resources.
inline constexpr char kNoticesFileName[] = "THIRD_PARTY_NOTICES.md";

// Places to look for the notices, in order: the running bundle's own
// resources, the resources of the app bundle that contains it (the helper
// apps live in Mozc.app/Contents/Resources), then the document directory.
// Empty directories are skipped.
std::vector<std::string> NoticesFileCandidates(
    const std::string &resources_dir, const std::string &document_dir);

// The candidates for the running process.
std::vector<std::string> DefaultNoticesFileCandidates();

// The anchor GitHub gives a Markdown heading: lower case, punctuation other
// than '-' and '_' removed, spaces turned into '-'. "#oshiruko" links in the
// notices use it.
QString HeadingAnchor(const QString &heading);

class NoticesDialog : public QDialog {
 public:
  // Shows the first readable file in `candidates`, or a message naming the
  // file and where else to read it when none can be read.
  explicit NoticesDialog(const std::vector<std::string> &candidates,
                         QWidget *parent = nullptr);

  bool found() const { return found_; }
  const QString &shown_path() const { return shown_path_; }
  // The rendered text, without Markdown syntax.
  QString text() const;
  // Milliseconds spent parsing the file into the view.
  qint64 load_ms() const { return load_ms_; }

  // Receives http(s) links clicked in the notices. Without a handler they do
  // nothing.
  void set_link_handler(std::function<void(const QString &)> handler) {
    link_handler_ = std::move(handler);
  }
  // Acts on a link as a click would. Returns true if it scrolled to a heading
  // or handed the link to the handler.
  bool OpenLink(const QUrl &url);

 protected:
  void changeEvent(QEvent *event) override;

 private:
  // Gives the Markdown tables visible borders in the current palette.
  void StyleTables();

  QTextBrowser *view_ = nullptr;
  bool found_ = false;
  QString shown_path_;
  qint64 load_ms_ = 0;
  std::function<void(const QString &)> link_handler_;
};

}  // namespace gui
}  // namespace mozc

#endif  // MOZC_GUI_ABOUT_DIALOG_NOTICES_DIALOG_H_

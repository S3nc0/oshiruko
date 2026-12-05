// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

// Tests for AboutDialog light/dark palette adaptation and link styling.

#include <QApplication>
#include <QColor>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QPoint>
#include <QProcess>
#include <QPushButton>
#include <QRect>
#include <QFrame>
#include <QGuiApplication>
#include <QLabel>
#include <QPalette>
#include <QImage>
#include <QPixmap>
#include <QScrollBar>
#include <QStyleHints>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextTable>
#include <QTranslator>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#ifdef __APPLE__
#include <objc/message.h>
#include <objc/runtime.h>
#endif  // __APPLE__

#include "gui/about_dialog/about_dialog.h"
#include "gui/about_dialog/notices_dialog.h"
#include "gui/base/util.h"
#include "testing/gunit.h"

void InitAboutDialogResources() { Q_INIT_RESOURCE(qrc_about_dialog); }

namespace mozc {
namespace gui {
namespace {

int g_argc = 1;
char g_arg0[] = "about_dialog_test";
char* g_argv[] = {g_arg0, nullptr};

// NoticesDialog has no Q_OBJECT, so it is found by its object name.
NoticesDialog* FindNotices(const QWidget& parent) {
  return static_cast<NoticesDialog*>(
      parent.findChild<QDialog*>(QStringLiteral("NoticesDialog")));
}

class QtEnvironment : public ::testing::Environment {
 public:
  void SetUp() override {
    if (getenv("QT_QPA_PLATFORM") == nullptr) {
      setenv("QT_QPA_PLATFORM", "offscreen", 1);
    }
    InitAboutDialogResources();
    app_ = GuiUtil::InitQt(g_argc, g_argv);
  }
  void TearDown() override { app_.reset(); }

 private:
  std::unique_ptr<QApplication> app_;
};

[[maybe_unused]] ::testing::Environment* const kQtEnvironment =
    ::testing::AddGlobalTestEnvironment(new QtEnvironment);

double LinearChannel(double c) {
  return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double RelativeLuminance(const QColor& color) {
  return 0.2126 * LinearChannel(color.redF()) +
         0.7152 * LinearChannel(color.greenF()) +
         0.0722 * LinearChannel(color.blueF());
}

double ContrastRatio(const QColor& a, const QColor& b) {
  const double l1 = RelativeLuminance(a);
  const double l2 = RelativeLuminance(b);
  return (std::max(l1, l2) + 0.05) / (std::min(l1, l2) + 0.05);
}

void SetDarkChrome(bool dark) {
  QGuiApplication::styleHints()->setColorScheme(
      dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
  if (dark) {
    QPalette palette;
    palette.setColor(QPalette::Window, QColor(0x25, 0x27, 0x24));
    palette.setColor(QPalette::WindowText, QColor(0xe2, 0xe3, 0xdd));
    palette.setColor(QPalette::Base, QColor(0x1a, 0x1c, 0x19));
    palette.setColor(QPalette::AlternateBase, QColor(0x25, 0x27, 0x24));
    palette.setColor(QPalette::Text, QColor(0xe2, 0xe3, 0xdd));
    palette.setColor(QPalette::Button, QColor(0x33, 0x36, 0x32));
    palette.setColor(QPalette::ButtonText, QColor(0xe2, 0xe3, 0xdd));
    palette.setColor(QPalette::Link, QColor(0x78, 0xdc, 0x77));
    qApp->setPalette(palette);
  } else {
    QPalette palette;
    palette.setColor(QPalette::Window, QColor(0xec, 0xec, 0xec));
    palette.setColor(QPalette::WindowText, QColor(0x1a, 0x1c, 0x19));
    palette.setColor(QPalette::Base, QColor(0xff, 0xff, 0xff));
    palette.setColor(QPalette::AlternateBase, QColor(0xf4, 0xf5, 0xf0));
    palette.setColor(QPalette::Text, QColor(0x1a, 0x1c, 0x19));
    palette.setColor(QPalette::Button, QColor(0xf0, 0xf0, 0xf0));
    palette.setColor(QPalette::ButtonText, QColor(0x1a, 0x1c, 0x19));
    palette.setColor(QPalette::Link, QColor(0x00, 0x6e, 0x1c));
    qApp->setPalette(palette);
  }
}

// BUG-26: AboutDialog must follow the system Dark Mode palette instead of
// hard-coding white/beige backgrounds, black text, and #0000ff links.
TEST(AboutDialogTest, FollowsDarkModePaletteAndHasReadableContrast) {
  SetDarkChrome(true);
  AboutDialog dialog;
  dialog.show();
  QCoreApplication::processEvents();

  const QColor top_bg = dialog.palette().color(QPalette::Window);
  const QColor top_fg = dialog.palette().color(QPalette::WindowText);
  EXPECT_LT(RelativeLuminance(top_bg), 0.25)
      << "Upper background stayed light in Dark Mode: "
      << top_bg.name().toStdString();
  EXPECT_GE(ContrastRatio(top_bg, top_fg), 4.5)
      << "Top text contrast too low: bg=" << top_bg.name().toStdString()
      << " fg=" << top_fg.name().toStdString();

  auto* color_frame = dialog.findChild<QFrame*>("color_frame");
  ASSERT_NE(color_frame, nullptr);
  const QColor bottom_bg = color_frame->palette().color(QPalette::Window);
  const QColor bottom_fg = color_frame->palette().color(QPalette::WindowText);
  EXPECT_LT(RelativeLuminance(bottom_bg), 0.25)
      << "Lower frame background stayed light in Dark Mode: "
      << bottom_bg.name().toStdString();
  EXPECT_GE(ContrastRatio(bottom_bg, bottom_fg), 4.5);

  auto* credits = dialog.findChild<QLabel*>("label_credits");
  auto* terms = dialog.findChild<QLabel*>("label_terms");
  ASSERT_NE(credits, nullptr);
  ASSERT_NE(terms, nullptr);
  EXPECT_EQ(credits->text().indexOf(QStringLiteral("#0000ff"), 0,
                                    Qt::CaseInsensitive),
            -1)
      << "Hard-coded #0000ff link remains in label_credits";
  EXPECT_EQ(terms->text().indexOf(QStringLiteral("#0000ff"), 0,
                                  Qt::CaseInsensitive),
            -1)
      << "Hard-coded #0000ff link remains in label_terms";

  // Live switch to Light Mode must update the dialog without reopening.
  SetDarkChrome(false);
  QCoreApplication::processEvents();
  const QColor light_top_bg = dialog.palette().color(QPalette::Window);
  const QColor light_top_fg = dialog.palette().color(QPalette::WindowText);
  EXPECT_GT(RelativeLuminance(light_top_bg), 0.7);
  EXPECT_GE(ContrastRatio(light_top_bg, light_top_fg), 4.5);

  const QColor light_bottom_bg = color_frame->palette().color(QPalette::Window);
  const QColor light_bottom_fg =
      color_frame->palette().color(QPalette::WindowText);
  EXPECT_GT(RelativeLuminance(light_bottom_bg), 0.6);
  EXPECT_GE(ContrastRatio(light_bottom_bg, light_bottom_fg), 4.5);

  dialog.close();
}

TEST(NoticesDialogTest, CandidatesLookInBundleThenEnclosingAppThenDocuments) {
  const std::vector<std::string> candidates = NoticesFileCandidates(
      "/X/Mozc.app/Contents/Resources/AboutDialog.app/Contents/Resources",
      "/Library/Input Methods/Mozc.app/Contents/Resources");
  ASSERT_EQ(candidates.size(), 3);
  EXPECT_EQ(candidates[0],
            "/X/Mozc.app/Contents/Resources/AboutDialog.app/Contents/"
            "Resources/THIRD_PARTY_NOTICES.md");
  EXPECT_EQ(candidates[1],
            "/X/Mozc.app/Contents/Resources/THIRD_PARTY_NOTICES.md");
  EXPECT_EQ(candidates[2],
            "/Library/Input Methods/Mozc.app/Contents/Resources/"
            "THIRD_PARTY_NOTICES.md");

  const std::vector<std::string> only_documents =
      NoticesFileCandidates("", "/docs");
  ASSERT_EQ(only_documents.size(), 1);
  EXPECT_EQ(only_documents[0], "/docs/THIRD_PARTY_NOTICES.md");
}

class RecordingLinkCallback : public LinkCallbackInterface {
 public:
  void linkActivated(const QString& str) override { links.push_back(str); }
  std::vector<QString> links;
};

QString WriteNotices(const QString& name, const QByteArray& markdown) {
  const QString dir = QDir::tempPath() + QStringLiteral("/notices_test");
  QDir().mkpath(dir);
  const QString path = dir + QLatin1Char('/') + name;
  QFile f(path);
  if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    f.write(markdown);
  }
  return path;
}

QTextBrowser* NoticesView(const QWidget& dialog) {
  return dialog.findChild<QTextBrowser*>(QStringLiteral("notices_view"));
}

std::vector<QTextTable*> Tables(QTextFrame* frame) {
  std::vector<QTextTable*> tables;
  for (QTextFrame* child : frame->childFrames()) {
    if (auto* table = qobject_cast<QTextTable*>(child)) {
      tables.push_back(table);
    }
    for (QTextTable* inner : Tables(child)) {
      tables.push_back(inner);
    }
  }
  return tables;
}

QTextBlock FirstHeading(const QTextDocument& document) {
  for (QTextBlock block = document.begin(); block.isValid();
       block = block.next()) {
    if (block.blockFormat().headingLevel() > 0) {
      return block;
    }
  }
  return QTextBlock();
}

TEST(NoticesDialogTest, ShowsFirstReadableFileAndSkipsEmptyOnes) {
  const QString empty = WriteNotices(QStringLiteral("empty.md"), "");
  const QString real = WriteNotices(
      QStringLiteral("real.md"), "# Third-party notices\n\nQt \xE3\x81\x82\n");
  NoticesDialog dialog(
      {(QDir::tempPath() + QStringLiteral("/notices_test/missing.md"))
           .toStdString(),
       empty.toStdString(), real.toStdString()});
  EXPECT_TRUE(dialog.found());
  EXPECT_EQ(dialog.shown_path(), QDir::cleanPath(real));
  auto* view = NoticesView(dialog);
  ASSERT_NE(view, nullptr);
  EXPECT_TRUE(view->isReadOnly());
  EXPECT_FALSE(view->openLinks());
  EXPECT_FALSE(view->openExternalLinks());
  // Rendered, not shown as source: the heading is a level-1 heading and the
  // "#" is gone.
  const QTextBlock heading = FirstHeading(*view->document());
  ASSERT_TRUE(heading.isValid());
  EXPECT_EQ(heading.blockFormat().headingLevel(), 1);
  EXPECT_EQ(heading.text(), QStringLiteral("Third-party notices"));
  EXPECT_FALSE(dialog.text().contains(QStringLiteral("# ")));
  EXPECT_TRUE(dialog.text().contains(QString::fromUtf8("Qt \xE3\x81\x82")));
}

// The package table must be a table, not lines of pipes.
TEST(NoticesDialogTest, ShowsMarkdownTablesAsTables) {
  const QString path = WriteNotices(
      QStringLiteral("table.md"),
      "# Notices\n\n"
      "| Component | Version or pin |\n"
      "| --- | --- |\n"
      "| Qt (qtbase) | 6.9.1 |\n\n"
      "**Licences** and `code`\n");
  NoticesDialog dialog({path.toStdString()});
  ASSERT_TRUE(dialog.found());
  EXPECT_FALSE(dialog.text().contains(QStringLiteral("| Component |")));
  EXPECT_FALSE(dialog.text().contains(QStringLiteral("| Qt (qtbase) | 6.9.1 |")));
  EXPECT_FALSE(dialog.text().contains(QStringLiteral("**Licences**")));
  auto* view = NoticesView(dialog);
  ASSERT_NE(view, nullptr);
  const std::vector<QTextTable*> tables = Tables(view->document()->rootFrame());
  ASSERT_EQ(tables.size(), 1);
  QTextTable* table = tables[0];
  EXPECT_EQ(table->rows(), 2);
  EXPECT_EQ(table->columns(), 2);
  QTextCursor cell = table->cellAt(1, 0).firstCursorPosition();
  cell.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
  EXPECT_EQ(cell.selectedText(), QStringLiteral("Qt (qtbase)"));
  EXPECT_EQ(table->format().border(), 1);
}

// Longest run of pixels close to `color` down any one column of `image`.
// Grid lines are long straight runs; text never makes one this long.
int LongestVerticalRun(const QImage& image, const QColor& color) {
  int longest = 0;
  for (int x = 0; x < image.width(); ++x) {
    int run = 0;
    for (int y = 0; y < image.height(); ++y) {
      const QColor pixel = image.pixelColor(x, y);
      if (std::abs(pixel.red() - color.red()) <= 24 &&
          std::abs(pixel.green() - color.green()) <= 24 &&
          std::abs(pixel.blue() - color.blue()) <= 24) {
        longest = std::max(longest, ++run);
      } else {
        run = 0;
      }
    }
  }
  return longest;
}

// The table grid is drawn, and stays visible on the dark and the light
// background.
TEST(NoticesDialogTest, TableBordersAreVisibleInLightAndDark) {
  const QString path = WriteNotices(
      QStringLiteral("grid.md"),
      "| A | B |\n| --- | --- |\n| 1 | 2 |\n| 3 | 4 |\n| 5 | 6 |\n");
  for (const bool dark : {false, true}) {
    SetDarkChrome(dark);
    NoticesDialog dialog({path.toStdString()});
    dialog.resize(400, 300);
    dialog.show();
    QCoreApplication::processEvents();
    auto* view = NoticesView(dialog);
    ASSERT_NE(view, nullptr);
    const std::vector<QTextTable*> tables =
        Tables(view->document()->rootFrame());
    ASSERT_EQ(tables.size(), 1);
    const QColor border = tables[0]->format().borderBrush().color();
    const QColor base = view->palette().color(QPalette::Base);
    const QColor text = view->palette().color(QPalette::Text);
    EXPECT_GE(ContrastRatio(border, base), 3.0)
        << (dark ? "dark" : "light") << " border "
        << border.name().toStdString() << " on "
        << base.name().toStdString();
    EXPECT_GE(ContrastRatio(text, base), 4.5) << (dark ? "dark" : "light");
    // Four rows of text: the vertical grid lines run at least three rows.
    const QImage image = view->viewport()->grab().toImage();
    const int row_height = view->fontMetrics().height();
    EXPECT_GE(LongestVerticalRun(image, border), 3 * row_height)
        << (dark ? "dark" : "light") << ": no grid line drawn";
  }
  SetDarkChrome(false);
}

TEST(NoticesDialogTest, HeadingAnchorsFollowGitHub) {
  EXPECT_EQ(HeadingAnchor(QStringLiteral("Oshiruko")),
            QStringLiteral("oshiruko"));
  EXPECT_EQ(HeadingAnchor(QStringLiteral("Zenz v3.2 small (GGUF)")),
            QStringLiteral("zenz-v32-small-gguf"));
  EXPECT_EQ(HeadingAnchor(QStringLiteral("Qt 6.9.1 (qtbase)")),
            QStringLiteral("qt-691-qtbase"));
  EXPECT_EQ(HeadingAnchor(QStringLiteral("D1. A licence for Oshiruko's own code")),
            QStringLiteral("d1-a-licence-for-oshirukos-own-code"));
}

// "#..." links scroll to the heading, http(s) links go to the handler, and
// links to other files never replace the notices with an empty page.
TEST(NoticesDialogTest, LinksNeverLoadAnotherFile) {
  const QString path = WriteNotices(
      QStringLiteral("links.md"),
      "# Notices\n\nSee [Oshiruko](#oshiruko), "
      "[the checklist](docs/release_licences.md) and "
      "[the site](https://example.com/x).\n\n"
      "## Software\n\ntext\n\n### Oshiruko\n\nOwn code.\n");
  NoticesDialog dialog({path.toStdString()});
  auto* view = NoticesView(dialog);
  ASSERT_NE(view, nullptr);
  const QString before = dialog.text();

  // A relative file: nothing happens, even when the view itself reports the
  // click.
  EXPECT_FALSE(dialog.OpenLink(QUrl(QStringLiteral("docs/release_licences.md"))));
  emit view->anchorClicked(QUrl(QStringLiteral("docs/release_licences.md")));
  QCoreApplication::processEvents();
  EXPECT_EQ(dialog.text(), before);
  EXPECT_TRUE(view->source().isEmpty());

  // An anchor: the cursor moves to that heading.
  emit view->anchorClicked(QUrl(QStringLiteral("#oshiruko")));
  EXPECT_EQ(view->textCursor().block().text(), QStringLiteral("Oshiruko"));
  EXPECT_EQ(view->textCursor().block().blockFormat().headingLevel(), 3);
  EXPECT_FALSE(dialog.OpenLink(QUrl(QStringLiteral("#no-such-heading"))));
  EXPECT_EQ(dialog.text(), before);

  // A web link: only through the handler.
  EXPECT_FALSE(dialog.OpenLink(QUrl(QStringLiteral("https://example.com/x"))));
  QString opened;
  dialog.set_link_handler([&opened](const QString& link) { opened = link; });
  emit view->anchorClicked(QUrl(QStringLiteral("https://example.com/x")));
  EXPECT_EQ(opened, QStringLiteral("https://example.com/x"));
  EXPECT_EQ(dialog.text(), before);
}

TEST(NoticesDialogTest, ExplainsWhereToReadNoticesWhenFileIsMissing) {
  NoticesDialog dialog(
      {(QDir::tempPath() + QStringLiteral("/no/such/file.md")).toStdString()});
  EXPECT_FALSE(dialog.found());
  EXPECT_TRUE(dialog.text().contains(QStringLiteral("THIRD_PARTY_NOTICES.md")));
  EXPECT_TRUE(dialog.text().contains(
      QStringLiteral("https://github.com/S3nc0/oshiruko/blob/main/")));
}

// The test bundle carries //data/installer:THIRD_PARTY_NOTICES.md in its own
// Resources, like Mozc.app does; the default lookup must find it, render it
// and open it quickly.
TEST(NoticesDialogTest, DefaultLookupFindsBundledNotices) {
  QElapsedTimer timer;
  timer.start();
  NoticesDialog dialog(DefaultNoticesFileCandidates());
  dialog.show();
  QCoreApplication::processEvents();
  const qint64 open_ms = timer.elapsed();
  std::cout << "NOTICES_OPEN_MS=" << open_ms
            << " NOTICES_PARSE_MS=" << dialog.load_ms() << std::endl;
  EXPECT_LT(open_ms, 3000);
  ASSERT_TRUE(dialog.found());
  auto* view = NoticesView(dialog);
  ASSERT_NE(view, nullptr);
  const QTextBlock heading = FirstHeading(*view->document());
  ASSERT_TRUE(heading.isValid());
  EXPECT_EQ(heading.text(), QStringLiteral("Third-party notices"));
  EXPECT_TRUE(dialog.text().contains(
      QStringLiteral("GNU LESSER GENERAL PUBLIC LICENSE")));
  // Long lines in code blocks wrap: no horizontal scrolling.
  EXPECT_EQ(view->horizontalScrollBar()->maximum(), 0);
  // The package table is rendered as a table.
  EXPECT_FALSE(dialog.text().contains(QStringLiteral("| Component |")));
  const std::vector<QTextTable*> tables = Tables(view->document()->rootFrame());
  ASSERT_FALSE(tables.empty());
  QTextCursor cell = tables[0]->cellAt(0, 0).firstCursorPosition();
  cell.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
  EXPECT_EQ(cell.selectedText(), QStringLiteral("Component"));
  // Every "#..." link in the notices leads to a heading.
  int anchors = 0;
  for (QTextBlock block = view->document()->begin(); block.isValid();
       block = block.next()) {
    for (auto it = block.begin(); !it.atEnd(); ++it) {
      const QTextCharFormat format = it.fragment().charFormat();
      if (format.isAnchor() &&
          format.anchorHref().startsWith(QLatin1Char('#'))) {
        ++anchors;
        EXPECT_TRUE(dialog.OpenLink(QUrl(format.anchorHref())))
            << format.anchorHref().toStdString();
      }
    }
  }
  EXPECT_GT(anchors, 0);
}

TEST(AboutDialogTest, LicencesLinkOpensNoticesInBothLanguages) {
  for (const char* language : {"en", "ja"}) {
    QTranslator translator;
    const bool loaded =
        translator.load(QString(":/about_dialog_%1.qm").arg(language));
    if (std::string(language) == "ja") {
      ASSERT_TRUE(loaded);
    }
    if (loaded) {
      qApp->installTranslator(&translator);
    }
    {
      AboutDialog dialog;
      auto* credits = dialog.findChild<QLabel*>("label_credits");
      ASSERT_NE(credits, nullptr);
      EXPECT_TRUE(credits->text().contains(QLatin1String(kNoticesLink)))
          << language;
      EXPECT_TRUE(credits->text().contains(
          QString::fromUtf8(std::string(language) == "ja" ? "ライセンス"
                                                          : "Licences")))
          << language;
      EXPECT_EQ(FindNotices(dialog), nullptr);
      dialog.linkActivated(QLatin1String(kNoticesLink));
      auto* notices = FindNotices(dialog);
      ASSERT_NE(notices, nullptr) << language;
      EXPECT_TRUE(notices->isVisible());
      EXPECT_TRUE(notices->found());
      EXPECT_EQ(notices->windowTitle(),
                QString::fromUtf8(std::string(language) == "ja"
                                      ? "ライセンスとサードパーティーの表示"
                                      : "Licences and third-party notices"));
      // A second click reuses the same window.
      dialog.linkActivated(QLatin1String(kNoticesLink));
      EXPECT_EQ(dialog.findChildren<QDialog*>("NoticesDialog").size(), 1);
      // A web link in the notices goes through the About window's own link
      // handling (here a recording callback instead of the browser).
      RecordingLinkCallback callback;
      dialog.SetLinkCallback(&callback);
      EXPECT_TRUE(notices->OpenLink(QUrl(QStringLiteral("https://example.com/n"))));
      EXPECT_EQ(callback.links,
                std::vector<QString>{QStringLiteral("https://example.com/n")});
      EXPECT_FALSE(notices->OpenLink(QUrl(QStringLiteral("docs/x.md"))));
      EXPECT_EQ(callback.links.size(), 1);
      dialog.SetLinkCallback(nullptr);
      notices->close();
    }
    if (loaded) {
      qApp->removeTranslator(&translator);
    }
  }
}

// The copyright line names Oshiruko, Mozkey and Google; the Qt line (LGPLv3
// section 4(c): Qt's notice among the ones shown, and a way to the licence
// texts) opens the notices. Every text line fits in the fixed window, above
// the OK button, in English and Japanese.
TEST(AboutDialogTest, CopyrightAndQtLinesFitInBothLanguages) {
  for (const char* language : {"en", "ja"}) {
    QTranslator translator;
    const bool loaded =
        translator.load(QString(":/about_dialog_%1.qm").arg(language));
    if (loaded) {
      qApp->installTranslator(&translator);
    }
    {
      AboutDialog dialog;
      dialog.show();
      QCoreApplication::processEvents();
      auto* copyright = dialog.findChild<QLabel*>("label_6");
      auto* qt = dialog.findChild<QLabel*>("label_qt");
      auto* credits = dialog.findChild<QLabel*>("label_credits");
      auto* terms = dialog.findChild<QLabel*>("label_terms");
      auto* ok = dialog.findChild<QPushButton*>("pushButton");
      ASSERT_NE(copyright, nullptr);
      ASSERT_NE(qt, nullptr);
      ASSERT_NE(credits, nullptr);
      ASSERT_NE(terms, nullptr);
      ASSERT_NE(ok, nullptr);

      EXPECT_EQ(copyright->text(),
                QStringLiteral("Copyright 2026 Oshiruko contributors. "
                               "Portions Copyright 2026 koyasi777 (Mozkey) "
                               "and 2010-2026 Google LLC."))
          << language;
      EXPECT_TRUE(qt->text().contains(QStringLiteral(
          "Qt: Copyright (C) The Qt Company Ltd. and other contributors")))
          << language;
      EXPECT_TRUE(qt->text().contains(QStringLiteral("GNU LGPL v3")))
          << language;
      EXPECT_TRUE(qt->text().contains(QLatin1String(kNoticesLink)))
          << language;
      EXPECT_TRUE(qt->text().contains(
          QString::fromUtf8(std::string(language) == "ja" ? "ライセンス文は"
                                                          : "licence texts")))
          << language;

      const QRect window_rect = dialog.rect();
      const int ok_top = ok->mapTo(&dialog, QPoint(0, 0)).y();
      for (QLabel* label : {copyright, qt, credits, terms}) {
        const QRect rect(label->mapTo(&dialog, QPoint(0, 0)), label->size());
        const std::string name =
            label->objectName().toStdString() + " (" + language + ")";
        EXPECT_TRUE(window_rect.contains(rect)) << name;
        EXPECT_LE(rect.bottom(), ok_top) << name;
        if (label->wordWrap()) {
          EXPECT_LE(label->heightForWidth(label->width()), label->height())
              << name;
        } else {
          EXPECT_LE(label->sizeHint().width(), label->width()) << name;
          EXPECT_LE(label->sizeHint().height(), label->height()) << name;
        }
      }

      // The Qt line's link opens the notices like Licences does.
      EXPECT_EQ(FindNotices(dialog), nullptr);
      Q_EMIT qt->linkActivated(QLatin1String(kNoticesLink));
      auto* notices = FindNotices(dialog);
      ASSERT_NE(notices, nullptr) << language;
      EXPECT_TRUE(notices->isVisible());
      notices->close();
    }
    if (loaded) {
      qApp->removeTranslator(&translator);
    }
  }
}

// Lets events, layout and painting settle before a picture is taken.
void Settle(int ms) {
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < ms) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
  }
}

#ifdef __APPLE__
// The window server number of a shown top-level widget's NSWindow.
long WindowNumber(QWidget* widget) {
  id view = reinterpret_cast<id>(widget->window()->winId());
  if (view == nullptr) {
    return 0;
  }
  id window = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(
      view, sel_registerName("window"));
  if (window == nullptr) {
    return 0;
  }
  return reinterpret_cast<long (*)(id, SEL)>(objc_msgSend)(
      window, sel_registerName("windowNumber"));
}
#endif  // __APPLE__

// Saves a picture of `widget`'s window. With OSHIRUKO_WINDOW_CAPTURE=1 (and
// QT_QPA_PLATFORM=cocoa, so the windows are real) it is a capture of that one
// window by the window server, title bar included; otherwise an offscreen
// grab of the widget.
bool SavePicture(QWidget* widget, const QString& file) {
  const char* capture = getenv("OSHIRUKO_WINDOW_CAPTURE");
#ifdef __APPLE__
  if (capture != nullptr && std::string(capture) == "1") {
    Settle(600);
    if (QGuiApplication::platformName() != QLatin1String("cocoa")) {
      return false;
    }
    const long number = WindowNumber(widget);
    if (number <= 0) {
      return false;
    }
    // screencapture now and then fails right after a window appears.
    for (int attempt = 0; attempt < 3; ++attempt) {
      if (QProcess::execute(
              QStringLiteral("/usr/sbin/screencapture"),
              {QStringLiteral("-x"), QStringLiteral("-o"),
               QStringLiteral("-l%1").arg(number), file}) == 0 &&
          QFile::exists(file)) {
        return true;
      }
      Settle(500);
    }
    return false;
  }
#endif  // __APPLE__
  Settle(100);
  return widget->grab().save(file);
}

TEST(AboutDialogTest, Snapshots) {
  const char* dir = getenv("OSHIRUKO_SNAPSHOT_DIR");
  if (dir == nullptr || *dir == '\0') {
    GTEST_SKIP() << "OSHIRUKO_SNAPSHOT_DIR is not set";
  }
  QDir().mkpath(QString::fromUtf8(dir));

  for (const char* language : {"en", "ja"}) {
    QTranslator translator;
    const bool loaded =
        translator.load(QString(":/about_dialog_%1.qm").arg(language));
    if (loaded) {
      qApp->installTranslator(&translator);
    }
    for (const bool dark : {false, true}) {
      SetDarkChrome(dark);
      const QString suffix = QStringLiteral("%1-%2").arg(language).arg(
          dark ? "dark" : "light");
      AboutDialog dialog;
      dialog.show();
      const QString file =
          QStringLiteral("%1/about-%2.png").arg(dir).arg(suffix);
      EXPECT_TRUE(SavePicture(&dialog, file)) << file.toStdString();
      dialog.linkActivated(QLatin1String(kNoticesLink));
      auto* notices = FindNotices(dialog);
      ASSERT_NE(notices, nullptr);
      // The start (package table), then the Qt entry (a licence text block).
      const QString top =
          QStringLiteral("%1/notices-%2.png").arg(dir).arg(suffix);
      EXPECT_TRUE(SavePicture(notices, top)) << top.toStdString();
      EXPECT_TRUE(notices->OpenLink(QUrl(QStringLiteral("#qt-691-qtbase"))));
      const QString qt =
          QStringLiteral("%1/notices-qt-%2.png").arg(dir).arg(suffix);
      EXPECT_TRUE(SavePicture(notices, qt)) << qt.toStdString();
      notices->close();
      dialog.close();
      Settle(100);
    }
    if (loaded) {
      qApp->removeTranslator(&translator);
    }
  }
  SetDarkChrome(false);
}

}  // namespace
}  // namespace gui
}  // namespace mozc

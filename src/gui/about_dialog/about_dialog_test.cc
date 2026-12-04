// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

// Tests for AboutDialog light/dark palette adaptation and link styling.

#include <QApplication>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFrame>
#include <QGuiApplication>
#include <QLabel>
#include <QPalette>
#include <QPixmap>
#include <QStyleHints>
#include <QTranslator>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>

#include "gui/about_dialog/about_dialog.h"
#include "gui/base/util.h"
#include "testing/gunit.h"

void InitAboutDialogResources() { Q_INIT_RESOURCE(qrc_about_dialog); }

namespace mozc {
namespace gui {
namespace {

int g_argc = 1;
char g_arg0[] = "about_dialog_test";
char* g_argv[] = {g_arg0, nullptr};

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
      AboutDialog dialog;
      dialog.show();
      QCoreApplication::processEvents();
      const QString file = QStringLiteral("%1/about-%2-%3.png")
                               .arg(dir)
                               .arg(language)
                               .arg(dark ? "dark" : "light");
      EXPECT_TRUE(dialog.grab().save(file)) << file.toStdString();
      dialog.close();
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

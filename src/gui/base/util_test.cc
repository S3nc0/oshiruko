// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

// Tests for GuiUtil::InitQt: the colours of a window that is not active.
//
// Qt's macOS theme leaves ButtonText and Link of the Inactive colour group at
// Qt's built-in defaults, so in Dark Mode a closed drop-down box drew black
// text on a dark grey button in every Oshiruko window behind a message box or
// another app. The tests run on the offscreen platform, which has no macOS
// theme, so they hand the installed style the palette the macOS theme gives
// (measured with Qt 6.9 on the Cocoa platform) the way QApplication does.

#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QImage>
#include <QPalette>
#include <QPixmap>
#include <QStyle>
#include <QWidget>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "gui/base/util.h"
#include "testing/gunit.h"

namespace mozc {
namespace gui {
namespace {

int g_argc = 1;
char g_arg0[] = "gui_util_test";
char* g_argv[] = {g_arg0, nullptr};

class QtEnvironment : public ::testing::Environment {
 public:
  void SetUp() override {
    if (getenv("QT_QPA_PLATFORM") == nullptr) {
      setenv("QT_QPA_PLATFORM", "offscreen", 1);
    }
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

// |front| may be translucent (macOS text colours are): it is laid over |back|.
double ContrastRatio(const QColor& front, const QColor& back) {
  const double a = front.alphaF();
  const QColor laid = QColor::fromRgbF(
      front.redF() * a + back.redF() * (1 - a),
      front.greenF() * a + back.greenF() * (1 - a),
      front.blueF() * a + back.blueF() * (1 - a));
  const double l1 = RelativeLuminance(laid);
  const double l2 = RelativeLuminance(back);
  return (std::max(l1, l2) + 0.05) / (std::min(l1, l2) + 0.05);
}

struct RoleColors {
  QPalette::ColorRole role;
  const char* name;
  QRgb active;
  QRgb inactive;
};

// The application palette of the macOS theme with Fusion, Qt 6.9, read on
// the Cocoa platform (Active and Inactive group). Disabled is left as Active.
std::vector<RoleColors> MacThemeColors(bool dark) {
  if (dark) {
    return {
        {QPalette::WindowText, "WindowText", 0xd8ffffff, 0xd8ffffff},
        {QPalette::Button, "Button", 0xff1e1e1e, 0xff1e1e1e},
        {QPalette::Light, "Light", 0xff212121, 0xff212121},
        {QPalette::Midlight, "Midlight", 0xff1f1f1f, 0xff1f1f1f},
        {QPalette::Dark, "Dark", 0xffbfbfbf, 0xffbfbfbf},
        {QPalette::Mid, "Mid", 0xff151515, 0xff151515},
        {QPalette::Text, "Text", 0xd8ffffff, 0xd8ffffff},
        {QPalette::BrightText, "BrightText", 0xff212121, 0xff212121},
        {QPalette::ButtonText, "ButtonText", 0xd8ffffff, 0xff000000},
        {QPalette::Base, "Base", 0xff171717, 0xff171717},
        {QPalette::Window, "Window", 0xff1e1e1e, 0xff1e1e1e},
        {QPalette::Shadow, "Shadow", 0xff000000, 0xff000000},
        {QPalette::Highlight, "Highlight", 0xff4a6442, 0xff363636},
        {QPalette::HighlightedText, "HighlightedText", 0xd8ffffff,
         0xd8ffffff},
        {QPalette::Link, "Link", 0xff3586ff, 0xff308cc6},
        {QPalette::LinkVisited, "LinkVisited", 0xffff00ff, 0xffff00ff},
        {QPalette::AlternateBase, "AlternateBase", 0xff8e8e8e, 0xff8e8e8e},
        {QPalette::ToolTipBase, "ToolTipBase", 0x3fffffff, 0x3fffffff},
        {QPalette::ToolTipText, "ToolTipText", 0xff000000, 0xff000000},
        {QPalette::PlaceholderText, "PlaceholderText", 0x8cffffff,
         0x8cffffff},
        {QPalette::Accent, "Accent", 0xff53b036, 0xff53b036},
    };
  }
  return {
      {QPalette::WindowText, "WindowText", 0xd8000000, 0xd8000000},
      {QPalette::Button, "Button", 0xffffffff, 0xffffffff},
      {QPalette::Light, "Light", 0xffffffff, 0xffffffff},
      {QPalette::Midlight, "Midlight", 0xffffffff, 0xffffffff},
      {QPalette::Dark, "Dark", 0xffbfbfbf, 0xffbfbfbf},
      {QPalette::Mid, "Mid", 0xffb6b6b6, 0xffb6b6b6},
      {QPalette::Text, "Text", 0xd8000000, 0xd8000000},
      {QPalette::BrightText, "BrightText", 0xffffffff, 0xffffffff},
      {QPalette::ButtonText, "ButtonText", 0xd8000000, 0xff000000},
      {QPalette::Base, "Base", 0xffffffff, 0xffffffff},
      {QPalette::Window, "Window", 0xffffffff, 0xffffffff},
      {QPalette::Shadow, "Shadow", 0xff000000, 0xff000000},
      {QPalette::Highlight, "Highlight", 0xffc6e7bc, 0xffd4d4d4},
      {QPalette::HighlightedText, "HighlightedText", 0xd8000000, 0xd8000000},
      {QPalette::Link, "Link", 0xff094fd1, 0xff0000ff},
      {QPalette::LinkVisited, "LinkVisited", 0xffff00ff, 0xffff00ff},
      {QPalette::AlternateBase, "AlternateBase", 0xffffffff, 0xffffffff},
      {QPalette::ToolTipBase, "ToolTipBase", 0xffffffff, 0xffffffff},
      {QPalette::ToolTipText, "ToolTipText", 0xff000000, 0xff000000},
      {QPalette::PlaceholderText, "PlaceholderText", 0x7f000000, 0x7f000000},
      {QPalette::Accent, "Accent", 0xff53b036, 0xff53b036},
  };
}

QPalette MacThemePalette(bool dark) {
  QPalette palette;
  for (const RoleColors& c : MacThemeColors(dark)) {
    const QColor active = QColor::fromRgba(c.active);
    palette.setColor(QPalette::Active, c.role, active);
    palette.setColor(QPalette::Disabled, c.role, active);
    palette.setColor(QPalette::Inactive, c.role,
                     QColor::fromRgba(c.inactive));
  }
  // Qt's own palettes reach the style with an empty resolve mask.
  palette.setResolveMask(0);
  return palette;
}

// Passes |palette| through the style InitQt installed, as QApplication does
// with the application palette and the per-widget palettes of the theme.
QPalette Polished(QPalette palette) {
  QApplication::style()->polish(palette);
  return palette;
}

bool IsTextRole(QPalette::ColorRole role) {
  switch (role) {
    case QPalette::WindowText:
    case QPalette::Text:
    case QPalette::ButtonText:
    case QPalette::BrightText:
    case QPalette::PlaceholderText:
    case QPalette::ToolTipText:
    case QPalette::Link:
    case QPalette::LinkVisited:
      return true;
    default:
      return false;
  }
}

class InactiveWindowColorsTest : public ::testing::TestWithParam<bool> {};

INSTANTIATE_TEST_SUITE_P(LightAndDark, InactiveWindowColorsTest,
                         ::testing::Values(false, true),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return std::string(info.param ? "Dark" : "Light");
                         });

// Text in a window that is not active has the colours of an active window,
// as macOS draws it. Closed drop-down boxes draw their text in ButtonText.
TEST_P(InactiveWindowColorsTest, TextKeepsTheActiveColors) {
  const QPalette theme = MacThemePalette(GetParam());
  const QPalette polished = Polished(theme);
  for (const RoleColors& c : MacThemeColors(GetParam())) {
    if (!IsTextRole(c.role)) continue;
    EXPECT_EQ(QColor::fromRgba(c.active),
              polished.color(QPalette::Inactive, c.role))
        << c.name;
  }
  const QColor button = polished.color(QPalette::Inactive, QPalette::Button);
  EXPECT_GE(
      ContrastRatio(polished.color(QPalette::Inactive, QPalette::ButtonText),
                    button),
      4.5);
  EXPECT_GE(
      ContrastRatio(polished.color(QPalette::Inactive, QPalette::WindowText),
                    polished.color(QPalette::Inactive, QPalette::Window)),
      4.5);
  EXPECT_GE(ContrastRatio(polished.color(QPalette::Inactive, QPalette::Text),
                          polished.color(QPalette::Inactive, QPalette::Base)),
            4.5);
}

// Active windows look exactly as before, disabled controls too, and the
// quieter selection of an inactive window stays.
TEST_P(InactiveWindowColorsTest, OnlyInactiveTextChanges) {
  const QPalette theme = MacThemePalette(GetParam());
  const QPalette polished = Polished(theme);
  for (int r = 0; r < QPalette::NColorRoles; ++r) {
    const auto role = static_cast<QPalette::ColorRole>(r);
    if (role == QPalette::NoRole) continue;
    EXPECT_EQ(theme.brush(QPalette::Active, role),
              polished.brush(QPalette::Active, role))
        << "role " << r;
    EXPECT_EQ(theme.brush(QPalette::Disabled, role),
              polished.brush(QPalette::Disabled, role))
        << "role " << r;
    if (!IsTextRole(role)) {
      EXPECT_EQ(theme.brush(QPalette::Inactive, role),
                polished.brush(QPalette::Inactive, role))
          << "role " << r;
    }
  }
  EXPECT_NE(polished.color(QPalette::Active, QPalette::Highlight),
            polished.color(QPalette::Inactive, QPalette::Highlight));
}

// The palette stays Qt's own (empty resolve mask), so it keeps following
// Light and Dark Mode changes instead of counting as one the app set.
TEST_P(InactiveWindowColorsTest, PaletteStaysQts) {
  EXPECT_EQ(0, Polished(MacThemePalette(GetParam())).resolveMask());
}

// The whole way to the screen: a closed drop-down box in a window that is not
// active draws its text readable on its button, in Light and Dark Mode.
TEST_P(InactiveWindowColorsTest, ClosedComboBoxTextIsReadable) {
  QPalette palette = Polished(MacThemePalette(GetParam()));
  // Every role counts as set, so the box draws with this palette rather than
  // the offscreen platform's.
  palette.setResolveMask(~QPalette::ResolveMask{0});
  QComboBox box;
  box.addItem(QStringLiteral("WWWW"));
  box.setPalette(palette);
  box.resize(160, 32);
  // A hidden widget draws as if active: show it, with another window active.
  box.setAttribute(Qt::WA_ShowWithoutActivating);
  box.show();
  QWidget other;
  other.resize(40, 40);
  other.show();
  other.activateWindow();
  QCoreApplication::processEvents();
  ASSERT_TRUE(box.isVisible());
  ASSERT_FALSE(box.isActiveWindow());
  const QImage image =
      box.grab().toImage().convertToFormat(QImage::Format_ARGB32);
  ASSERT_FALSE(image.isNull());
  const QColor button = palette.color(QPalette::Inactive, QPalette::Button);
  // The text sits in the left half; the arrow and the frame are elsewhere.
  double best = 1.0;
  for (int y = image.height() / 4; y < image.height() * 3 / 4; ++y) {
    for (int x = image.width() / 16; x < image.width() / 2; ++x) {
      best = std::max(best,
                      ContrastRatio(QColor::fromRgba(image.pixel(x, y)),
                                    button));
    }
  }
  EXPECT_GE(best, 4.5) << (GetParam() ? "dark" : "light");
}

}  // namespace
}  // namespace gui
}  // namespace mozc

// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

#include "mac/english_toggle.h"

#include <vector>

#include "testing/gunit.h"

namespace mozc {
namespace mac {
namespace {

TEST(EnglishToggleDoublePressTest, SecondPressWithinTheWindow) {
  EnglishToggleDoublePress press;
  EXPECT_FALSE(press.IsSecondPress(10.0));
  press.Arm(10.0);
  EXPECT_TRUE(press.IsSecondPress(10.0));
  EXPECT_TRUE(press.IsSecondPress(10.2));
  EXPECT_TRUE(press.IsSecondPress(10.39));
  EXPECT_FALSE(press.IsSecondPress(10.41));
  EXPECT_FALSE(press.IsSecondPress(11.0));
  // A clock that went back is not a double press.
  EXPECT_FALSE(press.IsSecondPress(9.9));
}

TEST(EnglishToggleDoublePressTest, CancelAndRearm) {
  EnglishToggleDoublePress press;
  press.Arm(1.0);
  EXPECT_TRUE(press.armed());
  press.Cancel();
  EXPECT_FALSE(press.armed());
  EXPECT_FALSE(press.IsSecondPress(1.1));
  press.Arm(2.0);
  EXPECT_FALSE(press.IsSecondPress(1.1));
  EXPECT_TRUE(press.IsSecondPress(2.3));
}

TEST(EnglishToggleDoublePressTest, WindowIsAboutFourHundredMilliseconds) {
  EXPECT_GE(kEnglishToggleDoublePressSeconds, 0.3);
  EXPECT_LE(kEnglishToggleDoublePressSeconds, 0.5);
  EXPECT_EQ(kEnglishToggleMessageSeconds, 1.0);
}

TEST(EnglishToggleMessageTest, BothLanguages) {
  EXPECT_EQ(EnglishToggleMessage(true, false), "Suggestions on");
  EXPECT_EQ(EnglishToggleMessage(false, false), "Suggestions off");
  EXPECT_EQ(EnglishToggleMessage(true, true), "英語の候補: オン");
  EXPECT_EQ(EnglishToggleMessage(false, true), "英語の候補: オフ");
}

TEST(LiveConversionToggleMessageTest, BothLanguages) {
  EXPECT_EQ(LiveConversionToggleMessage(true, false), "Live conversion: On");
  EXPECT_EQ(LiveConversionToggleMessage(false, false), "Live conversion: Off");
  EXPECT_EQ(LiveConversionToggleMessage(true, true), "ライブ変換: オン");
  EXPECT_EQ(LiveConversionToggleMessage(false, true), "ライブ変換: オフ");
  EXPECT_EQ(LiveConversionBlockedMessage(false),
            "Live conversion: Off (convert at punctuations is on)");
  EXPECT_EQ(LiveConversionBlockedMessage(true), "ライブ変換: オフ（句読点変換がオン）");
}

TEST(EnglishToggleMessageTest, UiLanguage) {
  EXPECT_TRUE(IsJapaneseUiLanguage("ja"));
  EXPECT_TRUE(IsJapaneseUiLanguage("ja-JP"));
  EXPECT_TRUE(IsJapaneseUiLanguage("ja_JP"));
  EXPECT_FALSE(IsJapaneseUiLanguage("en"));
  EXPECT_FALSE(IsJapaneseUiLanguage("en-JP"));
  EXPECT_FALSE(IsJapaneseUiLanguage("jam"));
  EXPECT_FALSE(IsJapaneseUiLanguage(""));
}

TEST(EnglishTogglePressTimeTest, WithoutATimestampTheClock) {
  EXPECT_EQ(EnglishTogglePressTime(12.5, 99.0), 12.5);
  EXPECT_EQ(EnglishTogglePressTime(0, 99.0), 99.0);
  // Two such presses far apart are not a double press.
  EnglishToggleDoublePress press;
  press.Arm(EnglishTogglePressTime(0, 100.0));
  EXPECT_FALSE(press.IsSecondPress(EnglishTogglePressTime(0, 105.0)));
  EXPECT_TRUE(press.IsSecondPress(EnglishTogglePressTime(0, 100.2)));
}

TEST(PickScreenForCursorTest, TheScreenHoldingTheCursor) {
  // Two screens side by side, the second one higher.
  const std::vector<ScreenRect> screens = {{0, 0, 1440, 900},
                                           {1440, 200, 1920, 1080}};
  EXPECT_EQ(PickScreenForCursor({100, 400, 2, 18}, screens, 0, 0), 0);
  EXPECT_EQ(PickScreenForCursor({2000, 900, 2, 18}, screens, 0, 0), 1);
  // A caret at the very left edge of the second screen.
  EXPECT_EQ(PickScreenForCursor({1440, 500, 0, 18}, screens, 0, 0), 1);
  // A caret without height on the bottom edge of the first screen.
  EXPECT_EQ(PickScreenForCursor({300, 0, 0, 0}, screens, 2000, 900), 0);
  // Across both: the one with most of it.
  EXPECT_EQ(PickScreenForCursor({1430, 500, 30, 18}, screens, 0, 0), 1);
  EXPECT_EQ(PickScreenForCursor({1420, 500, 30, 18}, screens, 0, 0), 0);
}

TEST(PickScreenForCursorTest, FallBackToTheMouseThenTheMainScreen) {
  const std::vector<ScreenRect> screens = {{0, 0, 1440, 900},
                                           {1440, 200, 1920, 1080}};
  // Off every screen: the screen with the mouse.
  EXPECT_EQ(PickScreenForCursor({-500, -500, 2, 18}, screens, 2000, 900), 1);
  EXPECT_EQ(PickScreenForCursor({-500, -500, 2, 18}, screens, 10, 10), 0);
  // Nowhere: the main screen.
  EXPECT_EQ(PickScreenForCursor({-500, -500, 2, 18}, screens, -1, -1), -1);
  EXPECT_EQ(PickScreenForCursor({100, 100, 2, 18}, {}, 100, 100), -1);
}

}  // namespace
}  // namespace mac
}  // namespace mozc

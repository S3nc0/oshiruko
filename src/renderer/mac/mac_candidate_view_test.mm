// Copyright 2026, Mozkey authors.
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
//     * Neither the name of Mozkey authors nor the names of its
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

// Layout tests of the macOS candidate window and usage panel views. The views
// are laid out without a window; the style is built from a config in memory,
// so no user setting is read.

#import <Cocoa/Cocoa.h>
#import <CoreText/CoreText.h>

#include <string>

#include "base/coordinates.h"
#include "protocol/candidate_window.pb.h"
#include "protocol/config.pb.h"
#include "protocol/renderer_style.pb.h"
#include "renderer/mac/CandidateView.h"
#include "renderer/mac/ConversionStatusWindow.h"
#include "renderer/mac/InfolistView.h"
#include "renderer/mac/mac_view_util.h"
#include "renderer/mac/mac_writing_direction.h"
#include "renderer/renderer_color_theme.h"
#include "renderer/renderer_material_theme.h"
#include "renderer/renderer_style_config.h"
#include "renderer/renderer_style_handler.h"
#include "testing/gunit.h"

namespace mozc {
namespace renderer {
namespace mac {
namespace {

using commands::CandidateWindow;
using ::mozc::renderer::ConversionDisplayStatus;

// Installs the look the renderer would build for |config|.
void InstallLook(const config::Config &config) {
  const CandidateWindowLook look =
      BuildCandidateWindowLook(config, SystemColorTheme::kLight);
  RendererStyleHandler::SetRendererWindowStyles(
      look.style, look.style, RendererStyleHandler::RubyWindowStyle(),
      look.corner_radius, look.corner_radius,
      RendererStyleHandler::CandidateWindowEffectStyle(),
      RendererStyleHandler::CandidateWindowEffectStyle());
}

void AddCandidate(CandidateWindow *window, int index, const std::string &value,
                  bool ai = false, const std::string &description = "") {
  CandidateWindow::Candidate *candidate = window->add_candidate();
  candidate->set_index(index);
  candidate->set_id(index);
  candidate->set_value(value);
  candidate->mutable_annotation()->set_shortcut(std::to_string(index + 1));
  if (!description.empty()) {
    candidate->mutable_annotation()->set_description(description);
  }
  if (ai) {
    candidate->set_ai_chosen(true);
  }
}

CandidateWindow ConversionWindow(int rows, bool footer = true) {
  CandidateWindow window;
  window.set_category(commands::CONVERSION);
  window.set_size(rows);
  window.set_page_size(9);
  window.set_focused_index(0);
  for (int i = 0; i < rows; ++i) {
    AddCandidate(&window, i, "候補");
  }
  if (footer) {
    window.mutable_footer()->set_index_visible(true);
  }
  return window;
}

NSSize LayOut(const CandidateWindow &window, WritingDirection direction,
              CandidateView **out_view = nullptr) {
  CandidateView *view =
      [[CandidateView alloc] initWithFrame:NSMakeRect(0, 0, 1, 1)];
  [view setWritingDirection:direction];
  [view setCandidateWindow:&window];
  const NSSize size = [view updateLayout];
  if (out_view != nullptr) {
    *out_view = view;
  }
  return size;
}

class MacCandidateViewTest : public ::testing::Test {
 protected:
  void SetUp() override {
    [NSApplication sharedApplication];
    InstallLook(config::Config());
  }
  void TearDown() override {
    RendererStyleHandler::SetRendererWindowStyles(
        RendererStyle(), RendererStyle(),
        RendererStyleHandler::RubyWindowStyle(), 16, 16,
        RendererStyleHandler::CandidateWindowEffectStyle(),
        RendererStyleHandler::CandidateWindowEffectStyle());
  }
};

// BUG-19: long candidates made a vertical window taller than the screen.
TEST_F(MacCandidateViewTest, VerticalWindowHeightIsCapped) {
  CandidateWindow window = ConversionWindow(3);
  window.mutable_candidate(1)->set_value(
      "これはとても長い候補の文字列で縦書きの候補ウィンドウが画面より高くなる例です"
      "さらに続く長い長い文章");
  window.mutable_candidate(2)->set_value(
      "supercalifragilisticexpialidocious-extremely-long-identifier");
  const NSSize short_size = LayOut(ConversionWindow(3), WritingDirection::kVertical);
  const NSSize size = LayOut(window, WritingDirection::kVertical);
  // About 18 characters of the candidate font at the largest size, plus the
  // number, the paddings and the footer.
  EXPECT_LE(size.height, 520) << "short candidates: " << short_size.height;
  EXPECT_GT(size.height, short_size.height);
}

// BUG-22: long candidates made the horizontal window as wide as the screen.
TEST_F(MacCandidateViewTest, HorizontalWindowWidthIsCapped) {
  CandidateWindow window = ConversionWindow(3);
  window.mutable_candidate(1)->set_value(
      "これはとても長い候補の文字列で横書きの候補ウィンドウが画面の幅ほどになる例です");
  window.mutable_candidate(2)->mutable_annotation()->set_description(
      "とても長い説明の文字列もウィンドウを広げる例として付けておきます");
  const NSSize size = LayOut(window, WritingDirection::kHorizontal);
  EXPECT_LE(size.width, 480);
  const NSSize short_size =
      LayOut(ConversionWindow(3), WritingDirection::kHorizontal);
  EXPECT_GT(size.width, short_size.width);
}

// BUG-21: the focused column of the vertical window touched the top border.
TEST_F(MacCandidateViewTest, VerticalFocusedCandidateKeepsAnInset) {
  CandidateView *view = nil;
  LayOut(ConversionWindow(3), WritingDirection::kVertical, &view);
  const Rect focused = [view cascadingAnchorRectForRow:0];
  EXPECT_GE(focused.Top(), 4) << "the focused column starts at the border";
}

// BUG-21: the vertical window had no room for the AI label.
TEST_F(MacCandidateViewTest, VerticalWindowShowsTheAiLabel) {
  CandidateWindow plain = ConversionWindow(1);
  CandidateWindow ai = ConversionWindow(1);
  ai.mutable_candidate(0)->set_ai_chosen(true);
  const NSSize plain_size = LayOut(plain, WritingDirection::kVertical);
  const NSSize ai_size = LayOut(ai, WritingDirection::kVertical);
  EXPECT_GT(ai_size.height, plain_size.height)
      << "an AI-chosen candidate gets its label below the text";

  config::Config no_label;
  no_label.set_oshiruko_show_ai_label(false);
  InstallLook(no_label);
  EXPECT_EQ(LayOut(ai, WritingDirection::kVertical).height, plain_size.height);
}

// BUG-21: the vertical footer used the old one-line "2/9" look. It now has
// the divider and the height of the horizontal footer.
TEST_F(MacCandidateViewTest, VerticalFooterHasTheHorizontalHeight) {
  const NSSize with_footer =
      LayOut(ConversionWindow(3, true), WritingDirection::kVertical);
  const NSSize without_footer =
      LayOut(ConversionWindow(3, false), WritingDirection::kVertical);
  const NSSize horizontal_with =
      LayOut(ConversionWindow(3, true), WritingDirection::kHorizontal);
  const NSSize horizontal_without =
      LayOut(ConversionWindow(3, false), WritingDirection::kHorizontal);
  EXPECT_EQ(with_footer.height - without_footer.height,
            horizontal_with.height - horizontal_without.height);
}

// BUG-20.
// CoreText lays half-width katakana sideways in a vertical column, beside its
// centre line and touching each other. The helper moves such runs onto the
// centre line and spaces their glyphs; other text keeps its place.
TEST_F(MacCandidateViewTest, VerticalHalfWidthKatakanaIsCentredAndSpaced) {
  NSFont *font = [NSFont systemFontOfSize:20];
  NSMutableAttributedString *text = [[NSMutableAttributedString alloc]
      initWithString:@"今日ｷｮｳﾊ京"
          attributes:@{NSFontAttributeName : font}];
  MacViewUtil::CenterSidewaysHalfWidthKatakana(text);
  const CGFloat cap_half = CTFontGetCapHeight((__bridge CTFontRef)font) / 2;
  for (NSUInteger i = 0; i < [text length]; ++i) {
    const unichar c = [[text string] characterAtIndex:i];
    const bool half_width = c >= 0xFF61 && c <= 0xFF9F;
    NSNumber *offset =
        [text attribute:(__bridge NSString *)kCTBaselineOffsetAttributeName
                atIndex:i
         effectiveRange:nullptr];
    NSNumber *kern = [text attribute:(__bridge NSString *)kCTKernAttributeName
                             atIndex:i
                      effectiveRange:nullptr];
    if (half_width) {
      ASSERT_NE(nil, offset) << i;
      EXPECT_NEAR(cap_half, [offset doubleValue], 0.01) << i;
      ASSERT_NE(nil, kern) << i;
      EXPECT_NEAR(20 * 0.12, [kern doubleValue], 0.01) << i;
    } else {
      EXPECT_EQ(nil, offset) << i;
      EXPECT_EQ(nil, kern) << i;
    }
  }
}

// The same text in half-width katakana still lays out as a vertical window,
// shorter than in full width.
TEST_F(MacCandidateViewTest, VerticalHalfWidthKatakanaIsShorterThanFullWidth) {
  CandidateWindow half = ConversionWindow(1);
  half.mutable_candidate(0)->set_value("ｷｮｳﾊ");
  CandidateWindow full = ConversionWindow(1);
  full.mutable_candidate(0)->set_value("キョウハ");
  const NSSize half_size = LayOut(half, WritingDirection::kVertical);
  const NSSize full_size = LayOut(full, WritingDirection::kVertical);
  EXPECT_GT(half_size.height, 0);
  EXPECT_LE(half_size.height, full_size.height);
}

CandidateWindow UsageWindow(int entries, bool ai) {
  CandidateWindow window = ConversionWindow(2);
  window.mutable_candidate(0)->set_information_id(0);
  if (ai) {
    window.mutable_candidate(0)->set_ai_chosen(true);
  }
  commands::InformationList *usages = window.mutable_usages();
  usages->set_focused_index(0);
  for (int i = 0; i < entries; ++i) {
    commands::Information *info = usages->add_information();
    info->set_id(0);
    info->set_title("今日は");
    info->set_description(
        "「今日は」の誤変換の例。説明の文が長いときは何行かに折り返して表示されます。");
    info->add_candidate_id(0);
  }
  return window;
}

NSSize LayOutUsage(const CandidateWindow &window, WritingDirection direction,
                   int maximum_height = 0) {
  InfolistView *view =
      [[InfolistView alloc] initWithFrame:NSMakeRect(0, 0, 1, 1)];
  [view setWritingDirection:direction];
  [view setCandidateWindow:&window];
  [view setMaximumHeight:maximum_height];
  return [view updateLayout];
}

// The usage panel stops at its height limit; a short one is not stretched.
TEST_F(MacCandidateViewTest, UsagePanelHeightIsCapped) {
  const CandidateWindow tall = UsageWindow(12, false);
  const NSSize free_size = LayOutUsage(tall, WritingDirection::kHorizontal);
  ASSERT_GT(free_size.height, 300);
  EXPECT_EQ(300, LayOutUsage(tall, WritingDirection::kHorizontal, 300).height);
  const CandidateWindow one = UsageWindow(1, false);
  EXPECT_EQ(LayOutUsage(one, WritingDirection::kHorizontal).height,
            LayOutUsage(one, WritingDirection::kHorizontal, 300).height);
}

// Pixels of text in the rows from |top| to |bottom| (fractions of the
// height) of |view| drawn at its own size: pixels much darker than the
// panel's left padding on the same row.
int TextPixelsIn(NSView *view, CGFloat top, CGFloat bottom) {
  const NSRect bounds = view.bounds;
  NSBitmapImageRep *rep = [view bitmapImageRepForCachingDisplayInRect:bounds];
  [view cacheDisplayInRect:bounds toBitmapImageRep:rep];
  const NSInteger width = rep.pixelsWide;
  const NSInteger height = rep.pixelsHigh;
  const auto brightness = [&](NSInteger x, NSInteger y) {
    NSColor *color = [[rep colorAtX:x y:y]
        colorUsingColorSpace:[NSColorSpace sRGBColorSpace]];
    return (color.redComponent + color.greenComponent + color.blueComponent) /
           3.0;
  };
  int count = 0;
  for (NSInteger y = height * top; y < height * bottom; ++y) {
    const CGFloat background = brightness(width / 50 + 2, y);
    for (NSInteger x = width / 10; x < width * 9 / 10; ++x) {
      if (background - brightness(x, y) > 0.25) {
        ++count;
      }
    }
  }
  return count;
}

// A usage entry much taller than the height limit: the lines that fit are
// drawn, the last one cut with an ellipsis. The examples were left out
// whole, so the panel was empty below the meaning.
TEST_F(MacCandidateViewTest, TallUsageEntryFillsThePanelAtTheHeightLimit) {
  CandidateWindow window = UsageWindow(1, false);
  std::string description = "意味の行です。";
  for (int i = 1; i <= 60; ++i) {
    description += "\n例文その" + std::to_string(i) + "。この行は例です。";
  }
  window.mutable_usages()->mutable_information(0)->set_description(
      description);
  InfolistView *view =
      [[InfolistView alloc] initWithFrame:NSMakeRect(0, 0, 1, 1)];
  [view setWritingDirection:WritingDirection::kHorizontal];
  [view setCandidateWindow:&window];
  [view setMaximumHeight:300];
  const NSSize size = [view updateLayout];
  ASSERT_EQ(300, size.height);
  [view setFrameSize:size];
  // The word and the meaning are at the top, so the capture works...
  ASSERT_GT(TextPixelsIn(view, 0.0, 0.3), 100);
  // ...and the examples fill the lower half of the panel.
  EXPECT_GT(TextPixelsIn(view, 0.5, 0.95), 500);
}

// BUG-21: the vertical usage panel had no AI note. It now has the box, so an
// AI-chosen entry takes more room across the columns.
TEST_F(MacCandidateViewTest, VerticalUsagePanelShowsTheAiNote) {
  const NSSize plain = LayOutUsage(UsageWindow(1, false),
                                   WritingDirection::kVertical);
  const NSSize ai = LayOutUsage(UsageWindow(1, true), WritingDirection::kVertical);
  EXPECT_GT(ai.width, plain.width);
}

// The three sizes: every window and the panel grow from Small to Large, and
// Medium is about 20 % smaller than Large.
TEST_F(MacCandidateViewTest, WindowsFollowTheWindowSize) {
  const CandidateWindow window = UsageWindow(1, true);
  NSSize horizontal[3], vertical[3], usage[3];
  const config::Config::OshirukoWindowSize sizes[] = {
      config::Config::OSHIRUKO_WINDOW_SIZE_SMALL,
      config::Config::OSHIRUKO_WINDOW_SIZE_MEDIUM,
      config::Config::OSHIRUKO_WINDOW_SIZE_LARGE};
  for (int i = 0; i < 3; ++i) {
    config::Config config;
    config.set_oshiruko_window_size(sizes[i]);
    InstallLook(config);
    horizontal[i] = LayOut(window, WritingDirection::kHorizontal);
    vertical[i] = LayOut(window, WritingDirection::kVertical);
    usage[i] = LayOutUsage(window, WritingDirection::kHorizontal);
  }
  for (int i = 0; i < 2; ++i) {
    EXPECT_LT(horizontal[i].width, horizontal[i + 1].width) << i;
    EXPECT_LT(horizontal[i].height, horizontal[i + 1].height) << i;
    EXPECT_LT(vertical[i].width, vertical[i + 1].width) << i;
    EXPECT_LT(vertical[i].height, vertical[i + 1].height) << i;
    EXPECT_LT(usage[i].width, usage[i + 1].width) << i;
  }
  EXPECT_NEAR(0.8, horizontal[1].height / horizontal[2].height, 0.06);
  EXPECT_NEAR(0.8, horizontal[1].width / horizontal[2].width, 0.06);
  EXPECT_NEAR(0.8, usage[1].width / usage[2].width, 0.06);
}


// --- the text of the windows follows the macOS language ---------------------

bool HasJapanese(NSString *text) {
  for (NSUInteger i = 0; i < text.length; ++i) {
    const unichar c = [text characterAtIndex:i];
    if ((c >= 0x3041 && c <= 0x30FA) || (c >= 0x30FC && c <= 0x30FF) ||
        (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xFF66 && c <= 0xFF9F)) {
      return true;
    }
  }
  return false;
}

class ScopedPreferredLanguages {
 public:
  explicit ScopedPreferredLanguages(NSArray<NSString *> *languages) {
    MacViewUtil::SetPreferredLanguagesForTesting(languages);
  }
  ~ScopedPreferredLanguages() { MacViewUtil::SetPreferredLanguagesForTesting(nil); }
};

TEST(MacViewUtilLanguageTest, TheFirstOfJapaneseAndEnglishWins) {
  EXPECT_TRUE(MacViewUtil::IsJapaneseUiForLanguages(@[ @"ja-JP", @"en-US" ]));
  EXPECT_FALSE(MacViewUtil::IsJapaneseUiForLanguages(@[ @"en-GB", @"ja-JP" ]));
  EXPECT_TRUE(MacViewUtil::IsJapaneseUiForLanguages(@[ @"fr-FR", @"ja" ]));
  EXPECT_FALSE(MacViewUtil::IsJapaneseUiForLanguages(@[ @"fr-FR" ]));
  EXPECT_FALSE(MacViewUtil::IsJapaneseUiForLanguages(@[]));
}

// The footer of the conversion and suggestion windows (also the English list),
// the pin item of the right-click menu, the usage panel's AI note and the
// conversion status indicator: English words in the English UI, Japanese in
// the Japanese UI. The English list showed "Tab 選択 / Enter 確定" before.
TEST(MacRendererLanguageTest, WindowTextFollowsTheMacOSLanguage) {
  using config::Config;
  for (const bool japanese : {false, true}) {
    SCOPED_TRACE(japanese ? "ja" : "en");
    const ScopedPreferredLanguages languages(japanese ? @[ @"ja-JP" ]
                                                      : @[ @"en-US" ]);
    ASSERT_EQ(japanese, MacViewUtil::IsJapaneseUi());
    NSArray<NSString *> *texts = @[
      [CandidateView footerHintTextForCategory:commands::CONVERSION],
      [CandidateView footerHintTextForCategory:commands::SUGGESTION],
      [CandidateView footerHintTextForCategory:commands::PREDICTION],
      [CandidateView pinMenuTitleForPinnedCandidate:NO],
      [CandidateView pinMenuTitleForPinnedCandidate:YES],
      [InfolistView aiNoteText],
      @(ConversionStatusWindow::LabelText(ConversionDisplayStatus::kMozc,
                                          Config::CONVERSION_STATUS_FULL_LABEL)
            .c_str()),
      @(ConversionStatusWindow::LabelText(ConversionDisplayStatus::kReading,
                                          Config::CONVERSION_STATUS_FULL_LABEL)
            .c_str()),
      @(ConversionStatusWindow::LabelText(ConversionDisplayStatus::kMozc,
                                          Config::CONVERSION_STATUS_SYMBOL)
            .c_str()),
    ];
    for (NSString *text in texts) {
      ASSERT_GT(text.length, 0u);
      EXPECT_EQ(japanese, HasJapanese(text)) << text.UTF8String;
    }
    EXPECT_STREQ(japanese ? "Space 次へ Enter 確定" : "Space Next Enter Commit",
                 [CandidateView footerHintTextForCategory:commands::CONVERSION]
                     .UTF8String);
    for (const commands::Category category :
         {commands::SUGGESTION, commands::PREDICTION}) {
      EXPECT_STREQ(japanese ? "Tab 選択 Enter 確定" : "Tab Select Enter Commit",
                   [CandidateView footerHintTextForCategory:category].UTF8String);
    }
  }
}

}  // namespace
}  // namespace mac
}  // namespace renderer
}  // namespace mozc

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


// Renders the candidate window and the usage panel to PNG files without
// showing a window, for a visual check of the Material 3 theme:
//
//   bazelisk run --config=oss_macos //renderer:candidate_view_snapshot -- DIR
//
// It builds the styles directly, or for the size-* images from a made-up
// config through BuildCandidateWindowLook() as the renderer does (no user
// config is read or written), and uses a fake AI flag on some candidates. The window shadow is a separate window in
// the real renderer; here a soft drop shadow stands in for it.

#import <Cocoa/Cocoa.h>

#include <cstdio>
#include <string>
#include <vector>

#include "protocol/candidate_window.pb.h"
#include "protocol/config.pb.h"
#include "protocol/renderer_style.pb.h"
#include "renderer/mac/CandidateView.h"
#include "renderer/mac/InfolistView.h"
#include "renderer/mac/mac_view_util.h"
#include "renderer/mac/mac_writing_direction.h"
#include "renderer/renderer_material_theme.h"
#include "renderer/renderer_color_theme.h"
#include "renderer/renderer_style_config.h"
#include "renderer/renderer_style_handler.h"

namespace {

using mozc::commands::CandidateWindow;
using mozc::renderer::MaterialSeed;
using mozc::renderer::RendererStyle;
using mozc::renderer::RendererStyleHandler;
using mozc::renderer::mac::WritingDirection;

struct Options {
  bool dark = false;
  MaterialSeed seed = MaterialSeed::kGreen;
  uint32_t radius = 16;
  uint32_t size_percent = 100;
  bool show_ai_label = true;
  // A Config::OshirukoWindowSize: the style comes from a config with this
  // size (and the options above) as in the renderer. -1: built directly.
  int window_size = -1;
};

void InstallStyle(const Options &options) {
  if (options.window_size >= 0) {
    mozc::config::Config config;
    config.set_oshiruko_window_size(
        static_cast<mozc::config::Config::OshirukoWindowSize>(
            options.window_size));
    config.set_candidate_window_color_theme(
        options.dark ? mozc::config::Config::RENDERER_WINDOW_COLOR_DARK
                     : mozc::config::Config::RENDERER_WINDOW_COLOR_LIGHT);
    config.set_oshiruko_theme_seed(
        static_cast<mozc::config::Config::OshirukoThemeSeed>(options.seed));
    config.set_candidate_window_custom_corner_radius(options.radius);
    config.set_oshiruko_show_ai_label(options.show_ai_label);
    const mozc::renderer::CandidateWindowLook look =
        mozc::renderer::BuildCandidateWindowLook(
            config, options.dark ? mozc::renderer::SystemColorTheme::kDark
                                 : mozc::renderer::SystemColorTheme::kLight);
    RendererStyleHandler::SetRendererWindowStyles(
        look.style, look.style, RendererStyleHandler::RubyWindowStyle(),
        look.corner_radius, look.corner_radius,
        RendererStyleHandler::CandidateWindowEffectStyle(),
        RendererStyleHandler::CandidateWindowEffectStyle());
    return;
  }
  RendererStyle style;
  RendererStyleHandler::GetDefaultRendererStyle(&style);
  RendererStyleHandler::ApplyCandidateWindowTheme(options.dark, options.seed,
                                                  &style);
  RendererStyleHandler::ApplyCandidateWindowSize(options.size_percent, &style);
  style.set_show_ai_label(options.show_ai_label);
  RendererStyleHandler::SetRendererWindowStyles(
      style, style, RendererStyleHandler::RubyWindowStyle(), options.radius,
      options.radius, RendererStyleHandler::CandidateWindowEffectStyle(),
      RendererStyleHandler::CandidateWindowEffectStyle());
}

void AddCandidate(CandidateWindow *window, int index, const char *value,
                  const char *shortcut, const char *description, bool ai,
                  bool has_usage) {
  auto *candidate = window->add_candidate();
  candidate->set_index(index);
  candidate->set_id(index);
  candidate->set_value(value);
  if (shortcut != nullptr) {
    candidate->mutable_annotation()->set_shortcut(shortcut);
  }
  if (description != nullptr) {
    candidate->mutable_annotation()->set_description(description);
  }
  if (ai) {
    candidate->set_ai_chosen(true);
  }
  if (has_usage) {
    candidate->set_information_id(0);
  }
}

CandidateWindow ConversionWindow(int focused, bool history_label) {
  CandidateWindow window;
  window.set_category(mozc::commands::CONVERSION);
  window.set_size(18);
  window.set_position(0);
  window.set_page_size(9);
  window.set_focused_index(focused);
  AddCandidate(&window, 0, "今日は", "1", nullptr, false, false);
  AddCandidate(&window, 1, "京は", "2", nullptr, true, true);
  AddCandidate(&window, 2, "教派", "3", nullptr, false, false);
  AddCandidate(&window, 3, "きょうは", "4", "ひらがな", true, false);
  AddCandidate(&window, 4, "キョウハ", "5", "カタカナ", false, false);
  AddCandidate(&window, 5, "今日わ", "6", nullptr, false, false);
  AddCandidate(&window, 6, "強は", "7", nullptr, false, false);
  AddCandidate(&window, 7, "共は", "8", nullptr, false, false);
  AddCandidate(&window, 8, "ｷｮｳﾊ", "9", "半角カタカナ", false, false);
  auto *footer = window.mutable_footer();
  footer->set_index_visible(true);
  if (history_label) {
    footer->set_label("Ctrl+Delで履歴削除");
  }
  return window;
}

CandidateWindow SuggestionWindow() {
  CandidateWindow window;
  window.set_category(mozc::commands::SUGGESTION);
  window.set_size(3);
  window.set_position(0);
  AddCandidate(&window, 0, "ありがとうございます", nullptr, nullptr, false,
               false);
  AddCandidate(&window, 1, "ありがとう", nullptr, nullptr, false, false);
  AddCandidate(&window, 2, "ありがたい", nullptr, nullptr, true, false);
  window.mutable_footer()->set_label("Tabキーで選択");
  return window;
}

// The same three rows while typing (a suggestion: no numbers, nothing
// focused), after Tab (a prediction) and after Space (a conversion). The window
// must not change size or move its text between the three.
CandidateWindow SameTextWindow(mozc::commands::Category category) {
  CandidateWindow window;
  window.set_category(category);
  window.set_size(3);
  window.set_position(0);
  window.set_page_size(9);
  const bool numbered = category != mozc::commands::SUGGESTION;
  const char *values[] = {"ありがとう", "ありがとうございます", "有難う"};
  const char *numbers[] = {"1", "2", "3"};
  for (int i = 0; i < 3; ++i) {
    AddCandidate(&window, i, values[i], numbered ? numbers[i] : nullptr,
                 nullptr, i == 1, false);
  }
  if (numbered) {
    window.set_focused_index(0);
    window.mutable_footer()->set_index_visible(true);
  } else {
    window.mutable_footer()->set_label("Tabキーで選択");
  }
  return window;
}

CandidateWindow UsageWindow(bool ai) {
  CandidateWindow window = ConversionWindow(1, false);
  auto *usages = window.mutable_usages();
  usages->set_focused_index(0);
  auto *first = usages->add_information();
  first->set_id(0);
  first->set_title("京は");
  first->set_description(
      "「今日は」の誤変換の例として挙げられる語。\n"
      "例: 京は晴れです。\n"
      "例: 京都の京は、都という意味。");
  first->add_candidate_id(ai ? 1 : 0);
  return window;
}

// Three usage entries; the second belongs to the focused candidate.
CandidateWindow MultiUsageWindow(bool ai) {
  CandidateWindow window = ConversionWindow(1, false);
  auto *usages = window.mutable_usages();
  usages->set_focused_index(1);
  const char *titles[] = {"今日は", "京は", "教派"};
  const char *descriptions[] = {
      "その日、本日を表す語に助詞「は」が付いた形。\n例: 今日は晴れです。",
      "「今日は」の誤変換の例として挙げられる語。\n例: 京は晴れです。\n例: 京都の京は、都という意味。",
      "ある教えの流派。\n例: 教派を超えた対話。"};
  for (int i = 0; i < 3; ++i) {
    auto *info = usages->add_information();
    info->set_id(i);
    info->set_title(titles[i]);
    info->set_description(descriptions[i]);
    // Entry i belongs to candidate id i (1 is the AI-chosen 京は).
    info->add_candidate_id(i == 1 && !ai ? 0 : i);
  }
  return window;
}

// Long made-up candidates: the window must stay a reasonable size and cut
// the text with an ellipsis.
CandidateWindow LongWindow() {
  CandidateWindow window;
  window.set_category(mozc::commands::CONVERSION);
  window.set_size(4);
  window.set_position(0);
  window.set_page_size(9);
  window.set_focused_index(1);
  AddCandidate(&window, 0, "長い候補", "1", nullptr, false, false);
  AddCandidate(&window, 1,
               "これはとても長い候補の文字列で窓が画面ほどに広がる例です",
               "2", nullptr, true, false);
  AddCandidate(&window, 2,
               "supercalifragilistic-example-identifier-that-is-long", "3",
               "英数", false, false);
  AddCandidate(&window, 3, "半角ｶﾀｶﾅ全角カナ混合の例", "4",
               "とても長い説明の文字列の例です", false, false);
  window.mutable_footer()->set_index_visible(true);
  return window;
}

// A usage entry much taller than a screen.
CandidateWindow TallUsageWindow() {
  CandidateWindow window = ConversionWindow(1, false);
  auto *usages = window.mutable_usages();
  usages->set_focused_index(0);
  auto *info = usages->add_information();
  info->set_id(0);
  info->set_title("京は");
  std::string description = "とても長い用例の説明。";
  for (int i = 1; i <= 60; ++i) {
    description += "\n例" + std::to_string(i) + ": 京は晴れです。京都の京は、都という意味。";
  }
  info->set_description(description);
  info->add_candidate_id(1);
  return window;
}

bool WritePng(NSBitmapImageRep *rep, NSString *path) {
  NSData *data = [rep representationUsingType:NSBitmapImageFileTypePNG
                                   properties:@{}];
  return [data writeToFile:path atomically:YES];
}

NSBitmapImageRep *NewRep(NSSize size, int scale) {
  NSBitmapImageRep *rep = [[NSBitmapImageRep alloc]
      initWithBitmapDataPlanes:nullptr
                    pixelsWide:static_cast<NSInteger>(size.width) * scale
                    pixelsHigh:static_cast<NSInteger>(size.height) * scale
                 bitsPerSample:8
               samplesPerPixel:4
                      hasAlpha:YES
                      isPlanar:NO
                colorSpaceName:NSCalibratedRGBColorSpace
                   bytesPerRow:0
                  bitsPerPixel:0];
  [rep setSize:size];
  return rep;
}

// Draws |view| at |size| (logical pixels) and |scale| device pixels each.
NSBitmapImageRep *DrawView(NSView *view, NSSize size, int scale) {
  [view setFrame:NSMakeRect(0, 0, size.width, size.height)];
  NSBitmapImageRep *content = NewRep(size, scale);
  NSGraphicsContext *context =
      [NSGraphicsContext graphicsContextWithBitmapImageRep:content];
  [NSGraphicsContext saveGraphicsState];
  [NSGraphicsContext setCurrentContext:context];
  [view displayRectIgnoringOpacity:[view bounds] inContext:context];
  [NSGraphicsContext restoreGraphicsState];
  return content;
}

struct Placed {
  NSBitmapImageRep *rep;
  NSRect rect;  // from the top left of the content, in logical pixels
};

// Draws the windows onto a backdrop with a soft shadow each, and saves a PNG.
bool Compose(const std::vector<Placed> &windows, const Options &options,
             int scale, NSString *path) {
  const CGFloat margin = 24;
  NSRect bounds = NSZeroRect;
  for (const Placed &placed : windows) {
    bounds = NSUnionRect(bounds, placed.rect);
  }
  const NSSize total = NSMakeSize(NSMaxX(bounds) + margin * 2,
                                  NSMaxY(bounds) + margin * 2);
  NSBitmapImageRep *final_rep = NewRep(total, scale);
  NSGraphicsContext *final_context =
      [NSGraphicsContext graphicsContextWithBitmapImageRep:final_rep];
  [NSGraphicsContext saveGraphicsState];
  [NSGraphicsContext setCurrentContext:final_context];
  // A desktop-like backdrop: light grey for light, dark grey for dark.
  [(options.dark ? [NSColor colorWithCalibratedWhite:0.12 alpha:1]
                 : [NSColor colorWithCalibratedWhite:0.82 alpha:1]) setFill];
  NSRectFill(NSMakeRect(0, 0, total.width, total.height));
  NSShadow *shadow = [[NSShadow alloc] init];
  [shadow setShadowOffset:NSMakeSize(0, -2)];
  [shadow setShadowBlurRadius:8];
  [shadow setShadowColor:[NSColor colorWithCalibratedWhite:0 alpha:0.20]];
  for (const Placed &placed : windows) {
    [NSGraphicsContext saveGraphicsState];
    [shadow set];
    NSImage *image = [[NSImage alloc] initWithSize:placed.rect.size];
    [image addRepresentation:placed.rep];
    // Cocoa counts from the bottom.
    [image drawInRect:NSMakeRect(margin + NSMinX(placed.rect),
                                 total.height - margin - NSMaxY(placed.rect),
                                 NSWidth(placed.rect), NSHeight(placed.rect))
             fromRect:NSZeroRect
            operation:NSCompositingOperationSourceOver
             fraction:1.0];
    [NSGraphicsContext restoreGraphicsState];
  }
  [NSGraphicsContext restoreGraphicsState];
  return WritePng(final_rep, path);
}

// Draws |view| at 2x onto a backdrop with a soft shadow, and saves a PNG.
bool Snapshot(NSView *view, NSSize size, const Options &options,
              NSString *path) {
  const int scale = 2;
  return Compose({{DrawView(view, size, scale),
                   NSMakeRect(0, 0, size.width, size.height)}},
                 options, scale, path);
}

// The usage panel's height limit, as the renderer sets it.
int UsageMaximumHeight() {
  RendererStyle style;
  RendererStyleHandler::GetRendererStyle(&style);
  return mozc::renderer::ScaleMaterialMetric(
      mozc::renderer::GetMaterialMetrics().usage_max_height,
      style.size_percent());
}

bool RenderCandidates(const CandidateWindow &window, WritingDirection direction,
                      const Options &options, NSString *path) {
  InstallStyle(options);
  CandidateView *view = [[CandidateView alloc] initWithFrame:NSMakeRect(0, 0, 1, 1)];
  [view setWritingDirection:direction];
  [view setCandidateWindow:&window];
  const NSSize size = [view updateLayout];
  std::printf("%s: %.0fx%.0f\n", [[path lastPathComponent] UTF8String],
              size.width, size.height);
  return Snapshot(view, size, options, path);
}

// Lays the three states of SameTextWindow() out and reports any difference
// in size or in where the candidate text starts.
bool SameLayoutInEveryState(WritingDirection direction,
                            const Options &options) {
  InstallStyle(options);
  bool same = true;
  NSSize first_size = NSZeroSize;
  mozc::Point first_anchor;
  bool first = true;
  for (const mozc::commands::Category category :
       {mozc::commands::SUGGESTION, mozc::commands::PREDICTION,
        mozc::commands::CONVERSION}) {
    const CandidateWindow window = SameTextWindow(category);
    CandidateView *view =
        [[CandidateView alloc] initWithFrame:NSMakeRect(0, 0, 1, 1)];
    [view setWritingDirection:direction];
    [view setCandidateWindow:&window];
    const NSSize size = [view updateLayout];
    const mozc::Point anchor = [view candidateAnchorOffset];
    std::printf("layout %s %s: %.0fx%.0f, text at %d,%d\n",
                direction == WritingDirection::kVertical ? "vertical"
                                                         : "horizontal",
                std::string(mozc::commands::Category_Name(category)).c_str(), size.width,
                size.height, anchor.x, anchor.y);
    if (first) {
      first_size = size;
      first_anchor = anchor;
      first = false;
    } else if (!NSEqualSizes(size, first_size) || anchor.x != first_anchor.x ||
               anchor.y != first_anchor.y) {
      same = false;
    }
  }
  if (!same) {
    std::fprintf(stderr, "the window changes between the three states\n");
  }
  return same;
}

bool RenderUsage(const CandidateWindow &window, WritingDirection direction,
                 const Options &options, NSString *path) {
  InstallStyle(options);
  InfolistView *view = [[InfolistView alloc] initWithFrame:NSMakeRect(0, 0, 1, 1)];
  [view setWritingDirection:direction];
  [view setCandidateWindow:&window];
  [view setMaximumHeight:UsageMaximumHeight()];
  const NSSize size = [view updateLayout];
  std::printf("%s: %.0fx%.0f\n", [[path lastPathComponent] UTF8String],
              size.width, size.height);
  return Snapshot(view, size, options, path);
}

// One window size: the suggestion window above, the conversion window with its
// usage panel below, at the gap the renderer keeps; at |scale| (1: a screen
// without Retina, 2: Retina). Horizontal or vertical writing.
bool RenderSizeSet(WritingDirection direction, const Options &options,
                   int scale, NSString *path) {
  InstallStyle(options);
  RendererStyle style;
  RendererStyleHandler::GetRendererStyle(&style);
  const CGFloat gap = mozc::renderer::ScaleMaterialMetric(
      mozc::renderer::GetMaterialMetrics().window_gap, style.size_percent());
  const CGFloat row_gap = 24;

  const CandidateWindow suggestion = SuggestionWindow();
  CandidateView *suggestion_view =
      [[CandidateView alloc] initWithFrame:NSMakeRect(0, 0, 1, 1)];
  [suggestion_view setWritingDirection:direction];
  [suggestion_view setCandidateWindow:&suggestion];
  const NSSize suggestion_size = [suggestion_view updateLayout];

  const CandidateWindow conversion = UsageWindow(true);
  CandidateView *conversion_view =
      [[CandidateView alloc] initWithFrame:NSMakeRect(0, 0, 1, 1)];
  [conversion_view setWritingDirection:direction];
  [conversion_view setCandidateWindow:&conversion];
  const NSSize conversion_size = [conversion_view updateLayout];

  InfolistView *usage_view =
      [[InfolistView alloc] initWithFrame:NSMakeRect(0, 0, 1, 1)];
  [usage_view setWritingDirection:direction];
  [usage_view setCandidateWindow:&conversion];
  [usage_view setMaximumHeight:UsageMaximumHeight()];
  const NSSize usage_size = [usage_view updateLayout];

  std::vector<Placed> windows;
  windows.push_back({DrawView(suggestion_view, suggestion_size, scale),
                     NSMakeRect(0, 0, suggestion_size.width,
                                suggestion_size.height)});
  const CGFloat top = suggestion_size.height + row_gap;
  if (direction == WritingDirection::kVertical) {
    // The panel goes on the left of a vertical window.
    windows.push_back({DrawView(usage_view, usage_size, scale),
                       NSMakeRect(0, top, usage_size.width, usage_size.height)});
    windows.push_back({DrawView(conversion_view, conversion_size, scale),
                       NSMakeRect(usage_size.width + gap, top,
                                  conversion_size.width,
                                  conversion_size.height)});
  } else {
    windows.push_back({DrawView(conversion_view, conversion_size, scale),
                       NSMakeRect(0, top, conversion_size.width,
                                  conversion_size.height)});
    windows.push_back({DrawView(usage_view, usage_size, scale),
                       NSMakeRect(conversion_size.width + gap, top,
                                  usage_size.width, usage_size.height)});
  }
  std::printf("%s: suggestion %.0fx%.0f, conversion %.0fx%.0f, usage "
              "%.0fx%.0f, gap %.0f, %d%%, font %.0f\n",
              [[path lastPathComponent] UTF8String], suggestion_size.width,
              suggestion_size.height, conversion_size.width,
              conversion_size.height, usage_size.width, usage_size.height, gap,
              style.size_percent(), style.candidate_style().font_size());
  return Compose(windows, options, scale, path);
}

}  // namespace

int RunCandidateViewSnapshot(int argc, char **argv) {
  @autoreleasepool {
    if (argc < 2) {
      std::fprintf(stderr, "usage: candidate_view_snapshot OUTPUT_DIR [en|ja]\n");
      return 2;
    }
    [NSApplication sharedApplication];
    // The words of the windows (footer, notes) follow the macOS language;
    // "en" or "ja" draws them in that language instead.
    if (argc >= 3) {
      mozc::renderer::mac::MacViewUtil::SetPreferredLanguagesForTesting(
          @[ [NSString stringWithUTF8String:argv[2]] ]);
    }
    NSString *dir = [NSString stringWithUTF8String:argv[1]];
    [[NSFileManager defaultManager] createDirectoryAtPath:dir
                              withIntermediateDirectories:YES
                                               attributes:nil
                                                    error:nil];
    int failures = 0;
    auto save = [&](bool ok) {
      if (!ok) ++failures;
    };
    auto path = [&](const char *name, const Options &o) {
      static const char *kSeeds[] = {"green", "teal", "blue", "purple", "orange"};
      return [dir stringByAppendingPathComponent:
                      [NSString stringWithFormat:@"%s-%s-%s.png",
                                                 kSeeds[static_cast<int>(o.seed)],
                                                 o.dark ? "dark" : "light", name]];
    };

    for (const bool dark : {false, true}) {
      // The three window sizes, from a config as the renderer reads it, on
      // Retina (2x) and on a screen without Retina (1x).
      const struct {
        mozc::config::Config::OshirukoWindowSize size;
        const char *name;
      } sizes[] = {
          {mozc::config::Config::OSHIRUKO_WINDOW_SIZE_SMALL, "small"},
          {mozc::config::Config::OSHIRUKO_WINDOW_SIZE_MEDIUM, "medium"},
          {mozc::config::Config::OSHIRUKO_WINDOW_SIZE_LARGE, "large"},
      };
      for (const auto &size : sizes) {
        Options z;
        z.dark = dark;
        z.window_size = size.size;
        for (const int scale : {2, 1}) {
          for (const WritingDirection direction :
               {WritingDirection::kHorizontal, WritingDirection::kVertical}) {
            const std::string name =
                std::string("size-") + size.name +
                (direction == WritingDirection::kVertical ? "-vertical" : "") +
                (scale == 1 ? "-1x" : "");
            save(RenderSizeSet(direction, z, scale, path(name.c_str(), z)));
          }
        }
      }

      Options o;
      o.dark = dark;
      // The same text while typing, after Tab and after Space, in two base
      // colours: the windows must look the same and not jump.
      for (const MaterialSeed seed : {MaterialSeed::kGreen, MaterialSeed::kBlue}) {
        Options s = o;
        s.seed = seed;
        save(SameLayoutInEveryState(WritingDirection::kHorizontal, s));
        save(RenderCandidates(SameTextWindow(mozc::commands::SUGGESTION),
                              WritingDirection::kHorizontal, s,
                              path("same-text-1-suggestion", s)));
        save(RenderCandidates(SameTextWindow(mozc::commands::PREDICTION),
                              WritingDirection::kHorizontal, s,
                              path("same-text-2-prediction", s)));
        save(RenderCandidates(SameTextWindow(mozc::commands::CONVERSION),
                              WritingDirection::kHorizontal, s,
                              path("same-text-3-conversion", s)));
      }
      save(SameLayoutInEveryState(WritingDirection::kVertical, o));
      save(RenderCandidates(ConversionWindow(1, false),
                            WritingDirection::kHorizontal, o, path("candidates", o)));
      save(RenderCandidates(ConversionWindow(8, true),
                            WritingDirection::kHorizontal, o, path("history-label", o)));
      save(RenderCandidates(SuggestionWindow(), WritingDirection::kHorizontal, o,
                            path("suggestion", o)));
      save(RenderCandidates(ConversionWindow(1, false),
                            WritingDirection::kVertical, o, path("candidates-vertical", o)));
      save(RenderUsage(UsageWindow(true), WritingDirection::kHorizontal, o,
                       path("usage-ai", o)));
      save(RenderUsage(UsageWindow(false), WritingDirection::kHorizontal, o,
                       path("usage", o)));
      save(RenderUsage(UsageWindow(true), WritingDirection::kVertical, o,
                       path("usage-vertical", o)));
      save(RenderUsage(MultiUsageWindow(true), WritingDirection::kHorizontal, o,
                       path("usage-multi", o)));
      save(RenderUsage(MultiUsageWindow(true), WritingDirection::kVertical, o,
                       path("usage-multi-vertical", o)));

      // The window layout bugs from the bug hunt.
      save(RenderCandidates(LongWindow(), WritingDirection::kVertical, o,
                            path("bug-vertical-long", o)));
      save(RenderCandidates(LongWindow(), WritingDirection::kHorizontal, o,
                            path("bug-horizontal-long", o)));
      save(RenderUsage(TallUsageWindow(), WritingDirection::kHorizontal, o,
                       path("bug-usage-tall", o)));
      {
        Options r4 = o;
        r4.radius = 4;
        save(RenderUsage(MultiUsageWindow(true), WritingDirection::kHorizontal,
                         r4, path("bug-usage-multi-radius4", o)));
      }

      Options no_ai = o;
      no_ai.show_ai_label = false;
      save(RenderCandidates(ConversionWindow(1, false),
                            WritingDirection::kHorizontal, no_ai, path("candidates-no-ai", o)));

      Options radius_small = o;
      radius_small.radius = 4;
      save(RenderCandidates(ConversionWindow(1, false),
                            WritingDirection::kHorizontal, radius_small,
                            path("candidates-radius4", o)));
      Options radius_big = o;
      radius_big.radius = 28;
      save(RenderCandidates(ConversionWindow(1, false),
                            WritingDirection::kHorizontal, radius_big,
                            path("candidates-radius28", o)));
      Options large = o;
      large.size_percent = 150;
      save(RenderCandidates(ConversionWindow(1, false),
                            WritingDirection::kHorizontal, large, path("candidates-150", o)));

      for (const MaterialSeed seed :
           {MaterialSeed::kTeal, MaterialSeed::kBlue, MaterialSeed::kPurple,
            MaterialSeed::kOrange}) {
        Options s = o;
        s.seed = seed;
        save(RenderCandidates(ConversionWindow(1, false),
                              WritingDirection::kHorizontal, s, path("candidates", s)));
      }
    }
    std::printf("wrote snapshots to %s (%d failures)\n", argv[1], failures);
    return failures == 0 ? 0 : 1;
  }
}

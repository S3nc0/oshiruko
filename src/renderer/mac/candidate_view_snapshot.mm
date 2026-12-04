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
// It builds the styles directly (no user config is read or written) and uses a
// fake AI flag on some candidates. The window shadow is a separate window in
// the real renderer; here a soft drop shadow stands in for it.

#import <Cocoa/Cocoa.h>

#include <cstdio>
#include <string>
#include <vector>

#include "protocol/candidate_window.pb.h"
#include "protocol/renderer_style.pb.h"
#include "renderer/mac/CandidateView.h"
#include "renderer/mac/InfolistView.h"
#include "renderer/mac/mac_writing_direction.h"
#include "renderer/renderer_material_theme.h"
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
};

void InstallStyle(const Options &options) {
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

bool WritePng(NSBitmapImageRep *rep, NSString *path) {
  NSData *data = [rep representationUsingType:NSBitmapImageFileTypePNG
                                   properties:@{}];
  return [data writeToFile:path atomically:YES];
}

// Draws |view| at 2x onto a backdrop with a soft shadow, and saves a PNG.
bool Snapshot(NSView *view, NSSize size, const Options &options,
              NSString *path) {
  const int scale = 2;
  const CGFloat margin = 24;
  [view setFrame:NSMakeRect(0, 0, size.width, size.height)];

  NSBitmapImageRep *content = [[NSBitmapImageRep alloc]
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
  [content setSize:size];
  NSGraphicsContext *context =
      [NSGraphicsContext graphicsContextWithBitmapImageRep:content];
  [NSGraphicsContext saveGraphicsState];
  [NSGraphicsContext setCurrentContext:context];
  [view displayRectIgnoringOpacity:[view bounds] inContext:context];
  [NSGraphicsContext restoreGraphicsState];

  const NSSize total = NSMakeSize(size.width + margin * 2, size.height + margin * 2);
  NSBitmapImageRep *final_rep = [[NSBitmapImageRep alloc]
      initWithBitmapDataPlanes:nullptr
                    pixelsWide:static_cast<NSInteger>(total.width) * scale
                    pixelsHigh:static_cast<NSInteger>(total.height) * scale
                 bitsPerSample:8
               samplesPerPixel:4
                      hasAlpha:YES
                      isPlanar:NO
                colorSpaceName:NSCalibratedRGBColorSpace
                   bytesPerRow:0
                  bitsPerPixel:0];
  [final_rep setSize:total];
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
  [NSGraphicsContext saveGraphicsState];
  [shadow set];
  NSImage *image = [[NSImage alloc] initWithSize:size];
  [image addRepresentation:content];
  [image drawInRect:NSMakeRect(margin, margin, size.width, size.height)
           fromRect:NSZeroRect
          operation:NSCompositingOperationSourceOver
           fraction:1.0];
  [NSGraphicsContext restoreGraphicsState];
  [NSGraphicsContext restoreGraphicsState];
  return WritePng(final_rep, path);
}

bool RenderCandidates(const CandidateWindow &window, WritingDirection direction,
                      const Options &options, NSString *path) {
  InstallStyle(options);
  CandidateView *view = [[CandidateView alloc] initWithFrame:NSMakeRect(0, 0, 1, 1)];
  [view setWritingDirection:direction];
  [view setCandidateWindow:&window];
  const NSSize size = [view updateLayout];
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
  const NSSize size = [view updateLayout];
  return Snapshot(view, size, options, path);
}

}  // namespace

int RunCandidateViewSnapshot(int argc, char **argv) {
  @autoreleasepool {
    if (argc < 2) {
      std::fprintf(stderr, "usage: candidate_view_snapshot OUTPUT_DIR\n");
      return 2;
    }
    [NSApplication sharedApplication];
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

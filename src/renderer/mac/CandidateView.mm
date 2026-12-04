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

#import "renderer/mac/CandidateView.h"

#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "absl/log/log.h"
#include "absl/strings/str_format.h"
#include "client/client_interface.h"
#include "protocol/commands.pb.h"
#include "protocol/renderer_style.pb.h"
#include "renderer/mac/mac_candidate_interaction.h"
#include "renderer/mac/mac_vertical_candidate_layout.h"
#include "renderer/mac/mac_view_util.h"
#include "renderer/renderer_material_theme.h"
#include "renderer/renderer_style_handler.h"
#include "renderer/table_layout.h"

using mozc::client::SendCommandInterface;
using mozc::commands::CandidateWindow;
using mozc::commands::Output;
using mozc::commands::SessionCommand;
using mozc::renderer::RendererStyleHandler;
using mozc::renderer::ColumnType;
using mozc::renderer::kColumnShortcut;
using mozc::renderer::kColumnGap1;
using mozc::renderer::kColumnCandidate;
using mozc::renderer::kColumnDescription;
using mozc::renderer::kNumberOfColumns;
using mozc::renderer::TableLayout;
using mozc::renderer::mac::ContainsPassiveSuggestionCandidateIdentity;
using mozc::renderer::mac::GetPassiveSuggestionCandidateIdentity;
using mozc::renderer::mac::IsPassiveSuggestionCandidateWindow;
using mozc::renderer::mac::MacVerticalCandidateLayout;
using mozc::renderer::mac::PassiveSuggestionCandidateIdentity;
using mozc::renderer::mac::MacViewUtil;
using mozc::renderer::mac::WritingDirection;

namespace {

constexpr int kVerticalCrossAxisEdgePadding = 2;
constexpr int kVerticalCandidateGap = 1;
constexpr int kVerticalCardHorizontalPadding = 2;
constexpr int kVerticalCardVerticalPadding = 7;
constexpr int kVerticalShortcutBodyGap = 5;
constexpr int kVerticalValueDescriptionGap = 12;

constexpr int kVerticalCoreTextSafety = 4;
constexpr int kVerticalInformationMarkerGap = 2;
constexpr int kVerticalInformationMarkerWidth = 14;
constexpr int kVerticalInformationMarkerHeight = 2;

NSDictionary *VerticalFrameAttributes() {
  return @{
    (__bridge id)kCTFrameProgressionAttributeName :
        @(kCTFrameProgressionRightToLeft)
  };
}

bool ShouldRenderFooterText(const std::string &text) {
  return text != "Tabキーで選択";
}

// Preserve the history-deletion wording, but render that long instruction
// slightly smaller in the native vertical footer so it does not dominate the
// candidate window's cross-axis width. Scale relative to the configured
// footer size so renderer style preferences remain effective.
bool IsHistoryDeletionFooterText(const std::string &text) {
  return text == "control+fn+deleteで履歴から削除";
}

CGFloat VerticalHistoryFooterLabelIndexGap(
    const mozc::renderer::RendererStyle::TextStyle &style) {
  return std::max<CGFloat>(
      0.0, static_cast<CGFloat>(style.right_padding()) * 2.0);
}

mozc::renderer::RendererStyle::TextStyle VerticalFooterTextStyle(
    const std::string &text,
    const mozc::renderer::RendererStyle::TextStyle &style) {
  auto result = style;
  if (IsHistoryDeletionFooterText(text) && result.has_font_size()) {
    result.set_font_size(result.font_size() * 6.0 / 7.0);
  }
  return result;
}

NSAttributedString *MakeVerticalAttributedString(
    const std::string &text,
    const mozc::renderer::RendererStyle::TextStyle &style) {
  NSAttributedString *base =
      MacViewUtil::ToNSAttributedString(text, style);
  NSMutableAttributedString *vertical =
      [[NSMutableAttributedString alloc] initWithAttributedString:base];
  if ([vertical length] == 0) {
    return vertical;
  }

  const NSRange full_range = NSMakeRange(0, [vertical length]);
  [vertical addAttribute:(__bridge id)kCTVerticalFormsAttributeName
                   value:@YES
                   range:full_range];

  NSFont *font =
      [base attribute:NSFontAttributeName atIndex:0 effectiveRange:nullptr];
  if (font != nil) {
    CTFontRef ct_font = CTFontCreateWithName(
        (__bridge CFStringRef)[font fontName], [font pointSize], nullptr);
    if (ct_font != nullptr) {
      [vertical addAttribute:(__bridge id)kCTFontAttributeName
                       value:(__bridge id)ct_font
                       range:full_range];
      CFRelease(ct_font);
    }
  }

  NSColor *foreground = [base attribute:NSForegroundColorAttributeName
                                atIndex:0
                         effectiveRange:nullptr];
  if (foreground != nil) {
    NSColor *rgb = [foreground colorUsingColorSpace:
        [NSColorSpace deviceRGBColorSpace]];
    if (rgb != nil && [rgb CGColor] != nullptr) {
      [vertical addAttribute:(__bridge id)kCTForegroundColorAttributeName
                       value:(__bridge id)[rgb CGColor]
                       range:full_range];
    }
  }

  return vertical;
}

CFIndex VisibleVerticalStringLength(
    CTFramesetterRef framesetter, CGFloat width, CGFloat height) {
  if (framesetter == nullptr || width <= 0 || height <= 0) {
    return 0;
  }

  const CGRect local_rect = CGRectMake(0, 0, width, height);
  CGPathRef path = CGPathCreateWithRect(local_rect, nullptr);
  if (path == nullptr) {
    return 0;
  }

  CTFrameRef frame = CTFramesetterCreateFrame(
      framesetter, CFRangeMake(0, 0), path,
      (__bridge CFDictionaryRef)VerticalFrameAttributes());
  CGPathRelease(path);
  if (frame == nullptr) {
    return 0;
  }

  const CFRange visible = CTFrameGetVisibleStringRange(frame);
  CFRelease(frame);
  return visible.length;
}

struct VerticalTextMeasurement {
  mozc::Size layout_size;
  int frame_width = 0;
};

VerticalTextMeasurement MeasureVerticalAttributedString(
    const NSAttributedString *text) {
  if (text == nil || [text length] == 0) {
    return VerticalTextMeasurement();
  }

  CTFramesetterRef framesetter = CTFramesetterCreateWithAttributedString(
      (__bridge CFAttributedStringRef)text);
  if (framesetter == nullptr) {
    return VerticalTextMeasurement();
  }

  CFRange fit_range = CFRangeMake(0, 0);
  const CGSize suggested = CTFramesetterSuggestFrameSizeWithConstraints(
      framesetter, CFRangeMake(0, 0),
      (__bridge CFDictionaryRef)VerticalFrameAttributes(),
      CGSizeMake(CGFLOAT_MAX, CGFLOAT_MAX), &fit_range);

  NSFont *font =
      [text attribute:NSFontAttributeName atIndex:0 effectiveRange:nullptr];
  const CGFloat line_floor =
      font != nil
          ? std::ceil(std::max<CGFloat>(
                1.0, [font ascender] - [font descender] + [font leading]))
          : 1.0;
  const CGFloat point_size =
      font != nil ? std::max<CGFloat>(1.0, [font pointSize]) : 16.0;

  // Core Text needs this technical frame width for reliable vertical
  // full-fit. Keep it independent from the visible candidate-card width.
  const CGFloat frame_width = std::ceil(std::max<CGFloat>(
      line_floor, std::max<CGFloat>(1.0, suggested.width) + 1.0));

  CGFloat low = 1.0;
  CGFloat high = std::max({
      std::ceil(std::max<CGFloat>(1.0, suggested.height)) + 4.0,
      line_floor + 4.0,
      point_size * std::max<NSUInteger>(1, [text length]) * 2.5 + 32.0,
  });

  const CFIndex total_length = static_cast<CFIndex>([text length]);
  while (VisibleVerticalStringLength(framesetter, frame_width, high) <
         total_length) {
    high *= 2.0;
    if (high > 20000.0) {
      break;
    }
  }

  for (int iteration = 0; iteration < 24; ++iteration) {
    const CGFloat middle = (low + high) / 2.0;
    if (VisibleVerticalStringLength(framesetter, frame_width, middle) >=
        total_length) {
      high = middle;
    } else {
      low = middle;
    }
  }

  const CGFloat visible_fit_height = std::ceil(high + 1.0);
  const CGFloat frame_height = std::ceil(std::max({
      std::max<CGFloat>(1.0, suggested.height),
      visible_fit_height,
      line_floor,
  }));

  const CFIndex visible_length =
      VisibleVerticalStringLength(framesetter, frame_width, frame_height);

  // Keep the visible card width independent from Core Text's technical
  // typographic cross-axis.  In vertical mode ASCII can report about twice the
  // nominal CJK cross-axis even though its rasterized glyph ink is much
  // narrower.  Use one normal line box as the floor and expand only when the
  // actual glyph-path ink really exceeds it.  The full-fit technical frame
  // width above remains unchanged.
  CGFloat visual_width = line_floor;
  CTLineRef line = CTLineCreateWithAttributedString(
      (__bridge CFAttributedStringRef)text);
  if (line != nullptr) {
    const CGRect glyph_bounds =
        CTLineGetBoundsWithOptions(line, kCTLineBoundsUseGlyphPathBounds);
    if (std::isfinite(glyph_bounds.size.height)) {
      visual_width = std::ceil(std::max<CGFloat>(
          line_floor, std::max<CGFloat>(1.0, glyph_bounds.size.height)));
    }
    CFRelease(line);
  }

  CFRelease(framesetter);

  if (fit_range.location != 0 ||
      fit_range.length != total_length ||
      visible_length != total_length) {
    LOG(WARNING) << "Core Text vertical measurement mismatch: suggested="
                 << fit_range.location << "+" << fit_range.length
                 << " visible=" << visible_length
                 << " total=" << total_length;
  }

  return VerticalTextMeasurement{
      mozc::Size(
          std::max(1, static_cast<int>(visual_width)),
          std::max(1, static_cast<int>(frame_height))),
      std::max(1, static_cast<int>(frame_width)),
  };
}

void DrawVerticalAttributedString(const NSAttributedString *text,
                                  const NSRect &rect,
                                  CGFloat frame_width) {
  if (text == nil || [text length] == 0 ||
      rect.size.width <= 0 || rect.size.height <= 0) {
    return;
  }

  CTFramesetterRef framesetter = CTFramesetterCreateWithAttributedString(
      (__bridge CFAttributedStringRef)text);
  if (framesetter == nullptr) {
    return;
  }

  // Keep the proven full-fit Core Text frame width even when the visible
  // layout/card is narrower. Center that technical frame over the visual rect,
  // then apply the existing direct CTFrame line-origin correction.
  const CGFloat draw_width =
      std::max<CGFloat>(1.0, frame_width) + kVerticalCoreTextSafety;
  const NSRect draw_rect = NSMakeRect(
      NSMidX(rect) - draw_width / 2.0, rect.origin.y,
      draw_width, rect.size.height);
  const CGRect local_rect =
      CGRectMake(0, 0, draw_rect.size.width, draw_rect.size.height);
  CGPathRef path = CGPathCreateWithRect(local_rect, nullptr);
  if (path == nullptr) {
    CFRelease(framesetter);
    return;
  }
  CTFrameRef frame = CTFramesetterCreateFrame(
      framesetter, CFRangeMake(0, 0), path,
      (__bridge CFDictionaryRef)VerticalFrameAttributes());

  CGFloat correction_x = 0.0;
  if (frame != nullptr) {
    CFArrayRef lines = CTFrameGetLines(frame);
    const CFIndex line_count =
        lines != nullptr ? CFArrayGetCount(lines) : 0;
    if (line_count > 0) {
      std::vector<CGPoint> origins(static_cast<size_t>(line_count));
      CTFrameGetLineOrigins(
          frame, CFRangeMake(0, 0), origins.data());

      // kCTFrameProgressionRightToLeft places the vertical line off the
      // geometric center of the frame.  Center the actual CTFrame line origin
      // directly; adding or subtracting half a glyph width over-corrects it.
      correction_x = draw_rect.size.width / 2.0 - origins[0].x;
    }
    if (line_count != 1) {
      LOG(WARNING) << "Unexpected vertical CTFrame line count: "
                   << line_count;
    }
  }

  CGContextRef context = [[NSGraphicsContext currentContext] CGContext];
  if (context != nullptr && frame != nullptr) {
    // CandidateView is flipped. Core Text draws in Quartz coordinates, so
    // compensate locally rather than changing the NSView's global geometry.
    CGContextSaveGState(context);
    CGContextSetTextMatrix(context, CGAffineTransformIdentity);
    CGContextTranslateCTM(
        context, NSMinX(draw_rect) + correction_x, NSMaxY(draw_rect));
    CGContextScaleCTM(context, 1.0, -1.0);
    CTFrameDraw(frame, context);
    CGContextRestoreGState(context);
  }

  if (frame != nullptr) {
    CFRelease(frame);
  }
  CGPathRelease(path);
  CFRelease(framesetter);
}


// ---------------------------------------------------------------------------
// Material 3 helpers (see renderer/renderer_material_theme.h for the numbers).
// ---------------------------------------------------------------------------
using mozc::renderer::RendererStyle;

int ScaledMetric(const RendererStyle &style, int value) {
  return mozc::renderer::ScaleMaterialMetric(value, style.size_percent());
}

double ScaledFont(const RendererStyle &style, double value) {
  return value * style.size_percent() / 100.0;
}

NSColor *ColorOf(const RendererStyle::RGBAColor &color) {
  return MacViewUtil::ToNSColor(color);
}

// Candidate text as shown, with the annotation prefix and suffix.
std::string CandidateDisplayValue(const CandidateWindow::Candidate &candidate) {
  std::string value = candidate.value();
  if (candidate.annotation().has_prefix()) {
    value.insert(0, candidate.annotation().prefix());
  }
  if (candidate.annotation().has_suffix()) {
    value.append(candidate.annotation().suffix());
  }
  return value;
}

// The "AI" label is drawn only when the Appearance switch is on and the core
// marked the candidate as AI-chosen (CandidateWindow.Candidate.ai_chosen).
bool ShowsAiLabel(const RendererStyle &style,
                  const CandidateWindow::Candidate &candidate) {
  return style.show_ai_label() && candidate.ai_chosen();
}

// Text of the focused row: onSecondaryContainer, at least medium weight.
// |bump_weight| is false for vertical text, whose frames are measured at the
// regular weight.
RendererStyle::TextStyle FocusedTextStyle(const RendererStyle::TextStyle &base,
                                          const RendererStyle &style,
                                          bool bump_weight = true) {
  RendererStyle::TextStyle result = base;
  if (style.has_focused_text_color()) {
    *result.mutable_foreground_color() = style.focused_text_color();
  }
  if (bump_weight) {
    result.set_font_weight(
        std::max(result.font_weight(), mozc::renderer::kMaterialMediumWeight));
  }
  return result;
}

RendererStyle::TextStyle AiLabelTextStyle(const RendererStyle &style) {
  RendererStyle::TextStyle result;
  result.set_font_size(ScaledFont(
      style, mozc::renderer::GetMaterialTypeScale().ai_label));
  result.set_font_weight(mozc::renderer::kMaterialMediumWeight);
  if (style.has_candidate_style() && style.candidate_style().has_font_name()) {
    result.set_font_name(style.candidate_style().font_name());
  }
  *result.mutable_foreground_color() = style.ai_label_text_color();
  return result;
}

RendererStyle::TextStyle KeyHintTextStyle(const RendererStyle &style,
                                          bool key_cap) {
  RendererStyle::TextStyle result = style.footer_style();
  result.set_left_padding(0);
  result.set_right_padding(0);
  result.set_font_size(ScaledFont(
      style, key_cap ? mozc::renderer::GetMaterialTypeScale().key_hint
                     : mozc::renderer::GetMaterialTypeScale().footer));
  return result;
}

struct FooterHint {
  const char *key;
  const char *label;
};

// The suggestion window (shown while typing, nothing chosen yet) has the same
// footer as the other two, so the window keeps its height when Tab, Space or
// an arrow key turns it into a prediction or conversion window. Its hints say
// what the keys do in that state: Tab enters the list, Enter commits.
std::vector<FooterHint> FooterHintsFor(mozc::commands::Category category) {
  switch (category) {
    case mozc::commands::CONVERSION:
      return {{"Space", "次へ"}, {"Enter", "確定"}};
    case mozc::commands::PREDICTION:
    case mozc::commands::SUGGESTION:
      return {{"Tab", "選択"}, {"Enter", "確定"}};
    default:
      return {};
  }
}

// "page / pages" for the footer, from the focused candidate.
std::string FooterPageText(const CandidateWindow &window) {
  const int page_size = std::max<int>(1, window.page_size());
  const int total = std::max<int>(1, window.size());
  const int pages = (total + page_size - 1) / page_size;
  const int focused = window.has_focused_index()
                          ? static_cast<int>(window.focused_index())
                          : 0;
  const int page = std::min(pages, focused / page_size + 1);
  return absl::StrFormat("%d / %d", page, pages);
}

// The footer is drawn when the core sent one and there is something to say:
// a page count, an action label or the key hints.
bool MaterialFooterVisible(const CandidateWindow &window) {
  if (!window.has_footer()) {
    return false;
  }
  const mozc::commands::Footer &footer = window.footer();
  return footer.index_visible() ||
         (footer.has_label() && ShouldRenderFooterText(footer.label())) ||
         !FooterHintsFor(window.category()).empty();
}

// A rounded rectangle whose radius never exceeds half of its shorter side.
NSBezierPath *RoundedRectPath(NSRect rect, CGFloat radius) {
  const CGFloat limit =
      std::max<CGFloat>(0.0, std::min(NSWidth(rect), NSHeight(rect)) / 2.0);
  const CGFloat r = std::min(std::max<CGFloat>(radius, 0.0), limit);
  return [NSBezierPath bezierPathWithRoundedRect:rect xRadius:r yRadius:r];
}

CGFloat TextWidth(const std::string &text,
                  const RendererStyle::TextStyle &style) {
  if (text.empty()) {
    return 0.0;
  }
  return std::ceil([MacViewUtil::ToNSAttributedString(text, style) size].width);
}

// Draws |text| left-aligned at |x|, vertically centred in [top, top+height).
void DrawTextCentered(const std::string &text,
                      const RendererStyle::TextStyle &style, CGFloat x,
                      CGFloat top, CGFloat height) {
  if (text.empty()) {
    return;
  }
  NSAttributedString *string = MacViewUtil::ToNSAttributedString(text, style);
  const NSSize size = [string size];
  [string drawAtPoint:NSMakePoint(x, top + (height - size.height) / 2.0)];
}

// Draws the "AI" pill with its right edge at |right|. Returns its width.
CGFloat DrawAiPill(const RendererStyle &style, CGFloat right, CGFloat row_top,
                   CGFloat row_height) {
  const auto &metrics = mozc::renderer::GetMaterialMetrics();
  const RendererStyle::TextStyle text_style = AiLabelTextStyle(style);
  const CGFloat text_width = TextWidth("AI", text_style);
  const CGFloat width =
      text_width + 2 * ScaledMetric(style, metrics.ai_pill_horizontal_padding);
  const CGFloat height = ScaledMetric(style, metrics.ai_pill_height);
  const NSRect pill = NSMakeRect(right - width, row_top + (row_height - height) / 2.0,
                                 width, height);
  [ColorOf(style.ai_label_background_color()) setFill];
  [[NSBezierPath bezierPathWithRoundedRect:pill
                                   xRadius:height / 2.0
                                   yRadius:height / 2.0] fill];
  DrawTextCentered("AI", text_style,
                   pill.origin.x + (width - text_width) / 2.0, pill.origin.y,
                   height);
  return width;
}

CGFloat AiPillWidth(const RendererStyle &style) {
  const auto &metrics = mozc::renderer::GetMaterialMetrics();
  return TextWidth("AI", AiLabelTextStyle(style)) +
         2 * ScaledMetric(style, metrics.ai_pill_horizontal_padding);
}

// Width of "[key] label" hints, drawn right to left by DrawFooterHints.
CGFloat FooterHintsWidth(const RendererStyle &style,
                         const std::vector<FooterHint> &hints) {
  const auto &metrics = mozc::renderer::GetMaterialMetrics();
  const RendererStyle::TextStyle cap_style = KeyHintTextStyle(style, true);
  const RendererStyle::TextStyle label_style = KeyHintTextStyle(style, false);
  CGFloat width = 0;
  for (size_t i = 0; i < hints.size(); ++i) {
    if (i > 0) {
      width += ScaledMetric(style, 12);
    }
    width += TextWidth(hints[i].key, cap_style) +
             2 * ScaledMetric(style, metrics.key_cap_padding) +
             ScaledMetric(style, 4) + TextWidth(hints[i].label, label_style);
  }
  return width;
}

// Draws the key hints with the right edge of the last hint at |right|.
void DrawFooterHints(const RendererStyle &style,
                     const std::vector<FooterHint> &hints, CGFloat right,
                     CGFloat top, CGFloat height) {
  const auto &metrics = mozc::renderer::GetMaterialMetrics();
  const RendererStyle::TextStyle cap_style = KeyHintTextStyle(style, true);
  const RendererStyle::TextStyle label_style = KeyHintTextStyle(style, false);
  const CGFloat cap_height = ScaledMetric(style, metrics.key_cap_height);
  CGFloat x = right;
  for (size_t i = hints.size(); i > 0; --i) {
    const FooterHint &hint = hints[i - 1];
    const CGFloat label_width = TextWidth(hint.label, label_style);
    x -= label_width;
    DrawTextCentered(hint.label, label_style, x, top, height);
    x -= ScaledMetric(style, 4);
    const CGFloat key_width = TextWidth(hint.key, cap_style);
    const CGFloat cap_width =
        key_width + 2 * ScaledMetric(style, metrics.key_cap_padding);
    const NSRect cap = NSMakeRect(x - cap_width, top + (height - cap_height) / 2.0,
                                  cap_width, cap_height);
    [ColorOf(style.divider_color()) setStroke];
    NSBezierPath *outline = RoundedRectPath(
        NSInsetRect(cap, 0.5, 0.5), ScaledMetric(style, metrics.key_cap_radius));
    [outline setLineWidth:1.0];
    [outline stroke];
    DrawTextCentered(hint.key, cap_style,
                     cap.origin.x + (cap_width - key_width) / 2.0, cap.origin.y,
                     cap_height);
    x -= cap_width;
    if (i > 1) {
      x -= ScaledMetric(style, 12);
    }
  }
}

// Draws |text| right-aligned, ending at |right|, clipped with an ellipsis to
// |max_width|.
void DrawRightAlignedLabel(const std::string &text,
                           const RendererStyle::TextStyle &style, CGFloat right,
                           CGFloat max_width, CGFloat top, CGFloat height) {
  NSAttributedString *string = MacViewUtil::ToNSAttributedString(text, style);
  const CGFloat width = std::min<CGFloat>(std::ceil([string size].width), max_width);
  NSMutableParagraphStyle *paragraph = [[NSMutableParagraphStyle alloc] init];
  [paragraph setLineBreakMode:NSLineBreakByTruncatingTail];
  [paragraph setAlignment:NSTextAlignmentRight];
  NSMutableAttributedString *drawn =
      [[NSMutableAttributedString alloc] initWithAttributedString:string];
  [drawn addAttribute:NSParagraphStyleAttributeName
                value:paragraph
                range:NSMakeRange(0, [drawn length])];
  const CGFloat line_height = [string size].height;
  [drawn drawInRect:NSMakeRect(right - width, top + (height - line_height) / 2.0,
                               width, line_height)];
}

}  // namespace

// Those constants and most rendering logic is as same as Windows
// native candidate window.
// TODO(mukai): integrate and share the code among Win and Mac.

// Private method declarations.
@interface CandidateView ()
- (void)initializeDefaultStyle;
- (void)reloadStyleForCandidateWindow;
- (void)updateStyleDependentResources;
- (NSSize)updateVerticalLayout;
- (NSSize)verticalFooterSizeForAvailableWidth:(CGFloat)availableWidth;
- (void)drawVerticalRect:(NSRect)rect;
- (void)drawVerticalCandidate:(int)row;
- (void)drawVerticalFooter;

// Draw the |row|-th row.
- (void)drawRow:(int)row;

// Draw footer
- (void)drawFooter;

// Returns the candidate row under |localPos|, or -1 outside all rows.
- (int)candidateRowAtPoint:(mozc::Point)localPos;
@end

@implementation CandidateView {
  const NSImage *logoImage_;
  int columnMinimumWidth_;

  mozc::commands::CandidateWindow candidate_window_;
  mozc::renderer::TableLayout tableLayout_;
  mozc::renderer::mac::MacVerticalCandidateLayout verticalLayout_;
  mozc::renderer::RendererStyle style_;
  mozc::renderer::mac::WritingDirection writingDirection_;
  CGFloat cornerRadius_;
  bool verticalFooterLogoVisible_;

  // The row which has focused background.
  int focusedRow_;

  // Cache of attributed strings which is allocated at updateLayout.
  NSArray *candidateStringsCache_;

  // Core Text's technical vertical frame widths are intentionally wider than
  // the visual card widths. Keep them per candidate so drawing can preserve
  // full-fit while MacVerticalCandidateLayout stays purely visual.
  std::vector<int> verticalValueFrameWidths_;
  std::vector<int> verticalDescriptionFrameWidths_;

  // |command_sender_| holds a callback for mouse clicks.
  mozc::client::SendCommandInterface *command_sender_;

  // Passive suggestions are generated from a cloned Session context. Keep the
  // exact ID selected during the mouse gesture so an asynchronous renderer
  // refresh cannot reinterpret mouse-up against an unrelated candidate list.
  bool suggestionMouseGestureActive_;
  std::optional<PassiveSuggestionCandidateIdentity>
      pressedSuggestionCandidate_;

  // Captured identity for the synchronous native context menu.
  int32_t pinMenuCandidateId_;
  std::string pinMenuCandidateValue_;
  std::string pinMenuReading_;
  bool pinMenuWasPinned_;
}

#pragma mark initialization

- (id)initWithFrame:(NSRect)frame {
  self = [super initWithFrame:frame];
  if (self) {
    [self initializeDefaultStyle];
    focusedRow_ = -1;
    verticalFooterLogoVisible_ = false;
    writingDirection_ = WritingDirection::kHorizontal;
    suggestionMouseGestureActive_ = false;
  }
  return self;
}

- (void)initializeDefaultStyle {
  if (!RendererStyleHandler::GetRendererStyleForWindowType(
          RendererStyleHandler::RendererStyleType::kCandidate, &style_)) {
    RendererStyleHandler::GetDefaultRendererStyle(&style_);
  }
  cornerRadius_ = static_cast<CGFloat>(
      RendererStyleHandler::GetCandidateWindowCornerRadius(
          RendererStyleHandler::RendererStyleType::kCandidate));
  [self updateStyleDependentResources];

  // Default line width is specified as 1.0 pt, but the renderer expects
  // a one-pixel logical border.
  [NSBezierPath setDefaultLineWidth:1.0];
  [NSBezierPath setDefaultLineJoinStyle:NSLineJoinStyleMiter];
}

- (void)reloadStyleForCandidateWindow {
  const RendererStyleHandler::RendererStyleType style_type =
      RendererStyleHandler::GetRendererStyleTypeForCandidateWindow(
          candidate_window_);

  if (!RendererStyleHandler::GetRendererStyleForWindowType(style_type,
                                                            &style_)) {
    RendererStyleHandler::GetDefaultRendererStyle(&style_);
  }
  cornerRadius_ = static_cast<CGFloat>(
      RendererStyleHandler::GetCandidateWindowCornerRadius(style_type));

  [self updateStyleDependentResources];
}

- (void)updateStyleDependentResources {
  const std::string &logo_file_name = style_.logo_file_name();
  logoImage_ =
      [NSImage imageNamed:[NSString stringWithUTF8String:logo_file_name.c_str()]];

  if (logoImage_) {
    // Fix the image size. Sometimes the logical size can be smaller than the
    // underlying representation because of transparent margins.
    const NSArray *logoReps = [logoImage_ representations];
    if (logoReps && [logoReps count] > 0) {
      const NSImageRep *representation = [logoReps objectAtIndex:0];
      [logoImage_
          setSize:NSMakeSize([representation pixelsWide],
                             [representation pixelsHigh])];
    }
  }

  const NSAttributedString *minimumWidthText =
      MacViewUtil::ToNSAttributedString(
          style_.column_minimum_width_string(), style_.candidate_style());
  columnMinimumWidth_ =
      std::max(1, static_cast<int>([minimumWidthText size].width));
}

- (void)setCandidateWindow:(const CandidateWindow *)candidate_window {
  if (suggestionMouseGestureActive_ &&
      pressedSuggestionCandidate_.has_value() &&
      !ContainsPassiveSuggestionCandidateIdentity(
          *candidate_window, *pressedSuggestionCandidate_)) {
    pressedSuggestionCandidate_.reset();
  }

  candidate_window_ = *candidate_window;
  [self reloadStyleForCandidateWindow];
}

- (void)setWritingDirection:(WritingDirection)writing_direction {
  if (writingDirection_ == writing_direction) {
    return;
  }
  writingDirection_ = writing_direction;
  candidateStringsCache_ = nil;
}

- (void)setSendCommandInterface:(SendCommandInterface *)command_sender {
  command_sender_ = command_sender;
}

// Override of NSView.
- (BOOL)isFlipped {
  return YES;
}

- (void)dealloc {
  candidateStringsCache_ = nil;
}

- (const TableLayout *)tableLayout {
  return &tableLayout_;
}

- (mozc::Point)candidateAnchorOffset {
  if (writingDirection_ == WritingDirection::kVertical) {
    if (verticalLayout_.candidate_count() == 0) {
      return mozc::Point();
    }
    const mozc::Rect value_rect = verticalLayout_.GetValueRect(0);
    if (!value_rect.IsRectEmpty()) {
      return mozc::Point(value_rect.Left(), value_rect.Top());
    }
    const mozc::Rect candidate_rect = verticalLayout_.GetCandidateRect(0);
    return mozc::Point(candidate_rect.Left(), candidate_rect.Top());
  }

  return mozc::Point(
      tableLayout_.GetColumnRect(kColumnCandidate).Left(), 0);
}

- (mozc::Rect)cascadingAnchorRectForRow:(size_t)row {
  if (writingDirection_ == WritingDirection::kVertical) {
    return verticalLayout_.GetCandidateRect(row);
  }

  if (row >= static_cast<size_t>(tableLayout_.number_of_rows())) {
    return mozc::Rect();
  }
  mozc::Rect rect = tableLayout_.GetRowRect(static_cast<int>(row));
  // Preserve CandidateController's historical behavior: cascading placement
  // treats the scrollbar as part of the selected horizontal row.
  rect.size.width += tableLayout_.GetVScrollBarRect().Width();
  return rect;
}

#pragma mark drawing

- (NSSize)updateLayout {
  if (writingDirection_ == WritingDirection::kVertical) {
    return [self updateVerticalLayout];
  }

  candidateStringsCache_ = nil;
  verticalValueFrameWidths_.clear();
  verticalDescriptionFrameWidths_.clear();
  const auto &metrics = mozc::renderer::GetMaterialMetrics();
  const int rowPadding = style_.row_rect_padding();
  const int cellHeight =
      std::max(1, ScaledMetric(style_, metrics.row_height) - rowPadding * 2);

  tableLayout_.Initialize(candidate_window_.candidate_size(), kNumberOfColumns);
  tableLayout_.SetWindowBorder(style_.window_border());
  tableLayout_.SetRowRectPadding(rowPadding);

  // calculating focusedRow_
  if (candidate_window_.has_focused_index() && candidate_window_.candidate_size() > 0) {
    const int focusedIndex = candidate_window_.focused_index();
    focusedRow_ = focusedIndex - candidate_window_.candidate(0).index();
  } else {
    focusedRow_ = -1;
  }

  // Padding above the first row. The padding below the last row is the
  // footer, or a plain gap when there is no footer.
  tableLayout_.EnsureHeaderSize(
      mozc::Size(0, ScaledMetric(style_, metrics.window_padding)));
  if (MaterialFooterVisible(candidate_window_)) {
    const mozc::commands::Footer &footer = candidate_window_.footer();
    const bool hasLabel =
        footer.has_label() && ShouldRenderFooterText(footer.label());
    const std::string page =
        footer.index_visible() ? FooterPageText(candidate_window_) : "";
    RendererStyle::TextStyle footerText = style_.footer_style();
    footerText.set_left_padding(0);
    footerText.set_right_padding(0);
    const CGFloat rightWidth =
        hasLabel ? TextWidth(footer.label(), footerText)
                 : FooterHintsWidth(style_, FooterHintsFor(
                                                candidate_window_.category()));
    const CGFloat width =
        style_.footer_style().left_padding() + TextWidth(page, footerText) +
        (!page.empty() && rightWidth > 0 ? ScaledMetric(style_, 16) : 0) +
        rightWidth + style_.footer_style().right_padding();
    tableLayout_.EnsureFooterSize(mozc::Size(
        static_cast<int>(std::ceil(width)),
        ScaledMetric(style_, metrics.footer_gap) + 1 +
            ScaledMetric(style_, metrics.footer_height)));
  } else {
    tableLayout_.EnsureFooterSize(
        mozc::Size(0, ScaledMetric(style_, metrics.window_padding)));
  }

  // No scrollbar: the footer shows the page.

  // The gap column is a fixed spacer between the number and the candidate.
  // It also sets the row height.
  const int gapWidth = ScaledMetric(style_, metrics.number_gap);
  tableLayout_.EnsureCellSize(kColumnGap1, mozc::Size(gapWidth, cellHeight));

  const RendererStyle::TextStyle focusedCandidateStyle =
      FocusedTextStyle(style_.candidate_style(), style_);
  const bool showAiLabel = style_.show_ai_label();
  const CGFloat aiPillWidth = showAiLabel ? AiPillWidth(style_) : 0;
  const int numberMinWidth = ScaledMetric(style_, metrics.number_min_width);
  int shortcutColumnWidth = 0;

  for (int i = 0; i < candidate_window_.candidate_size(); ++i) {
    const CandidateWindow::Candidate &candidate = candidate_window_.candidate(i);
    const NSAttributedString *shortcut = MacViewUtil::ToNSAttributedString(
        (candidate.pinned() ? "固" : candidate.annotation().shortcut()),
        style_.shortcut_style());
    const std::string value = CandidateDisplayValue(candidate);

    const NSAttributedString *candidateValue =
        MacViewUtil::ToNSAttributedString(value, style_.candidate_style());
    const NSAttributedString *description = MacViewUtil::ToNSAttributedString(
        candidate.annotation().description(), style_.description_style());

    if ([shortcut length] > 0) {
      const int shortcutWidth = std::max<int>(
          static_cast<int>(std::ceil([shortcut size].width)), numberMinWidth) +
          style_.shortcut_style().left_padding() +
          style_.shortcut_style().right_padding();
      shortcutColumnWidth = std::max(shortcutColumnWidth, shortcutWidth);
    }
    if ([candidateValue length] > 0) {
      // Measure with the focused (medium) weight so that moving the focus
      // does not change the window width.
      const CGFloat valueWidth =
          TextWidth(value, focusedCandidateStyle) +
          style_.candidate_style().left_padding() +
          style_.candidate_style().right_padding();
      tableLayout_.EnsureCellSize(
          kColumnCandidate,
          mozc::Size(static_cast<int>(valueWidth), cellHeight));
    }

    // The description column holds the description and the AI label,
    // right-aligned, with a gap in front of it.
    CGFloat trailing = 0;
    if ([description length] > 0) {
      trailing += std::ceil([description size].width);
    }
    if (showAiLabel && candidate.ai_chosen()) {
      if (trailing > 0) {
        trailing += ScaledMetric(style_, metrics.ai_pill_gap);
      }
      trailing += aiPillWidth;
    }
    if (trailing > 0) {
      trailing += ScaledMetric(style_, metrics.row_text_padding) +
                  style_.description_style().right_padding();
      tableLayout_.EnsureCellSize(
          kColumnDescription,
          mozc::Size(static_cast<int>(std::ceil(trailing)), cellHeight));
    }
  }
  // The number column keeps its width when no row has a number (a
  // suggestion, or a list before Tab entered it), so the candidates stay where
  // they are when the numbers appear; the column is left blank.
  shortcutColumnWidth =
      std::max(shortcutColumnWidth,
               numberMinWidth + style_.shortcut_style().left_padding() +
                   style_.shortcut_style().right_padding());
  tableLayout_.EnsureCellSize(kColumnShortcut,
                              mozc::Size(shortcutColumnWidth, cellHeight));

  // At least 272 px wide in total, and wide enough for the longest
  // standard candidate. The candidate and description columns absorb the rest.
  const int borders = style_.window_border() * 2;
  const int availableForText =
      ScaledMetric(style_, metrics.window_width) - borders - rowPadding * 2 -
      shortcutColumnWidth - gapWidth;
  tableLayout_.EnsureColumnsWidth(kColumnCandidate, kColumnDescription,
                                  std::max(columnMinimumWidth_, availableForText));

  tableLayout_.FreezeLayout();
  return MacViewUtil::ToNSSize(tableLayout_.GetTotalSize());
}

- (NSSize)verticalFooterSizeForAvailableWidth:(CGFloat)availableWidth {
  verticalFooterLogoVisible_ = false;

  if (!candidate_window_.has_footer()) {
    return NSZeroSize;
  }

  const mozc::commands::Footer &footer = candidate_window_.footer();

  CGFloat textWidth = 0;
  CGFloat rightWidth = 0;
  CGFloat footerHeight = 0;
  bool hasOperationalText = false;

  if (footer.has_label() &&
      ShouldRenderFooterText(footer.label())) {
    const auto footerLabelStyle =
        VerticalFooterTextStyle(footer.label(), style_.footer_style());
    const NSAttributedString *footerLabel =
        MacViewUtil::ToNSAttributedString(footer.label(), footerLabelStyle);
    const NSSize labelSize = [footerLabel size];

    textWidth = std::max<CGFloat>(
        textWidth,
        std::max<CGFloat>(0.0, footerLabelStyle.left_padding()) +
            labelSize.width);
    footerHeight = std::max(footerHeight, labelSize.height);
    hasOperationalText = true;
  }

  if (footer.has_sub_label() &&
      ShouldRenderFooterText(footer.sub_label())) {
    const NSAttributedString *footerSubLabel =
        MacViewUtil::ToNSAttributedString(footer.sub_label(),
                                          style_.footer_sub_label_style());
    const NSSize subLabelSize = [footerSubLabel size];

    textWidth = std::max<CGFloat>(
        textWidth,
        std::max<CGFloat>(
            0.0, style_.footer_sub_label_style().left_padding()) +
            subLabelSize.width);
    footerHeight = std::max(footerHeight, subLabelSize.height);
    hasOperationalText = true;
  }

  // The index keeps its space while it is hidden (a suggestion, where nothing
  // is chosen yet), so the window does not change size when Tab, Space or an
  // arrow key shows it.
  {
    const NSString *footerIndex = [NSString
        stringWithFormat:@"%d/%d", candidate_window_.focused_index() + 1,
                         candidate_window_.size()];
    const NSAttributedString *footerAttributedIndex =
        MacViewUtil::ToNSAttributedString([footerIndex UTF8String],
                                          style_.footer_style());
    const NSSize indexSize = [footerAttributedIndex size];

    rightWidth =
        indexSize.width +
        std::max<CGFloat>(0.0, style_.footer_style().right_padding());
    footerHeight = std::max(footerHeight, indexSize.height);
  }

  CGFloat logoWidth = 0;
  CGFloat logoHeight = 0;
  if (footer.logo_visible() && logoImage_) {
    const NSSize logoSize = [logoImage_ size];
    logoWidth = logoSize.width;
    logoHeight = logoSize.height;
  }

  // Match the actual one-line drawing footprint:
  // [optional logo][label] ... [right-aligned index].
  const CGFloat labelIndexGap =
      footer.index_visible() && footer.has_label() &&
              ShouldRenderFooterText(footer.label()) &&
              IsHistoryDeletionFooterText(footer.label())
          ? VerticalHistoryFooterLabelIndexGap(style_.footer_style())
          : 0.0;
  const CGFloat withoutLogoWidth = textWidth + labelIndexGap + rightWidth;
  const CGFloat withLogoWidth = logoWidth + withoutLogoWidth;

  if (logoWidth > 0) {
    if (!hasOperationalText || availableWidth <= 0 ||
        withLogoWidth <= availableWidth) {
      verticalFooterLogoVisible_ = true;
    } else {
      // Operational text has priority over the decorative logo. If the logo
      // alone would force the whole vertical window wider, reuse that slot for
      // the label and keep the page index anchored at the right edge.
      verticalFooterLogoVisible_ = false;
    }
  }

  const CGFloat requiredWidth =
      (verticalFooterLogoVisible_ ? logoWidth : 0) + withoutLogoWidth;

  if (footerHeight > 0 && logoHeight > 0) {
    footerHeight = std::max(footerHeight, logoHeight);
  }
  if (footerHeight > 0) {
    footerHeight += style_.footer_border_colors_size();
  }

  return NSMakeSize(requiredWidth, footerHeight);
}

- (NSSize)updateVerticalLayout {
  candidateStringsCache_ = nil;
  verticalValueFrameWidths_.clear();
  verticalDescriptionFrameWidths_.clear();
  verticalValueFrameWidths_.reserve(candidate_window_.candidate_size());
  verticalDescriptionFrameWidths_.reserve(candidate_window_.candidate_size());

  if (candidate_window_.has_focused_index() &&
      candidate_window_.candidate_size() > 0) {
    const int focusedIndex = candidate_window_.focused_index();
    focusedRow_ = focusedIndex - candidate_window_.candidate(0).index();
  } else {
    focusedRow_ = -1;
  }

  std::vector<MacVerticalCandidateLayout::CandidateMetrics> metrics;
  metrics.reserve(candidate_window_.candidate_size());

  NSMutableArray *newCache = [[NSMutableArray array] init];
  const NSAttributedString *empty =
      [[NSAttributedString alloc] initWithString:@""];

  for (int i = 0; i < candidate_window_.candidate_size(); ++i) {
    const CandidateWindow::Candidate &candidate = candidate_window_.candidate(i);

    const NSAttributedString *shortcut = MacViewUtil::ToNSAttributedString(
        (candidate.pinned() ? "固" : candidate.annotation().shortcut()),
        style_.shortcut_style());

    std::string value = candidate.value();
    if (candidate.annotation().has_prefix()) {
      value.insert(0, candidate.annotation().prefix());
    }
    if (candidate.annotation().has_suffix()) {
      value.append(candidate.annotation().suffix());
    }

    const NSAttributedString *candidateValue = MakeVerticalAttributedString(
        value, style_.candidate_style());
    const NSAttributedString *description = MakeVerticalAttributedString(
        candidate.annotation().description(), style_.description_style());

    // A row without a number (a suggestion, or a list without shortcuts)
    // keeps the space of one, left blank, so the text does not move when Space
    // or an arrow key brings the numbers.
    const NSSize shortcutSize = [shortcut length] > 0
        ? [shortcut size]
        : [MacViewUtil::ToNSAttributedString("1", style_.shortcut_style())
              size];
    const VerticalTextMeasurement valueMeasurement =
        MeasureVerticalAttributedString(candidateValue);
    const VerticalTextMeasurement descriptionMeasurement =
        MeasureVerticalAttributedString(description);
    const mozc::Size informationMarkerSize =
        candidate.has_information_id()
            ? mozc::Size(kVerticalInformationMarkerWidth,
                         kVerticalInformationMarkerHeight)
            : mozc::Size();

    metrics.push_back(MacVerticalCandidateLayout::CandidateMetrics{
        MacViewUtil::ToSize(shortcutSize), valueMeasurement.layout_size,
        descriptionMeasurement.layout_size, informationMarkerSize});
    verticalValueFrameWidths_.push_back(valueMeasurement.frame_width);
    verticalDescriptionFrameWidths_.push_back(
        descriptionMeasurement.frame_width);

    // Preserve the existing four-column cache indexing so horizontal and
    // vertical drawing share the same semantic string slots. The gap entry is
    // intentionally empty because the vertical layout owns spacing as geometry.
    [newCache addObject:[NSArray arrayWithObjects:shortcut, empty, candidateValue,
                                                   description, nil]];
  }

  // Suggestions use the same geometry as conversion and prediction, so the
  // window does not change shape when Space or an arrow key turns one into
  // the other.
  MacVerticalCandidateLayout::Parameters parameters;
  parameters.window_border = style_.window_border();
  parameters.cross_axis_edge_padding = kVerticalCrossAxisEdgePadding;
  parameters.candidate_gap = kVerticalCandidateGap;
  parameters.card_horizontal_padding = kVerticalCardHorizontalPadding;
  parameters.card_vertical_padding = kVerticalCardVerticalPadding;
  parameters.shortcut_body_gap = kVerticalShortcutBodyGap;
  parameters.value_description_gap = kVerticalValueDescriptionGap;
  parameters.information_marker_gap = kVerticalInformationMarkerGap;

  // Establish the candidate body's natural cross-axis width first. Footer
  // content reuses that width before it is allowed to enlarge the window.
  parameters.footer_size = mozc::Size();
  verticalLayout_.Initialize(metrics, parameters);

  const CGFloat naturalInnerWidth = std::max<CGFloat>(
      0.0, verticalLayout_.GetTotalSize().width -
               parameters.window_border * 2);

  parameters.footer_size = MacViewUtil::ToSize(
      [self verticalFooterSizeForAvailableWidth:naturalInnerWidth]);

  verticalLayout_.Initialize(metrics, parameters);
  candidateStringsCache_ = newCache;
  return MacViewUtil::ToNSSize(verticalLayout_.GetTotalSize());
}

- (void)drawRect:(NSRect)rect {
  if (!Category_IsValid(candidate_window_.category())) {
    LOG(WARNING) << "Unknown candidates category: "
                 << candidate_window_.category();
    return;
  }

  if (writingDirection_ == WritingDirection::kVertical) {
    [self drawVerticalRect:rect];
    return;
  }

  // The NSPanel is transparent so the rounded silhouette must explicitly
  // clear stale pixels before drawing a new frame.
  NSRectFillUsingOperation(self.bounds, NSCompositingOperationClear);

  const NSRect pathBounds = NSInsetRect(self.bounds, 0.5, 0.5);
  const CGFloat maximumRadius = std::max<CGFloat>(
      0.0, std::min(NSWidth(pathBounds), NSHeight(pathBounds)) / 2.0);
  const CGFloat effectiveRadius =
      std::min(std::max<CGFloat>(cornerRadius_, 0.0), maximumRadius);
  NSBezierPath *windowPath =
      [NSBezierPath bezierPathWithRoundedRect:pathBounds
                                     xRadius:effectiveRadius
                                     yRadius:effectiveRadius];

  [NSGraphicsContext saveGraphicsState];
  [windowPath addClip];

  // Paint the complete view before drawing individual cells. Otherwise,
  // column gaps and unused layout regions would remain transparent.
  if (style_.candidate_style().has_background_color()) {
    [MacViewUtil::ToNSColor(
        style_.candidate_style().background_color()) set];
  } else {
    [NSColor.windowBackgroundColor set];
  }
  [NSBezierPath fillRect:self.bounds];

  for (int i = 0; i < candidate_window_.candidate_size(); ++i) {
    [self drawRow:i];
  }

  [self drawFooter];

  [NSGraphicsContext restoreGraphicsState];

  // Draw the rounded outer border last so it remains crisp at the clip edge.
  [MacViewUtil::ToNSColor(style_.border_color()) setStroke];
  [windowPath setLineWidth:1.0];
  [windowPath stroke];
}

- (void)drawVerticalRect:(NSRect)rect {
  (void)rect;
  // The outer silhouette intentionally mirrors the proven horizontal path.
  NSRectFillUsingOperation(self.bounds, NSCompositingOperationClear);

  const NSRect pathBounds = NSInsetRect(self.bounds, 0.5, 0.5);
  const CGFloat maximumRadius = std::max<CGFloat>(
      0.0, std::min(NSWidth(pathBounds), NSHeight(pathBounds)) / 2.0);
  const CGFloat effectiveRadius =
      std::min(std::max<CGFloat>(cornerRadius_, 0.0), maximumRadius);
  NSBezierPath *windowPath =
      [NSBezierPath bezierPathWithRoundedRect:pathBounds
                                     xRadius:effectiveRadius
                                     yRadius:effectiveRadius];

  [NSGraphicsContext saveGraphicsState];
  [windowPath addClip];

  if (style_.candidate_style().has_background_color()) {
    [MacViewUtil::ToNSColor(
        style_.candidate_style().background_color()) set];
  } else {
    [NSColor.windowBackgroundColor set];
  }
  [NSBezierPath fillRect:self.bounds];

  for (int i = 0; i < candidate_window_.candidate_size(); ++i) {
    [self drawVerticalCandidate:i];
  }
  [self drawVerticalFooter];

  [NSGraphicsContext restoreGraphicsState];

  [MacViewUtil::ToNSColor(style_.border_color()) setStroke];
  [windowPath setLineWidth:1.0];
  [windowPath stroke];
}

- (void)drawVerticalCandidate:(int)row {
  if (row < 0 ||
      static_cast<size_t>(row) >= verticalLayout_.candidate_count()) {
    return;
  }

  NSRect candidateRect =
      MacViewUtil::ToNSRect(verticalLayout_.GetCandidateRect(row));
  const bool focused = (row == focusedRow_);
  const CandidateWindow::Candidate &candidateInfo =
      candidate_window_.candidate(row);

  if (focused) {
    // Same inset rounded shape as the horizontal list.
    [ColorOf(style_.focused_background_color()) setFill];
    // Row radius is the window radius minus 4, at every size percentage.
    [RoundedRectPath(candidateRect,
                     cornerRadius_ - mozc::renderer::GetMaterialMetrics()
                                         .row_radius_delta) fill];
  }

  NSArray<NSAttributedString *> *candidate =
      [candidateStringsCache_ objectAtIndex:row];

  // The focused row uses the focused text colour; its strings are rebuilt
  // because the colour is part of the attributed string.
  const NSAttributedString *shortcut =
      [candidate objectAtIndex:kColumnShortcut];
  const NSAttributedString *valueText =
      [candidate objectAtIndex:kColumnCandidate];
  const NSAttributedString *descriptionText =
      [candidate objectAtIndex:kColumnDescription];
  if (focused) {
    const RendererStyle::TextStyle shortcutStyle =
        FocusedTextStyle(style_.shortcut_style(), style_, false);
    shortcut = MacViewUtil::ToNSAttributedString(
        (candidateInfo.pinned() ? "固" : candidateInfo.annotation().shortcut()),
        shortcutStyle);
    valueText = MakeVerticalAttributedString(
        CandidateDisplayValue(candidateInfo),
        FocusedTextStyle(style_.candidate_style(), style_, false));
    RendererStyle::TextStyle descriptionStyle = style_.description_style();
    if (style_.has_focused_text_color()) {
      *descriptionStyle.mutable_foreground_color() = style_.focused_text_color();
    }
    descriptionText = MakeVerticalAttributedString(
        candidateInfo.annotation().description(), descriptionStyle);
  }

  const NSRect shortcutRect =
      MacViewUtil::ToNSRect(verticalLayout_.GetShortcutRect(row));
  if ([shortcut length] > 0 && shortcutRect.size.width > 0 &&
      shortcutRect.size.height > 0) {
    NSPoint position = shortcutRect.origin;
    // Centred over the vertical text; the style's horizontal padding belongs
    // to the horizontal list.
    position.x += (shortcutRect.size.width - [shortcut size].width) / 2;
    position.y += (shortcutRect.size.height - [shortcut size].height) / 2;
    [shortcut drawAtPoint:position];
  }

  const size_t verticalRow = static_cast<size_t>(row);
  const CGFloat valueFrameWidth =
      verticalRow < verticalValueFrameWidths_.size()
          ? verticalValueFrameWidths_[verticalRow]
          : verticalLayout_.GetValueRect(verticalRow).Width();
  const CGFloat descriptionFrameWidth =
      verticalRow < verticalDescriptionFrameWidths_.size()
          ? verticalDescriptionFrameWidths_[verticalRow]
          : verticalLayout_.GetDescriptionRect(verticalRow).Width();

  DrawVerticalAttributedString(
      valueText,
      MacViewUtil::ToNSRect(verticalLayout_.GetValueRect(verticalRow)),
      valueFrameWidth);
  DrawVerticalAttributedString(
      descriptionText,
      MacViewUtil::ToNSRect(verticalLayout_.GetDescriptionRect(verticalRow)),
      descriptionFrameWidth);

  const mozc::Rect informationRect =
      verticalLayout_.GetInformationMarkerRect(row);
  if (!informationRect.IsRectEmpty()) {
    [ColorOf(style_.has_primary_color() ? style_.primary_color()
                                        : style_.focused_border_color()) set];
    [NSBezierPath fillRect:MacViewUtil::ToNSRect(informationRect)];
  }
}

- (void)drawVerticalFooter {
  const mozc::Rect footerLogicalRect = verticalLayout_.GetFooterRect();
  if (!candidate_window_.has_footer() || footerLogicalRect.IsRectEmpty()) {
    return;
  }
  const mozc::commands::Footer &footer = candidate_window_.footer();
  NSRect footerRect = MacViewUtil::ToNSRect(footerLogicalRect);

  for (int i = 0; i < style_.footer_border_colors_size(); ++i) {
    [MacViewUtil::ToNSColor(style_.footer_border_colors(i)) set];
    const NSPoint fromPoint =
        NSMakePoint(footerRect.origin.x, footerRect.origin.y + 0.5);
    const NSPoint toPoint =
        NSMakePoint(footerRect.origin.x + footerRect.size.width,
                    footerRect.origin.y + 0.5);
    [NSBezierPath strokeLineFromPoint:fromPoint toPoint:toPoint];
    footerRect.origin.y += 1;
  }

  const NSGradient *footerBackground = [[NSGradient alloc]
      initWithStartingColor:MacViewUtil::ToNSColor(style_.footer_top_color())
                endingColor:MacViewUtil::ToNSColor(style_.footer_bottom_color())];
  [footerBackground drawInRect:footerRect angle:90.0];

  if (verticalFooterLogoVisible_ && logoImage_) {
    const NSPoint logoPoint = footerRect.origin;
    const NSSize logoSize = logoImage_.size;
    const NSRect logoRect = NSMakeRect(
        logoPoint.x, logoPoint.y, logoSize.width, logoSize.height);
    [logoImage_ drawInRect:logoRect
                  fromRect:NSZeroRect
                 operation:NSCompositingOperationSourceOver
                  fraction:1.0
            respectFlipped:YES
                     hints:nil];
    footerRect.origin.x += logoSize.width;
    footerRect.size.width -= logoSize.width;
  }

  if (footer.has_label() &&
      ShouldRenderFooterText(footer.label())) {
    const auto footerLabelStyle =
        VerticalFooterTextStyle(footer.label(), style_.footer_style());
    const NSAttributedString *footerLabel =
        MacViewUtil::ToNSAttributedString(footer.label(), footerLabelStyle);
    const NSSize labelSize = [footerLabel size];

    if (IsHistoryDeletionFooterText(footer.label()) &&
        footer.index_visible()) {
      const std::string footerIndex =
          absl::StrFormat("%d/%d", candidate_window_.focused_index() + 1,
                          candidate_window_.size());
      const NSAttributedString *footerAttributedIndex =
          MacViewUtil::ToNSAttributedString(footerIndex, style_.footer_style());
      const NSSize indexSize = [footerAttributedIndex size];

      const CGFloat minimumLabelX =
          footerRect.origin.x +
          std::max<CGFloat>(0.0, footerLabelStyle.left_padding());
      const CGFloat indexLeft =
          footerRect.origin.x + footerRect.size.width - indexSize.width -
          std::max<CGFloat>(0.0, style_.footer_style().right_padding());
      const CGFloat preferredLabelX =
          indexLeft -
          VerticalHistoryFooterLabelIndexGap(style_.footer_style()) -
          labelSize.width;

      NSPoint labelPosition = footerRect.origin;
      labelPosition.x = std::max(minimumLabelX, preferredLabelX);
      labelPosition.y += (footerRect.size.height - labelSize.height) / 2;
      [footerLabel drawAtPoint:labelPosition];
    } else {
      footerRect.origin.x += footerLabelStyle.left_padding();
      const NSPoint labelPosition =
          NSMakePoint(footerRect.origin.x,
                      footerRect.origin.y +
                          (footerRect.size.height - labelSize.height) / 2);
      [footerLabel drawAtPoint:labelPosition];
    }
  }

  if (footer.has_sub_label() &&
      ShouldRenderFooterText(footer.sub_label())) {
    const NSAttributedString *footerSubLabel =
        MacViewUtil::ToNSAttributedString(footer.sub_label(),
                                          style_.footer_sub_label_style());
    footerRect.origin.x += style_.footer_sub_label_style().left_padding();
    const NSSize subLabelSize = [footerSubLabel size];
    NSPoint subLabelPosition = footerRect.origin;
    subLabelPosition.y +=
        (footerRect.size.height - subLabelSize.height) / 2;
    [footerSubLabel drawAtPoint:subLabelPosition];
  }

  if (footer.index_visible()) {
    const std::string footerIndex =
        absl::StrFormat("%d/%d", candidate_window_.focused_index() + 1,
                        candidate_window_.size());
    const NSAttributedString *footerAttributedIndex =
        MacViewUtil::ToNSAttributedString(footerIndex, style_.footer_style());
    const NSSize footerSize = [footerAttributedIndex size];
    NSPoint footerPosition = footerRect.origin;
    footerPosition.x = footerPosition.x + footerRect.size.width -
                       footerSize.width -
                       style_.footer_style().right_padding();
    [footerAttributedIndex drawAtPoint:footerPosition];
  }
}

#pragma mark drawing aux methods

- (void)drawRow:(int)row {
  const auto &metrics = mozc::renderer::GetMaterialMetrics();
  const bool focused = (row == focusedRow_);
  const CandidateWindow::Candidate &candidate = candidate_window_.candidate(row);
  const NSRect rowRect = MacViewUtil::ToNSRect(tableLayout_.GetRowRect(row));
  const NSRect shape = NSInsetRect(rowRect, style_.row_rect_padding(), 0);

  if (focused) {
    // The focused row is an inset rounded shape. Its radius follows the
    // window radius minus 4.
    [ColorOf(style_.focused_background_color()) setFill];
    [RoundedRectPath(shape, cornerRadius_ - metrics.row_radius_delta) fill];
  }

  const RendererStyle::TextStyle shortcutStyle =
      focused ? FocusedTextStyle(style_.shortcut_style(), style_)
              : style_.shortcut_style();
  const RendererStyle::TextStyle valueStyle =
      focused ? FocusedTextStyle(style_.candidate_style(), style_)
              : style_.candidate_style();
  RendererStyle::TextStyle descriptionStyle = style_.description_style();
  if (focused && style_.has_focused_text_color()) {
    *descriptionStyle.mutable_foreground_color() = style_.focused_text_color();
  }

  auto cellRect = [&](ColumnType type) {
    return MacViewUtil::ToNSRect(tableLayout_.GetCellRect(row, type));
  };

  // Number.
  const std::string shortcut =
      candidate.pinned() ? "固" : candidate.annotation().shortcut();
  const NSRect shortcutCell = cellRect(kColumnShortcut);
  DrawTextCentered(shortcut, shortcutStyle,
                   shortcutCell.origin.x + shortcutStyle.left_padding(),
                   shortcutCell.origin.y, shortcutCell.size.height);

  // Candidate.
  const NSRect valueCell = cellRect(kColumnCandidate);
  DrawTextCentered(CandidateDisplayValue(candidate), valueStyle,
                   valueCell.origin.x + valueStyle.left_padding(),
                   valueCell.origin.y, valueCell.size.height);

  // Description and AI label, right-aligned.
  const NSRect descriptionCell = cellRect(kColumnDescription);
  // Anchored to the row, not the cell: a wide footer can make the row wider
  // than the columns.
  CGFloat right = NSMaxX(shape) - style_.description_style().right_padding();
  if (ShowsAiLabel(style_, candidate)) {
    right -= DrawAiPill(style_, right, descriptionCell.origin.y,
                        descriptionCell.size.height);
    right -= ScaledMetric(style_, metrics.ai_pill_gap);
  }
  const std::string &description = candidate.annotation().description();
  if (!description.empty()) {
    const CGFloat width = TextWidth(description, descriptionStyle);
    DrawTextCentered(description, descriptionStyle, right - width,
                     descriptionCell.origin.y, descriptionCell.size.height);
  }
}

- (void)drawFooter {
  if (!MaterialFooterVisible(candidate_window_)) {
    return;
  }
  const mozc::Rect footerLogicalRect = tableLayout_.GetFooterRect();
  if (footerLogicalRect.IsRectEmpty()) {
    return;
  }
  const auto &metrics = mozc::renderer::GetMaterialMetrics();
  const mozc::commands::Footer &footer = candidate_window_.footer();
  const NSRect footerRect = MacViewUtil::ToNSRect(footerLogicalRect);
  const CGFloat inset = style_.row_rect_padding();

  // Divider, then the text area below it.
  const CGFloat dividerY = footerRect.origin.y + ScaledMetric(style_, metrics.footer_gap);
  [ColorOf(style_.divider_color()) setFill];
  NSRectFill(NSMakeRect(footerRect.origin.x + inset, dividerY,
                        footerRect.size.width - 2 * inset, 1.0));
  const CGFloat textTop = dividerY + 1.0;
  const CGFloat textHeight = NSMaxY(footerRect) - textTop;

  RendererStyle::TextStyle footerText = style_.footer_style();
  footerText.set_left_padding(0);
  footerText.set_right_padding(0);

  // Left: "page / pages".
  CGFloat pageRight = footerRect.origin.x + style_.footer_style().left_padding();
  if (footer.index_visible()) {
    const std::string page = FooterPageText(candidate_window_);
    DrawTextCentered(page, footerText, pageRight, textTop, textHeight);
    pageRight += TextWidth(page, footerText);
  }

  // Right: the core's action label when there is one, otherwise key hints.
  const CGFloat right =
      NSMaxX(footerRect) - style_.footer_style().right_padding();
  if (footer.has_label() && ShouldRenderFooterText(footer.label())) {
    DrawRightAlignedLabel(footer.label(), footerText, right,
                          std::max<CGFloat>(0.0, right - pageRight -
                                                     ScaledMetric(style_, 16)),
                          textTop, textHeight);
  } else {
    DrawFooterHints(style_, FooterHintsFor(candidate_window_.category()), right,
                    textTop, textHeight);
  }
}

- (int)candidateRowAtPoint:(mozc::Point)localPos {
  if (writingDirection_ == WritingDirection::kVertical) {
    if (candidate_window_.candidate_size() <
        static_cast<int>(verticalLayout_.candidate_count())) {
      return -1;
    }
    for (size_t i = 0; i < verticalLayout_.candidate_count(); ++i) {
      if (verticalLayout_.GetCandidateRect(i).PtrInRect(localPos)) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }

  if (candidate_window_.candidate_size() < tableLayout_.number_of_rows()) {
    return -1;
  }
  for (int i = 0; i < tableLayout_.number_of_rows(); ++i) {
    if (tableLayout_.GetRowRect(i).PtrInRect(localPos)) {
      return i;
    }
  }
  return -1;
}

#pragma mark event handling callbacks

- (void)togglePinFromContextMenu:(id)sender {
  if (command_sender_ == nullptr || pinMenuCandidateValue_.empty()) return;
  SessionCommand command;
  command.set_type(pinMenuWasPinned_ ? SessionCommand::UNPIN_CANDIDATE
                                   : SessionCommand::PIN_CANDIDATE);
  command.set_id(pinMenuCandidateId_);
  command.set_text(pinMenuCandidateValue_);
  command.set_pin_reading(pinMenuReading_);
  Output output;
  command_sender_->SendCommand(command, &output);
}

- (void)rightMouseDown:(NSEvent *)event {
  if (command_sender_ == nullptr ||
      candidate_window_.category() != mozc::commands::CONVERSION) return;
  const NSPoint location = [self convertPoint:[event locationInWindow]
                                   fromView:nil];
  const int clicked = [self candidateRowAtPoint:MacViewUtil::ToPoint(location)];
  if (clicked < 0) return;
  const auto& candidate = candidate_window_.candidate(clicked);
  if (!candidate.has_id() || candidate.value().empty() ||
      (!candidate.pinned() && !candidate.pin_eligible())) return;

  pinMenuCandidateId_ = candidate.id();
  pinMenuCandidateValue_ = candidate.value();
  pinMenuReading_ = candidate_window_.pin_reading();
  if (pinMenuReading_.empty()) return;
  pinMenuWasPinned_ = candidate.pinned();
  NSMenu* menu = [[NSMenu alloc] initWithTitle:@""];
  NSMenuItem* item = [menu addItemWithTitle:(pinMenuWasPinned_
                       ? @"固定を解除" : @"先頭に固定")
                                      action:@selector(togglePinFromContextMenu:)
                               keyEquivalent:@""];
  [item setTarget:self];
  [menu popUpMenuPositioningItem:nil atLocation:location inView:self];
#if !__has_feature(objc_arc)
  [menu release];
#endif
}

- (void)mouseDown:(NSEvent *)event {
  const mozc::Point localPos =
      MacViewUtil::ToPoint([self convertPoint:[event locationInWindow]
                                     fromView:nil]);
  const int clickedRow = [self candidateRowAtPoint:localPos];

  if (IsPassiveSuggestionCandidateWindow(candidate_window_)) {
    suggestionMouseGestureActive_ = true;
    pressedSuggestionCandidate_ =
        GetPassiveSuggestionCandidateIdentity(candidate_window_, clickedRow);
  } else {
    suggestionMouseGestureActive_ = false;
    pressedSuggestionCandidate_.reset();
  }

  if (clickedRow >= 0 && clickedRow != focusedRow_) {
    focusedRow_ = clickedRow;
    [self setNeedsDisplay:YES];
  }
}

- (void)mouseUp:(NSEvent *)event {
  if (suggestionMouseGestureActive_) {
    suggestionMouseGestureActive_ = false;
    const std::optional<PassiveSuggestionCandidateIdentity> candidate =
        pressedSuggestionCandidate_;
    pressedSuggestionCandidate_.reset();

    if (command_sender_ != nullptr && candidate.has_value()) {
      SessionCommand command;
      command.set_type(SessionCommand::SUBMIT_CANDIDATE);
      command.set_id(candidate->id);
      Output dummy_output;
      command_sender_->SendCommand(command, &dummy_output);
    }
    return;
  }

  if (command_sender_ == nullptr) {
    return;
  }

  const mozc::Point localPos =
      MacViewUtil::ToPoint([self convertPoint:[event locationInWindow]
                                     fromView:nil]);
  const int clickedRow = [self candidateRowAtPoint:localPos];
  if (clickedRow < 0) {
    return;
  }

  SessionCommand command;
  command.set_type(SessionCommand::SELECT_CANDIDATE);
  command.set_id(candidate_window_.candidate(clickedRow).id());
  Output dummy_output;
  command_sender_->SendCommand(command, &dummy_output);
}

- (void)mouseDragged:(NSEvent *)event {
  if (!suggestionMouseGestureActive_) {
    [self mouseDown:event];
    return;
  }

  const mozc::Point localPos =
      MacViewUtil::ToPoint([self convertPoint:[event locationInWindow]
                                     fromView:nil]);

  if (!IsPassiveSuggestionCandidateWindow(candidate_window_)) {
    pressedSuggestionCandidate_.reset();
    return;
  }

  const int clickedRow = [self candidateRowAtPoint:localPos];
  pressedSuggestionCandidate_ =
      GetPassiveSuggestionCandidateIdentity(candidate_window_, clickedRow);
  if (pressedSuggestionCandidate_.has_value() &&
      clickedRow != focusedRow_) {
    focusedRow_ = clickedRow;
    [self setNeedsDisplay:YES];
  }
}
@end

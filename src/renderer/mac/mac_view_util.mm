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

#include "renderer/mac/mac_view_util.h"

#import <CoreText/CoreText.h>

#include <algorithm>
#include <string>

#include "absl/strings/string_view.h"
#include "base/coordinates.h"
#include "base/strings/unicode.h"
#include "protocol/renderer_style.pb.h"

namespace {

NSFontWeight ToNSFontWeight(int renderer_weight) {
  const int weight = std::clamp(renderer_weight, 100, 900);

  if (weight < 150) {
    return NSFontWeightUltraLight;
  }
  if (weight < 250) {
    return NSFontWeightThin;
  }
  if (weight < 350) {
    return NSFontWeightLight;
  }
  if (weight < 450) {
    return NSFontWeightRegular;
  }
  if (weight < 550) {
    return NSFontWeightMedium;
  }
  if (weight < 650) {
    return NSFontWeightSemibold;
  }
  if (weight < 750) {
    return NSFontWeightBold;
  }
  if (weight < 850) {
    return NSFontWeightHeavy;
  }
  return NSFontWeightBlack;
}

bool FontFamilyInstalled(NSString *family) {
  static NSSet<NSString *> *families = nil;
  static dispatch_once_t once;
  dispatch_once(&once, ^{
    families = [NSSet setWithArray:[[NSFontManager sharedFontManager]
                                       availableFontFamilies]];
  });
  return [families containsObject:family];
}

// Returns nil when |family| has no font at |size|.
NSFont *FontForFamily(NSString *family, CGFloat size, NSFontWeight weight) {
  NSDictionary *traits = [NSDictionary
      dictionaryWithObject:[NSNumber numberWithDouble:weight]
                    forKey:NSFontWeightTrait];
  NSDictionary *attributes = [NSDictionary
      dictionaryWithObjectsAndKeys:
          family, NSFontFamilyAttribute,
          traits, NSFontTraitsAttribute,
          nil];
  NSFontDescriptor *descriptor =
      [NSFontDescriptor fontDescriptorWithFontAttributes:attributes];
  NSFont *font = [NSFont fontWithDescriptor:descriptor size:size];
  if (font != nil) {
    return font;
  }
  // Preserve the selected family even when the family does not publish
  // the requested weight through its font descriptor.
  return [NSFont fontWithName:family size:size];
}

// The default look: Roboto for Latin text and Noto Sans JP for Japanese when
// they are installed, otherwise the system font (SF Pro with Hiragino Sans).
NSFont *PreferredDefaultFont(CGFloat size, NSFontWeight weight) {
  NSString *kRoboto = @"Roboto";
  NSString *kNotoSansJp = @"Noto Sans JP";
  const bool has_roboto = FontFamilyInstalled(kRoboto);
  const bool has_noto = FontFamilyInstalled(kNotoSansJp);
  if (!has_roboto && !has_noto) {
    return nil;
  }
  NSFont *font =
      FontForFamily(has_roboto ? kRoboto : kNotoSansJp, size, weight);
  if (font == nil || !has_roboto || !has_noto) {
    return font;
  }
  // Roboto has no Japanese glyphs: send them to Noto Sans JP, not to
  // whichever font Core Text picks first.
  // The fallback font gets the same weight, or Japanese text would stay at
  // Regular when Roboto is Medium.
  NSFont *noto_font = FontForFamily(kNotoSansJp, size, weight);
  NSFontDescriptor *noto =
      noto_font != nil
          ? [noto_font fontDescriptor]
          : [NSFontDescriptor fontDescriptorWithFontAttributes:@{
              NSFontFamilyAttribute : kNotoSansJp
            }];
  NSFontDescriptor *cascaded = [[font fontDescriptor]
      fontDescriptorByAddingAttributes:@{NSFontCascadeListAttribute : @[ noto ]}];
  NSFont *result = [NSFont fontWithDescriptor:cascaded size:size];
  return result != nil ? result : font;
}

NSFont *CreateFontForStyle(
    const mozc::renderer::RendererStyle::TextStyle &style) {
  const CGFloat font_size =
      std::max<CGFloat>(1.0, static_cast<CGFloat>(style.font_size()));
  const NSFontWeight font_weight = ToNSFontWeight(style.font_weight());

  if (style.has_font_name() && !style.font_name().empty()) {
    NSString *family =
        [NSString stringWithUTF8String:style.font_name().c_str()];
    NSFont *font = FontForFamily(family, font_size, font_weight);
    if (font != nil) {
      return font;
    }
  } else {
    NSFont *font = PreferredDefaultFont(font_size, font_weight);
    if (font != nil) {
      return font;
    }
  }

  return [NSFont systemFontOfSize:font_size weight:font_weight];
}

}  // namespace

namespace mozc {
namespace renderer {
namespace mac {

NSPoint MacViewUtil::ToNSPoint(const mozc::Point &point) { return NSMakePoint(point.x, point.y); }

mozc::Point MacViewUtil::ToPoint(const NSPoint &nspoint) {
  return mozc::Point(nspoint.x, nspoint.y);
}

NSSize MacViewUtil::ToNSSize(const mozc::Size &size) { return NSMakeSize(size.width, size.height); }

mozc::Size MacViewUtil::ToSize(const NSSize &nssize) {
  return mozc::Size(nssize.width, nssize.height);
}

NSRect MacViewUtil::ToNSRect(const mozc::Rect &rect) {
  return NSMakeRect(rect.origin.x, rect.origin.y, rect.size.width, rect.size.height);
}

mozc::Rect MacViewUtil::ToRect(const NSRect &nsrect) {
  return mozc::Rect(ToPoint(nsrect.origin), ToSize(nsrect.size));
}

NSSize MacViewUtil::applyTheme(const NSSize &size, const RendererStyle::TextStyle &style) {
  return NSMakeSize(size.width + style.left_padding() + style.right_padding(), size.height);
}

NSColor *MacViewUtil::MacViewUtil::ToNSColor(
    const mozc::renderer::RendererStyle::RGBAColor &color) {
  return [NSColor colorWithCalibratedRed:color.r() / 255.0
                                   green:color.g() / 255.0
                                    blue:color.b() / 255.0
                                   alpha:color.a()];
}

NSFont *MacViewUtil::ToNSFont(
    const mozc::renderer::RendererStyle::TextStyle &style) {
  return CreateFontForStyle(style);
}

NSAttributedString *MacViewUtil::ToNSAttributedString(
    const std::string &str,
    const RendererStyle::TextStyle &style) {
  NSString *nsstr = [NSString stringWithUTF8String:str.c_str()];
  if (nsstr == nil) {
    // Not valid UTF-8. -[NSAttributedString initWithString:] throws on nil,
    // which would end the renderer; show U+FFFD for the broken bytes instead.
    const std::string repaired = strings::Utf32ToUtf8(
        strings::Utf8ToUtf32(absl::string_view(str.c_str())));
    nsstr = [NSString stringWithUTF8String:repaired.c_str()];
    if (nsstr == nil) {
      nsstr = @"";
    }
  }
  NSFont *font = CreateFontForStyle(style);

  NSMutableDictionary *attributes =
      [NSMutableDictionary dictionaryWithObject:font
                                         forKey:NSFontAttributeName];

  if (style.has_foreground_color()) {
    [attributes setObject:ToNSColor(style.foreground_color())
                   forKey:NSForegroundColorAttributeName];
  }

  return [[NSAttributedString alloc] initWithString:nsstr
                                         attributes:attributes];
}
namespace {
// Half-width katakana and its marks (U+FF61 to U+FF9F).
bool IsHalfWidthKatakana(unichar c) { return c >= 0xFF61 && c <= 0xFF9F; }
}  // namespace

namespace {
NSArray<NSString *> *g_preferred_languages_for_testing = nil;
}  // namespace

bool MacViewUtil::IsJapaneseUiForLanguages(NSArray<NSString *> *languages) {
  for (NSString *language in languages) {
    NSString *lower = language.lowercaseString;
    if ([lower hasPrefix:@"ja"]) {
      return true;
    }
    if ([lower hasPrefix:@"en"]) {
      return false;
    }
  }
  return false;
}

bool MacViewUtil::IsJapaneseUi() {
  return IsJapaneseUiForLanguages(g_preferred_languages_for_testing != nil
                                      ? g_preferred_languages_for_testing
                                      : [NSLocale preferredLanguages]);
}

const char *MacViewUtil::UiText(const char *english, const char *japanese) {
  return IsJapaneseUi() ? japanese : english;
}

void MacViewUtil::SetPreferredLanguagesForTesting(
    NSArray<NSString *> *languages) {
#if !__has_feature(objc_arc)
  [g_preferred_languages_for_testing release];
#endif  // !__has_feature(objc_arc)
  g_preferred_languages_for_testing = [languages copy];
}

void MacViewUtil::CenterSidewaysHalfWidthKatakana(
    NSMutableAttributedString *vertical_text) {
  if (vertical_text == nil) {
    return;
  }
  NSString *text = [vertical_text string];
  const NSUInteger length = [text length];
  NSUInteger start = 0;
  while (start < length) {
    if (!IsHalfWidthKatakana([text characterAtIndex:start])) {
      ++start;
      continue;
    }
    NSUInteger end = start + 1;
    while (end < length && IsHalfWidthKatakana([text characterAtIndex:end])) {
      ++end;
    }
    const NSRange run = NSMakeRange(start, end - start);
    CTFontRef font = (__bridge CTFontRef)[vertical_text
        attribute:(__bridge id)kCTFontAttributeName
          atIndex:start
   effectiveRange:nullptr];
    if (font != nullptr) {
      const CGFloat size = CTFontGetSize(font);
      [vertical_text addAttribute:(__bridge id)kCTBaselineOffsetAttributeName
                            value:@(CTFontGetCapHeight(font) / 2.0)
                            range:run];
      [vertical_text addAttribute:(__bridge id)kCTKernAttributeName
                            value:@(size * 0.12)
                            range:run];
    }
    start = end;
  }
}

}  // namespace mozc::renderer::mac
}  // namespace mozc::renderer
}  // namespace mozc

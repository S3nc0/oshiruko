// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

#import "mac/english_toggle_indicator.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "mac/english_toggle.h"
#include "protocol/renderer_style.pb.h"

namespace {

constexpr CGFloat kHorizontalPadding = 12;
constexpr CGFloat kVerticalPadding = 6;
constexpr CGFloat kGapToCursor = 6;
constexpr CGFloat kFontSize = 13;

NSColor *ToColor(const mozc::renderer::RendererStyle::RGBAColor &color) {
  return [NSColor colorWithSRGBRed:color.r() / 255.0
                             green:color.g() / 255.0
                              blue:color.b() / 255.0
                             alpha:1.0];
}

}  // namespace

@interface EnglishToggleIndicatorView : NSView
@property(nonatomic, copy) NSAttributedString *text;
@property(nonatomic) NSColor *fill;
@property(nonatomic) CGFloat radius;
@end

@implementation EnglishToggleIndicatorView
- (BOOL)isOpaque {
  return NO;
}

- (void)drawRect:(NSRect)dirtyRect {
  [[NSColor clearColor] set];
  NSRectFill([self bounds]);
  NSBezierPath *path = [NSBezierPath bezierPathWithRoundedRect:[self bounds]
                                                       xRadius:self.radius
                                                       yRadius:self.radius];
  [self.fill set];
  [path fill];
  const NSSize size = [self.text size];
  [self.text drawAtPoint:NSMakePoint(std::round((NSWidth([self bounds]) - size.width) / 2),
                                     std::round((NSHeight([self bounds]) - size.height) / 2))];
}
@end

@implementation EnglishToggleIndicator {
  NSPanel *panel_;
  EnglishToggleIndicatorView *view_;
  NSTimer *hideTimer_;
}

+ (EnglishToggleIndicator *)sharedIndicator {
  static EnglishToggleIndicator *indicator = nil;
  if (indicator == nil) {
    indicator = [[EnglishToggleIndicator alloc] init];
  }
  return indicator;
}

- (NSWindow *)window {
  return panel_;
}

- (void)createPanel {
  if (panel_ != nil) {
    return;
  }
  // Non-activating and borderless: it can never become the key window, so the
  // app keeps the focus and the typing goes on.
  panel_ = [[NSPanel alloc]
      initWithContentRect:NSMakeRect(0, 0, 10, 10)
                styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                  backing:NSBackingStoreBuffered
                    defer:YES];
  [panel_ setReleasedWhenClosed:NO];
  [panel_ setOpaque:NO];
  [panel_ setBackgroundColor:[NSColor clearColor]];
  [panel_ setHasShadow:YES];
  [panel_ setIgnoresMouseEvents:YES];
  [panel_ setHidesOnDeactivate:NO];
  [panel_ setBecomesKeyOnlyIfNeeded:YES];
  // The same level as the candidate window.
  [panel_ setLevel:NSPopUpMenuWindowLevel];
  [panel_ setCollectionBehavior:NSWindowCollectionBehaviorCanJoinAllSpaces |
                                NSWindowCollectionBehaviorFullScreenAuxiliary |
                                NSWindowCollectionBehaviorTransient |
                                NSWindowCollectionBehaviorIgnoresCycle];
  view_ = [[EnglishToggleIndicatorView alloc] initWithFrame:NSMakeRect(0, 0, 10, 10)];
  [panel_ setContentView:view_];
}

- (void)showMessage:(NSString *)message
         cursorRect:(NSRect)cursorRect
               look:(const mozc::renderer::CandidateWindowLook &)look {
  [self createPanel];
  NSDictionary *attributes = @{
    NSFontAttributeName : [NSFont systemFontOfSize:kFontSize weight:NSFontWeightMedium],
    NSForegroundColorAttributeName : ToColor(look.style.focused_text_color()),
  };
  NSAttributedString *text = [[NSAttributedString alloc] initWithString:message
                                                             attributes:attributes];
  const NSSize textSize = [text size];
  const NSSize size = NSMakeSize(std::ceil(textSize.width) + 2 * kHorizontalPadding,
                                 std::ceil(textSize.height) + 2 * kVerticalPadding);
  view_.text = text;
  view_.fill = ToColor(look.style.focused_background_color());
  // The window's corner radius, at most a pill.
  view_.radius = std::min<CGFloat>(look.corner_radius, size.height / 2);
  [panel_ setAlphaValue:look.opacity_percent / 100.0];
  [panel_ setAppearance:[NSAppearance appearanceNamed:look.dark ? NSAppearanceNameDarkAqua
                                                                : NSAppearanceNameAqua]];

  NSRect anchor = cursorRect;
  if (NSIsEmptyRect(anchor) && NSEqualPoints(anchor.origin, NSZeroPoint)) {
    // The app did not say where the cursor is.
    const NSPoint mouse = [NSEvent mouseLocation];
    anchor = NSMakeRect(mouse.x, mouse.y, 0, 0);
  }
  // The screen holding the cursor, else the one with the mouse, else the main
  // screen.
  NSArray<NSScreen *> *screens = [NSScreen screens];
  std::vector<mozc::mac::ScreenRect> frames;
  for (NSScreen *candidate in screens) {
    const NSRect frame = [candidate frame];
    frames.push_back({NSMinX(frame), NSMinY(frame), NSWidth(frame), NSHeight(frame)});
  }
  const NSPoint mouse = [NSEvent mouseLocation];
  const int picked = mozc::mac::PickScreenForCursor(
      {NSMinX(anchor), NSMinY(anchor), NSWidth(anchor), NSHeight(anchor)}, frames, mouse.x,
      mouse.y);
  NSScreen *screen = picked >= 0 ? screens[picked] : [NSScreen mainScreen];
  const NSRect visible = screen != nil ? [screen visibleFrame] : NSMakeRect(0, 0, 10000, 10000);
  // Below the line, like the candidate window; above it at the screen's bottom.
  CGFloat y = NSMinY(anchor) - kGapToCursor - size.height;
  if (y < NSMinY(visible)) {
    y = NSMaxY(anchor) + kGapToCursor;
  }
  y = std::clamp<CGFloat>(y, NSMinY(visible),
                          std::max(NSMinY(visible), NSMaxY(visible) - size.height));
  const CGFloat x = std::clamp<CGFloat>(NSMinX(anchor), NSMinX(visible),
                                        std::max(NSMinX(visible), NSMaxX(visible) - size.width));
  [panel_ setFrame:NSMakeRect(x, y, size.width, size.height) display:NO];
  [view_ setFrame:NSMakeRect(0, 0, size.width, size.height)];
  [view_ setNeedsDisplay:YES];
  [panel_ orderFrontRegardless];
  [panel_ invalidateShadow];

  [hideTimer_ invalidate];
  hideTimer_ = [NSTimer scheduledTimerWithTimeInterval:mozc::mac::kEnglishToggleMessageSeconds
                                                target:self
                                              selector:@selector(hideFromTimer:)
                                              userInfo:nil
                                               repeats:NO];
}

- (void)hideFromTimer:(NSTimer *)timer {
  hideTimer_ = nil;
  [panel_ orderOut:nil];
}

- (void)hide {
  [hideTimer_ invalidate];
  hideTimer_ = nil;
  [panel_ orderOut:nil];
}

@end

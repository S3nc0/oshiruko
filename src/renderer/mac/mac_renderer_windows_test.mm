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

// Tests of the macOS renderer windows that need real Cocoa windows: crashes
// on malformed renderer commands, the usage panel timers, and where the
// windows are placed on the screen. The windows are created but placed
// for one test at a time and never take key focus. Every test runs with a
// temporary user profile, so the user's settings are never read.

#import <Cocoa/Cocoa.h>
#include <objc/runtime.h>
#include <stdlib.h>

#include <cstring>
#include <new>
#include <string>

#include "base/system_util.h"
#include "protocol/candidate_window.pb.h"
#include "protocol/commands.pb.h"
#include "protocol/renderer_command.pb.h"
#include "protocol/renderer_style.pb.h"
#include "renderer/mac/CandidateController.h"
#include "renderer/mac/InfolistWindow.h"
#include "renderer/mac/mac_view_util.h"
#include "testing/gunit.h"

namespace mozc {
namespace renderer {
namespace mac {
namespace {

using commands::CandidateWindow;
using commands::RendererCommand;

constexpr int kCandidates = 9;

void SpinRunLoop(NSTimeInterval seconds) {
  [[NSRunLoop currentRunLoop]
      runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]];
}

// A candidate window with |kCandidates| rows that all have a usage entry.
CandidateWindow MakeCandidateWindow(int focused_index, int usage_delay_msec) {
  CandidateWindow window;
  for (int i = 0; i < kCandidates; ++i) {
    CandidateWindow::Candidate *candidate = window.add_candidate();
    candidate->set_index(i);
    candidate->set_id(i);
    candidate->set_value("候補" + std::to_string(i));
    candidate->set_information_id(i);
  }
  window.set_focused_index(focused_index);
  commands::InformationList *usages = window.mutable_usages();
  usages->set_delay(usage_delay_msec);
  for (int i = 0; i < kCandidates; ++i) {
    commands::Information *information = usages->add_information();
    information->set_id(i);
    information->set_title("候補" + std::to_string(i));
    information->set_description("説明");
  }
  return window;
}

// |top| and |left| are in the host coordinates of the base screen: the
// origin is its top-left corner and y grows downwards.
RendererCommand MakeCommand(int focused_index, int left, int top,
                            bool vertical = false) {
  RendererCommand command;
  command.set_type(RendererCommand::UPDATE);
  command.set_visible(true);
  command.mutable_application_info()
      ->mutable_composition_target()
      ->set_vertical_writing(vertical);
  RendererCommand::Rectangle *rect = command.mutable_preedit_rectangle();
  rect->set_left(left);
  rect->set_top(top);
  rect->set_right(left + 40);
  rect->set_bottom(top + 20);
  *command.mutable_output()->mutable_candidate_window() =
      MakeCandidateWindow(focused_index, 0);
  return command;
}

NSScreen *BaseScreen() {
  for (NSScreen *screen in [NSScreen screens]) {
    const NSRect frame = [screen frame];
    if (frame.origin.x == 0 && frame.origin.y == 0) {
      return screen;
    }
  }
  return [NSScreen mainScreen];
}

// Frames of our own renderer panels at |level| that are on screen or were
// placed by the last command.
NSArray<NSValue *> *FramesAtLevel(NSInteger level, bool visible_only) {
  NSMutableArray<NSValue *> *frames = [NSMutableArray array];
  for (NSWindow *window in [NSApp windows]) {
    if ([window level] != level || ![window isKindOfClass:[NSPanel class]]) {
      continue;
    }
    if (visible_only && ![window isVisible]) {
      continue;
    }
    [frames addObject:[NSValue valueWithRect:[window frame]]];
  }
  return frames;
}

class MacRendererWindowsTest : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    std::string pattern = std::string([NSTemporaryDirectory() UTF8String]) +
                          "/mozc_renderer_windows_test.XXXXXX";
    char *profile = mkdtemp(pattern.data());
    ASSERT_NE(profile, nullptr);
    SystemUtil::SetUserProfileDirectory(profile);
    [NSApplication sharedApplication];
  }
};

// BUG-01: a focused index one past the last row used to read past the end
// of the candidate list and abort the renderer.
TEST_F(MacRendererWindowsTest, FocusedIndexOutsideTheListDoesNotCrash) {
  CandidateController controller;
  EXPECT_TRUE(controller.ExecCommand(MakeCommand(kCandidates, 200, 300)));
  EXPECT_TRUE(controller.ExecCommand(MakeCommand(kCandidates + 5, 200, 300)));

  // Below the first row (the list starts at index 10 here).
  RendererCommand command = MakeCommand(0, 200, 300);
  CandidateWindow *window =
      command.mutable_output()->mutable_candidate_window();
  for (int i = 0; i < window->candidate_size(); ++i) {
    window->mutable_candidate(i)->set_index(10 + i);
  }
  window->set_focused_index(3);
  EXPECT_TRUE(controller.ExecCommand(command));
  SpinRunLoop(0.05);

  // No usage panel for a row that does not exist.
  EXPECT_EQ(
      [FramesAtLevel(NSPopUpMenuWindowLevel - 1, /*visible_only=*/true) count],
      0u);
}

// BUG-05: text that is not valid UTF-8 used to throw an uncaught
// NSInvalidArgumentException from -[NSAttributedString initWithString:].
TEST_F(MacRendererWindowsTest, InvalidUtf8BecomesReplacementCharacters) {
  RendererStyle::TextStyle style;
  style.set_font_size(14);
  NSAttributedString *result = nil;
  @try {
    result = MacViewUtil::ToNSAttributedString("ab\xff\xfe" "cd", style);
  } @catch (NSException *exception) {
    FAIL() << "exception: " << [[exception name] UTF8String];
  }
  ASSERT_NE(result, nil);
  EXPECT_TRUE([[result string] isEqualToString:@"ab\uFFFD\uFFFDcd"])
      << [[result string] UTF8String];

  // Valid text, including an embedded NUL, keeps its old meaning: the string
  // ends at the NUL as with a C string.
  const std::string with_nul("候補\0tail", sizeof("候補\0tail") - 1);
  EXPECT_TRUE([[MacViewUtil::ToNSAttributedString(with_nul, style) string]
      isEqualToString:@"候補"]);
  EXPECT_TRUE(
      [[MacViewUtil::ToNSAttributedString("", style) string] isEqualToString:@""]);
}

// A delayed timer that is still pending applies the newest state when it
// fires, so an immediate Show() or Hide() in between is never undone.
TEST_F(MacRendererWindowsTest, PendingTimerKeepsTheNewestState) {
  InfolistWindow window;
  window.SetCandidateWindow(MakeCandidateWindow(0, 0));

  window.DelayHide(20);
  window.Show();
  SpinRunLoop(0.15);
  EXPECT_TRUE(window.IsVisible());

  window.DelayShow(20);
  window.Hide();
  SpinRunLoop(0.15);
  EXPECT_FALSE(window.IsVisible());
}

// BUG-03: a timer still pending when the window is destroyed used to call
// back into the freed window. The memory is cleared after destruction, so a
// stale call through the object's virtual table crashes at once instead of
// by chance.
TEST_F(MacRendererWindowsTest, DestroyedWindowIgnoresPendingTimer) {
  alignas(InfolistWindow) unsigned char storage[sizeof(InfolistWindow)];
  for (const bool show : {true, false}) {
    InfolistWindow *window = new (storage) InfolistWindow();
    window->SetCandidateWindow(MakeCandidateWindow(0, 0));
    if (show) {
      window->DelayShow(10);
    } else {
      window->DelayHide(10);
    }
    window->~InfolistWindow();
    std::memset(storage, 0, sizeof(storage));
    SpinRunLoop(0.1);
  }
  SUCCEED();
}

// BUG-23: the windows must stay inside the screen's visible frame, below the
// menu bar and clear of the Dock, even for text right at the top edge.
TEST_F(MacRendererWindowsTest, WindowsStayBelowTheMenuBar) {
  NSScreen *screen = BaseScreen();
  ASSERT_NE(screen, nil);
  const NSRect visible = [screen visibleFrame];
  if (NSMaxY(visible) >= NSMaxY([screen frame])) {
    GTEST_SKIP() << "the menu bar is hidden on this screen";
  }

  for (const bool vertical : {false, true}) {
    SCOPED_TRACE(vertical ? "vertical" : "horizontal");
    CandidateController controller;
    // Text at the very top-left of the base screen, inside the menu bar.
    ASSERT_TRUE(controller.ExecCommand(MakeCommand(0, 0, 0, vertical)));
    SpinRunLoop(0.05);

    NSArray<NSValue *> *candidates =
        FramesAtLevel(NSPopUpMenuWindowLevel, /*visible_only=*/true);
    ASSERT_EQ([candidates count], 1u);
    NSArray<NSValue *> *usages =
        FramesAtLevel(NSPopUpMenuWindowLevel - 1, /*visible_only=*/true);
    ASSERT_EQ([usages count], 1u);

    for (NSValue *value in [candidates arrayByAddingObjectsFromArray:usages]) {
      const NSRect frame = [value rectValue];
      EXPECT_LE(NSMaxY(frame), NSMaxY(visible) + 0.5)
          << "window top " << NSMaxY(frame)
          << " is above the visible frame " << NSMaxY(visible);
      EXPECT_GE(NSMinY(frame), NSMinY(visible) - 0.5);
      EXPECT_GE(NSMinX(frame), NSMinX(visible) - 0.5);
      EXPECT_LE(NSMaxX(frame), NSMaxX(visible) + 0.5);
    }
  }
}

// BUG-28: creating a window must not put it on screen. The panel used to be
// made key and ordered in, then ordered out again at once (a 1x1 flash).
int g_order_in_calls = 0;
IMP g_original_order_window = nullptr;
IMP g_original_make_key = nullptr;

void CountingOrderWindow(id self, SEL cmd, NSWindowOrderingMode place,
                         NSInteger other) {
  if (place != NSWindowOut) {
    ++g_order_in_calls;
  }
  reinterpret_cast<void (*)(id, SEL, NSWindowOrderingMode, NSInteger)>(
      g_original_order_window)(self, cmd, place, other);
}

void CountingMakeKey(id self, SEL cmd, id sender) {
  ++g_order_in_calls;
  reinterpret_cast<void (*)(id, SEL, id)>(g_original_make_key)(self, cmd,
                                                               sender);
}

TEST_F(MacRendererWindowsTest, CreatingAWindowDoesNotShowIt) {
  Method order_window =
      class_getInstanceMethod([NSWindow class], @selector(orderWindow:relativeTo:));
  Method make_key =
      class_getInstanceMethod([NSWindow class], @selector(makeKeyAndOrderFront:));
  ASSERT_NE(order_window, nullptr);
  ASSERT_NE(make_key, nullptr);
  g_original_order_window = method_setImplementation(
      order_window, reinterpret_cast<IMP>(&CountingOrderWindow));
  g_original_make_key = method_setImplementation(
      make_key, reinterpret_cast<IMP>(&CountingMakeKey));

  g_order_in_calls = 0;
  {
    // SetCandidateWindow creates the panel without showing it.
    InfolistWindow window;
    window.SetCandidateWindow(MakeCandidateWindow(0, 0));
    EXPECT_EQ(g_order_in_calls, 0);
    EXPECT_FALSE(window.IsVisible());

    window.Show();
    EXPECT_GT(g_order_in_calls, 0);
    EXPECT_TRUE(window.IsVisible());
    window.Hide();
  }

  method_setImplementation(order_window, g_original_order_window);
  method_setImplementation(make_key, g_original_make_key);
}

}  // namespace
}  // namespace mac
}  // namespace renderer
}  // namespace mozc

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

#import "mac/mozc_imk_input_controller.h"

#import <Cocoa/Cocoa.h>
#import <Foundation/Foundation.h>

#import "mac/KeyCodeMap.h"

#include <objc/objc-class.h>

#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/log/log.h"
#include "absl/status/statusor.h"
#include "absl/time/clock.h"
#include "absl/time/time.h"
#include "base/mac/mac_util.h"
#include "base/config_file_stream.h"
#include "base/file/temp_dir.h"
#include "base/system_util.h"
#include "base/util.h"
#include "client/client_mock.h"
#include "config/config_handler.h"
#include "config/stored_config_test_util.h"
#include "mac/english_toggle.h"
#include "protocol/candidate_window.pb.h"
#include "renderer/renderer_interface.h"
#include "testing/gmock.h"
#include "testing/gunit.h"

@interface MockIMKServer : NSObject <ServerCallback> {
  // The controller which accepts user's clicks
  __weak id<ControllerCallback> expectedController_;
  int setCurrentController_count_;
}
@property(readwrite, weak) id<ControllerCallback> expectedController;
@end

@implementation MockIMKServer
@synthesize expectedController = expectedController_;

- (MockIMKServer *)init {
  self = [super init];
  expectedController_ = nil;
  setCurrentController_count_ = 0;
  return self;
}

- (void)sendData:(NSData *)data {
  // Do nothing
}
- (void)outputResult:(NSData *)data {
  // Do nothing
}

- (void)setCurrentController:(id<ControllerCallback>)controller {
  EXPECT_EQ(controller, expectedController_);
  ++setCurrentController_count_;
}
@end

@interface MockClient : NSObject {
  __weak NSString *bundleIdentifier;
  NSRect expectedCursor;
  NSRange expectedRange;
  NSDictionary *expectedAttributes;
  int lastCharacterIndex_;
  NSRange lastMarkedSelectionRange_;
  std::string selectedMode_;
  NSString *insertedText_;
  NSString *overriddenLayout_;
  NSAttributedString *attributedString_;
  absl::flat_hash_map<std::string, int> counters_;
}
@property(readwrite, weak) NSString *bundleIdentifier;
@property(readwrite, assign) NSRect expectedCursor;
@property(readwrite) NSDictionary *expectedAttributes;
@property(readwrite, assign) NSRange expectedRange;
@property(readonly) int lastCharacterIndex;
@property(readonly) NSRange lastMarkedSelectionRange;
@property(readonly) std::string selectedMode;
@property(readonly) NSString *insertedText;
@property(readonly) NSString *overriddenLayout;
@end

@implementation MockClient
@synthesize bundleIdentifier;
@synthesize expectedCursor;
@synthesize expectedAttributes;
@synthesize expectedRange;
@synthesize lastCharacterIndex = lastCharacterIndex_;
@synthesize lastMarkedSelectionRange = lastMarkedSelectionRange_;
@synthesize selectedMode = selectedMode_;
@synthesize insertedText = insertedText_;
@synthesize overriddenLayout = overriddenLayout_;

- (MockClient *)init {
  self = [super init];
  self.bundleIdentifier = @"com.google.exampleBundle";
  expectedRange = NSMakeRange(NSNotFound, NSNotFound);
  lastCharacterIndex_ = NSNotFound;
  lastMarkedSelectionRange_ = NSMakeRange(NSNotFound, NSNotFound);
  return self;
}

- (void)dealloc {
}

- (int)getCounter:(const char *)selector {
  return counters_[selector];
}

- (NSConnection *)connectionForProxy {
  return nil;
}

- (NSDictionary *)attributesForCharacterIndex:(int)index lineHeightRectangle:(NSRect *)rect {
  counters_["attributesForCharacterIndex:lineHeightRectangle:"]++;
  counters_[std::string("attributesForCharacterIndex:") +
            std::to_string(index)]++;
  lastCharacterIndex_ = index;
  *rect = expectedCursor;
  return expectedAttributes;
}

- (NSRange)selectedRange {
  counters_["selectedRange"]++;
  return expectedRange;
}

- (NSRange)markedRange {
  counters_["markedRange"]++;
  return expectedRange;
}

- (void)selectInputMode:(NSString *)mode {
  counters_["selectInputMode:"]++;
  selectedMode_.assign([mode UTF8String]);
}

- (void)setAttributedString:(NSAttributedString *)newString {
  attributedString_ = [newString copy];
}

- (NSInteger)length {
  return [attributedString_ length];
}

- (NSAttributedString *)attributedSubstringFromRange:(NSRange)range {
  counters_["attributedSubstringFromRange:"]++;
  counters_[std::string("attributedSubstringFromRange:") +
            std::to_string(range.location) + ":" +
            std::to_string(range.length)]++;
  return [attributedString_ attributedSubstringFromRange:range];
}

// a placeholder method which is necessary internally
- (void)setMarkedText:(id)string
       selectionRange:(NSRange)selectionRange
     replacementRange:(NSRange)replacementRange {
  counters_["setMarkedText:selectionRange:replacementRange:"]++;
  lastMarkedSelectionRange_ = selectionRange;
}

- (void)insertText:(NSString *)result replacementRange:(NSRange)range {
  counters_["insertText:replacementRange:"]++;
  insertedText_ = result;
}

- (void)overrideKeyboardWithKeyboardNamed:(NSString *)newLayout {
  counters_["overrideKeyboardWithKeyboardNamed:"]++;
  overriddenLayout_ = newLayout;
}
@end

namespace mozc {
namespace {

using ::testing::_;
using ::testing::DoAll;
using ::testing::ElementsAre;
using ::testing::InSequence;
using ::testing::Mock;
using ::testing::NotNull;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::SetArgPointee;

MATCHER_P(HasSpecialKey, key, "") { return arg.has_special_key() && arg.special_key() == key; }
MATCHER_P(Type, type, "") { return arg.type() == type; }
MATCHER_P(CompositionMode, mode, "") { return arg.composition_mode() == mode; }
MATCHER_P(Text, text, "") { return arg.text() == text; }

constexpr NSTimeInterval kDoubleTapInterval = 0.5;
int gOpenURLCount = 0;
BOOL openURL_test(id self, SEL selector, NSURL *url) {
  gOpenURLCount++;
  return true;
}

class MockRenderer : public renderer::RendererInterface {
 public:
  MockRenderer() : Activate_counter_(0), IsAvailable_counter_(0), ExecCommand_counter_(0) {}

  bool Activate() override {
    Activate_counter_++;
    return true;
  }
  int counter_Activate() const { return Activate_counter_; }

  bool ExecCommand(const commands::RendererCommand &command) override {
    ExecCommand_counter_++;
    called_command_ = command;
    return true;
  }
  int counter_ExecCommand() const { return ExecCommand_counter_; }
  const commands::RendererCommand &CalledCommand() const { return called_command_; }

  bool IsAvailable() const override {
    IsAvailable_counter_++;
    return true;
  }
  int counter_IsAvailable() const { return IsAvailable_counter_; }

#undef MockMethod

 private:
  int Activate_counter_;
  mutable int IsAvailable_counter_;
  int ExecCommand_counter_;
  commands::RendererCommand called_command_;
};

class MozcImkInputControllerTest : public testing::Test {
 protected:
  void SetUp() override {
    mock_server_ = [[MockIMKServer alloc] init];
    mock_client_ = [[MockClient alloc] init];
    // setup workspace
    Method method = class_getInstanceMethod([NSWorkspace class], @selector(openURL:));
    method_setImplementation(method, reinterpret_cast<IMP>(openURL_test));
    gOpenURLCount = 0;

    SetUpController();
  }

  void TearDown() override {
    [controller_ setMozcClient:std::unique_ptr<mozc::client::ClientMock>()];
    [controller_ setRenderer:std::unique_ptr<MockRenderer>()];
    mock_renderer_ = nullptr;
    mock_mozc_client_ = nullptr;
    mock_server_ = nil;
    mock_client_ = nil;
    controller_ = nil;
  }

  void SetUpController() {
    // Initialize MozcImkInputController for testing by setting initWithServer to nil.
    controller_ = [[MozcImkInputController alloc] initWithServer:nil
                                                        delegate:nil
                                                          client:mock_client_];
    mock_server_.expectedController = controller_;
    auto mock_mozc_client = std::make_unique<mozc::client::ClientMock>();
    mock_mozc_client_ = mock_mozc_client.get();
    [controller_ setMozcClient:std::move(mock_mozc_client)];
    auto mock_renderer = std::make_unique<MockRenderer>();
    mock_renderer_ = mock_renderer.get();
    [controller_ setRenderer:std::move(mock_renderer)];
  }

  void ResetClientBundleIdentifier(NSString *new_bundle_id) {
    controller_ = nil;
    mock_client_.bundleIdentifier = new_bundle_id;
    SetUpController();
  }

  client::ClientMock *mock_mozc_client_;
  MockClient *mock_client_;
  const MockRenderer *mock_renderer_;

  MozcImkInputController *controller_;

 private:
  MockIMKServer *mock_server_;
};

// Because preedit has NSMarkedClauseSegment attribute which has to
// change for each call of creating preedit, we can't use simple
// isEqualToAttributedString method.
bool ComparePreedit(NSAttributedString *expected, NSAttributedString *actual) {
  if ([expected length] != [actual length]) {
    LOG(ERROR) << "length is different";
    return false;
  }

  if (![[expected string] isEqualToString:[actual string]]) {
    LOG(ERROR) << "content string is different";
    return false;
  }

  // Check the attributes
  int cursor = 0;
  NSSet<NSAttributedStringKey> *knownAttributeNames =
      [NSSet setWithObjects:NSUnderlineStyleAttributeName, NSUnderlineColorAttributeName,
                            NSMarkedClauseSegmentAttributeName, nil];
  while (cursor < [expected length]) {
    NSRange expectedRange = NSMakeRange(NSNotFound, NSNotFound);
    NSRange actualRange = NSMakeRange(NSNotFound, NSNotFound);
    NSDictionary<NSAttributedStringKey, id> *expectedAttributes =
        [expected attributesAtIndex:cursor effectiveRange:&expectedRange];
    NSDictionary<NSAttributedStringKey, id> *actualAttributes =
        [actual attributesAtIndex:cursor effectiveRange:&actualRange];
    // false if attribute over different range.
    if (expectedRange.location != actualRange.location ||
        expectedRange.length != actualRange.length) {
      LOG(ERROR) << "range is different";
      return false;
    }

    // Check attributes for underlines
    NSNumber *expectedUnderlineStyle =
        [expectedAttributes valueForKey:NSUnderlineStyleAttributeName];
    NSNumber *actualUnderlineStyle = [actualAttributes valueForKey:NSUnderlineStyleAttributeName];
    if (![expectedUnderlineStyle isEqualToNumber:actualUnderlineStyle] ||
        actualUnderlineStyle == nil) {
      LOG(ERROR) << "underline style is different at range (" << expectedRange.location << ", "
                 << expectedRange.length << ")";
      return false;
    }
    NSColor *expectedUnderlineColor =
        [expectedAttributes valueForKey:NSUnderlineColorAttributeName];
    NSColor *actualUnderlineColor = [actualAttributes valueForKey:NSUnderlineColorAttributeName];
    if (![[NSString stringWithFormat:@"%@", expectedUnderlineColor]
            isEqualToString:[NSString stringWithFormat:@"%@", actualUnderlineColor]]) {
      LOG(ERROR) << "underline color is different at range (" << expectedRange.location << ", "
                 << expectedRange.length << ")";
      return false;
    }

    // Check if it contains unknown attributes
    for (NSString *key in [expectedAttributes keyEnumerator]) {
      if (![knownAttributeNames containsObject:key]) {
        LOG(ERROR) << "expected value contains an unknown key: " << [key UTF8String];
        return false;
      }
    }
    for (NSString *key in [actualAttributes keyEnumerator]) {
      if (![knownAttributeNames containsObject:key]) {
        LOG(ERROR) << "actual value contains an unknown key: " << [key UTF8String];
        return false;
      }
    }
    cursor += expectedRange.length;
  }

  // true if it passes every check
  return true;
}

NSTimeInterval GetDoubleTapInterval() {
  // TODO(horo): This value should be get from system configuration.
  return kDoubleTapInterval;
}

BOOL SendKeyEvent(unsigned short keyCode, MozcImkInputController *controller, MockClient *client) {
  // tap Kana-key
  NSEvent *kanaKeyEvent = [NSEvent keyEventWithType:NSEventTypeKeyDown
                                           location:NSZeroPoint
                                      modifierFlags:0
                                          timestamp:0
                                       windowNumber:0
                                            context:nil
                                         characters:@" "
                        charactersIgnoringModifiers:@" "
                                          isARepeat:NO
                                            keyCode:keyCode];
  return [controller handleEvent:kanaKeyEvent client:client];
}

TEST_F(MozcImkInputControllerTest, UpdateComposedString) {
  // If preedit is nullptr, it still calls setMarkedText, with an empty string.
  NSMutableAttributedString *expected = [[NSMutableAttributedString alloc] initWithString:@""];
  [controller_ updateComposedString:nullptr];
  EXPECT_TRUE([expected isEqualToAttributedString:[controller_ composedString:nil]]);

  // If preedit has some data, it returns a data with highlighting information
  commands::Preedit preedit;
  commands::Preedit::Segment *new_segment = preedit.add_segment();
  // UNDERLINE segment
  new_segment->set_annotation(commands::Preedit::Segment::UNDERLINE);
  new_segment->set_value("a");
  new_segment->set_value_length(1);
  new_segment = preedit.add_segment();
  // Second segment is HIGHLIGHT
  new_segment->set_annotation(commands::Preedit::Segment::HIGHLIGHT);
  new_segment->set_value("bc");
  new_segment->set_value_length(2);
  // Third segment is NONE annotation but it seems same as UNDERLINE
  // at this time
  new_segment = preedit.add_segment();
  new_segment->set_annotation(commands::Preedit::Segment::NONE);
  new_segment->set_value("def");
  new_segment->set_value_length(2);

  NSDictionary *highlightAttributes = [controller_ markForStyle:kTSMHiliteSelectedConvertedText
                                                        atRange:NSMakeRange(NSNotFound, 0)];
  NSDictionary *underlineAttributes = [controller_ markForStyle:kTSMHiliteConvertedText
                                                        atRange:NSMakeRange(NSNotFound, 0)];
  expected = [[NSMutableAttributedString alloc] initWithString:@"abcdef"];
  [expected addAttributes:underlineAttributes range:NSMakeRange(0, 1)];
  [expected addAttributes:highlightAttributes range:NSMakeRange(1, 2)];
  [expected addAttributes:underlineAttributes range:NSMakeRange(3, 3)];
  [controller_ updateComposedString:&preedit];
  NSAttributedString *actual = [controller_ composedString:nil];
  EXPECT_TRUE(ComparePreedit(expected, actual))
      << [[NSString stringWithFormat:@"expected:%@ actual:%@", expected, actual] UTF8String];
}

TEST_F(MozcImkInputControllerTest, ExplicitConversionPreservesFocusedClauseCursor) {
  commands::Preedit preedit;
  preedit.set_cursor(4);

  commands::Preedit::Segment *segment = preedit.add_segment();
  segment->set_annotation(commands::Preedit::Segment::HIGHLIGHT);
  segment->set_value("どういう");
  segment->set_value_length(4);

  segment = preedit.add_segment();
  segment->set_annotation(commands::Preedit::Segment::UNDERLINE);
  segment->set_value("こと");
  segment->set_value_length(2);

  [controller_ updateComposedString:&preedit];

  EXPECT_TRUE(NSEqualRanges(mock_client_.lastMarkedSelectionRange, NSMakeRange(4, 0)));
  NSDictionary *highlightAttributes =
      [controller_ markForStyle:kTSMHiliteSelectedConvertedText
                        atRange:NSMakeRange(NSNotFound, 0)];
  NSDictionary *underlineAttributes =
      [controller_ markForStyle:kTSMHiliteConvertedText
                        atRange:NSMakeRange(NSNotFound, 0)];
  NSMutableAttributedString *expected =
      [[NSMutableAttributedString alloc] initWithString:@"どういうこと"];
  [expected addAttributes:highlightAttributes range:NSMakeRange(0, 4)];
  [expected addAttributes:underlineAttributes range:NSMakeRange(4, 2)];
  NSAttributedString *actual = [controller_ composedString:nil];
  EXPECT_TRUE(ComparePreedit(expected, actual))
      << [[NSString stringWithFormat:@"expected:%@ actual:%@", expected, actual] UTF8String];
}

TEST_F(MozcImkInputControllerTest,
       LiveConversionUsesUnfocusedTextAndUnspecifiedSelection) {
  commands::Preedit preedit;
  preedit.set_cursor(4);

  commands::Preedit::Segment *segment = preedit.add_segment();
  segment->set_annotation(commands::Preedit::Segment::HIGHLIGHT);
  segment->set_value("どういう");
  segment->set_value_length(4);

  segment = preedit.add_segment();
  segment->set_annotation(commands::Preedit::Segment::UNDERLINE);
  segment->set_value("こと");
  segment->set_value_length(2);

  [controller_ updateComposedString:&preedit liveConversion:true];

  EXPECT_TRUE(NSEqualRanges(mock_client_.lastMarkedSelectionRange,
                            NSMakeRange(NSNotFound, 0)));
  NSAttributedString *actual = [controller_ composedString:nil];
  EXPECT_EQ([actual length], 6);
  EXPECT_EQ([[actual attributesAtIndex:0 effectiveRange:nullptr] count], 0);
  EXPECT_EQ([[actual attributesAtIndex:4 effectiveRange:nullptr] count], 0);
  EXPECT_EQ([mock_client_ getCounter:"attributesForCharacterIndex:lineHeightRectangle:"], 0);
}

TEST_F(MozcImkInputControllerTest, ProcessOutputAppliesLiveConversionPresentation) {
  commands::Output output;
  output.set_consumed(true);
  output.set_live_conversion(true);
  commands::Preedit *preedit = output.mutable_preedit();
  preedit->set_cursor(1);
  commands::Preedit::Segment *segment = preedit->add_segment();
  segment->set_annotation(commands::Preedit::Segment::HIGHLIGHT);
  segment->set_value("愛");
  segment->set_value_length(1);

  [controller_ processOutput:&output client:mock_client_];

  EXPECT_TRUE(NSEqualRanges(mock_client_.lastMarkedSelectionRange,
                            NSMakeRange(NSNotFound, 0)));
  NSAttributedString *actual = [controller_ composedString:nil];
  EXPECT_EQ([[actual attributesAtIndex:0 effectiveRange:nullptr] count], 0);
}

TEST_F(MozcImkInputControllerTest, CompositionConvertsCodePointCursorToUtf16) {
  commands::Preedit preedit;
  preedit.set_cursor(1);

  commands::Preedit::Segment *segment = preedit.add_segment();
  segment->set_annotation(commands::Preedit::Segment::UNDERLINE);
  segment->set_value("😀あ");
  segment->set_value_length(2);

  [controller_ updateComposedString:&preedit];

  EXPECT_TRUE(NSEqualRanges(mock_client_.lastMarkedSelectionRange, NSMakeRange(2, 0)));
}

TEST_F(MozcImkInputControllerTest, LiveConversionUsesDisplayedValueWithoutClauseFocus) {
  commands::Preedit preedit;
  preedit.set_cursor(2);

  commands::Preedit::Segment *segment = preedit.add_segment();
  segment->set_annotation(commands::Preedit::Segment::HIGHLIGHT);
  segment->set_key("あい");
  segment->set_value("愛");
  segment->set_value_length(1);

  [controller_ updateComposedString:&preedit liveConversion:true];

  EXPECT_TRUE(NSEqualRanges(mock_client_.lastMarkedSelectionRange,
                            NSMakeRange(NSNotFound, 0)));
  NSAttributedString *actual = [controller_ composedString:nil];
  EXPECT_TRUE([[actual string] isEqualToString:@"愛"]);
  EXPECT_EQ([[actual attributesAtIndex:0 effectiveRange:nullptr] count], 0);
}

TEST_F(MozcImkInputControllerTest, ExplicitCompositionRestoresSpecifiedSelectionAfterLiveConversion) {
  commands::Preedit live_preedit;
  live_preedit.set_cursor(1);
  commands::Preedit::Segment *segment = live_preedit.add_segment();
  segment->set_annotation(commands::Preedit::Segment::HIGHLIGHT);
  segment->set_value("愛");
  segment->set_value_length(1);
  [controller_ updateComposedString:&live_preedit liveConversion:true];
  ASSERT_TRUE(NSEqualRanges(mock_client_.lastMarkedSelectionRange,
                            NSMakeRange(NSNotFound, 0)));

  commands::Preedit composition;
  composition.set_cursor(1);
  segment = composition.add_segment();
  segment->set_annotation(commands::Preedit::Segment::UNDERLINE);
  segment->set_value("あ");
  segment->set_value_length(1);
  [controller_ updateComposedString:&composition];

  EXPECT_TRUE(NSEqualRanges(mock_client_.lastMarkedSelectionRange, NSMakeRange(1, 0)));
}

TEST_F(MozcImkInputControllerTest, ClearCandidates) {
  [controller_ clearCandidates];
  EXPECT_EQ(mock_renderer_->counter_ExecCommand(), 1);
  // After clearing candidates, the candidate window has to be invisible.
  EXPECT_FALSE(mock_renderer_->CalledCommand().visible());
}

TEST_F(MozcImkInputControllerTest, UpdateCandidates) {
  // When output is null, same as ClearCandidate
  [controller_ updateCandidates:nullptr];
  // Run the runloop so "delayedUpdateCandidates" can be called
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
  EXPECT_EQ(mock_renderer_->counter_ExecCommand(), 1);
  EXPECT_FALSE(mock_renderer_->CalledCommand().visible());
  EXPECT_EQ([mock_client_ getCounter:"attributesForCharacterIndex:lineHeightRectangle:"], 0);

  // create an output
  commands::Output output;
  // a candidate has to have at least a candidate
  commands::CandidateWindow *candidate_window = output.mutable_candidate_window();
  candidate_window->set_focused_index(0);
  candidate_window->set_size(1);
  commands::CandidateWindow::Candidate *candidate = candidate_window->add_candidate();
  candidate->set_index(0);
  candidate->set_value("abc");

  // setup the cursor position
  mock_client_.expectedCursor = NSMakeRect(50, 50, 1, 10);
  mock_client_.expectedAttributes =
      @{@"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(50, 718)]};
  [controller_ updateCandidates:&output];
  // Run the runloop so "delayedUpdateCandidates" can be called
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
  EXPECT_EQ([mock_client_ getCounter:"attributesForCharacterIndex:lineHeightRectangle:"], 1);
  const commands::RendererCommand &rendererCommand = controller_.rendererCommand;
  EXPECT_EQ(mock_renderer_->counter_ExecCommand(), 2);
  EXPECT_TRUE(rendererCommand.visible());
  const commands::RendererCommand::Rectangle &preedit_rectangle =
      rendererCommand.preedit_rectangle();
  EXPECT_EQ(preedit_rectangle.left(), 50);
  EXPECT_EQ(preedit_rectangle.top(), 708);
  EXPECT_EQ(preedit_rectangle.right(), 51);
  EXPECT_EQ(preedit_rectangle.bottom(), 718);

  // reshow the candidate window again -- but cursor position has changed.
  mock_client_.expectedCursor = NSMakeRect(60, 50, 1, 10);
  [controller_ updateCandidates:&output];
  // Run the runloop so "delayedUpdateCandidates" can be called
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
  // Does not change: not call again
  EXPECT_EQ([mock_client_ getCounter:"attributesForCharacterIndex:lineHeightRectangle:"], 1);
  EXPECT_EQ(mock_renderer_->counter_ExecCommand(), 3);
  EXPECT_TRUE(rendererCommand.visible());
  // Does not change the position
  EXPECT_EQ(rendererCommand.preedit_rectangle().DebugString(), preedit_rectangle.DebugString());

  // Then update without candidate entries -- goes invisible.
  output.Clear();
  [controller_ updateCandidates:&output];
  // Run the runloop so "delayedUpdateCandidates" can be called
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
  // Does not change: not call again
  EXPECT_EQ([mock_client_ getCounter:"attributesForCharacterIndex:lineHeightRectangle:"], 1);
  EXPECT_EQ(mock_renderer_->counter_ExecCommand(), 4);
  EXPECT_FALSE(rendererCommand.visible());
}

TEST_F(MozcImkInputControllerTest,
       SuppressUnfocusedSuggestionOutsideLiveConversionOutput) {
  controller_.useLiveConversionForTest = true;

  commands::Output output;
  commands::CandidateWindow *candidate_window =
      output.mutable_candidate_window();
  candidate_window->set_category(commands::SUGGESTION);
  candidate_window->set_size(1);

  commands::CandidateWindow::Candidate *candidate =
      candidate_window->add_candidate();
  candidate->set_index(0);
  candidate->set_value("abc");

  [controller_ updateCandidates:&output];

  [[NSRunLoop currentRunLoop]
      runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];

  EXPECT_EQ(mock_renderer_->counter_ExecCommand(), 1);
  EXPECT_FALSE(controller_.rendererCommand.visible());
}

TEST_F(MozcImkInputControllerTest,
       PreLiveReadingKeepsRendererVisibleWhileSuggestionIsSuppressed) {
  controller_.useLiveConversionForTest = true;

  commands::Output output;
  output.set_pre_live_conversion_reading(true);

  commands::Preedit *preedit = output.mutable_preedit();
  preedit->set_cursor(1);
  commands::Preedit::Segment *segment = preedit->add_segment();
  segment->set_annotation(commands::Preedit::Segment::UNDERLINE);
  segment->set_key("あ");
  segment->set_value("あ");
  segment->set_value_length(1);

  commands::CandidateWindow *candidate_window =
      output.mutable_candidate_window();
  candidate_window->set_category(commands::SUGGESTION);
  candidate_window->set_size(1);
  commands::CandidateWindow::Candidate *candidate =
      candidate_window->add_candidate();
  candidate->set_index(0);
  candidate->set_value("ありがとう");

  mock_client_.expectedCursor = NSMakeRect(50, 50, 1, 10);
  mock_client_.expectedAttributes =
      @{@"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(50, 718)]};

  [controller_ updateCandidates:&output];
  [[NSRunLoop currentRunLoop]
      runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];

  const commands::RendererCommand &renderer_command =
      controller_.rendererCommand;
  EXPECT_EQ(mock_renderer_->counter_ExecCommand(), 1);
  EXPECT_TRUE(renderer_command.visible());
  EXPECT_TRUE(renderer_command.output().pre_live_conversion_reading());
  EXPECT_FALSE(renderer_command.output().live_conversion());
  EXPECT_FALSE(renderer_command.output().has_candidate_window());
  EXPECT_EQ(mock_client_.lastCharacterIndex, 0);
  EXPECT_TRUE(renderer_command.has_ruby_preedit_rectangle());
}

TEST_F(MozcImkInputControllerTest,
       ShowFocusedConversionCandidateWindowWhileLiveConversionEnabled) {
  controller_.useLiveConversionForTest = true;

  commands::Output output;
  commands::CandidateWindow *candidate_window = output.mutable_candidate_window();
  candidate_window->set_category(commands::CONVERSION);
  candidate_window->set_focused_index(0);
  candidate_window->set_size(1);
  commands::CandidateWindow::Candidate *candidate = candidate_window->add_candidate();
  candidate->set_index(0);
  candidate->set_value("abc");

  mock_client_.expectedCursor = NSMakeRect(50, 50, 1, 10);
  mock_client_.expectedAttributes =
      @{@"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(50, 718)]};

  [controller_ updateCandidates:&output];
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];

  EXPECT_EQ(mock_renderer_->counter_ExecCommand(), 1);
  EXPECT_TRUE(controller_.rendererCommand.visible());
}

TEST_F(MozcImkInputControllerTest,
       TabShowsPredictionCandidateWindowDuringLiveConversion) {
  controller_.mode = commands::HIRAGANA;
  controller_.useLiveConversionForTest = true;

  commands::Output output;
  output.set_consumed(true);

  commands::CandidateWindow *candidate_window =
      output.mutable_candidate_window();
  candidate_window->set_category(commands::PREDICTION);
  candidate_window->set_focused_index(0);
  candidate_window->set_size(2);

  commands::CandidateWindow::Candidate *candidate =
      candidate_window->add_candidate();
  candidate->set_index(0);
  candidate->set_value("ありがとう");

  candidate = candidate_window->add_candidate();
  candidate->set_index(1);
  candidate->set_value("ありがたい");

  mock_client_.expectedCursor = NSMakeRect(50, 50, 1, 10);
  mock_client_.expectedAttributes =
      @{@"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(50, 718)]};

  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(
                  HasSpecialKey(commands::KeyEvent::TAB), _, NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(output), Return(true)));

  EXPECT_TRUE(SendKeyEvent(kVK_Tab, controller_, mock_client_));

  [[NSRunLoop currentRunLoop]
      runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];

  EXPECT_TRUE(controller_.rendererCommand.visible());
  EXPECT_EQ(controller_.rendererCommand.output().candidate_window().category(),
            commands::PREDICTION);
  EXPECT_EQ(
      controller_.rendererCommand.output().candidate_window().focused_index(),
      0);
}

TEST_F(MozcImkInputControllerTest,
       DownKeepsFocusedPredictionWindowVisibleDuringLiveConversion) {
  controller_.mode = commands::HIRAGANA;
  controller_.useLiveConversionForTest = true;

  commands::Output output;
  output.set_consumed(true);

  commands::CandidateWindow *candidate_window =
      output.mutable_candidate_window();
  candidate_window->set_category(commands::PREDICTION);
  candidate_window->set_focused_index(1);
  candidate_window->set_size(2);

  commands::CandidateWindow::Candidate *candidate =
      candidate_window->add_candidate();
  candidate->set_index(0);
  candidate->set_value("abc");

  candidate = candidate_window->add_candidate();
  candidate->set_index(1);
  candidate->set_value("def");

  mock_client_.expectedCursor = NSMakeRect(50, 50, 1, 10);
  mock_client_.expectedAttributes =
      @{@"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(50, 718)]};

  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(
                  HasSpecialKey(commands::KeyEvent::DOWN), _, NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(output), Return(true)));

  EXPECT_TRUE(SendKeyEvent(kVK_DownArrow, controller_, mock_client_));

  [[NSRunLoop currentRunLoop]
      runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];

  EXPECT_TRUE(controller_.rendererCommand.visible());
  EXPECT_EQ(
      controller_.rendererCommand.output().candidate_window().focused_index(),
      1);
}
TEST_F(MozcImkInputControllerTest, UpdateCandidatesForLiveConversionWithoutCandidateWindow) {
  commands::Output output;
  output.set_live_conversion(true);

  commands::Preedit *preedit = output.mutable_preedit();
  preedit->set_cursor(2);
  commands::Preedit::Segment *segment = preedit->add_segment();
  segment->set_annotation(commands::Preedit::Segment::HIGHLIGHT);
  segment->set_key("あい");
  segment->set_value("愛");
  segment->set_value_length(1);

  mock_client_.expectedCursor = NSMakeRect(50, 50, 1, 10);
  mock_client_.expectedAttributes =
      @{@"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(50, 718)]};

  [controller_ updateCandidates:&output];
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];

  const commands::RendererCommand &rendererCommand = controller_.rendererCommand;
  EXPECT_EQ([mock_client_ getCounter:"attributesForCharacterIndex:lineHeightRectangle:"], 1);
  EXPECT_EQ(mock_client_.lastCharacterIndex, 0);
  EXPECT_EQ(mock_renderer_->counter_ExecCommand(), 1);
  EXPECT_TRUE(rendererCommand.visible());
  EXPECT_EQ(rendererCommand.output().preedit().cursor(), 2);

  const commands::RendererCommand::Rectangle &preedit_rectangle =
      rendererCommand.preedit_rectangle();
  EXPECT_EQ(preedit_rectangle.left(), 50);
  EXPECT_EQ(preedit_rectangle.top(), 708);
  EXPECT_EQ(preedit_rectangle.right(), 51);
  EXPECT_EQ(preedit_rectangle.bottom(), 718);
}

TEST_F(
    MozcImkInputControllerTest,
    LiveConversionSuggestionUsesCandidateWindowPosition) {
  commands::Output output;
  output.set_live_conversion(true);

  commands::Preedit *preedit = output.mutable_preedit();
  preedit->set_cursor(4);

  commands::Preedit::Segment *segment = preedit->add_segment();
  segment->set_annotation(commands::Preedit::Segment::HIGHLIGHT);
  segment->set_key("こうほひょうじ");
  segment->set_value("候補表示");
  segment->set_value_length(4);

  commands::CandidateWindow *candidate_window =
      output.mutable_candidate_window();
  candidate_window->set_category(commands::SUGGESTION);
  candidate_window->set_position(1);
  candidate_window->set_size(1);

  commands::CandidateWindow::Candidate *candidate =
      candidate_window->add_candidate();
  candidate->set_index(0);
  candidate->set_value("候補表示");

  mock_client_.expectedCursor = NSMakeRect(50, 50, 1, 10);
  mock_client_.expectedAttributes =
      @{@"IMKBaseline" :
            [NSValue valueWithPoint:NSMakePoint(50, 718)]};

  [controller_ updateCandidates:&output];

  [[NSRunLoop currentRunLoop]
      runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];

  EXPECT_EQ(
      [mock_client_
          getCounter:"attributesForCharacterIndex:lineHeightRectangle:"],
      2);
  EXPECT_EQ(
      [mock_client_ getCounter:"attributesForCharacterIndex:1"], 1);
  EXPECT_EQ(
      [mock_client_ getCounter:"attributesForCharacterIndex:0"], 1);

  // Candidate geometry is queried at index 1. Ruby geometry is queried
  // independently at composition index 0.
  EXPECT_EQ(mock_client_.lastCharacterIndex, 0);
  EXPECT_EQ(mock_renderer_->counter_ExecCommand(), 1);
  EXPECT_TRUE(controller_.rendererCommand.visible());

  ASSERT_TRUE(controller_.rendererCommand.has_preedit_rectangle());
  ASSERT_TRUE(controller_.rendererCommand.has_ruby_preedit_rectangle());

  EXPECT_EQ(controller_.rendererCommand.preedit_rectangle().left(), 50);
  EXPECT_EQ(controller_.rendererCommand.preedit_rectangle().top(), 708);
  EXPECT_EQ(controller_.rendererCommand.preedit_rectangle().right(), 51);
  EXPECT_EQ(controller_.rendererCommand.preedit_rectangle().bottom(), 718);

  EXPECT_EQ(
      controller_.rendererCommand.ruby_preedit_rectangle().left(), 50);
  EXPECT_EQ(
      controller_.rendererCommand.ruby_preedit_rectangle().top(), 708);
  EXPECT_EQ(
      controller_.rendererCommand.ruby_preedit_rectangle().right(), 51);
  EXPECT_EQ(
      controller_.rendererCommand.ruby_preedit_rectangle().bottom(), 718);
}

TEST_F(MozcImkInputControllerTest, LiveConversionRecalculatesRendererPosition) {
  commands::Output output;
  output.set_live_conversion(true);

  commands::Preedit *preedit = output.mutable_preedit();
  preedit->set_cursor(1);
  commands::Preedit::Segment *segment = preedit->add_segment();
  segment->set_annotation(commands::Preedit::Segment::HIGHLIGHT);
  segment->set_key("か");
  segment->set_value("蚊");
  segment->set_value_length(1);

  mock_client_.expectedCursor = NSMakeRect(50, 50, 1, 10);
  mock_client_.expectedAttributes =
      @{@"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(50, 718)]};
  [controller_ updateCandidates:&output];
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];

  EXPECT_EQ([mock_client_ getCounter:"attributesForCharacterIndex:lineHeightRectangle:"], 1);
  EXPECT_TRUE(controller_.rendererCommand.visible());
  EXPECT_EQ(controller_.rendererCommand.preedit_rectangle().left(), 50);

  mock_client_.expectedCursor = NSMakeRect(70, 50, 1, 10);
  mock_client_.expectedAttributes =
      @{@"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(70, 718)]};
  [controller_ updateCandidates:&output];
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];

  EXPECT_EQ([mock_client_ getCounter:"attributesForCharacterIndex:lineHeightRectangle:"], 2);
  EXPECT_EQ(mock_renderer_->counter_ExecCommand(), 2);
  EXPECT_TRUE(controller_.rendererCommand.visible());
  EXPECT_EQ(controller_.rendererCommand.preedit_rectangle().left(), 50);
  EXPECT_EQ(controller_.rendererCommand.preedit_rectangle().right(), 51);
}

TEST_F(MozcImkInputControllerTest,
       VerticalWritingDirectionPropagatesToRendererAndKeyContext) {
  controller_.mode = commands::HIRAGANA;

  commands::Output output;
  commands::CandidateWindow *candidate_window =
      output.mutable_candidate_window();
  candidate_window->set_focused_index(0);
  candidate_window->set_size(1);
  commands::CandidateWindow::Candidate *candidate =
      candidate_window->add_candidate();
  candidate->set_index(0);
  candidate->set_value("候補");

  mock_client_.expectedCursor = NSMakeRect(50, 50, 10, 1);
  mock_client_.expectedAttributes = @{
    @"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(60, 718)],
    IMKTextOrientationName : @(NO),
  };

  [controller_ updateCandidates:&output];
  [[NSRunLoop currentRunLoop]
      runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];

  const commands::RendererCommand &renderer_command =
      controller_.rendererCommand;
  ASSERT_TRUE(renderer_command.has_application_info());
  ASSERT_TRUE(
      renderer_command.application_info().has_composition_target());
  ASSERT_TRUE(renderer_command.application_info()
                  .composition_target()
                  .has_vertical_writing());
  EXPECT_TRUE(renderer_command.application_info()
                  .composition_target()
                  .vertical_writing());

  commands::Output send_output;
  send_output.set_consumed(true);
  commands::Context send_context;
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(
                  HasSpecialKey(commands::KeyEvent::LEFT), _, NotNull()))
      .WillOnce(DoAll(SaveArg<1>(&send_context),
                      SetArgPointee<2>(send_output), Return(true)));

  EXPECT_TRUE(SendKeyEvent(kVK_LeftArrow, controller_, mock_client_));
  EXPECT_TRUE(send_context.vertical_writing());

  [controller_ updateComposedString:nullptr];
  EXPECT_FALSE(renderer_command.application_info()
                   .composition_target()
                   .has_vertical_writing());
}

TEST_F(MozcImkInputControllerTest,
       HorizontalWritingDirectionOverridesGeometryHeuristic) {
  commands::Output output;
  commands::CandidateWindow *candidate_window =
      output.mutable_candidate_window();
  candidate_window->set_focused_index(0);
  candidate_window->set_size(1);
  commands::CandidateWindow::Candidate *candidate =
      candidate_window->add_candidate();
  candidate->set_index(0);
  candidate->set_value("候補");

  // Deliberately use a geometry shape that the historical heuristic would
  // interpret as vertical.  Explicit IMK orientation must win.
  mock_client_.expectedCursor = NSMakeRect(50, 50, 10, 1);
  mock_client_.expectedAttributes = @{
    @"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(60, 718)],
    IMKTextOrientationName : @(YES),
  };

  [controller_ updateCandidates:&output];
  [[NSRunLoop currentRunLoop]
      runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];

  const commands::RendererCommand &renderer_command =
      controller_.rendererCommand;
  ASSERT_TRUE(renderer_command.has_application_info());
  ASSERT_TRUE(
      renderer_command.application_info().has_composition_target());
  ASSERT_TRUE(renderer_command.application_info()
                  .composition_target()
                  .has_vertical_writing());
  EXPECT_FALSE(renderer_command.application_info()
                   .composition_target()
                   .vertical_writing());
}

TEST_F(MozcImkInputControllerTest,
       MissingWritingDirectionKeepsRendererOrientationUnknown) {
  commands::Output output;
  commands::CandidateWindow *candidate_window =
      output.mutable_candidate_window();
  candidate_window->set_focused_index(0);
  candidate_window->set_size(1);
  commands::CandidateWindow::Candidate *candidate =
      candidate_window->add_candidate();
  candidate->set_index(0);
  candidate->set_value("候補");

  mock_client_.expectedCursor = NSMakeRect(50, 50, 1, 10);
  mock_client_.expectedAttributes =
      @{@"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(50, 718)]};

  [controller_ updateCandidates:&output];
  [[NSRunLoop currentRunLoop]
      runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];

  const commands::RendererCommand &renderer_command =
      controller_.rendererCommand;
  ASSERT_TRUE(renderer_command.has_application_info());
  if (renderer_command.application_info().has_composition_target()) {
    EXPECT_FALSE(renderer_command.application_info()
                     .composition_target()
                     .has_vertical_writing());
  }
}

TEST_F(MozcImkInputControllerTest, OpenLink) {
  EXPECT_EQ(gOpenURLCount, 0);
  [controller_ openLink:[NSURL URLWithString:@"http://www.example.com/"]];
  // openURL is invoked
  EXPECT_EQ(gOpenURLCount, 1);
  // Change to the unsecure bundle ID
  ResetClientBundleIdentifier(@"com.apple.securityagent");
  // The counter does not change during the initialization
  EXPECT_EQ(gOpenURLCount, 1);
  [controller_ openLink:[NSURL URLWithString:@"http://www.example.com/"]];
  // openURL is not invoked
  EXPECT_EQ(gOpenURLCount, 1);
}

TEST_F(MozcImkInputControllerTest, SwitchModeToDirect) {
  // setup the IME status
  controller_.mode = commands::HIRAGANA;
  commands::Preedit preedit;
  commands::Preedit::Segment *new_segment = preedit.add_segment();
  new_segment->set_annotation(commands::Preedit::Segment::UNDERLINE);
  new_segment->set_value("abcdef");
  new_segment->set_value_length(6);
  [controller_ updateComposedString:&preedit];
  commands::Output output;
  output.mutable_result()->set_type(commands::Result::STRING);
  output.mutable_result()->set_value("foo");
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(HasSpecialKey(commands::KeyEvent::OFF), _, NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(output), Return(true)));

  [controller_ switchMode:commands::DIRECT client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::DIRECT);
  EXPECT_EQ([mock_client_ getCounter:"insertText:replacementRange:"], 1);
  EXPECT_TRUE([@"foo" isEqualToString:mock_client_.insertedText]);
  EXPECT_EQ([[controller_ composedString:nil] length], 0);
  EXPECT_FALSE(controller_.rendererCommand.visible());
}

TEST_F(MozcImkInputControllerTest, SwitchMode) {
  // When a mode changes from DIRECT, it should invoke "ON" command beforehand.
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(HasSpecialKey(commands::KeyEvent::ON), _, NotNull()))
      .WillOnce(Return(true));
  commands::SessionCommand actual_command;
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, NotNull()))
      .Times(2)
      .WillRepeatedly(DoAll(SaveArg<0>(&actual_command), Return(true)));

  controller_.mode = commands::DIRECT;
  [controller_ switchMode:commands::HIRAGANA client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::HIRAGANA);
  EXPECT_THAT(actual_command, Type(commands::SessionCommand::SWITCH_COMPOSITION_MODE));
  EXPECT_THAT(actual_command, CompositionMode(commands::HIRAGANA));

  // Switch from HIRAGANA to KATAKANA.  Just sending mode switching command.
  controller_.mode = commands::HIRAGANA;
  [controller_ switchMode:commands::HALF_KATAKANA client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::HALF_KATAKANA);
  EXPECT_THAT(actual_command, Type(commands::SessionCommand::SWITCH_COMPOSITION_MODE));
  EXPECT_THAT(actual_command, CompositionMode(commands::HALF_KATAKANA));
  Mock::VerifyAndClearExpectations(&mock_mozc_client_);

  // going to same mode does not cause sendcommand
  [controller_ switchMode:commands::HALF_KATAKANA client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::HALF_KATAKANA);
}

TEST_F(MozcImkInputControllerTest, SwitchDisplayMode) {
  EXPECT_TRUE(mock_client_.selectedMode.empty());
  EXPECT_EQ(controller_.mode, commands::DIRECT);
  [controller_ switchDisplayMode];
  EXPECT_EQ([mock_client_ getCounter:"selectInputMode:"], 1);
  EXPECT_EQ(mock_client_.selectedMode, "com.apple.inputmethod.Roman");

  // Does not change the display mode for MS Word.  See
  // MozcImkInputController.mm for the detailed information.
  ResetClientBundleIdentifier(@"com.microsoft.Word");
  [controller_ switchMode:commands::HIRAGANA client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::HIRAGANA);
  [controller_ switchDisplayMode];
  // still remains 1 and display mode does not change.
  EXPECT_EQ([mock_client_ getCounter:"selectInputMode:"], 1);
  EXPECT_EQ(mock_client_.selectedMode, "com.apple.inputmethod.Roman");
}

TEST_F(MozcImkInputControllerTest, commitText) {
  controller_.replacementRange = NSMakeRange(0, 1);
  [controller_ commitText:"foo" client:mock_client_];

  EXPECT_EQ([mock_client_ getCounter:"insertText:replacementRange:"], 1);
  EXPECT_TRUE([@"foo" isEqualToString:mock_client_.insertedText]);
  // location has to be cleared after the commit.
  EXPECT_EQ([controller_ replacementRange].location, NSNotFound);
}

TEST_F(MozcImkInputControllerTest, handleConfig) {
  // Does not support multiple-calculation
  config::Config config;
  config.set_preedit_method(config::Config::KANA);
  config.set_yen_sign_character(config::Config::BACKSLASH);
  config.set_use_japanese_layout(true);
  config.set_use_live_conversion(true);
  config.set_use_zenz_live_correction(true);
  EXPECT_CALL(*mock_mozc_client_, GetConfig(NotNull()))
      .WillOnce(DoAll(SetArgPointee<0>(config), Return(true)));

  [controller_ handleConfig];
  EXPECT_EQ(controller_.keyCodeMap.inputMode, KANA);
  EXPECT_EQ(controller_.yenSignCharacter, config::Config::BACKSLASH);
  EXPECT_TRUE(controller_.useLiveConversionForTest);
  EXPECT_TRUE(controller_.useZenzContextAcquisitionForTest);
  EXPECT_EQ([mock_client_ getCounter:"overrideKeyboardWithKeyboardNamed:"], 1);
  EXPECT_TRUE([@"com.apple.keylayout.US" isEqualToString:mock_client_.overriddenLayout])
      << [mock_client_.overriddenLayout UTF8String];
}

TEST_F(MozcImkInputControllerTest, SuppressLiveConversionForDictionaryTools) {
  struct TestCase {
    NSString *bundle_id;
    bool suppress;
  };
  const TestCase cases[] = {
      {@"org.mozc.inputmethod.Japanese.Tool.DictionaryCostInspector", true},
      {@"org.mozc.inputmethod.Japanese.Tool.DictionaryCostInspector.Other", false},
      {@"com.example.DictionaryCostInspector", false},
      {@"org.mozc.inputmethod.Japanese.Tool.DictionaryTool", true},
      {@"org.mozc.inputmethod.Japanese.Tool.WordRegisterDialog", true},
      {@"org.mozc.inputmethod.Japanese.Tool.ConfigDialog", false},
      {@"org.mozc.inputmethod.Japanese.Tool.DictionaryTool.Other", false},
      {@"com.example.DictionaryTool", false},
      {@"com.apple.TextEdit", false},
      {@"", false},
  };
  for (const auto &test : cases) {
    SCOPED_TRACE([test.bundle_id UTF8String]);
    ResetClientBundleIdentifier(test.bundle_id);
    commands::Capability capability;
    EXPECT_CALL(*mock_mozc_client_, set_client_capability(_))
        .WillOnce(SaveArg<0>(&capability));
    [controller_ setupCapability];
    EXPECT_EQ(capability.suppress_live_conversion(), test.suppress);
    EXPECT_EQ(capability.text_deletion(),
              commands::Capability::DELETE_PRECEDING_TEXT);

    // Repeated config reads must not undo the session-local policy.
    const bool live_settings[] = {true, false, true};
    for (bool live : live_settings) {
      config::Config config;
      config.set_use_live_conversion(live);
      config.set_use_zenz_live_correction(true);
      EXPECT_CALL(*mock_mozc_client_, GetConfig(NotNull()))
          .WillOnce(DoAll(SetArgPointee<0>(config), Return(true)));
      [controller_ handleConfig];
      EXPECT_EQ(controller_.useLiveConversionForTest, live && !test.suppress);
      EXPECT_EQ(controller_.useZenzContextAcquisitionForTest,
                live && !test.suppress);
    }
  }
}

TEST_F(MozcImkInputControllerTest, DoubleTapKanaReconvert) {
  // tap (short) tap with text selected -> reconvert it
  controller_.mode = commands::HIRAGANA;

  // set attributedString for Reconvert
  [mock_client_ setAttributedString:[[NSAttributedString alloc] initWithString:@"abcde"]];
  mock_client_.expectedRange = NSMakeRange(1, 3);

  // Send Kana-key.
  // Because of special hack for Eisu/Kana keys, it returns YES.
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);
  // Check if it did not send keys or commands.
  Mock::VerifyAndClearExpectations(mock_mozc_client_);

  // Sleep less than DoubleTapInterval (sec)
  absl::SleepFor(absl::Seconds(GetDoubleTapInterval()) / 2);

  // Send Kana-key.
  commands::SessionCommand actual_command;
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, NotNull()))
      .WillOnce(DoAll(SaveArg<0>(&actual_command), Return(true)));
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);
  // It reconverts the selected text (and does not turn live conversion on or
  // off: no config is read or stored).
  EXPECT_THAT(actual_command, Type(commands::SessionCommand::CONVERT_REVERSE));
  EXPECT_THAT(actual_command, Text("bcd"));
}

// かな twice with nothing selected turns live conversion on or off
// (LiveConversionToggleTest below); it no longer undoes the last commit (Undo
// is Ctrl+Backspace). Here the config cannot be read, so nothing happens.
TEST_F(MozcImkInputControllerTest, DoubleTapKanaDoesNotUndo) {
  // tap (short) tap -> no undo command
  controller_.mode = commands::HIRAGANA;
  EXPECT_CALL(*mock_mozc_client_, GetConfig(NotNull())).WillRepeatedly(Return(false));

  // Nothing selected (where Undo used to be sent).
  mock_client_.expectedRange = NSMakeRange(1, 0);

  // Send Kana-key.
  // Because of special hack for Eisu/Kana keys, it returns YES.
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);
  // Check if it did not send keys or commands.
  Mock::VerifyAndClearExpectations(mock_mozc_client_);

  // Sleep less than DoubleTapInterval (sec)
  absl::SleepFor(absl::Seconds(GetDoubleTapInterval()) / 2);

  // Send Kana-key.
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);
}

TEST_F(MozcImkInputControllerTest, DoubleTapKanaUndoTimeOver) {
  // tap (long) tap -> don't emit undo command
  controller_.mode = commands::HIRAGANA;

  // set expectedRange for Undo
  mock_client_.expectedRange = NSMakeRange(1, 0);

  // Send Kana-key.
  // Because of special hack for Eisu/Kana keys, it returns YES.
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);

  // Sleep more than DoubleTapInterval (sec)
  absl::SleepFor(absl::Seconds(GetDoubleTapInterval()) * 2);

  // Send Kana-key.
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);
}

TEST_F(MozcImkInputControllerTest, SingleAndDoubleTapKanaDoesNotUndo) {
  // tap (long) tap (short) tap -> no undo command
  controller_.mode = commands::HIRAGANA;
  EXPECT_CALL(*mock_mozc_client_, GetConfig(NotNull())).WillRepeatedly(Return(false));

  // set expectedRange for Undo
  mock_client_.expectedRange = NSMakeRange(1, 0);

  // Send Kana-key.
  // Because of special hack for Eisu/Kana keys, it returns YES.
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);

  // Sleep more than DoubleTapInterval (sec)
  absl::SleepFor(absl::Seconds(GetDoubleTapInterval()) * 2);

  // Send Kana-key.
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);
  // Check if it did not send keys or commands.
  Mock::VerifyAndClearExpectations(mock_mozc_client_);

  // Sleep less than DoubleTapInterval (sec)
  absl::SleepFor(absl::Seconds(GetDoubleTapInterval()) / 2);

  // Send Kana-key.
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);
}

TEST_F(MozcImkInputControllerTest, TripleTapKanaDoesNotUndo) {
  // tap (short) tap (short) tap -> no undo command
  controller_.mode = commands::HIRAGANA;
  EXPECT_CALL(*mock_mozc_client_, GetConfig(NotNull())).WillRepeatedly(Return(false));

  // set expectedRange for Undo
  mock_client_.expectedRange = NSMakeRange(1, 0);

  // Send Kana-key.
  // Because of special hack for Eisu/Kana keys, it returns YES.
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);
  // Check if it did not send keys or commands.
  Mock::VerifyAndClearExpectations(mock_mozc_client_);

  // Sleep less than DoubleTapInterval (sec)
  absl::SleepFor(absl::Seconds(GetDoubleTapInterval()) / 2);

  // Send Kana-key.
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);

  // Sleep less than DoubleTapInterval (sec)
  absl::SleepFor(absl::Seconds(GetDoubleTapInterval()) / 2);

  // Send Kana-key.
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);
}

TEST_F(MozcImkInputControllerTest, QuadrupleTapKanaDoesNotUndo) {
  // tap (short) tap (short) tap (short) tap -> no undo command
  controller_.mode = commands::HIRAGANA;
  EXPECT_CALL(*mock_mozc_client_, GetConfig(NotNull())).WillRepeatedly(Return(false));

  // set expectedRange for Undo
  mock_client_.expectedRange = NSMakeRange(1, 0);

  // Send Kana-key.
  // Because of special hack for Eisu/Kana keys, it returns YES.
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);
  Mock::VerifyAndClearExpectations(mock_mozc_client_);

  // Sleep less than DoubleTapInterval (sec)
  absl::SleepFor(absl::Seconds(GetDoubleTapInterval()) / 2);

  // Send Kana-key.
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);

  // Sleep less than DoubleTapInterval (sec)
  absl::SleepFor(absl::Seconds(GetDoubleTapInterval()) / 2);

  // Send Kana-key.
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);

  // Sleep less than DoubleTapInterval (sec)
  absl::SleepFor(absl::Seconds(GetDoubleTapInterval()) / 2);

  // Send Kana-key.
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Kana, controller_, mock_client_), YES);
}

TEST_F(MozcImkInputControllerTest, DoubleTapEisuCommitRawText) {
  // Inside a Japanese composition. (In "A" two presses turn English
  // suggestions on or off instead: EisuTwice* below.)
  controller_.mode = commands::HIRAGANA;
  commands::Preedit preedit;
  commands::Preedit::Segment *segment = preedit.add_segment();
  segment->set_annotation(commands::Preedit::Segment::UNDERLINE);
  segment->set_value("abc");
  segment->set_value_length(3);
  [controller_ updateComposedString:&preedit];
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(CompositionMode(commands::HALF_ASCII), _,
                                                         NotNull()))
      .WillOnce(Return(true));
  // Send Eisu-key.
  // Because of special hack for Eisu/Kana keys, it returns YES.
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Eisu, controller_, mock_client_), YES);
  EXPECT_EQ(controller_.mode, commands::HALF_ASCII);
  Mock::VerifyAndClearExpectations(mock_mozc_client_);
  EXPECT_CALL(*mock_mozc_client_, GetConfig(_)).Times(0);
  EXPECT_CALL(*mock_mozc_client_, CompareAndUpdateStoredConfig(_, _, _)).Times(0);

  // Sleep less than DoubleTapInterval (sec)
  absl::SleepFor(absl::Seconds(GetDoubleTapInterval()) / 2);

  // Send Eisu-key.
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::COMMIT_RAW_TEXT), _, NotNull()))
      .WillOnce(Return(true));
  EXPECT_EQ(SendKeyEvent(kVK_JIS_Eisu, controller_, mock_client_), YES);
}

TEST_F(MozcImkInputControllerTest,
       ZenzContextPreflightAttachesRequestedDirectionalContext) {
  controller_.mode = commands::HIRAGANA;
  controller_.useZenzContextAcquisitionForTest = true;
  [mock_client_ setAttributedString:[[NSAttributedString alloc]
      initWithString:@"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"]];
  mock_client_.expectedRange = NSMakeRange(30, 0);

  commands::Output testOutput;
  testOutput.set_zenz_preceding_text_request_length(24);
  testOutput.set_zenz_following_text_request_length(3);
  commands::Output sendOutput;
  sendOutput.set_consumed(true);
  commands::Context testContext;
  commands::Context sendContext;

  {
    InSequence sequence;
    EXPECT_CALL(*mock_mozc_client_,
                TestSendKeyWithContext(
                    HasSpecialKey(commands::KeyEvent::TAB), _, NotNull()))
        .WillOnce(DoAll(SaveArg<1>(&testContext),
                        SetArgPointee<2>(testOutput), Return(true)));
    EXPECT_CALL(*mock_mozc_client_,
                SendKeyWithContext(
                    HasSpecialKey(commands::KeyEvent::TAB), _, NotNull()))
        .WillOnce(DoAll(SaveArg<1>(&sendContext),
                        SetArgPointee<2>(sendOutput), Return(true)));
  }

  EXPECT_TRUE(SendKeyEvent(kVK_Tab, controller_, mock_client_));
  EXPECT_EQ(testContext.preceding_text(), "ABCDEFGHIJKLMNOPQRST");
  EXPECT_FALSE(testContext.has_zenz_preceding_text());
  EXPECT_FALSE(testContext.has_zenz_following_text());

  EXPECT_EQ(sendContext.preceding_text(), "ABCDEFGHIJKLMNOPQRST");
  EXPECT_EQ(sendContext.zenz_preceding_text(),
            "6789ABCDEFGHIJKLMNOPQRST");
  EXPECT_EQ(sendContext.zenz_following_text(), "UVW");
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 3);
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:10:20"], 1);
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:0:30"], 1);
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:30:7"], 1);
}

TEST_F(MozcImkInputControllerTest,
       ZenzContextPreflightDoesNotReadZeroRequestDirection) {
  controller_.mode = commands::HIRAGANA;
  controller_.useZenzContextAcquisitionForTest = true;
  [mock_client_ setAttributedString:[[NSAttributedString alloc]
      initWithString:@"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"]];
  mock_client_.expectedRange = NSMakeRange(20, 0);

  commands::Output testOutput;
  testOutput.set_zenz_following_text_request_length(3);
  commands::Output sendOutput;
  sendOutput.set_consumed(true);
  commands::Context sendContext;

  EXPECT_CALL(*mock_mozc_client_,
              TestSendKeyWithContext(
                  HasSpecialKey(commands::KeyEvent::TAB), _, NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(testOutput), Return(true)));
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(
                  HasSpecialKey(commands::KeyEvent::TAB), _, NotNull()))
      .WillOnce(DoAll(SaveArg<1>(&sendContext),
                      SetArgPointee<2>(sendOutput), Return(true)));

  EXPECT_TRUE(SendKeyEvent(kVK_Tab, controller_, mock_client_));
  EXPECT_FALSE(sendContext.has_zenz_preceding_text());
  EXPECT_EQ(sendContext.zenz_following_text(), "KLM");
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 2);
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:0:20"], 1);
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:20:7"], 1);
}

TEST_F(MozcImkInputControllerTest,
       ZenzContextPreflightFailureFallsBackToGenericSend) {
  controller_.mode = commands::HIRAGANA;
  controller_.useZenzContextAcquisitionForTest = true;
  [mock_client_ setAttributedString:[[NSAttributedString alloc]
      initWithString:@"abcdefghij"]];
  mock_client_.expectedRange = NSMakeRange(5, 0);

  commands::Output sendOutput;
  sendOutput.set_consumed(true);
  commands::Context sendContext;

  EXPECT_CALL(*mock_mozc_client_,
              TestSendKeyWithContext(
                  HasSpecialKey(commands::KeyEvent::TAB), _, NotNull()))
      .WillOnce(Return(false));
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(
                  HasSpecialKey(commands::KeyEvent::TAB), _, NotNull()))
      .WillOnce(DoAll(SaveArg<1>(&sendContext),
                      SetArgPointee<2>(sendOutput), Return(true)));

  EXPECT_TRUE(SendKeyEvent(kVK_Tab, controller_, mock_client_));
  EXPECT_EQ(sendContext.preceding_text(), "abcde");
  EXPECT_FALSE(sendContext.has_zenz_preceding_text());
  EXPECT_FALSE(sendContext.has_zenz_following_text());
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 1);
}

TEST_F(MozcImkInputControllerTest,
       LongDocumentStillAcquiresBoundedZenzContext) {
  controller_.mode = commands::HIRAGANA;
  controller_.useZenzContextAcquisitionForTest = true;
  controller_.secureEventInputStateForTest = 0;

  NSMutableString *document =
      [NSMutableString stringWithCapacity:1200];
  for (int i = 0; i < 1100; ++i) {
    [document appendString:@"L"];
  }
  for (int i = 0; i < 100; ++i) {
    [document appendString:@"R"];
  }

  [mock_client_ setAttributedString:[[NSAttributedString alloc]
      initWithString:document]];
  mock_client_.expectedRange = NSMakeRange(1100, 0);

  commands::Output testOutput;
  testOutput.set_zenz_preceding_text_request_length(4);
  testOutput.set_zenz_following_text_request_length(5);

  commands::Output sendOutput;
  sendOutput.set_consumed(true);
  commands::Context testContext;
  commands::Context sendContext;

  EXPECT_CALL(*mock_mozc_client_,
              TestSendKeyWithContext(
                  HasSpecialKey(commands::KeyEvent::TAB), _, NotNull()))
      .WillOnce(DoAll(SaveArg<1>(&testContext),
                      SetArgPointee<2>(testOutput), Return(true)));
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(
                  HasSpecialKey(commands::KeyEvent::TAB), _, NotNull()))
      .WillOnce(DoAll(SaveArg<1>(&sendContext),
                      SetArgPointee<2>(sendOutput), Return(true)));

  EXPECT_TRUE(SendKeyEvent(kVK_Tab, controller_, mock_client_));

  EXPECT_FALSE(testContext.has_preceding_text());
  EXPECT_FALSE(sendContext.has_preceding_text());

  EXPECT_EQ(sendContext.zenz_preceding_text(), "LLLL");
  EXPECT_EQ(sendContext.zenz_following_text(), "RRRRR");

  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 2);
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:1091:9"], 1);
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:1100:11"], 1);
}

TEST_F(MozcImkInputControllerTest,
       SecureEventInputSuppressesAllSurroundingContext) {
  controller_.mode = commands::HIRAGANA;
  controller_.useZenzContextAcquisitionForTest = true;
  controller_.secureEventInputStateForTest = 1;

  [mock_client_ setAttributedString:[[NSAttributedString alloc]
      initWithString:@"secret-neighboring-application-text"]];
  mock_client_.expectedRange = NSMakeRange(10, 0);

  commands::Output sendOutput;
  sendOutput.set_consumed(true);
  commands::Context sendContext;

  EXPECT_CALL(*mock_mozc_client_, TestSendKeyWithContext(_, _, _)).Times(0);
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(
                  HasSpecialKey(commands::KeyEvent::TAB), _, NotNull()))
      .WillOnce(DoAll(SaveArg<1>(&sendContext),
                      SetArgPointee<2>(sendOutput), Return(true)));

  EXPECT_TRUE(SendKeyEvent(kVK_Tab, controller_, mock_client_));

  ASSERT_TRUE(sendContext.has_input_field_type());
  EXPECT_EQ(sendContext.input_field_type(), commands::Context::PASSWORD);
  EXPECT_FALSE(sendContext.has_preceding_text());
  EXPECT_FALSE(sendContext.has_following_text());
  EXPECT_FALSE(sendContext.has_zenz_preceding_text());
  EXPECT_FALSE(sendContext.has_zenz_following_text());

  EXPECT_EQ([mock_client_ getCounter:"selectedRange"], 0);
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 0);
}

TEST_F(MozcImkInputControllerTest,
       NonSecureOverridePreservesZenzContextPreflight) {
  controller_.mode = commands::HIRAGANA;
  controller_.useZenzContextAcquisitionForTest = true;
  controller_.secureEventInputStateForTest = 0;

  [mock_client_ setAttributedString:[[NSAttributedString alloc]
      initWithString:@"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"]];
  mock_client_.expectedRange = NSMakeRange(20, 0);

  commands::Output testOutput;
  testOutput.set_zenz_following_text_request_length(3);
  commands::Output sendOutput;
  sendOutput.set_consumed(true);
  commands::Context sendContext;

  EXPECT_CALL(*mock_mozc_client_,
              TestSendKeyWithContext(
                  HasSpecialKey(commands::KeyEvent::TAB), _, NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(testOutput), Return(true)));
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(
                  HasSpecialKey(commands::KeyEvent::TAB), _, NotNull()))
      .WillOnce(DoAll(SaveArg<1>(&sendContext),
                      SetArgPointee<2>(sendOutput), Return(true)));

  EXPECT_TRUE(SendKeyEvent(kVK_Tab, controller_, mock_client_));

  EXPECT_FALSE(sendContext.has_input_field_type());
  EXPECT_EQ(sendContext.preceding_text(), "0123456789ABCDEFGHIJ");
  EXPECT_EQ(sendContext.zenz_following_text(), "KLM");
}

TEST_F(MozcImkInputControllerTest,
       ZenzContextPreflightIsSkippedWhenFeatureGateIsDisabled) {
  controller_.mode = commands::HIRAGANA;
  controller_.useZenzContextAcquisitionForTest = false;
  [mock_client_ setAttributedString:[[NSAttributedString alloc]
      initWithString:@"abcdefghij"]];
  mock_client_.expectedRange = NSMakeRange(5, 0);

  commands::Output sendOutput;
  sendOutput.set_consumed(true);
  commands::Context sendContext;

  EXPECT_CALL(*mock_mozc_client_, TestSendKeyWithContext(_, _, _)).Times(0);
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(
                  HasSpecialKey(commands::KeyEvent::TAB), _, NotNull()))
      .WillOnce(DoAll(SaveArg<1>(&sendContext),
                      SetArgPointee<2>(sendOutput), Return(true)));

  EXPECT_TRUE(SendKeyEvent(kVK_Tab, controller_, mock_client_));
  EXPECT_EQ(sendContext.preceding_text(), "abcde");
  EXPECT_FALSE(sendContext.has_zenz_preceding_text());
  EXPECT_FALSE(sendContext.has_zenz_following_text());
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 1);
}

TEST_F(MozcImkInputControllerTest,
       ZenzContextPrecedingReadDropsLeadingLowSurrogate) {
  const unichar characters[] = {'A', 0xD83D, 0xDE00, 'B', 'C'};
  NSString *nativeText = [NSString stringWithCharacters:characters length:5];
  [mock_client_ setAttributedString:[[NSAttributedString alloc]
      initWithString:nativeText]];
  mock_client_.expectedRange = NSMakeRange(5, 0);

  commands::Context context;
  EXPECT_TRUE([controller_ fillZenzSurroundingContext:&context
                                               client:(id)mock_client_
                                      precedingLength:1
                                      followingLength:0]);

  ASSERT_TRUE(context.has_zenz_preceding_text());
  EXPECT_EQ(context.zenz_preceding_text(), "C");
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:2:3"], 1);
}

TEST_F(MozcImkInputControllerTest,
       ZenzContextFollowingReadDropsTrailingHighSurrogate) {
  const unichar characters[] = {'A', 'B', 0xD83D, 0xDE00, 'C'};
  NSString *nativeText = [NSString stringWithCharacters:characters length:5];
  [mock_client_ setAttributedString:[[NSAttributedString alloc]
      initWithString:nativeText]];
  mock_client_.expectedRange = NSMakeRange(0, 0);

  commands::Context context;
  EXPECT_TRUE([controller_ fillZenzSurroundingContext:&context
                                               client:(id)mock_client_
                                      precedingLength:0
                                      followingLength:1]);

  ASSERT_TRUE(context.has_zenz_following_text());
  EXPECT_EQ(context.zenz_following_text(), "A");
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:0:3"], 1);
}

TEST_F(MozcImkInputControllerTest,
       ZenzContextBoundarySetsExplicitEmptyWithoutNativeRead) {
  [mock_client_ setAttributedString:[[NSAttributedString alloc]
      initWithString:@"abcde"]];
  mock_client_.expectedRange = NSMakeRange(0, 0);

  commands::Context context;
  EXPECT_TRUE([controller_ fillZenzSurroundingContext:&context
                                               client:(id)mock_client_
                                      precedingLength:4
                                      followingLength:0]);
  EXPECT_TRUE(context.has_zenz_preceding_text());
  EXPECT_TRUE(context.zenz_preceding_text().empty());
  EXPECT_FALSE(context.has_zenz_following_text());
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 0);
}

TEST_F(MozcImkInputControllerTest, fillSurroundingContext) {
  [mock_client_ setAttributedString:[[NSAttributedString alloc] initWithString:@"abcde"]];
  mock_client_.expectedRange = NSMakeRange(2, 1);
  commands::Context context;
  [controller_ fillSurroundingContext:&context client:(id)mock_client_];
  EXPECT_EQ(context.preceding_text(), "ab");
  EXPECT_EQ([mock_client_ getCounter:"selectedRange"], 1);
  EXPECT_EQ([mock_client_ getCounter:"markedRange"], 0);

  [mock_client_ setAttributedString:[[NSAttributedString alloc]
                                        initWithString:@"012345678901234567890abcde"]];

  mock_client_.expectedRange = NSMakeRange(1, 0);
  [controller_ fillSurroundingContext:&context client:(id)mock_client_];
  EXPECT_EQ(context.preceding_text(), "0");
  EXPECT_EQ([mock_client_ getCounter:"selectedRange"], 2);
  EXPECT_EQ([mock_client_ getCounter:"markedRange"], 0);

  mock_client_.expectedRange = NSMakeRange(22, 1);
  [controller_ fillSurroundingContext:&context client:(id)mock_client_];
  EXPECT_EQ(context.preceding_text(), "2345678901234567890a");
  EXPECT_EQ([mock_client_ getCounter:"selectedRange"], 3);
  EXPECT_EQ([mock_client_ getCounter:"markedRange"], 0);

  [mock_client_ setAttributedString:[[NSAttributedString alloc] initWithString:@"012abc345"]];
  commands::Preedit preedit;
  commands::Preedit::Segment *new_segment = preedit.add_segment();
  new_segment->set_annotation(commands::Preedit::Segment::HIGHLIGHT);
  new_segment->set_value("abc");
  new_segment->set_value_length(3);
  [controller_ updateComposedString:&preedit];
  mock_client_.expectedRange = NSMakeRange(3, 3);
  [controller_ fillSurroundingContext:&context client:(id)mock_client_];
  EXPECT_EQ(context.preceding_text(), "012");
  EXPECT_EQ([mock_client_ getCounter:"selectedRange"], 4);
  EXPECT_EQ([mock_client_ getCounter:"markedRange"], 0);
}

// English mode.

BOOL SendLetter(NSString *characters, MozcImkInputController *controller, MockClient *client,
                NSEventModifierFlags flags = 0) {
  NSEvent *event = [NSEvent keyEventWithType:NSEventTypeKeyDown
                                    location:NSZeroPoint
                               modifierFlags:flags
                                   timestamp:0
                                windowNumber:0
                                     context:nil
                                  characters:characters
                 charactersIgnoringModifiers:characters
                                   isARepeat:NO
                                     keyCode:kVK_ANSI_A];
  return [controller handleEvent:event client:client];
}

commands::Output EnglishOutput(absl::string_view typed) {
  commands::Output output;
  output.set_consumed(true);
  output.set_mode(commands::ENGLISH);
  if (!typed.empty()) {
    commands::Preedit::Segment *segment = output.mutable_preedit()->add_segment();
    segment->set_annotation(commands::Preedit::Segment::UNDERLINE);
    segment->set_key(typed);
    segment->set_value(typed);
    segment->set_value_length(typed.size());
    output.mutable_preedit()->set_cursor(typed.size());
  }
  return output;
}

TEST_F(MozcImkInputControllerTest, EnglishSettingAndAppList) {
  struct TestCase {
    bool suggestions;
    const char *apps;
    bool expected;
  };
  const TestCase cases[] = {
      {true, "", true},
      {false, "", false},
      {true, "com.example.Other\n com.google.exampleBundle \n", false},
      {true, "com.google.exampleBundle2\ncom.google", true},
  };
  for (const TestCase &test : cases) {
    SCOPED_TRACE(test.apps);
    config::Config config;
    config.set_english_suggestions(test.suggestions);
    config.set_english_direct_input_apps(test.apps);
    EXPECT_CALL(*mock_mozc_client_, GetConfig(NotNull()))
        .WillOnce(DoAll(SetArgPointee<0>(config), Return(true)));
    [controller_ handleConfig];
    EXPECT_EQ(controller_.useEnglishModeForTest, test.expected);
  }
}

// With the setting off, no key may reach the converter in "A".
TEST_F(MozcImkInputControllerTest, EnglishSuggestionsOffSendsNothing) {
  config::Config config;
  config.set_english_suggestions(false);
  EXPECT_CALL(*mock_mozc_client_, GetConfig(NotNull()))
      .WillRepeatedly(DoAll(SetArgPointee<0>(config), Return(true)));
  EXPECT_CALL(*mock_mozc_client_, IsDirectModeCommand(_)).WillRepeatedly(Return(false));
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);

  [controller_ selectInputModeWithValue:@"com.apple.inputmethod.Roman" client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::DIRECT);
  EXPECT_FALSE(SendLetter(@"a", controller_, mock_client_));
  // Nor the keys that ask for next words: nothing is read for the model. The
  // app list gives the same direct input (EnglishSettingAndAppList).
  EXPECT_CALL(*mock_mozc_client_, TestSendKeyWithContext(_, _, _)).Times(0);
  EXPECT_FALSE(SendKeyEvent(kVK_Space, controller_, mock_client_));
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 0);
}

TEST_F(MozcImkInputControllerTest, SelectingRomanStartsEnglishMode) {
  EXPECT_CALL(*mock_mozc_client_, GetConfig(NotNull()))
      .WillRepeatedly(DoAll(SetArgPointee<0>(config::Config()), Return(true)));
  commands::SessionCommand command;
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, NotNull()))
      .WillOnce(DoAll(SaveArg<0>(&command), SetArgPointee<2>(EnglishOutput("")), Return(true)));

  [controller_ selectInputModeWithValue:@"com.apple.inputmethod.Roman" client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::ENGLISH);
  EXPECT_THAT(command, Type(commands::SessionCommand::SWITCH_COMPOSITION_MODE));
  EXPECT_THAT(command, CompositionMode(commands::ENGLISH));
}

TEST_F(MozcImkInputControllerTest, EisuKeyStartsEnglishMode) {
  controller_.useEnglishModeForTest = true;
  controller_.mode = commands::HIRAGANA;
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(CompositionMode(commands::ENGLISH), _,
                                                         NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(EnglishOutput("")), Return(true)));
  EXPECT_TRUE(SendKeyEvent(kVK_JIS_Eisu, controller_, mock_client_));
  EXPECT_EQ(controller_.mode, commands::ENGLISH);
  EXPECT_EQ(mock_client_.selectedMode, "com.apple.inputmethod.Roman");
}

// As today: inside a composition the key only switches the letters.
TEST_F(MozcImkInputControllerTest, EisuKeyInsideJapaneseComposition) {
  controller_.useEnglishModeForTest = true;
  controller_.mode = commands::HIRAGANA;
  [controller_ updateComposedString:&EnglishOutput("abc").preedit()];
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(CompositionMode(commands::HALF_ASCII), _,
                                                         NotNull()))
      .WillOnce(Return(true));
  EXPECT_TRUE(SendKeyEvent(kVK_JIS_Eisu, controller_, mock_client_));
  EXPECT_EQ(controller_.mode, commands::HALF_ASCII);
}

TEST_F(MozcImkInputControllerTest, EnglishLetterSendsOnlyOneBit) {
  controller_.useEnglishModeForTest = true;
  controller_.mode = commands::ENGLISH;
  [mock_client_ setAttributedString:[[NSAttributedString alloc] initWithString:@"ab cdは"]];
  commands::KeyEvent key;
  commands::Context context;
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, NotNull()))
      .WillRepeatedly(DoAll(SaveArg<0>(&key), SaveArg<1>(&context),
                            SetArgPointee<2>(EnglishOutput("")), Return(true)));
  struct TestCase {
    NSUInteger cursor;
    bool behind_letter;
  };
  for (const TestCase &test : {TestCase{0, false}, {2, true}, {3, false}, {5, true}, {6, false}}) {
    SCOPED_TRACE(test.cursor);
    mock_client_.expectedRange = NSMakeRange(test.cursor, 0);
    EXPECT_TRUE(SendLetter(@"a", controller_, mock_client_));
    EXPECT_EQ(key.mode(), commands::ENGLISH);
    EXPECT_EQ(key.key_code(), 'a');
    EXPECT_FALSE(key.has_key_string());
    commands::Context expected;
    expected.set_cursor_behind_letter(test.behind_letter);
    EXPECT_EQ(context.SerializeAsString(), expected.SerializeAsString());
  }
  // One character each, except at the start of the text.
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 4);

  // Inside a word the text is not read at all.
  [controller_ updateComposedString:&EnglishOutput("a").preedit()];
  EXPECT_TRUE(SendLetter(@"b", controller_, mock_client_));
  EXPECT_EQ(context.ByteSizeLong(), 0);
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 4);
}

TEST_F(MozcImkInputControllerTest, EnglishCapsLockLetter) {
  controller_.mode = commands::ENGLISH;
  commands::KeyEvent key;
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, NotNull()))
      .WillRepeatedly(
          DoAll(SaveArg<0>(&key), SetArgPointee<2>(EnglishOutput("A")), Return(true)));
  EXPECT_TRUE(SendLetter(@"A", controller_, mock_client_, NSEventModifierFlagCapsLock));
  EXPECT_EQ(key.key_code(), 'A');
  EXPECT_TRUE(SendLetter(@"A", controller_, mock_client_, NSEventModifierFlagShift));
  EXPECT_EQ(key.key_code(), 'A');
}

TEST_F(MozcImkInputControllerTest, EnglishCommitAndPassKey) {
  controller_.mode = commands::ENGLISH;
  [controller_ updateComposedString:&EnglishOutput("abc").preedit()];
  commands::Output output = EnglishOutput("");
  output.set_pass_key_to_application(true);
  output.mutable_result()->set_type(commands::Result::STRING);
  output.mutable_result()->set_value("abc");
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(HasSpecialKey(commands::KeyEvent::ENTER), _,
                                                     NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(output), Return(true)));
  EXPECT_FALSE(SendKeyEvent(kVK_Return, controller_, mock_client_));
  EXPECT_TRUE([@"abc" isEqualToString:mock_client_.insertedText]);
  EXPECT_EQ([[controller_ composedString:nil] length], 0);
}

// Secure input: the word is committed and the key goes past the converter.
TEST_F(MozcImkInputControllerTest, EnglishSecureInputSendsNoKey) {
  controller_.mode = commands::ENGLISH;
  controller_.secureEventInputStateForTest = 1;
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);
  EXPECT_FALSE(SendLetter(@"a", controller_, mock_client_));
  EXPECT_EQ([mock_client_ getCounter:"selectedRange"], 0);
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 0);
  Mock::VerifyAndClearExpectations(mock_mozc_client_);

  [controller_ updateComposedString:&EnglishOutput("abc").preedit()];
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::REVERT), _, NotNull()))
      .WillOnce(Return(true));
  EXPECT_FALSE(SendLetter(@"d", controller_, mock_client_));
  EXPECT_TRUE([@"abc" isEqualToString:mock_client_.insertedText]);
}

TEST_F(MozcImkInputControllerTest, EnglishYenKey) {
  config::Config config;
  config.set_yen_sign_character(config::Config::BACKSLASH);
  EXPECT_CALL(*mock_mozc_client_, GetConfig(NotNull()))
      .WillRepeatedly(DoAll(SetArgPointee<0>(config), Return(true)));
  [controller_ handleConfig];
  controller_.mode = commands::ENGLISH;
  commands::Output output;
  output.set_consumed(false);
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(output), Return(true)));
  EXPECT_TRUE(SendKeyEvent(kVK_JIS_Yen, controller_, mock_client_));
  EXPECT_TRUE([@"\\" isEqualToString:mock_client_.insertedText]);
}

// The list has no focus at first, and live conversion hides such lists in
// Japanese mode only.
TEST_F(MozcImkInputControllerTest, EnglishListIsShownWithLiveConversionOn) {
  controller_.useLiveConversionForTest = true;
  commands::Output output = EnglishOutput("th");
  commands::CandidateWindow *window = output.mutable_candidate_window();
  window->set_category(commands::SUGGESTION);
  window->set_size(1);
  window->set_position(0);
  window->add_candidate()->set_value("the");
  mock_client_.expectedCursor = NSMakeRect(50, 50, 1, 10);
  mock_client_.expectedAttributes =
      @{@"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(50, 718)]};
  [controller_ updateCandidates:&output];
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
  EXPECT_TRUE(controller_.rendererCommand.visible());

  // Without a list there is nothing to show, also no conversion status.
  output.clear_candidate_window();
  [controller_ updateCandidates:&output];
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
  EXPECT_FALSE(controller_.rendererCommand.visible());
}

// One ↓ is one key for the converter: no test call first, no second key, and
// the highlight it returns reaches the window as it is.
TEST_F(MozcImkInputControllerTest, EnglishDownIsSentOnce) {
  controller_.mode = commands::ENGLISH;
  [controller_ updateComposedString:&EnglishOutput("th").preedit()];
  mock_client_.expectedCursor = NSMakeRect(50, 50, 1, 10);
  mock_client_.expectedAttributes =
      @{@"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(50, 718)]};
  EXPECT_CALL(*mock_mozc_client_, TestSendKeyWithContext(_, _, _)).Times(0);
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);
  for (const uint32_t focused : {0, 1}) {
    SCOPED_TRACE(focused);
    commands::Output output = EnglishOutput("th");
    commands::CandidateWindow *window = output.mutable_candidate_window();
    window->set_category(commands::PREDICTION);
    window->set_size(3);
    window->set_position(0);
    for (const char *value : {"th", "the", "there"}) {
      window->add_candidate()->set_value(value);
    }
    window->set_focused_index(focused);
    EXPECT_CALL(*mock_mozc_client_,
                SendKeyWithContext(HasSpecialKey(commands::KeyEvent::DOWN), _, NotNull()))
        .WillOnce(DoAll(SetArgPointee<2>(output), Return(true)));
    EXPECT_TRUE(SendKeyEvent(kVK_DownArrow, controller_, mock_client_));
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
    EXPECT_TRUE(controller_.rendererCommand.visible());
    EXPECT_EQ(controller_.rendererCommand.output().candidate_window().focused_index(), focused);
    testing::Mock::VerifyAndClearExpectations(mock_mozc_client_);
    EXPECT_CALL(*mock_mozc_client_, TestSendKeyWithContext(_, _, _)).Times(0);
    EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);
  }
}

// Next-word suggestions: Space reads the text before the typed word, as much
// as the converter asks for, and nothing else.
TEST_F(MozcImkInputControllerTest, EnglishSpaceReadsTheTextBeforeTheWord) {
  controller_.mode = commands::ENGLISH;
  [mock_client_ setAttributedString:[[NSAttributedString alloc]
                                        initWithString:@"Thank you very after"]];
  // The word "very" is the marked text.
  mock_client_.expectedRange = NSMakeRange(10, 4);
  [controller_ updateComposedString:&EnglishOutput("very").preedit()];

  commands::Output testOutput;
  testOutput.set_zenz_preceding_text_request_length(6);
  commands::Context testContext;
  commands::Context sendContext;
  {
    InSequence sequence;
    EXPECT_CALL(*mock_mozc_client_, TestSendKeyWithContext(
                                        HasSpecialKey(commands::KeyEvent::SPACE), _, NotNull()))
        .WillOnce(DoAll(SaveArg<1>(&testContext), SetArgPointee<2>(testOutput), Return(true)));
    EXPECT_CALL(*mock_mozc_client_,
                SendKeyWithContext(HasSpecialKey(commands::KeyEvent::SPACE), _, NotNull()))
        .WillOnce(DoAll(SaveArg<1>(&sendContext), SetArgPointee<2>(EnglishOutput("")),
                        Return(true)));
  }
  EXPECT_TRUE(SendKeyEvent(kVK_Space, controller_, mock_client_));
  EXPECT_EQ(testContext.ByteSizeLong(), 0);
  commands::Context expected;
  // The six characters before the word; "very" is not among them.
  expected.set_zenz_preceding_text("k you ");
  EXPECT_EQ(sendContext.SerializeAsString(), expected.SerializeAsString());
  EXPECT_EQ([mock_client_ getCounter:"markedRange"], 1);
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 1);
}

TEST_F(MozcImkInputControllerTest, EnglishPunctuationWithNothingTypedReadsBeforeTheCursor) {
  controller_.mode = commands::ENGLISH;
  [mock_client_ setAttributedString:[[NSAttributedString alloc] initWithString:@"Hello there"]];
  mock_client_.expectedRange = NSMakeRange(5, 0);
  commands::Output testOutput;
  testOutput.set_zenz_preceding_text_request_length(128);
  commands::Context sendContext;
  EXPECT_CALL(*mock_mozc_client_, TestSendKeyWithContext(_, _, NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(testOutput), Return(true)));
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, NotNull()))
      .WillOnce(DoAll(SaveArg<1>(&sendContext), SetArgPointee<2>(EnglishOutput("")),
                      Return(true)));
  NSEvent *comma = [NSEvent keyEventWithType:NSEventTypeKeyDown
                                    location:NSZeroPoint
                               modifierFlags:0
                                   timestamp:0
                                windowNumber:0
                                     context:nil
                                  characters:@","
                 charactersIgnoringModifiers:@","
                                   isARepeat:NO
                                     keyCode:kVK_ANSI_Comma];
  [controller_ handleEvent:comma client:mock_client_];
  EXPECT_EQ(sendContext.zenz_preceding_text(), "Hello");
  EXPECT_FALSE(sendContext.has_zenz_following_text());
  EXPECT_EQ([mock_client_ getCounter:"markedRange"], 0);
}

// The converter decides: with a zero length (password field, incognito,
// private input, setting off) nothing is read.
TEST_F(MozcImkInputControllerTest, EnglishSpaceReadsNothingWithoutARequest) {
  controller_.mode = commands::ENGLISH;
  [mock_client_ setAttributedString:[[NSAttributedString alloc] initWithString:@"Thank you"]];
  mock_client_.expectedRange = NSMakeRange(9, 0);
  commands::Context sendContext;
  EXPECT_CALL(*mock_mozc_client_, TestSendKeyWithContext(_, _, NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(EnglishOutput("")), Return(true)));
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, NotNull()))
      .WillOnce(DoAll(SaveArg<1>(&sendContext), SetArgPointee<2>(EnglishOutput("")),
                      Return(true)));
  SendKeyEvent(kVK_Space, controller_, mock_client_);
  EXPECT_EQ(sendContext.ByteSizeLong(), 0);
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 0);
}

// Letters and Secure Event Input: no request, no reading.
TEST_F(MozcImkInputControllerTest, EnglishOnlySpaceAndPunctuationAsk) {
  controller_.mode = commands::ENGLISH;
  [mock_client_ setAttributedString:[[NSAttributedString alloc] initWithString:@"Thank you "]];
  mock_client_.expectedRange = NSMakeRange(10, 0);
  EXPECT_CALL(*mock_mozc_client_, TestSendKeyWithContext(_, _, _)).Times(0);
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, NotNull()))
      .WillRepeatedly(DoAll(SetArgPointee<2>(EnglishOutput("")), Return(true)));
  SendLetter(@"a", controller_, mock_client_);
  // Only the one character of the letter check.
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 1);
  Mock::VerifyAndClearExpectations(mock_mozc_client_);

  controller_.secureEventInputStateForTest = 1;
  EXPECT_CALL(*mock_mozc_client_, TestSendKeyWithContext(_, _, _)).Times(0);
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  EXPECT_FALSE(SendKeyEvent(kVK_Space, controller_, mock_client_));
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 1);
}

// The poll callback is sent back as a command; its list is drawn.
TEST_F(MozcImkInputControllerTest, EnglishNextWordPollShowsTheList) {
  controller_.mode = commands::ENGLISH;
  commands::Output poll = EnglishOutput("");
  poll.mutable_callback()->mutable_session_command()->set_type(
      commands::SessionCommand::APPLY_ENGLISH_NEXT_WORD);
  poll.mutable_callback()->mutable_session_command()->set_live_conversion_generation(3);
  poll.mutable_callback()->set_delay_millisec(1);
  commands::Output list = EnglishOutput("");
  commands::CandidateWindow *window = list.mutable_candidate_window();
  window->set_category(commands::SUGGESTION);
  window->set_size(1);
  window->set_position(0);
  commands::CandidateWindow::Candidate *candidate = window->add_candidate();
  candidate->set_index(0);
  candidate->set_value("much");
  candidate->set_ai_chosen(true);
  commands::SessionCommand sent;
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::APPLY_ENGLISH_NEXT_WORD), _,
                                     NotNull()))
      .WillOnce(DoAll(SaveArg<0>(&sent), SetArgPointee<2>(list), Return(true)));
  mock_client_.expectedCursor = NSMakeRect(50, 50, 1, 10);
  mock_client_.expectedAttributes =
      @{@"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(50, 718)]};
  [controller_ processOutput:&poll client:mock_client_];
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
  EXPECT_EQ(sent.live_conversion_generation(), 3);
  EXPECT_TRUE(controller_.rendererCommand.visible());
  EXPECT_EQ([mock_client_ getCounter:"setMarkedText:selectionRange:replacementRange:"], 0);
}

// Puts the controller in English mode with next words on screen (with their
// 5 s close timer), or with only a pending poll.
enum class NextWordState { kList, kPoll };

void SetUpNextWords(MozcImkInputController *controller, MockClient *client,
                    NextWordState state) {
  controller.mode = commands::ENGLISH;
  commands::Output output = EnglishOutput("");
  commands::SessionCommand *callback = output.mutable_callback()->mutable_session_command();
  callback->set_type(commands::SessionCommand::APPLY_ENGLISH_NEXT_WORD);
  callback->set_live_conversion_generation(7);
  // Long enough never to fire during the test.
  output.mutable_callback()->set_delay_millisec(state == NextWordState::kList ? 5000 : 60000);
  if (state == NextWordState::kList) {
    commands::CandidateWindow *window = output.mutable_candidate_window();
    window->set_category(commands::SUGGESTION);
    window->set_size(1);
    window->set_position(0);
    commands::CandidateWindow::Candidate *candidate = window->add_candidate();
    candidate->set_index(0);
    candidate->set_value("much");
    candidate->set_ai_chosen(true);
  }
  client.expectedCursor = NSMakeRect(50, 50, 1, 10);
  client.expectedAttributes = @{@"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(50, 718)]};
  [controller processOutput:&output client:client];
  // The window is drawn on the next turn of the run loop.
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
}

class EnglishNextWordCleanupTest : public MozcImkInputControllerTest,
                                   public testing::WithParamInterface<NextWordState> {
 protected:
  void SetUpNextWordsForTest() {
    SetUpNextWords(controller_, mock_client_, GetParam());
    ASSERT_TRUE(controller_.hasDelayedSessionCommandForTest);
    ASSERT_EQ(controller_.rendererCommand.visible(), GetParam() == NextWordState::kList);
  }
  void ExpectGone() {
    EXPECT_FALSE(controller_.hasDelayedSessionCommandForTest);
    EXPECT_FALSE(controller_.rendererCommand.visible());
    if (mock_renderer_->counter_ExecCommand() > 0) {
      EXPECT_FALSE(mock_renderer_->CalledCommand().visible());
    }
  }
};

INSTANTIATE_TEST_SUITE_P(ListAndPoll, EnglishNextWordCleanupTest,
                         testing::Values(NextWordState::kList, NextWordState::kPoll));

TEST_P(EnglishNextWordCleanupTest, SwitchToDirect) {
  SetUpNextWordsForTest();
  commands::Output off;
  off.set_consumed(true);
  off.set_mode(commands::DIRECT);
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(HasSpecialKey(commands::KeyEvent::OFF), _, NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(off), Return(true)));
  [controller_ switchMode:commands::DIRECT client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::DIRECT);
  ExpectGone();
}

TEST_P(EnglishNextWordCleanupTest, SwitchToHiragana) {
  SetUpNextWordsForTest();
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, NotNull()))
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, NotNull()))
      .WillRepeatedly(Return(true));
  [controller_ switchMode:commands::HIRAGANA client:mock_client_];
  ExpectGone();
}

TEST_P(EnglishNextWordCleanupTest, DeactivateThenActivate) {
  SetUpNextWordsForTest();
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::REVERT), _, NotNull()))
      .WillOnce(Return(true));
  [controller_ deactivateServer:mock_client_];
  ExpectGone();
  Mock::VerifyAndClearExpectations(mock_mozc_client_);

  // Coming back to the app shows nothing old.
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);
  [controller_ activateServer:mock_client_];
  ExpectGone();
}

TEST_P(EnglishNextWordCleanupTest, ActivateNeverShowsAnOldList) {
  SetUpNextWordsForTest();
  // Activated again without a deactivation first.
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::REVERT), _, NotNull()))
      .WillOnce(Return(true));
  [controller_ activateServer:mock_client_];
  ExpectGone();
}

TEST_P(EnglishNextWordCleanupTest, SecureEventInput) {
  SetUpNextWordsForTest();
  controller_.secureEventInputStateForTest = 1;
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  EXPECT_CALL(*mock_mozc_client_, TestSendKeyWithContext(_, _, _)).Times(0);
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::REVERT), _, NotNull()))
      .WillOnce(Return(true));
  EXPECT_FALSE(SendLetter(@"a", controller_, mock_client_));
  ExpectGone();
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 0);
  Mock::VerifyAndClearExpectations(mock_mozc_client_);

  // Later keys under Secure Event Input send nothing at all.
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);
  EXPECT_FALSE(SendLetter(@"b", controller_, mock_client_));
}

TEST_P(EnglishNextWordCleanupTest, CommitComposition) {
  SetUpNextWordsForTest();
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::REVERT), _, NotNull()))
      .WillOnce(Return(true));
  [controller_ commitComposition:mock_client_];
  ExpectGone();
  EXPECT_EQ([mock_client_ getCounter:"insertText:replacementRange:"], 0);
}

// "=" behind an arithmetic expression: the key goes to the application and
// the calculator's list stays, like a next-word list (no preedit, 5 s close).
TEST_F(MozcImkInputControllerTest, EnglishCalculationListPassesTheKey) {
  controller_.mode = commands::ENGLISH;
  commands::Output output = EnglishOutput("");
  output.set_pass_key_to_application(true);
  commands::CandidateWindow *window = output.mutable_candidate_window();
  window->set_category(commands::SUGGESTION);
  window->set_size(1);
  window->set_position(0);
  window->add_candidate()->set_value("36");
  commands::SessionCommand *callback = output.mutable_callback()->mutable_session_command();
  callback->set_type(commands::SessionCommand::APPLY_ENGLISH_NEXT_WORD);
  callback->set_live_conversion_generation(0);
  output.mutable_callback()->set_delay_millisec(5000);
  commands::KeyEvent key;
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, NotNull()))
      .WillOnce(DoAll(SaveArg<0>(&key), SetArgPointee<2>(output), Return(true)));
  // "=" is not a next-word key: nothing is read from the app.
  EXPECT_CALL(*mock_mozc_client_, TestSendKeyWithContext(_, _, _)).Times(0);
  mock_client_.expectedCursor = NSMakeRect(50, 50, 1, 10);
  mock_client_.expectedAttributes =
      @{@"IMKBaseline" : [NSValue valueWithPoint:NSMakePoint(50, 718)]};
  NSEvent *event = [NSEvent keyEventWithType:NSEventTypeKeyDown
                                    location:NSZeroPoint
                               modifierFlags:0
                                   timestamp:0
                                windowNumber:0
                                     context:nil
                                  characters:@"="
                 charactersIgnoringModifiers:@"="
                                   isARepeat:NO
                                     keyCode:kVK_ANSI_Equal];
  EXPECT_FALSE([controller_ handleEvent:event client:mock_client_]);
  EXPECT_EQ(key.key_code(), '=');
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
  EXPECT_TRUE(controller_.rendererCommand.visible());
  EXPECT_TRUE(controller_.hasDelayedSessionCommandForTest);
  EXPECT_EQ([mock_client_ getCounter:"insertText:replacementRange:"], 0);
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 0);
  EXPECT_EQ([[controller_ composedString:nil] length], 0);
  Mock::VerifyAndClearExpectations(mock_mozc_client_);

  // A click elsewhere closes it and tells the converter.
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::REVERT), _, NotNull()))
      .WillOnce(Return(true));
  [controller_ commitComposition:mock_client_];
  EXPECT_FALSE(controller_.hasDelayedSessionCommandForTest);
  EXPECT_FALSE(controller_.rendererCommand.visible());
}

// Oshiruko: the converter builds the calculator's expression from keys only.
// When the caret may have moved without a key (a click, another field or
// app), it must forget it, or "12*3", a click elsewhere, then "=" opens a
// stale list. RESET_CONTEXT does that; it is sent once, only after English
// keys went to the converter.
void SendEnglishDigit(MozcImkInputController *controller, MockClient *client) {
  NSEvent *event = [NSEvent keyEventWithType:NSEventTypeKeyDown
                                    location:NSZeroPoint
                               modifierFlags:0
                                   timestamp:0
                                windowNumber:0
                                     context:nil
                                  characters:@"3"
                 charactersIgnoringModifiers:@"3"
                                   isARepeat:NO
                                     keyCode:kVK_ANSI_3];
  [controller handleEvent:event client:client];
}

NSEvent *MouseDown(NSEventType type) {
  return [NSEvent mouseEventWithType:type
                            location:NSMakePoint(10, 10)
                       modifierFlags:0
                           timestamp:0
                        windowNumber:0
                             context:nil
                         eventNumber:0
                          clickCount:1
                            pressure:1.0];
}

class EnglishCaretMoveTest : public MozcImkInputControllerTest {
 protected:
  void TypeDigit() {
    controller_.mode = commands::ENGLISH;
    commands::Output passed = EnglishOutput("");
    passed.set_consumed(false);
    EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, NotNull()))
        .WillOnce(DoAll(SetArgPointee<2>(passed), Return(true)));
    SendEnglishDigit(controller_, mock_client_);
    Mock::VerifyAndClearExpectations(mock_mozc_client_);
  }
  void ExpectResetOnce() {
    EXPECT_CALL(*mock_mozc_client_,
                SendCommandWithContext(Type(commands::SessionCommand::RESET_CONTEXT), _,
                                       NotNull()))
        .WillOnce(Return(true));
  }
  void ExpectNothingSent() {
    EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);
  }
};

TEST_F(EnglishCaretMoveTest, RecognizesMouseDown) {
  const NSUInteger mask = [controller_ recognizedEvents:mock_client_];
  EXPECT_NE(mask & NSEventMaskLeftMouseDown, 0u);
  EXPECT_NE(mask & NSEventMaskRightMouseDown, 0u);
  EXPECT_NE(mask & NSEventMaskOtherMouseDown, 0u);
  EXPECT_NE(mask & NSEventMaskKeyDown, 0u);
  EXPECT_NE(mask & NSEventMaskFlagsChanged, 0u);
}

TEST_F(EnglishCaretMoveTest, ClickForgetsTheKeys) {
  for (const NSEventType type :
       {NSEventTypeLeftMouseDown, NSEventTypeRightMouseDown, NSEventTypeOtherMouseDown}) {
    SCOPED_TRACE(type);
    TypeDigit();
    ExpectResetOnce();
    // The click itself goes on to the application.
    EXPECT_FALSE([controller_ handleEvent:MouseDown(type) client:mock_client_]);
    Mock::VerifyAndClearExpectations(mock_mozc_client_);
    // A second click has nothing more to forget.
    ExpectNothingSent();
    EXPECT_FALSE([controller_ handleEvent:MouseDown(type) client:mock_client_]);
    Mock::VerifyAndClearExpectations(mock_mozc_client_);
  }
  EXPECT_EQ([mock_client_ getCounter:"insertText:replacementRange:"], 0);
  EXPECT_EQ([mock_client_ getCounter:"attributedSubstringFromRange:"], 0);
}

TEST_F(EnglishCaretMoveTest, CommitCompositionForgetsTheKeys) {
  TypeDigit();
  ExpectResetOnce();
  [controller_ commitComposition:mock_client_];
  Mock::VerifyAndClearExpectations(mock_mozc_client_);
  ExpectNothingSent();
  [controller_ commitComposition:mock_client_];
  EXPECT_EQ([mock_client_ getCounter:"insertText:replacementRange:"], 0);
}

TEST_F(EnglishCaretMoveTest, DeactivateForgetsTheKeys) {
  TypeDigit();
  ExpectResetOnce();
  [controller_ deactivateServer:mock_client_];
  Mock::VerifyAndClearExpectations(mock_mozc_client_);
  ExpectNothingSent();
  [controller_ activateServer:mock_client_];
}

TEST_F(EnglishCaretMoveTest, ActivateForgetsTheKeys) {
  TypeDigit();
  ExpectResetOnce();
  [controller_ activateServer:mock_client_];
}

TEST_F(EnglishCaretMoveTest, NothingToForgetSendsNothing) {
  controller_.mode = commands::ENGLISH;
  ExpectNothingSent();
  EXPECT_FALSE([controller_ handleEvent:MouseDown(NSEventTypeLeftMouseDown)
                                 client:mock_client_]);
  [controller_ commitComposition:mock_client_];
  [controller_ deactivateServer:mock_client_];
  [controller_ activateServer:mock_client_];
}

TEST_F(EnglishCaretMoveTest, JapaneseModeClickChangesNothing) {
  controller_.mode = commands::HIRAGANA;
  ExpectNothingSent();
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  EXPECT_FALSE([controller_ handleEvent:MouseDown(NSEventTypeLeftMouseDown)
                                 client:mock_client_]);
}

// With a word typed, a click keeps it: nothing is sent and nothing is
// committed (IMK commits it with commitComposition when the caret moves).
TEST_F(EnglishCaretMoveTest, ClickWithAWordTypedKeepsIt) {
  TypeDigit();
  [controller_ updateComposedString:&EnglishOutput("hel").preedit()];
  ExpectNothingSent();
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  for (const NSEventType type :
       {NSEventTypeLeftMouseDown, NSEventTypeRightMouseDown, NSEventTypeOtherMouseDown}) {
    SCOPED_TRACE(type);
    EXPECT_FALSE([controller_ handleEvent:MouseDown(type) client:mock_client_]);
  }
  EXPECT_TRUE([@"hel" isEqualToString:[[controller_ composedString:nil] string]]);
  EXPECT_EQ([mock_client_ getCounter:"insertText:replacementRange:"], 0);
}

// Leaving the app with a word typed sends no RESET_CONTEXT, which would drop
// the word in the converter.
TEST_F(EnglishCaretMoveTest, DeactivateWithAWordTypedSendsNoReset) {
  TypeDigit();
  [controller_ updateComposedString:&EnglishOutput("hel").preedit()];
  ExpectNothingSent();
  [controller_ deactivateServer:mock_client_];
  EXPECT_TRUE([@"hel" isEqualToString:[[controller_ composedString:nil] string]]);
  EXPECT_EQ([mock_client_ getCounter:"insertText:replacementRange:"], 0);
}

// Japanese mode sends nothing on a click, with or without a composition,
// even after English keys went to the converter.
TEST_F(EnglishCaretMoveTest, JapaneseModeClickSendsNothing) {
  TypeDigit();
  controller_.mode = commands::HIRAGANA;
  ExpectNothingSent();
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  EXPECT_FALSE([controller_ handleEvent:MouseDown(NSEventTypeLeftMouseDown)
                                 client:mock_client_]);
  Mock::VerifyAndClearExpectations(mock_mozc_client_);

  TypeDigit();
  controller_.mode = commands::HIRAGANA;
  [controller_ updateComposedString:&EnglishOutput("abc").preedit()];
  ExpectNothingSent();
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  EXPECT_FALSE([controller_ handleEvent:MouseDown(NSEventTypeLeftMouseDown)
                                 client:mock_client_]);
  EXPECT_TRUE([@"abc" isEqualToString:[[controller_ composedString:nil] string]]);
  EXPECT_EQ([mock_client_ getCounter:"insertText:replacementRange:"], 0);
}

// A converter that does not answer must not lose the typed word.
TEST_F(MozcImkInputControllerTest, EnglishWordIsKeptWhenTurningOffFails) {
  controller_.mode = commands::ENGLISH;
  [controller_ updateComposedString:&EnglishOutput("abc").preedit()];
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(HasSpecialKey(commands::KeyEvent::OFF), _, NotNull()))
      .WillOnce(Return(false));
  [controller_ switchMode:commands::DIRECT client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::DIRECT);
  EXPECT_EQ([mock_client_ getCounter:"insertText:replacementRange:"], 1);
  EXPECT_TRUE([@"abc" isEqualToString:mock_client_.insertedText]);
  EXPECT_EQ([[controller_ composedString:nil] length], 0);
}

// Japanese mode is unchanged: its preedit may show a candidate nobody chose.
TEST_F(MozcImkInputControllerTest, JapanesePreeditIsDroppedWhenTurningOffFails) {
  controller_.mode = commands::HIRAGANA;
  [controller_ updateComposedString:&EnglishOutput("abc").preedit()];
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(HasSpecialKey(commands::KeyEvent::OFF), _, NotNull()))
      .WillOnce(Return(false));
  [controller_ switchMode:commands::DIRECT client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::DIRECT);
  EXPECT_EQ([mock_client_ getCounter:"insertText:replacementRange:"], 0);
  EXPECT_EQ([[controller_ composedString:nil] length], 0);
}

TEST_F(MozcImkInputControllerTest, JapaneseTurnedOffByKeyStartsEnglishMode) {
  controller_.useEnglishModeForTest = true;
  controller_.mode = commands::HIRAGANA;
  commands::Output output;
  output.set_consumed(true);
  output.set_mode(commands::DIRECT);
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(CompositionMode(commands::ENGLISH), _,
                                                         NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(EnglishOutput("")), Return(true)));
  [controller_ processOutput:&output client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::ENGLISH);
}

// Pressing 英数 twice turns English suggestions on or off.

NSEvent *EisuEvent(NSTimeInterval timestamp, bool repeat = false, NSEventModifierFlags flags = 0) {
  return [NSEvent keyEventWithType:NSEventTypeKeyDown
                          location:NSZeroPoint
                     modifierFlags:flags
                         timestamp:timestamp
                      windowNumber:0
                           context:nil
                        characters:@" "
       charactersIgnoringModifiers:@" "
                         isARepeat:repeat
                           keyCode:kVK_JIS_Eisu];
}

// A stored profile with a few fields of its own; english_suggestions is
// absent (on by default).
config::Config StoredProfile() {
  config::Config config;
  config.set_use_emoji_conversion(false);
  config.set_english_direct_input_apps("com.example.Terminal");
  config.set_candidate_window_custom_corner_radius(12);
  return config;
}

class EnglishToggleTest : public MozcImkInputControllerTest {
 protected:
  void SetUp() override {
    MozcImkInputControllerTest::SetUp();
    controller_.uiLanguageForTest = @"en-US";
    stored_ = StoredProfile();
    EXPECT_CALL(*mock_mozc_client_, GetConfig(NotNull()))
        .WillRepeatedly([this](config::Config *config) {
          *config = stored_;
          return true;
        });
    EXPECT_CALL(*mock_mozc_client_, IsDirectModeCommand(_)).WillRepeatedly(Return(false));
    // The whole config is never written.
    EXPECT_CALL(*mock_mozc_client_, CompareAndSetConfig(_, _, _)).Times(0);
  }

  // Stores what the controller sends, as the converter would: the fields
  // sent are set and the rest is kept.
  void ExpectStore(int times) {
    if (times == 0) {
      EXPECT_CALL(*mock_mozc_client_, CompareAndUpdateStoredConfig(_, _, _)).Times(0);
      return;
    }
    EXPECT_CALL(*mock_mozc_client_, CompareAndUpdateStoredConfig(_, _, NotNull()))
        .Times(times)
        .WillRepeatedly([this](const config::Config &expected, const config::Config &fields,
                               config::Config *committed) {
          if (expected.SerializeAsString() != stored_.SerializeAsString()) {
            return commands::Output::CONFIG_UPDATE_CONFLICT;
          }
          sent_.push_back(fields);
          stored_.MergeFrom(fields);
          *committed = stored_;
          return commands::Output::CONFIG_UPDATE_SUCCESS;
        });
  }

  // "A" in English mode, nothing typed.
  void StartInEnglishMode() {
    [controller_ applyConfig:stored_];
    controller_.mode = commands::ENGLISH;
  }

  void ExpectTurnedOff() {
    commands::Output off;
    off.set_consumed(true);
    off.set_mode(commands::DIRECT);
    EXPECT_CALL(*mock_mozc_client_,
                SendKeyWithContext(HasSpecialKey(commands::KeyEvent::OFF), _, NotNull()))
        .WillOnce(DoAll(SetArgPointee<2>(off), Return(true)));
  }

  config::Config stored_;
  std::vector<config::Config> sent_;
};

TEST_F(EnglishToggleTest, EisuTwiceTurnsSuggestionsOff) {
  StartInEnglishMode();
  ExpectStore(1);
  // The first press does what it always did: "A" stays selected.
  EXPECT_TRUE([controller_ handleEvent:EisuEvent(100.0) client:mock_client_]);
  EXPECT_EQ(controller_.mode, commands::ENGLISH);
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
  ASSERT_TRUE(sent_.empty());

  ExpectTurnedOff();
  EXPECT_TRUE([controller_ handleEvent:EisuEvent(100.25) client:mock_client_]);
  EXPECT_EQ(controller_.mode, commands::DIRECT);
  EXPECT_FALSE(controller_.useEnglishModeForTest);
  EXPECT_TRUE([controller_.lastEnglishToggleMessageForTest isEqualToString:@"Suggestions off"]);

  // Only english_suggestions is sent, and only it is added.
  ASSERT_EQ(sent_.size(), 1u);
  EXPECT_THAT(config::ChangedStoredFields(config::Config(), sent_[0]),
              ElementsAre("english_suggestions"));
  EXPECT_FALSE(sent_[0].english_suggestions());
  EXPECT_THAT(config::ChangedStoredFields(StoredProfile(), stored_),
              ElementsAre("english_suggestions"));
}

// 英数 twice right after a digit. The first press commits the (empty)
// composition, which forgets the expression: exactly one RESET_CONTEXT. None
// follows: neither a click in direct input nor a click after turning
// suggestions on again (no English key was sent since). Suggestions turn off
// and on, one stored field each time.
TEST_F(EnglishToggleTest, EisuTwiceAfterADigitResetsOnce) {
  StartInEnglishMode();
  commands::Output passed = EnglishOutput("");
  passed.set_consumed(false);
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(passed), Return(true)));
  SendEnglishDigit(controller_, mock_client_);
  Mock::VerifyAndClearExpectations(mock_mozc_client_);
  EXPECT_CALL(*mock_mozc_client_, GetConfig(NotNull()))
      .WillRepeatedly([this](config::Config *config) {
        *config = stored_;
        return true;
      });
  EXPECT_CALL(*mock_mozc_client_, IsDirectModeCommand(_)).WillRepeatedly(Return(false));
  EXPECT_CALL(*mock_mozc_client_, CompareAndSetConfig(_, _, _)).Times(0);

  ExpectStore(2);
  ExpectTurnedOff();
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);
  // A second press of 英数 always sends COMMIT_RAW_TEXT (nothing typed here).
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::COMMIT_RAW_TEXT), _, _))
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::RESET_CONTEXT), _, NotNull()))
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(CompositionMode(commands::ENGLISH), _,
                                                         NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(EnglishOutput("")), Return(true)));
  EXPECT_TRUE([controller_ handleEvent:EisuEvent(200.0) client:mock_client_]);
  EXPECT_TRUE([controller_ handleEvent:EisuEvent(200.25) client:mock_client_]);
  EXPECT_EQ(controller_.mode, commands::DIRECT);
  EXPECT_FALSE(controller_.useEnglishModeForTest);
  ASSERT_EQ(sent_.size(), 1u);
  EXPECT_FALSE(sent_[0].english_suggestions());
  EXPECT_THAT(config::ChangedStoredFields(StoredProfile(), stored_),
              ElementsAre("english_suggestions"));

  EXPECT_FALSE([controller_ handleEvent:MouseDown(NSEventTypeLeftMouseDown)
                                 client:mock_client_]);
  EXPECT_TRUE([controller_ handleEvent:EisuEvent(300.0) client:mock_client_]);
  EXPECT_TRUE([controller_ handleEvent:EisuEvent(300.25) client:mock_client_]);
  EXPECT_EQ(controller_.mode, commands::ENGLISH);
  ASSERT_EQ(sent_.size(), 2u);
  EXPECT_TRUE(sent_[1].english_suggestions());
  EXPECT_FALSE([controller_ handleEvent:MouseDown(NSEventTypeLeftMouseDown)
                                 client:mock_client_]);
}

TEST_F(EnglishToggleTest, EisuTwiceTurnsSuggestionsOnInJapanese) {
  stored_.set_english_suggestions(false);
  const config::Config before = stored_;
  [controller_ applyConfig:stored_];
  controller_.mode = commands::HIRAGANA;
  controller_.uiLanguageForTest = @"ja-JP";
  ExpectStore(1);
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, NotNull()))
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(CompositionMode(commands::ENGLISH), _,
                                                         NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(EnglishOutput("")), Return(true)));
  // From Japanese mode, nothing typed: the first press selects "A" (direct
  // input, since suggestions are off).
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(HasSpecialKey(commands::KeyEvent::OFF), _, NotNull()))
      .WillOnce(Return(true));
  EXPECT_TRUE([controller_ handleEvent:EisuEvent(5.0) client:mock_client_]);
  EXPECT_EQ(controller_.mode, commands::DIRECT);
  EXPECT_TRUE(sent_.empty());

  EXPECT_TRUE([controller_ handleEvent:EisuEvent(5.3) client:mock_client_]);
  EXPECT_EQ(controller_.mode, commands::ENGLISH);
  EXPECT_TRUE([controller_.lastEnglishToggleMessageForTest isEqualToString:@"英語の候補: オン"]);
  ASSERT_EQ(sent_.size(), 1u);
  EXPECT_THAT(config::ChangedStoredFields(config::Config(), sent_[0]),
              ElementsAre("english_suggestions"));
  EXPECT_TRUE(sent_[0].english_suggestions());
  EXPECT_THAT(config::ChangedStoredFields(before, stored_), ElementsAre("english_suggestions"));
  EXPECT_EQ(mock_client_.selectedMode, "com.apple.inputmethod.Roman");
}

TEST_F(EnglishToggleTest, OnAndOffAgain) {
  StartInEnglishMode();
  ExpectStore(2);
  ExpectTurnedOff();
  [controller_ handleEvent:EisuEvent(1.0) client:mock_client_];
  [controller_ handleEvent:EisuEvent(1.1) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::DIRECT);
  // A third quick press is a new first press, not a toggle back.
  [controller_ handleEvent:EisuEvent(1.2) client:mock_client_];
  EXPECT_EQ(sent_.size(), 1u);
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(CompositionMode(commands::ENGLISH), _,
                                                         NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(EnglishOutput("")), Return(true)));
  [controller_ handleEvent:EisuEvent(1.5) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::ENGLISH);
  ASSERT_EQ(sent_.size(), 2u);
  EXPECT_TRUE(sent_[1].english_suggestions());
  EXPECT_TRUE([controller_.lastEnglishToggleMessageForTest isEqualToString:@"Suggestions on"]);
}

TEST_F(EnglishToggleTest, TimeWindow) {
  StartInEnglishMode();
  ExpectStore(1);
  const NSTimeInterval late = 10.0 + mac::kEnglishToggleDoublePressSeconds + 0.01;
  [controller_ handleEvent:EisuEvent(10.0) client:mock_client_];
  [controller_ handleEvent:EisuEvent(late) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::ENGLISH);
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
  EXPECT_TRUE(sent_.empty());

  // The late press was a first press of its own.
  ExpectTurnedOff();
  [controller_ handleEvent:EisuEvent(late + 0.3) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::DIRECT);
  EXPECT_EQ(sent_.size(), 1u);
}

// Inside a Japanese composition the second press commits the letters as
// typed and ends in "A"; a third quick press is a first press, not a toggle.
TEST_F(EnglishToggleTest, ThirdPressAfterTheRawCommitDoesNotToggle) {
  [controller_ applyConfig:stored_];
  controller_.mode = commands::HIRAGANA;
  [controller_ updateComposedString:&EnglishOutput("abc").preedit()];
  ExpectStore(0);
  commands::Output committed;
  committed.set_consumed(true);
  committed.set_mode(commands::HIRAGANA);
  committed.mutable_result()->set_type(commands::Result::STRING);
  committed.mutable_result()->set_value("abc");
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, NotNull()))
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::COMMIT_RAW_TEXT), _, NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(committed), Return(true)))
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(CompositionMode(commands::ENGLISH), _,
                                                         NotNull()))
      .WillRepeatedly(DoAll(SetArgPointee<2>(EnglishOutput("")), Return(true)));
  [controller_ handleEvent:EisuEvent(90.0) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::HALF_ASCII);
  [controller_ handleEvent:EisuEvent(90.1) client:mock_client_];
  EXPECT_TRUE([@"abc" isEqualToString:mock_client_.insertedText]);
  EXPECT_EQ(controller_.mode, commands::ENGLISH);
  [controller_ handleEvent:EisuEvent(90.2) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::ENGLISH);
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
}

// Some apps send events with timestamp 0: the clock times those presses.
TEST_F(EnglishToggleTest, PressesWithoutATimestampAreTimedByTheClock) {
  StartInEnglishMode();
  ExpectStore(1);
  [controller_ handleEvent:EisuEvent(0) client:mock_client_];
  absl::SleepFor(absl::Seconds(mac::kEnglishToggleDoublePressSeconds + 0.1));
  [controller_ handleEvent:EisuEvent(0) client:mock_client_];
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
  EXPECT_TRUE(sent_.empty());
  // A quick second press still toggles.
  ExpectTurnedOff();
  [controller_ handleEvent:EisuEvent(0) client:mock_client_];
  EXPECT_TRUE([controller_.lastEnglishToggleMessageForTest isEqualToString:@"Suggestions off"]);
}

TEST_F(EnglishToggleTest, HoldingTheKeyDoesNotToggle) {
  StartInEnglishMode();
  ExpectStore(0);
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  [controller_ handleEvent:EisuEvent(20.0) client:mock_client_];
  // Key repeats while the key is held.
  [controller_ handleEvent:EisuEvent(20.05, /*repeat=*/true) client:mock_client_];
  [controller_ handleEvent:EisuEvent(20.10, /*repeat=*/true) client:mock_client_];
  // Released and pressed again in time: the hold cancelled the first press.
  [controller_ handleEvent:EisuEvent(20.30) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::ENGLISH);
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
}

TEST_F(EnglishToggleTest, AnotherKeyInBetweenCancels) {
  stored_.set_english_suggestions(false);
  [controller_ applyConfig:stored_];
  controller_.mode = commands::DIRECT;
  ExpectStore(0);
  [controller_ handleEvent:EisuEvent(30.0) client:mock_client_];
  EXPECT_FALSE(SendLetter(@"a", controller_, mock_client_));
  [controller_ handleEvent:EisuEvent(30.2) client:mock_client_];

  // A modifier pressed in between.
  [controller_ handleEvent:EisuEvent(31.0) client:mock_client_];
  NSEvent *shift = [NSEvent keyEventWithType:NSEventTypeFlagsChanged
                                    location:NSZeroPoint
                               modifierFlags:NSEventModifierFlagShift
                                   timestamp:31.1
                                windowNumber:0
                                     context:nil
                                  characters:@""
                 charactersIgnoringModifiers:@""
                                   isARepeat:NO
                                     keyCode:kVK_Shift];
  [controller_ handleEvent:shift client:mock_client_];
  [controller_ handleEvent:EisuEvent(31.2) client:mock_client_];

  // 英数 with a modifier is not part of a double press.
  [controller_ handleEvent:EisuEvent(32.0) client:mock_client_];
  [controller_ handleEvent:EisuEvent(32.1, false, NSEventModifierFlagShift) client:mock_client_];
  [controller_ handleEvent:EisuEvent(33.0, false, NSEventModifierFlagControl) client:mock_client_];
  [controller_ handleEvent:EisuEvent(33.1) client:mock_client_];

  // Leaving the app in between.
  [controller_ handleEvent:EisuEvent(34.0) client:mock_client_];
  [controller_ deactivateServer:mock_client_];
  [controller_ activateServer:mock_client_];
  [controller_ handleEvent:EisuEvent(34.1) client:mock_client_];

  EXPECT_EQ(controller_.mode, commands::DIRECT);
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
}

TEST_F(EnglishToggleTest, NothingInPasswordFieldsOrSecureEventInput) {
  StartInEnglishMode();
  ExpectStore(0);
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  controller_.secureEventInputStateForTest = 1;
  [controller_ handleEvent:EisuEvent(40.0) client:mock_client_];
  [controller_ handleEvent:EisuEvent(40.1) client:mock_client_];
  // Secure Event Input starting between the presses.
  controller_.secureEventInputStateForTest = 0;
  [controller_ handleEvent:EisuEvent(41.0) client:mock_client_];
  controller_.secureEventInputStateForTest = 1;
  [controller_ handleEvent:EisuEvent(41.1) client:mock_client_];
  // And ending between them.
  [controller_ handleEvent:EisuEvent(42.0) client:mock_client_];
  controller_.secureEventInputStateForTest = 0;
  [controller_ handleEvent:EisuEvent(42.1) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::ENGLISH);
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
}

TEST_F(EnglishToggleTest, TheTypedWordIsCommittedFirst) {
  StartInEnglishMode();
  [controller_ updateComposedString:&EnglishOutput("abc").preedit()];
  ExpectStore(1);
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::SUBMIT), _, NotNull()))
      .WillOnce(Return(true));
  [controller_ handleEvent:EisuEvent(50.0) client:mock_client_];
  EXPECT_TRUE([@"abc" isEqualToString:mock_client_.insertedText]);
  EXPECT_EQ([[controller_ composedString:nil] length], 0);
  ExpectTurnedOff();
  [controller_ handleEvent:EisuEvent(50.2) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::DIRECT);
  EXPECT_EQ([mock_client_ getCounter:"insertText:replacementRange:"], 1);
}

TEST_F(EnglishToggleTest, StoreFailureChangesNothing) {
  StartInEnglishMode();
  EXPECT_CALL(*mock_mozc_client_, CompareAndUpdateStoredConfig(_, _, NotNull()))
      .WillOnce(Return(commands::Output::CONFIG_UPDATE_FAILED));
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  [controller_ handleEvent:EisuEvent(60.0) client:mock_client_];
  [controller_ handleEvent:EisuEvent(60.1) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::ENGLISH);
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
}

TEST_F(EnglishToggleTest, ChangedInBetweenIsReadAgain) {
  StartInEnglishMode();
  config::Config changed = StoredProfile();
  changed.set_use_emoji_conversion(true);
  bool first = true;
  EXPECT_CALL(*mock_mozc_client_, CompareAndUpdateStoredConfig(_, _, NotNull()))
      .Times(2)
      .WillRepeatedly([&](const config::Config &expected, const config::Config &fields,
                          config::Config *committed) {
        if (first) {
          // The settings dialog saved in the meantime.
          first = false;
          stored_ = changed;
          return commands::Output::CONFIG_UPDATE_CONFLICT;
        }
        EXPECT_EQ(expected.SerializeAsString(), changed.SerializeAsString());
        sent_.push_back(fields);
        stored_.MergeFrom(fields);
        *committed = stored_;
        return commands::Output::CONFIG_UPDATE_SUCCESS;
      });
  ExpectTurnedOff();
  [controller_ handleEvent:EisuEvent(70.0) client:mock_client_];
  [controller_ handleEvent:EisuEvent(70.1) client:mock_client_];
  ASSERT_EQ(sent_.size(), 1u);
  EXPECT_FALSE(sent_[0].english_suggestions());
  // The other change is kept.
  EXPECT_THAT(config::ChangedStoredFields(changed, stored_), ElementsAre("english_suggestions"));
}

// Most profiles store only the fields someone changed. The converter side
// here is the real config code over config1.db in a temporary profile; the
// file is read back raw and compared field by field.
class EnglishToggleStoredFileTest : public MozcImkInputControllerTest {
 protected:
  void SetUp() override {
    MozcImkInputControllerTest::SetUp();
    ASSERT_TRUE(temp_dir_.ok());
    original_profile_ = SystemUtil::GetUserProfileDirectory();
    SystemUtil::SetUserProfileDirectory(temp_dir_->path());
    ASSERT_TRUE(config::WriteRawConfigFile(StoredProfile()));
    controller_.uiLanguageForTest = @"en-US";
    EXPECT_CALL(*mock_mozc_client_, GetConfig(NotNull()))
        .WillRepeatedly([](config::Config *config) {
          *config = *config::ConfigHandler::GetSharedConfig();
          return true;
        });
    // The whole config is never written.
    EXPECT_CALL(*mock_mozc_client_, CompareAndSetConfig(_, _, _)).Times(0);
    EXPECT_CALL(*mock_mozc_client_, CompareAndUpdateStoredConfig(_, _, NotNull()))
        .WillRepeatedly([](const config::Config &expected, const config::Config &fields,
                           config::Config *committed) {
          return ToOutputResult(
              config::ConfigHandler::CompareAndUpdateStoredFields(expected, fields, committed));
        });
    EXPECT_CALL(*mock_mozc_client_, IsDirectModeCommand(_)).WillRepeatedly(Return(false));
    EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, NotNull()))
        .WillRepeatedly(Return(true));
    EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, NotNull()))
        .WillRepeatedly(Return(true));
  }

  void TearDown() override {
    MozcImkInputControllerTest::TearDown();
    SystemUtil::SetUserProfileDirectory(original_profile_);
    config::ConfigHandler::Reload();
  }

  static commands::Output::ConfigUpdateResult ToOutputResult(
      config::ConfigHandler::UpdateResult result) {
    switch (result) {
      case config::ConfigHandler::UpdateResult::kSuccess:
        return commands::Output::CONFIG_UPDATE_SUCCESS;
      case config::ConfigHandler::UpdateResult::kConflict:
        return commands::Output::CONFIG_UPDATE_CONFLICT;
      case config::ConfigHandler::UpdateResult::kFailure:
        break;
    }
    return commands::Output::CONFIG_UPDATE_FAILED;
  }

  config::Config StoredFile() {
    config::Config stored;
    EXPECT_TRUE(config::ReadRawConfigFile(&stored));
    return stored;
  }

  absl::StatusOr<TempDirectory> temp_dir_ = TempDirectory::Default().CreateTempDirectory();
  std::string original_profile_;
};

TEST_F(EnglishToggleStoredFileTest, OnlyTheFieldIsAddedToTheFile) {
  [controller_ applyConfig:*config::ConfigHandler::GetSharedConfig()];
  controller_.mode = commands::ENGLISH;
  [controller_ handleEvent:EisuEvent(100.0) client:mock_client_];
  [controller_ handleEvent:EisuEvent(100.25) client:mock_client_];
  EXPECT_TRUE([controller_.lastEnglishToggleMessageForTest isEqualToString:@"Suggestions off"]);
  config::Config stored = StoredFile();
  EXPECT_THAT(config::ChangedStoredFields(StoredProfile(), stored),
              ElementsAre("english_suggestions"));
  EXPECT_FALSE(stored.english_suggestions());

  [controller_ handleEvent:EisuEvent(101.0) client:mock_client_];
  [controller_ handleEvent:EisuEvent(101.25) client:mock_client_];
  EXPECT_TRUE([controller_.lastEnglishToggleMessageForTest isEqualToString:@"Suggestions on"]);
  stored = StoredFile();
  EXPECT_THAT(config::ChangedStoredFields(StoredProfile(), stored),
              ElementsAre("english_suggestions"));
  EXPECT_TRUE(stored.english_suggestions());

  // As after a restart.
  config::ConfigHandler::Reload();
  EXPECT_TRUE(config::ConfigHandler::GetSharedConfig()->english_suggestions());
}

class EnglishToggleListTest : public EnglishToggleTest,
                              public testing::WithParamInterface<NextWordState> {};

INSTANTIATE_TEST_SUITE_P(ListAndPoll, EnglishToggleListTest,
                         testing::Values(NextWordState::kList, NextWordState::kPoll));

// An open next-word list, or a pending request, goes at once.
TEST_P(EnglishToggleListTest, TurningOffClearsTheList) {
  [controller_ applyConfig:stored_];
  SetUpNextWords(controller_, mock_client_, GetParam());
  ASSERT_TRUE(controller_.hasDelayedSessionCommandForTest);
  ExpectStore(1);
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::REVERT), _, NotNull()))
      .WillOnce(Return(true));
  ExpectTurnedOff();
  [controller_ handleEvent:EisuEvent(80.0) client:mock_client_];
  [controller_ handleEvent:EisuEvent(80.3) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::DIRECT);
  EXPECT_FALSE(controller_.hasDelayedSessionCommandForTest);
  EXPECT_FALSE(controller_.rendererCommand.visible());
  EXPECT_FALSE(mock_renderer_->CalledCommand().visible());
  // Direct input from now on: letters go straight to the app.
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  EXPECT_FALSE(SendLetter(@"a", controller_, mock_client_));
}

// Pressing かな twice turns live conversion on or off, with the same rules as
// 英数 twice.

NSEvent *KanaEvent(NSTimeInterval timestamp, bool repeat = false, NSEventModifierFlags flags = 0) {
  return [NSEvent keyEventWithType:NSEventTypeKeyDown
                          location:NSZeroPoint
                     modifierFlags:flags
                         timestamp:timestamp
                      windowNumber:0
                           context:nil
                        characters:@" "
       charactersIgnoringModifiers:@" "
                         isARepeat:repeat
                           keyCode:kVK_JIS_Kana];
}

// Japanese text being typed, as the converter shows it.
commands::Output JapaneseOutput(absl::string_view shown, bool live) {
  commands::Output output;
  output.set_consumed(true);
  output.set_mode(commands::HIRAGANA);
  commands::Preedit::Segment *segment = output.mutable_preedit()->add_segment();
  segment->set_annotation(commands::Preedit::Segment::UNDERLINE);
  segment->set_value(shown);
  segment->set_value_length(Util::CharsLen(shown));
  output.mutable_preedit()->set_cursor(Util::CharsLen(shown));
  output.set_live_conversion(live);
  return output;
}

class LiveConversionToggleTest : public EnglishToggleTest {
 protected:
  void SetUp() override {
    EnglishToggleTest::SetUp();
    // Live conversion is on (the converter's config holds the product
    // default; the stored file need not).
    stored_.set_use_live_conversion(true);
    before_ = stored_;
    // Any other command (none expected) or key goes to a converter that does
    // nothing.
    EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, NotNull()))
        .WillRepeatedly(Return(true));
  }

  // Japanese mode, nothing typed.
  void StartInJapaneseMode() {
    [controller_ applyConfig:stored_];
    controller_.mode = commands::HIRAGANA;
  }

  void ExpectNoRedraw() {
    EXPECT_CALL(*mock_mozc_client_,
                SendCommandWithContext(Type(commands::SessionCommand::NONE), _, _))
        .Times(0);
  }

  // Only use_live_conversion was sent and only it changed.
  void ExpectOnlyTheField(size_t sent, bool on) {
    ASSERT_EQ(sent_.size(), sent);
    EXPECT_THAT(config::ChangedStoredFields(config::Config(), sent_.back()),
                ElementsAre("use_live_conversion"));
    EXPECT_EQ(sent_.back().use_live_conversion(), on);
    EXPECT_THAT(config::ChangedStoredFields(before_, stored_), ElementsAre("use_live_conversion"));
  }

  config::Config before_;
};

TEST_F(LiveConversionToggleTest, KanaTwiceTurnsLiveConversionOff) {
  StartInJapaneseMode();
  ASSERT_TRUE(controller_.useLiveConversionForTest);
  ExpectStore(1);
  ExpectNoRedraw();
  // The first press does what it always did: Japanese mode stays.
  EXPECT_TRUE([controller_ handleEvent:KanaEvent(100.0) client:mock_client_]);
  EXPECT_EQ(controller_.mode, commands::HIRAGANA);
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
  ASSERT_TRUE(sent_.empty());

  EXPECT_TRUE([controller_ handleEvent:KanaEvent(100.25) client:mock_client_]);
  EXPECT_EQ(controller_.mode, commands::HIRAGANA);
  EXPECT_FALSE(controller_.useLiveConversionForTest);
  EXPECT_TRUE(
      [controller_.lastEnglishToggleMessageForTest isEqualToString:@"Live conversion: Off"]);
  ExpectOnlyTheField(1, false);
  // English suggestions are not touched.
  EXPECT_TRUE(controller_.useEnglishModeForTest);
}

TEST_F(LiveConversionToggleTest, KanaTwiceTurnsLiveConversionOnInJapanese) {
  stored_.set_use_live_conversion(false);
  before_ = stored_;
  StartInJapaneseMode();
  controller_.uiLanguageForTest = @"ja-JP";
  ExpectStore(1);
  ExpectNoRedraw();
  [controller_ handleEvent:KanaEvent(5.0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(5.3) client:mock_client_];
  EXPECT_TRUE(controller_.useLiveConversionForTest);
  EXPECT_TRUE([controller_.lastEnglishToggleMessageForTest isEqualToString:@"ライブ変換: オン"]);
  ExpectOnlyTheField(1, true);
}

TEST_F(LiveConversionToggleTest, OffAndOnAgainAndTheThirdPress) {
  StartInJapaneseMode();
  ExpectStore(2);
  ExpectNoRedraw();
  [controller_ handleEvent:KanaEvent(1.0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(1.1) client:mock_client_];
  EXPECT_FALSE(controller_.useLiveConversionForTest);
  // A third quick press is a new first press, not a toggle back.
  [controller_ handleEvent:KanaEvent(1.2) client:mock_client_];
  EXPECT_EQ(sent_.size(), 1u);
  [controller_ handleEvent:KanaEvent(1.5) client:mock_client_];
  EXPECT_TRUE(controller_.useLiveConversionForTest);
  EXPECT_TRUE(
      [controller_.lastEnglishToggleMessageForTest isEqualToString:@"Live conversion: On"]);
  ASSERT_EQ(sent_.size(), 2u);
  EXPECT_TRUE(sent_[1].use_live_conversion());
  // Back where it started.
  EXPECT_TRUE(config::ChangedStoredFields(before_, stored_).empty());
}

TEST_F(LiveConversionToggleTest, TimeWindow) {
  StartInJapaneseMode();
  ExpectStore(1);
  const NSTimeInterval late = 10.0 + mac::kEnglishToggleDoublePressSeconds + 0.01;
  [controller_ handleEvent:KanaEvent(10.0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(late) client:mock_client_];
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
  EXPECT_TRUE(sent_.empty());
  // The late press was a first press of its own.
  [controller_ handleEvent:KanaEvent(late + 0.3) client:mock_client_];
  EXPECT_EQ(sent_.size(), 1u);
}

TEST_F(LiveConversionToggleTest, PressesWithoutATimestampAreTimedByTheClock) {
  StartInJapaneseMode();
  ExpectStore(1);
  [controller_ handleEvent:KanaEvent(0) client:mock_client_];
  absl::SleepFor(absl::Seconds(mac::kEnglishToggleDoublePressSeconds + 0.1));
  [controller_ handleEvent:KanaEvent(0) client:mock_client_];
  EXPECT_TRUE(sent_.empty());
  [controller_ handleEvent:KanaEvent(0) client:mock_client_];
  EXPECT_EQ(sent_.size(), 1u);
}

TEST_F(LiveConversionToggleTest, HoldingTheKeyDoesNotToggle) {
  StartInJapaneseMode();
  ExpectStore(0);
  [controller_ handleEvent:KanaEvent(20.0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(20.05, /*repeat=*/true) client:mock_client_];
  [controller_ handleEvent:KanaEvent(20.10, /*repeat=*/true) client:mock_client_];
  [controller_ handleEvent:KanaEvent(20.30) client:mock_client_];
  EXPECT_TRUE(controller_.useLiveConversionForTest);
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
}

TEST_F(LiveConversionToggleTest, AnotherKeyInBetweenCancels) {
  StartInJapaneseMode();
  ExpectStore(0);
  // A letter in between (it goes to the converter).
  [controller_ handleEvent:KanaEvent(30.0) client:mock_client_];
  SendLetter(@"a", controller_, mock_client_);
  [controller_ handleEvent:KanaEvent(30.2) client:mock_client_];

  // 英数 in between: it selects "A"; the second かな selects Japanese again.
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, NotNull()))
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(CompositionMode(commands::ENGLISH), _,
                                                         NotNull()))
      .WillRepeatedly(DoAll(SetArgPointee<2>(EnglishOutput("")), Return(true)));
  [controller_ handleEvent:KanaEvent(31.0) client:mock_client_];
  [controller_ handleEvent:EisuEvent(31.1) client:mock_client_];
  [controller_ handleEvent:KanaEvent(31.2) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::HIRAGANA);

  // A modifier pressed in between.
  [controller_ handleEvent:KanaEvent(32.0) client:mock_client_];
  NSEvent *shift = [NSEvent keyEventWithType:NSEventTypeFlagsChanged
                                    location:NSZeroPoint
                               modifierFlags:NSEventModifierFlagShift
                                   timestamp:32.1
                                windowNumber:0
                                     context:nil
                                  characters:@""
                 charactersIgnoringModifiers:@""
                                   isARepeat:NO
                                     keyCode:kVK_Shift];
  [controller_ handleEvent:shift client:mock_client_];
  [controller_ handleEvent:KanaEvent(32.2) client:mock_client_];

  // かな with a modifier is not part of a double press.
  [controller_ handleEvent:KanaEvent(33.0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(33.1, false, NSEventModifierFlagShift) client:mock_client_];
  [controller_ handleEvent:KanaEvent(34.0, false, NSEventModifierFlagCommand)
                    client:mock_client_];
  [controller_ handleEvent:KanaEvent(34.1) client:mock_client_];

  // Leaving the app in between.
  [controller_ handleEvent:KanaEvent(35.0) client:mock_client_];
  [controller_ deactivateServer:mock_client_];
  [controller_ activateServer:mock_client_];
  [controller_ handleEvent:KanaEvent(35.1) client:mock_client_];

  EXPECT_TRUE(controller_.useLiveConversionForTest);
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
}

// 英数 then かな quickly is not a pair either way, and かな twice does not touch
// English suggestions (nor 英数 twice live conversion).
TEST_F(LiveConversionToggleTest, EachKeyHasItsOwnPair) {
  StartInJapaneseMode();
  ExpectStore(2);
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, NotNull()))
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(CompositionMode(commands::ENGLISH), _,
                                                         NotNull()))
      .WillRepeatedly(DoAll(SetArgPointee<2>(EnglishOutput("")), Return(true)));
  ExpectTurnedOff();
  // 英数 twice from Japanese mode: "A", then suggestions off.
  [controller_ handleEvent:EisuEvent(40.0) client:mock_client_];
  [controller_ handleEvent:EisuEvent(40.2) client:mock_client_];
  ASSERT_EQ(sent_.size(), 1u);
  EXPECT_THAT(config::ChangedStoredFields(config::Config(), sent_[0]),
              ElementsAre("english_suggestions"));
  // かな twice: Japanese mode, then live conversion off.
  [controller_ handleEvent:KanaEvent(41.0) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::HIRAGANA);
  [controller_ handleEvent:KanaEvent(41.2) client:mock_client_];
  ASSERT_EQ(sent_.size(), 2u);
  EXPECT_THAT(config::ChangedStoredFields(config::Config(), sent_[1]),
              ElementsAre("use_live_conversion"));
  EXPECT_FALSE(sent_[1].use_live_conversion());
  EXPECT_TRUE(
      [controller_.lastEnglishToggleMessageForTest isEqualToString:@"Live conversion: Off"]);
}

// In "A" (English mode) the first かな press selects Japanese mode, as always;
// the second one, now in Japanese mode, turns live conversion off.
TEST_F(LiveConversionToggleTest, FromEnglishModeTheFirstPressSelectsJapanese) {
  StartInEnglishMode();
  ExpectStore(1);
  ExpectNoRedraw();
  ExpectTurnedOff();
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(CompositionMode(commands::HIRAGANA), _,
                                                         NotNull()))
      .WillOnce(Return(true));
  [controller_ handleEvent:KanaEvent(50.0) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::HIRAGANA);
  EXPECT_EQ(mock_client_.selectedMode, "com.apple.inputmethod.Japanese");
  EXPECT_TRUE(sent_.empty());
  [controller_ handleEvent:KanaEvent(50.2) client:mock_client_];
  EXPECT_EQ(controller_.mode, commands::HIRAGANA);
  ExpectOnlyTheField(1, false);
}

TEST_F(LiveConversionToggleTest, NothingInPasswordFieldsOrSecureEventInput) {
  StartInJapaneseMode();
  ExpectStore(0);
  controller_.secureEventInputStateForTest = 1;
  [controller_ handleEvent:KanaEvent(40.0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(40.1) client:mock_client_];
  controller_.secureEventInputStateForTest = 0;
  [controller_ handleEvent:KanaEvent(41.0) client:mock_client_];
  controller_.secureEventInputStateForTest = 1;
  [controller_ handleEvent:KanaEvent(41.1) client:mock_client_];
  [controller_ handleEvent:KanaEvent(42.0) client:mock_client_];
  controller_.secureEventInputStateForTest = 0;
  [controller_ handleEvent:KanaEvent(42.1) client:mock_client_];
  EXPECT_TRUE(controller_.useLiveConversionForTest);
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
}

// Text selected in the app: かな twice reconverts it, as before, and the
// setting stays.
TEST_F(LiveConversionToggleTest, SelectedTextIsReconverted) {
  StartInJapaneseMode();
  ExpectStore(0);
  [mock_client_ setAttributedString:[[NSAttributedString alloc] initWithString:@"abcde"]];
  mock_client_.expectedRange = NSMakeRange(1, 3);
  commands::SessionCommand reconvert;
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, NotNull()))
      .WillOnce(DoAll(SaveArg<0>(&reconvert), Return(true)));
  [controller_ handleEvent:KanaEvent(0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(0) client:mock_client_];
  EXPECT_THAT(reconvert, Type(commands::SessionCommand::CONVERT_REVERSE));
  EXPECT_THAT(reconvert, Text("bcd"));
  EXPECT_TRUE(controller_.useLiveConversionForTest);
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
}

// Nothing selected: no Undo any more, the setting changes.
TEST_F(LiveConversionToggleTest, NothingSelectedTogglesInsteadOfUndo) {
  StartInJapaneseMode();
  ExpectStore(1);
  mock_client_.expectedRange = NSMakeRange(1, 0);
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);
  [controller_ handleEvent:KanaEvent(0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(0) client:mock_client_];
  ExpectOnlyTheField(1, false);
}

// Turning it off while a live result is shown: the converter goes back to the
// reading (SessionTest.TurningLiveConversionOffShowsTheReadingAgain); the
// controller asks for the text again and shows it. Nothing is committed.
TEST_F(LiveConversionToggleTest, TypedTextStaysAndShowsTheReading) {
  StartInJapaneseMode();
  const commands::Output live = JapaneseOutput("漢字", true);
  [controller_ processOutput:&live client:mock_client_];
  ASSERT_TRUE([[[controller_ composedString:nil] string] isEqualToString:@"漢字"]);
  ExpectStore(1);
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::NONE), _, NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(JapaneseOutput("かんじ", false)), Return(true)));
  // The text is never committed, reverted or cleared.
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::SUBMIT), _, _))
      .Times(0);
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::REVERT), _, _))
      .Times(0);
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::UNDO), _, _))
      .Times(0);
  [controller_ handleEvent:KanaEvent(60.0) client:mock_client_];
  EXPECT_TRUE([[[controller_ composedString:nil] string] isEqualToString:@"漢字"]);
  [controller_ handleEvent:KanaEvent(60.2) client:mock_client_];
  ExpectOnlyTheField(1, false);
  EXPECT_TRUE([[[controller_ composedString:nil] string] isEqualToString:@"かんじ"]);
  EXPECT_EQ([mock_client_ getCounter:"insertText:replacementRange:"], 0);
  EXPECT_TRUE(
      [controller_.lastEnglishToggleMessageForTest isEqualToString:@"Live conversion: Off"]);
}

// Turning it on while typing: the text stays exactly as it is; the next key
// converts it.
TEST_F(LiveConversionToggleTest, TypedTextStaysWhenTurnedOn) {
  stored_.set_use_live_conversion(false);
  before_ = stored_;
  StartInJapaneseMode();
  const commands::Output typed = JapaneseOutput("かんじ", false);
  [controller_ processOutput:&typed client:mock_client_];
  ExpectStore(1);
  EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);
  [controller_ handleEvent:KanaEvent(61.0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(61.2) client:mock_client_];
  ExpectOnlyTheField(1, true);
  EXPECT_TRUE([[[controller_ composedString:nil] string] isEqualToString:@"かんじ"]);
  EXPECT_EQ([mock_client_ getCounter:"insertText:replacementRange:"], 0);
}

// Conversion at punctuation keeps live conversion off: nothing is stored and
// the message says why.
TEST_F(LiveConversionToggleTest, ConversionAtPunctuationStoresNothing) {
  stored_.set_use_auto_conversion(true);
  stored_.set_use_live_conversion(false);
  StartInJapaneseMode();
  ExpectStore(0);
  [controller_ handleEvent:KanaEvent(70.0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(70.2) client:mock_client_];
  EXPECT_FALSE(controller_.useLiveConversionForTest);
  EXPECT_TRUE([controller_.lastEnglishToggleMessageForTest
      isEqualToString:@"Live conversion: Off (convert at punctuations is on)"]);
  controller_.uiLanguageForTest = @"ja-JP";
  [controller_ handleEvent:KanaEvent(71.0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(71.2) client:mock_client_];
  EXPECT_TRUE([controller_.lastEnglishToggleMessageForTest
      isEqualToString:@"ライブ変換: オフ（句読点変換がオン）"]);
}

TEST_F(LiveConversionToggleTest, StoreFailureChangesNothing) {
  StartInJapaneseMode();
  EXPECT_CALL(*mock_mozc_client_, CompareAndUpdateStoredConfig(_, _, NotNull()))
      .WillOnce(Return(commands::Output::CONFIG_UPDATE_FAILED));
  [controller_ handleEvent:KanaEvent(80.0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(80.1) client:mock_client_];
  EXPECT_TRUE(controller_.useLiveConversionForTest);
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
}

TEST_F(LiveConversionToggleTest, ChangedInBetweenIsReadAgain) {
  StartInJapaneseMode();
  config::Config changed = stored_;
  changed.set_use_emoji_conversion(true);
  bool first = true;
  EXPECT_CALL(*mock_mozc_client_, CompareAndUpdateStoredConfig(_, _, NotNull()))
      .Times(2)
      .WillRepeatedly([&](const config::Config &expected, const config::Config &fields,
                          config::Config *committed) {
        if (first) {
          first = false;
          stored_ = changed;
          return commands::Output::CONFIG_UPDATE_CONFLICT;
        }
        EXPECT_EQ(expected.SerializeAsString(), changed.SerializeAsString());
        sent_.push_back(fields);
        stored_.MergeFrom(fields);
        *committed = stored_;
        return commands::Output::CONFIG_UPDATE_SUCCESS;
      });
  [controller_ handleEvent:KanaEvent(90.0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(90.1) client:mock_client_];
  ASSERT_EQ(sent_.size(), 1u);
  EXPECT_FALSE(sent_[0].use_live_conversion());
  EXPECT_THAT(config::ChangedStoredFields(changed, stored_), ElementsAre("use_live_conversion"));
}

// The real config code over config1.db in a temporary profile.
TEST_F(EnglishToggleStoredFileTest, KanaTwiceAddsOnlyLiveConversionToTheFile) {
  [controller_ applyConfig:*config::ConfigHandler::GetSharedConfig()];
  controller_.mode = commands::HIRAGANA;
  // On by default (the file does not have the field).
  ASSERT_TRUE(config::ConfigHandler::GetSharedConfig()->use_live_conversion());
  [controller_ handleEvent:KanaEvent(100.0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(100.25) client:mock_client_];
  EXPECT_TRUE(
      [controller_.lastEnglishToggleMessageForTest isEqualToString:@"Live conversion: Off"]);
  config::Config stored = StoredFile();
  EXPECT_THAT(config::ChangedStoredFields(StoredProfile(), stored),
              ElementsAre("use_live_conversion"));
  EXPECT_FALSE(stored.use_live_conversion());
  // As after a restart.
  config::ConfigHandler::Reload();
  EXPECT_FALSE(config::ConfigHandler::GetSharedConfig()->use_live_conversion());

  [controller_ handleEvent:KanaEvent(101.0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(101.25) client:mock_client_];
  EXPECT_TRUE(
      [controller_.lastEnglishToggleMessageForTest isEqualToString:@"Live conversion: On"]);
  stored = StoredFile();
  EXPECT_THAT(config::ChangedStoredFields(StoredProfile(), stored),
              ElementsAre("use_live_conversion"));
  EXPECT_TRUE(stored.use_live_conversion());
  config::ConfigHandler::Reload();
  EXPECT_TRUE(config::ConfigHandler::GetSharedConfig()->use_live_conversion());
}

// A config1.db that is there but cannot be parsed is never written over.
TEST_F(EnglishToggleStoredFileTest, KanaTwiceNeverWritesOverADamagedFile) {
  const std::string name = config::ConfigHandler::GetConfigFileNameForTesting();
  const std::string damaged = "\xff\xff\xff not a config";
  ASSERT_TRUE(ConfigFileStream::AtomicUpdate(name, damaged));
  config::ConfigHandler::Reload();
  [controller_ applyConfig:*config::ConfigHandler::GetSharedConfig()];
  controller_.mode = commands::HIRAGANA;
  [controller_ handleEvent:KanaEvent(110.0) client:mock_client_];
  [controller_ handleEvent:KanaEvent(110.25) client:mock_client_];
  EXPECT_TRUE(controller_.lastEnglishToggleMessageForTest == nil);
  std::unique_ptr<std::istream> in(ConfigFileStream::OpenReadBinary(name));
  ASSERT_NE(in, nullptr);
  const std::string after((std::istreambuf_iterator<char>(*in)), std::istreambuf_iterator<char>());
  EXPECT_EQ(after, damaged);
}

// Typing log: while the converter counts keys after a logged commit, the
// client reports what the converter does not see, once.
class TypingLogFixTrackingTest : public MozcImkInputControllerTest {
 protected:
  // A Backspace passed on to the app while the converter counts.
  void StartCounting() {
    controller_.mode = commands::HIRAGANA;
    commands::Output output;
    output.set_consumed(false);
    output.set_typing_log_fix_tracking(true);
    EXPECT_CALL(*mock_mozc_client_,
                SendKeyWithContext(HasSpecialKey(commands::KeyEvent::BACKSPACE), _, NotNull()))
        .WillOnce(DoAll(SetArgPointee<2>(output), Return(true)));
    EXPECT_FALSE(SendKeyEvent(kVK_Delete, controller_, mock_client_));
    Mock::VerifyAndClearExpectations(mock_mozc_client_);
    EXPECT_TRUE(controller_.typingLogFixTrackingForTest);
  }
  void ExpectStopOnce() {
    EXPECT_CALL(*mock_mozc_client_,
                SendCommandWithContext(
                    Type(commands::SessionCommand::STOP_TYPING_LOG_FIX_TRACKING), _, NotNull()))
        .WillOnce(Return(true));
  }
  void ExpectNothingSent() {
    EXPECT_CALL(*mock_mozc_client_, SendCommandWithContext(_, _, _)).Times(0);
  }
  static NSEvent *Modifier(NSEventModifierFlags flags, unsigned short keyCode) {
    return [NSEvent keyEventWithType:NSEventTypeFlagsChanged
                            location:NSZeroPoint
                       modifierFlags:flags
                           timestamp:0
                        windowNumber:0
                             context:nil
                          characters:@""
         charactersIgnoringModifiers:@""
                           isARepeat:NO
                             keyCode:keyCode];
  }
};

TEST_F(TypingLogFixTrackingTest, ClicksStopCountingOnce) {
  for (const NSEventType type :
       {NSEventTypeLeftMouseDown, NSEventTypeRightMouseDown, NSEventTypeOtherMouseDown}) {
    SCOPED_TRACE(type);
    StartCounting();
    ExpectStopOnce();
    EXPECT_FALSE([controller_ handleEvent:MouseDown(type) client:mock_client_]);
    Mock::VerifyAndClearExpectations(mock_mozc_client_);
    ExpectNothingSent();
    EXPECT_FALSE([controller_ handleEvent:MouseDown(type) client:mock_client_]);
    Mock::VerifyAndClearExpectations(mock_mozc_client_);
  }
}

TEST_F(TypingLogFixTrackingTest, ShortcutModifiersStopCounting) {
  for (const auto &[flags, keyCode] : {
           std::pair{NSEventModifierFlagCommand, kVK_Command},
           std::pair{NSEventModifierFlagControl, kVK_Control},
           std::pair{NSEventModifierFlagOption, kVK_Option},
       }) {
    SCOPED_TRACE(keyCode);
    StartCounting();
    ExpectStopOnce();
    [controller_ handleEvent:Modifier(flags, keyCode) client:mock_client_];
    Mock::VerifyAndClearExpectations(mock_mozc_client_);
  }

  // Shift alone does not stop it.
  StartCounting();
  ExpectNothingSent();
  [controller_ handleEvent:Modifier(NSEventModifierFlagShift, kVK_Shift) client:mock_client_];
  Mock::VerifyAndClearExpectations(mock_mozc_client_);
  EXPECT_TRUE(controller_.typingLogFixTrackingForTest);
}

// Command+V and the like, if they reach the input method at all.
TEST_F(TypingLogFixTrackingTest, CommandKeyStopsCounting) {
  StartCounting();
  ExpectStopOnce();
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  EXPECT_FALSE(SendLetter(@"v", controller_, mock_client_, NSEventModifierFlagCommand));
}

TEST_F(TypingLogFixTrackingTest, FieldOrAppChangeStopsCounting) {
  StartCounting();
  ExpectStopOnce();
  [controller_ deactivateServer:mock_client_];
  Mock::VerifyAndClearExpectations(mock_mozc_client_);

  StartCounting();
  ExpectStopOnce();
  [controller_ activateServer:mock_client_];
}

TEST_F(TypingLogFixTrackingTest, DirectInputKeysStopCounting) {
  StartCounting();
  controller_.mode = commands::DIRECT;
  ExpectStopOnce();
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  EXPECT_FALSE(SendLetter(@"a", controller_, mock_client_));
}

TEST_F(TypingLogFixTrackingTest, NotCountingSendsNothing) {
  controller_.mode = commands::HIRAGANA;
  ExpectNothingSent();
  EXPECT_CALL(*mock_mozc_client_, SendKeyWithContext(_, _, _)).Times(0);
  EXPECT_FALSE([controller_ handleEvent:MouseDown(NSEventTypeLeftMouseDown)
                                 client:mock_client_]);
  [controller_ handleEvent:Modifier(NSEventModifierFlagCommand, kVK_Command) client:mock_client_];
  [controller_ deactivateServer:mock_client_];
  [controller_ activateServer:mock_client_];
}

// The converter's latest answer decides: once it stopped by itself (an arrow
// key, say), a click sends nothing.
TEST_F(TypingLogFixTrackingTest, FollowsTheLatestOutput) {
  StartCounting();
  commands::Output output;
  output.set_consumed(false);
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(HasSpecialKey(commands::KeyEvent::LEFT), _, NotNull()))
      .WillOnce(DoAll(SetArgPointee<2>(output), Return(true)));
  EXPECT_FALSE(SendKeyEvent(kVK_LeftArrow, controller_, mock_client_));
  Mock::VerifyAndClearExpectations(mock_mozc_client_);
  EXPECT_FALSE(controller_.typingLogFixTrackingForTest);
  ExpectNothingSent();
  EXPECT_FALSE([controller_ handleEvent:MouseDown(NSEventTypeLeftMouseDown)
                                 client:mock_client_]);
}

// Some apps tell the input method about a click or a focus change only by
// asking it to commit, even with nothing composed.
TEST_F(TypingLogFixTrackingTest, EmptyCommitCompositionStopsCounting) {
  StartCounting();
  ExpectStopOnce();
  [controller_ commitComposition:mock_client_];
  Mock::VerifyAndClearExpectations(mock_mozc_client_);
  ExpectNothingSent();
  [controller_ commitComposition:mock_client_];
}

// Outputs that are not processed (mode switches here) still say whether the
// converter counts; after them a click sends nothing.
TEST_F(TypingLogFixTrackingTest, FollowsOutputsThatAreNotProcessed) {
  StartCounting();
  EXPECT_CALL(*mock_mozc_client_,
              SendCommandWithContext(Type(commands::SessionCommand::SWITCH_COMPOSITION_MODE), _,
                                     NotNull()))
      .WillOnce(Return(true));
  [controller_ switchMode:commands::FULL_KATAKANA client:mock_client_];
  Mock::VerifyAndClearExpectations(mock_mozc_client_);
  EXPECT_FALSE(controller_.typingLogFixTrackingForTest);
  ExpectNothingSent();
  EXPECT_FALSE([controller_ handleEvent:MouseDown(NSEventTypeLeftMouseDown)
                                 client:mock_client_]);
  Mock::VerifyAndClearExpectations(mock_mozc_client_);

  StartCounting();
  EXPECT_CALL(*mock_mozc_client_,
              SendKeyWithContext(HasSpecialKey(commands::KeyEvent::OFF), _, NotNull()))
      .WillOnce(Return(true));
  [controller_ switchMode:commands::DIRECT client:mock_client_];
  Mock::VerifyAndClearExpectations(mock_mozc_client_);
  EXPECT_FALSE(controller_.typingLogFixTrackingForTest);
  ExpectNothingSent();
  EXPECT_FALSE([controller_ handleEvent:MouseDown(NSEventTypeLeftMouseDown)
                                 client:mock_client_]);
}

}  // namespace
}  // namespace mozc

// Copyright 2026
// Licensed under the same terms as Mozc.

// A check by hand of the 英数 and かな double presses, not part of the regular
// tests.
// It drives the real controller with key events made in this process (no
// event reaches the system or any other input method), stores the setting
// with the real config code in a temporary profile, shows the real message
// window next to the cursor of a text view, and saves screenshots:
//
//   HOME=$(mktemp -d) CFFIXED_USER_HOME=$HOME \
//   OSHIRUKO_HAND_CHECK_DIR=/path/to/screenshots \
//     bazel-bin/mac/english_toggle_hand_check

#import <Carbon/Carbon.h>
#import <Cocoa/Cocoa.h>

#include <cstdlib>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#import "mac/english_toggle_indicator.h"
#import "mac/mozc_imk_input_controller.h"

#include "base/file_util.h"
#include "base/protobuf/text_format.h"
#include "base/system_util.h"
#include "client/client_mock.h"
#include "config/config_handler.h"
#include "config/stored_config_test_util.h"
#include "mac/english_toggle.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "renderer/renderer_interface.h"
#include "testing/gmock.h"
#include "testing/gunit.h"

// The input client: a real text view in a real window.
@interface HandCheckClient : NSObject
@property(nonatomic) NSTextView *textView;
@property(nonatomic) NSString *bundleIdentifier;
@end

@implementation HandCheckClient
- (NSDictionary *)attributesForCharacterIndex:(int)index lineHeightRectangle:(NSRect *)rect {
  // With text being typed, index 0 is its start.
  const NSRange range = [self.textView hasMarkedText]
                            ? NSMakeRange([self.textView markedRange].location + index, 0)
                            : [self.textView selectedRange];
  *rect = [self.textView firstRectForCharacterRange:range actualRange:nullptr];
  return @{};
}
- (NSRange)selectedRange {
  return [self.textView selectedRange];
}
- (NSRange)markedRange {
  return [self.textView hasMarkedText] ? [self.textView markedRange] : NSMakeRange(NSNotFound, 0);
}
- (void)selectInputMode:(NSString *)mode {
}
- (NSInteger)length {
  return [[self.textView string] length];
}
- (NSAttributedString *)attributedSubstringFromRange:(NSRange)range {
  return [[self.textView attributedString] attributedSubstringFromRange:range];
}
- (void)setMarkedText:(id)string
       selectionRange:(NSRange)selectionRange
     replacementRange:(NSRange)replacementRange {
  // Shown as the app would: underlined text being typed.
  [self.textView setMarkedText:string
                 selectedRange:selectionRange
              replacementRange:NSMakeRange(NSNotFound, 0)];
}
- (void)insertText:(NSString *)text replacementRange:(NSRange)range {
  [self.textView insertText:text replacementRange:[self.textView selectedRange]];
}
- (void)overrideKeyboardWithKeyboardNamed:(NSString *)layout {
}
@end

namespace mozc {
namespace {

using ::testing::_;
using ::testing::Return;

class NullRenderer : public renderer::RendererInterface {
 public:
  bool Activate() override { return true; }
  bool IsAvailable() const override { return true; }
  bool ExecCommand(const commands::RendererCommand &) override { return true; }
};

std::string OutputDir() {
  const char *dir = std::getenv("OSHIRUKO_HAND_CHECK_DIR");
  return dir == nullptr ? std::string() : std::string(dir);
}

void Spin(double seconds) {
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]];
}

// The window with the text view and the message (which lies inside it), as on
// screen. Only this window's area, so no other window is captured.
void Capture(NSWindow *window, const std::string &name) {
  const std::string dir = OutputDir();
  if (dir.empty()) {
    return;
  }
  // Never capture the screen area when the window is not what is shown there.
  if (![window isOnActiveSpace] || ![window isVisible]) {
    ADD_FAILURE() << "window not on screen, no capture of " << name;
    return;
  }
  const NSRect frame = [window frame];
  const CGFloat top = NSMaxY([[NSScreen screens][0] frame]);
  // screencapture takes top-left coordinates.
  NSString *region = [NSString stringWithFormat:@"%d,%d,%d,%d", static_cast<int>(NSMinX(frame)),
                                                static_cast<int>(top - NSMaxY(frame)),
                                                static_cast<int>(NSWidth(frame)),
                                                static_cast<int>(NSHeight(frame))];
  NSTask *task = [NSTask
      launchedTaskWithLaunchPath:@"/usr/sbin/screencapture"
                       arguments:@[
                         @"-x", @"-R", region,
                         [NSString stringWithUTF8String:(dir + "/" + name + ".png").c_str()]
                       ]];
  [task waitUntilExit];
}

// The message window alone, drawn by itself (no screen recording needed).
void SaveIndicator(const std::string &name) {
  const std::string dir = OutputDir();
  NSWindow *window = [EnglishToggleIndicator sharedIndicator].window;
  if (dir.empty() || window == nil) {
    return;
  }
  NSView *view = [window contentView];
  NSBitmapImageRep *rep = [view bitmapImageRepForCachingDisplayInRect:[view bounds]];
  [view cacheDisplayInRect:[view bounds] toBitmapImageRep:rep];
  NSData *png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
  [png writeToFile:[NSString stringWithUTF8String:(dir + "/" + name + "-alone.png").c_str()]
        atomically:YES];
}

NSEvent *Eisu(NSTimeInterval timestamp) {
  return [NSEvent keyEventWithType:NSEventTypeKeyDown
                          location:NSZeroPoint
                     modifierFlags:0
                         timestamp:timestamp
                      windowNumber:0
                           context:nil
                        characters:@" "
       charactersIgnoringModifiers:@" "
                         isARepeat:NO
                           keyCode:kVK_JIS_Eisu];
}

std::string Text(const config::Config &config) {
  std::string text;
  protobuf::TextFormat::PrintToString(config, &text);
  return text;
}

// The stored file as it is, not normalized.
config::Config StoredFile() {
  config::Config stored;
  EXPECT_TRUE(config::ReadRawConfigFile(&stored));
  return stored;
}

std::string Joined(const std::vector<std::string> &names) {
  std::string joined;
  for (const std::string &name : names) {
    joined += (joined.empty() ? "" : ", ") + name;
  }
  return joined.empty() ? "(none)" : joined;
}

TEST(EnglishToggleHandCheck, ShowAndStore) {
  // Never the owner's profile.
  const char *home = std::getenv("HOME");
  const char *fixed = std::getenv("CFFIXED_USER_HOME");
  ASSERT_NE(home, nullptr);
  ASSERT_NE(fixed, nullptr);
  ASSERT_EQ(std::string(home), std::string(fixed));
  ASSERT_EQ(std::string(home).find("/Users/"), std::string::npos) << home;
  const std::string profile = SystemUtil::GetUserProfileDirectory();
  ASSERT_EQ(profile.find(home), 0) << profile;
  ASSERT_TRUE(FileUtil::DirectoryExists(profile).ok() ||
              FileUtil::CreateDirectory(profile).ok());

  // A sparse config1.db with a few settings of its own, written as it is
  // (most stored profiles hold only the fields someone changed).
  config::Config start;
  start.set_use_emoji_conversion(false);
  start.set_english_direct_input_apps("com.example.Terminal");
  start.set_candidate_window_custom_corner_radius(12);
  ASSERT_TRUE(config::WriteRawConfigFile(start));
  const config::Config before = StoredFile();
  ASSERT_TRUE(config::ChangedStoredFields(start, before).empty());

  [NSApplication sharedApplication];
  [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
  [NSApp finishLaunching];

  NSScreen *screen = [NSScreen screens][0];
  const NSRect visible = [screen visibleFrame];
  NSWindow *window =
      [[NSWindow alloc] initWithContentRect:NSMakeRect(NSMidX(visible) - 260,
                                                       NSMidY(visible), 520, 120)
                                  styleMask:NSWindowStyleMaskTitled
                                    backing:NSBackingStoreBuffered
                                      defer:NO];
  [window setTitle:@"Oshiruko hand check"];
  [window setLevel:NSStatusWindowLevel];
  NSTextView *textView = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 520, 120)];
  [textView setFont:[NSFont systemFontOfSize:20]];
  [textView setString:@"Typing in English "];
  [textView setSelectedRange:NSMakeRange([[textView string] length], 0)];
  [window setContentView:textView];
  [window orderFrontRegardless];
  [window makeFirstResponder:textView];

  HandCheckClient *client = [[HandCheckClient alloc] init];
  client.textView = textView;
  client.bundleIdentifier = @"com.example.HandCheck";

  MozcImkInputController *controller =
      [[MozcImkInputController alloc] initWithServer:nil delegate:nil client:client];
  auto mock = std::make_unique<::testing::NiceMock<client::ClientMock>>();
  client::ClientMock *server = mock.get();
  [controller setMozcClient:std::move(mock)];
  [controller setRenderer:std::make_unique<NullRenderer>()];
  controller.englishToggleIndicatorForTest = [EnglishToggleIndicator sharedIndicator];

  // The converter's side, as SessionHandler does it.
  ON_CALL(*server, GetConfig(_)).WillByDefault([](config::Config *config) {
    *config = config::ConfigHandler::GetCopiedConfig();
    return true;
  });
  // The whole config is never written.
  EXPECT_CALL(*server, CompareAndSetConfig(_, _, _)).Times(0);
  ON_CALL(*server, CompareAndUpdateStoredConfig(_, _, _))
      .WillByDefault([](const config::Config &expected, const config::Config &fields,
                        config::Config *committed) {
        switch (config::ConfigHandler::CompareAndUpdateStoredFields(expected, fields, committed)) {
          case config::ConfigHandler::UpdateResult::kSuccess:
            return commands::Output::CONFIG_UPDATE_SUCCESS;
          case config::ConfigHandler::UpdateResult::kConflict:
            return commands::Output::CONFIG_UPDATE_CONFLICT;
          default:
            return commands::Output::CONFIG_UPDATE_FAILED;
        }
      });
  ON_CALL(*server, SendCommandWithContext(_, _, _))
      .WillByDefault([](const commands::SessionCommand &command, const commands::Context &,
                        commands::Output *output) {
        output->set_consumed(true);
        const bool english = command.composition_mode() == commands::ENGLISH &&
                             config::ConfigHandler::GetSharedConfig()->english_suggestions();
        output->set_mode(english ? commands::ENGLISH : commands::DIRECT);
        return true;
      });
  ON_CALL(*server, SendKeyWithContext(_, _, _)).WillByDefault(Return(true));
  ON_CALL(*server, IsDirectModeCommand(_)).WillByDefault(Return(false));

  [controller handleConfig];
  controller.mode = commands::ENGLISH;
  Spin(0.5);

  std::ofstream log(OutputDir().empty() ? "/dev/null" : OutputDir() + "/stored-config.txt");
  log << "Profile: " << profile << "\nStored file before ("
      << config::ConfigHandler::GetConfigFileNameForTesting() << ", "
      << before.SerializeAsString().size() << " bytes):\n"
      << Text(before) << "\n";

  struct Step {
    const char *name;
    NSString *language;
    bool dark;
    bool expect_on;
  };
  const Step steps[] = {
      {"1-en-light-off", @"en-US", false, false},
      {"2-en-light-on", @"en-US", false, true},
      {"3-ja-dark-off", @"ja-JP", true, false},
      {"4-ja-dark-on", @"ja-JP", true, true},
  };
  NSTimeInterval t = 1000;
  for (const Step &step : steps) {
    SCOPED_TRACE(step.name);
    controller.uiLanguageForTest = step.language;
    [NSApp setAppearance:[NSAppearance appearanceNamed:step.dark ? NSAppearanceNameDarkAqua
                                                                 : NSAppearanceNameAqua]];
    [window setAppearance:[NSApp appearance]];
    [controller handleEvent:Eisu(t) client:client];
    [controller handleEvent:Eisu(t + 0.2) client:client];
    t += 10;
    Spin(0.3);
    const config::Config now = config::ConfigHandler::GetCopiedConfig();
    EXPECT_EQ(now.english_suggestions(), step.expect_on);
    const config::Config stored = StoredFile();
    const std::vector<std::string> changed = config::ChangedStoredFields(before, stored);
    EXPECT_EQ(changed, std::vector<std::string>{"english_suggestions"});
    EXPECT_EQ(stored.english_suggestions(), step.expect_on);
    EXPECT_EQ(controller.mode, step.expect_on ? commands::ENGLISH : commands::DIRECT);
    NSWindow *indicator = [EnglishToggleIndicator sharedIndicator].window;
    EXPECT_TRUE([indicator isVisible]);
    EXPECT_FALSE([indicator isKeyWindow]);
    EXPECT_TRUE([window firstResponder] == textView);
    Capture(window, step.name);
    SaveIndicator(step.name);
    log << step.name << ": message \"" << [controller.lastEnglishToggleMessageForTest UTF8String]
        << "\" at " << [NSStringFromRect([indicator frame]) UTF8String] << ", text cursor at "
        << [NSStringFromRect([textView firstRectForCharacterRange:[textView selectedRange]
                                                      actualRange:nullptr]) UTF8String]
        << "\n  stored file: " << stored.SerializeAsString().size()
        << " bytes, fields changed from before: " << Joined(changed) << "\n";
    // Gone after about a second.
    Spin(mozc::mac::kEnglishToggleMessageSeconds + 0.2);
    EXPECT_FALSE([indicator isVisible]);
    if (std::string(step.name) == "1-en-light-off") {
      Capture(window, "1b-en-light-gone-after-1s");
    }
  }

  // Read from the file, as after a restart.
  config::ConfigHandler::Reload();
  const config::Config after = StoredFile();
  EXPECT_TRUE(config::ConfigHandler::GetCopiedConfig().english_suggestions());
  const std::vector<std::string> changed = config::ChangedStoredFields(before, after);
  EXPECT_EQ(changed, std::vector<std::string>{"english_suggestions"});
  log << "\nAfter four toggles, stored file (" << after.SerializeAsString().size()
      << " bytes):\n"
      << Text(after) << "\nFields changed from before, field by field: " << Joined(changed)
      << "\n";
  [window orderOut:nil];
  [controller setMozcClient:nullptr];
}

NSEvent *Kana(NSTimeInterval timestamp) {
  return [NSEvent keyEventWithType:NSEventTypeKeyDown
                          location:NSZeroPoint
                     modifierFlags:0
                         timestamp:timestamp
                      windowNumber:0
                           context:nil
                        characters:@" "
       charactersIgnoringModifiers:@" "
                         isARepeat:NO
                           keyCode:kVK_JIS_Kana];
}

// Japanese text being typed, as the converter shows it.
commands::Output Typed(const std::string &shown, bool live) {
  commands::Output output;
  output.set_consumed(true);
  output.set_mode(commands::HIRAGANA);
  commands::Preedit::Segment *segment = output.mutable_preedit()->add_segment();
  segment->set_annotation(commands::Preedit::Segment::UNDERLINE);
  segment->set_value(shown);
  const int length = static_cast<int>(
      [[NSString stringWithUTF8String:shown.c_str()] length]);
  segment->set_value_length(length);
  output.mutable_preedit()->set_cursor(length);
  output.set_live_conversion(live);
  return output;
}

// かな twice: live conversion off and on. Same rules as the 英数 check above:
// temporary HOME, real controller and config code, constructed events only.
//
//   HOME=$(mktemp -d) CFFIXED_USER_HOME=$HOME \
//   OSHIRUKO_HAND_CHECK_DIR=/path/to/screenshots \
//     bazel-bin/mac/english_toggle_hand_check --gtest_filter='KanaLive*'
TEST(KanaLiveToggleHandCheck, ShowAndStore) {
  const char *home = std::getenv("HOME");
  const char *fixed = std::getenv("CFFIXED_USER_HOME");
  ASSERT_NE(home, nullptr);
  ASSERT_NE(fixed, nullptr);
  ASSERT_EQ(std::string(home), std::string(fixed));
  ASSERT_EQ(std::string(home).find("/Users/"), std::string::npos) << home;
  const std::string profile = SystemUtil::GetUserProfileDirectory();
  ASSERT_EQ(profile.find(home), 0) << profile;
  ASSERT_TRUE(FileUtil::DirectoryExists(profile).ok() ||
              FileUtil::CreateDirectory(profile).ok());

  // A sparse config1.db without use_live_conversion (on by default).
  config::Config start;
  start.set_use_emoji_conversion(false);
  start.set_english_direct_input_apps("com.example.Terminal");
  start.set_candidate_window_custom_corner_radius(12);
  ASSERT_TRUE(config::WriteRawConfigFile(start));
  const config::Config before = StoredFile();
  ASSERT_TRUE(config::ConfigHandler::GetCopiedConfig().use_live_conversion());

  [NSApplication sharedApplication];
  [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
  [NSApp finishLaunching];

  NSScreen *screen = [NSScreen screens][0];
  const NSRect visible = [screen visibleFrame];
  NSWindow *window =
      [[NSWindow alloc] initWithContentRect:NSMakeRect(NSMidX(visible) - 260,
                                                       NSMidY(visible), 520, 120)
                                  styleMask:NSWindowStyleMaskTitled
                                    backing:NSBackingStoreBuffered
                                      defer:NO];
  [window setTitle:@"Oshiruko hand check"];
  [window setLevel:NSStatusWindowLevel];
  // On every Space, so a capture never shows another window instead.
  [window setCollectionBehavior:NSWindowCollectionBehaviorCanJoinAllSpaces |
                                NSWindowCollectionBehaviorFullScreenAuxiliary];
  NSTextView *textView = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 520, 120)];
  [textView setFont:[NSFont systemFontOfSize:20]];
  [window setContentView:textView];
  [window orderFrontRegardless];
  [window makeFirstResponder:textView];

  HandCheckClient *client = [[HandCheckClient alloc] init];
  client.textView = textView;
  client.bundleIdentifier = @"com.example.HandCheck";

  MozcImkInputController *controller =
      [[MozcImkInputController alloc] initWithServer:nil delegate:nil client:client];
  auto mock = std::make_unique<::testing::NiceMock<client::ClientMock>>();
  client::ClientMock *server = mock.get();
  [controller setMozcClient:std::move(mock)];
  [controller setRenderer:std::make_unique<NullRenderer>()];
  controller.englishToggleIndicatorForTest = [EnglishToggleIndicator sharedIndicator];

  ON_CALL(*server, GetConfig(_)).WillByDefault([](config::Config *config) {
    *config = config::ConfigHandler::GetCopiedConfig();
    return true;
  });
  EXPECT_CALL(*server, CompareAndSetConfig(_, _, _)).Times(0);
  ON_CALL(*server, CompareAndUpdateStoredConfig(_, _, _))
      .WillByDefault([](const config::Config &expected, const config::Config &fields,
                        config::Config *committed) {
        switch (config::ConfigHandler::CompareAndUpdateStoredFields(expected, fields, committed)) {
          case config::ConfigHandler::UpdateResult::kSuccess:
            return commands::Output::CONFIG_UPDATE_SUCCESS;
          case config::ConfigHandler::UpdateResult::kConflict:
            return commands::Output::CONFIG_UPDATE_CONFLICT;
          default:
            return commands::Output::CONFIG_UPDATE_FAILED;
        }
      });
  // The converter's answer to the redraw after turning live conversion off
  // while a live result is shown: the reading (SessionTest.
  // TurningLiveConversionOffShowsTheReadingAgain checks the real converter).
  std::string reading;
  ON_CALL(*server, SendCommandWithContext(_, _, _))
      .WillByDefault([&reading](const commands::SessionCommand &command,
                                const commands::Context &, commands::Output *output) {
        if (command.type() == commands::SessionCommand::NONE) {
          *output = Typed(reading, false);
        }
        return true;
      });
  ON_CALL(*server, SendKeyWithContext(_, _, _)).WillByDefault(Return(true));
  ON_CALL(*server, IsDirectModeCommand(_)).WillByDefault(Return(false));

  [controller handleConfig];
  controller.mode = commands::HIRAGANA;
  Spin(0.5);

  std::ofstream log(OutputDir().empty() ? "/dev/null"
                                        : OutputDir() + "/kana-stored-config.txt");
  log << "Profile: " << profile << "\nStored file before ("
      << before.SerializeAsString().size() << " bytes):\n"
      << Text(before) << "\n";

  struct Step {
    const char *name;
    NSString *language;
    bool dark;
    bool expect_on;
    // Text being typed before the presses ("" for none), and whether it is a
    // live result; |after| is what the screen should show afterwards.
    const char *typed;
    bool live;
    const char *after;
  };
  const Step steps[] = {
      {"k1-en-light-off", @"en-US", false, false, "", false, ""},
      {"k2-en-light-on", @"en-US", false, true, "", false, ""},
      {"k3-ja-dark-off", @"ja-JP", true, false, "", false, ""},
      {"k4-ja-dark-on", @"ja-JP", true, true, "", false, ""},
      {"k5-ja-light-typing-off", @"ja-JP", false, false, "漢字", true, "かんじ"},
      {"k6-en-dark-typing-on", @"en-US", true, true, "かんじ", false, "かんじ"},
      {"k7-en-dark-typing-off", @"en-US", true, false, "漢字", true, "かんじ"},
      {"k8-ja-light-typing-on", @"ja-JP", false, true, "かんじ", false, "かんじ"},
  };
  NSTimeInterval t = 2000;
  for (const Step &step : steps) {
    SCOPED_TRACE(step.name);
    controller.uiLanguageForTest = step.language;
    [NSApp setAppearance:[NSAppearance appearanceNamed:step.dark ? NSAppearanceNameDarkAqua
                                                                 : NSAppearanceNameAqua]];
    [window setAppearance:[NSApp appearance]];
    [textView setString:@"日本語を入力中 "];
    [textView setSelectedRange:NSMakeRange([[textView string] length], 0)];
    const bool typing = std::string(step.typed).size() > 0;
    if (typing) {
      const commands::Output shown = Typed(step.typed, step.live);
      [controller processOutput:&shown client:client];
      reading = step.after;
      Spin(0.2);
      Capture(window, std::string(step.name) + "-before");
    }
    [controller handleEvent:Kana(t) client:client];
    [controller handleEvent:Kana(t + 0.2) client:client];
    t += 10;
    Spin(0.3);
    EXPECT_EQ(config::ConfigHandler::GetCopiedConfig().use_live_conversion(), step.expect_on);
    const config::Config stored = StoredFile();
    const std::vector<std::string> changed = config::ChangedStoredFields(before, stored);
    EXPECT_EQ(changed, std::vector<std::string>{"use_live_conversion"});
    EXPECT_EQ(stored.use_live_conversion(), step.expect_on);
    EXPECT_EQ(controller.mode, commands::HIRAGANA);
    NSWindow *indicator = [EnglishToggleIndicator sharedIndicator].window;
    EXPECT_TRUE([indicator isVisible]);
    EXPECT_FALSE([indicator isKeyWindow]);
    EXPECT_TRUE([window firstResponder] == textView);
    const std::string shown = [[[controller composedString:nil] string] UTF8String];
    EXPECT_EQ(shown, step.after);
    // Nothing was committed: the document holds only the text set above.
    EXPECT_TRUE([[[textView string] substringToIndex:8] isEqualToString:@"日本語を入力中 "]);
    Capture(window, step.name);
    SaveIndicator(step.name);
    log << step.name << ": message \"" << [controller.lastEnglishToggleMessageForTest UTF8String]
        << "\" at " << [NSStringFromRect([indicator frame]) UTF8String] << "; typed before \""
        << step.typed << "\" shown after \"" << shown << "\"; text view \""
        << [[textView string] UTF8String] << "\"\n  stored file: "
        << stored.SerializeAsString().size()
        << " bytes, fields changed from before: " << Joined(changed) << "\n";
    Spin(mozc::mac::kEnglishToggleMessageSeconds + 0.2);
    EXPECT_FALSE([indicator isVisible]);
    if (typing) {
      // Leave the composition without committing it.
      [textView unmarkText];
      [controller updateComposedString:nullptr];
    }
  }

  // Conversion at punctuation keeps live conversion off: nothing is stored.
  config::Config punctuation = StoredFile();
  punctuation.set_use_auto_conversion(true);
  ASSERT_TRUE(config::WriteRawConfigFile(punctuation));
  const std::string bytes = StoredFile().SerializeAsString();
  controller.uiLanguageForTest = @"ja-JP";
  [NSApp setAppearance:[NSAppearance appearanceNamed:NSAppearanceNameAqua]];
  [window setAppearance:[NSApp appearance]];
  [textView setString:@"日本語を入力中 "];
  [controller handleEvent:Kana(t) client:client];
  [controller handleEvent:Kana(t + 0.2) client:client];
  Spin(0.3);
  EXPECT_EQ(StoredFile().SerializeAsString(), bytes);
  Capture(window, "k9-ja-light-punctuation-on");
  SaveIndicator("k9-ja-light-punctuation-on");
  log << "k9-ja-light-punctuation-on: message \""
      << [controller.lastEnglishToggleMessageForTest UTF8String]
      << "\"; stored file unchanged: " << (StoredFile().SerializeAsString() == bytes) << "\n";
  Spin(mozc::mac::kEnglishToggleMessageSeconds + 0.2);

  // Read from the file, as after a restart.
  config::ConfigHandler::Reload();
  const config::Config after = StoredFile();
  log << "\nAt the end, stored file (" << after.SerializeAsString().size() << " bytes):\n"
      << Text(after) << "\nFields changed from before, field by field: "
      << Joined(config::ChangedStoredFields(before, after)) << "\n";
  [window orderOut:nil];
  [controller setMozcClient:nullptr];
}

}  // namespace
}  // namespace mozc

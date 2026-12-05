// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

#include "session/typing_log_fix_tracker.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "absl/time/time.h"
#include "protocol/commands.pb.h"
#include "testing/gmock.h"
#include "testing/gunit.h"

namespace mozc {
namespace session {
namespace {

using ::mozc::commands::Command;
using ::mozc::commands::KeyEvent;
using ::mozc::commands::SessionCommand;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

// Made-up text only.
class TypingLogFixTrackerTest : public ::testing::Test {
 public:
  using Ids = std::vector<uint64_t>;

  TypingLogFixTracker::Step NextStep(Ids logged = {}) {
    now_ += absl::Seconds(1);
    TypingLogFixTracker::Step step;
    step.now = now_;
    step.logged_ids = std::move(logged);
    return step;
  }

  static void SetPreedit(Command* command, const std::string& text) {
    command->mutable_output()->mutable_preedit()->add_segment()->set_value(
        text);
  }

  // A letter that starts or extends a composition.
  Ids Compose(const std::string& preedit = "か") {
    Command command;
    command.mutable_input()->mutable_key()->set_key_code('k');
    command.mutable_output()->set_consumed(true);
    SetPreedit(&command, preedit);
    return tracker_.Observe(command, NextStep());
  }

  // Enter that commits `text`; `logged` are the entries written for it.
  Ids Commit(const std::string& text, Ids logged = {}) {
    Command command;
    command.mutable_input()->mutable_key()->set_special_key(KeyEvent::ENTER);
    command.mutable_output()->set_consumed(true);
    command.mutable_output()->mutable_result()->set_value(text);
    return tracker_.Observe(command, NextStep(std::move(logged)));
  }

  // A key that the converter passed on to the app.
  Ids Passed(KeyEvent::SpecialKey special) {
    Command command;
    command.mutable_input()->mutable_key()->set_special_key(special);
    command.mutable_output()->set_consumed(false);
    return tracker_.Observe(command, NextStep());
  }
  Ids PassedChar(char c) {
    Command command;
    command.mutable_input()->mutable_key()->set_key_code(c);
    command.mutable_output()->set_consumed(false);
    return tracker_.Observe(command, NextStep());
  }
  Ids Backspaces(int n) {
    Ids reverts;
    for (int i = 0; i < n; ++i) {
      for (const uint64_t id : Passed(KeyEvent::BACKSPACE)) {
        reverts.push_back(id);
      }
    }
    return reverts;
  }

  Ids SessionCommandStep(SessionCommand::CommandType type,
                         bool composing = false, uint64_t reconverted = 0,
                         const std::string& result = "") {
    Command command;
    command.mutable_input()->mutable_command()->set_type(type);
    command.mutable_output()->set_consumed(true);
    if (composing) {
      SetPreedit(&command, "かんじ");
    }
    if (!result.empty()) {
      command.mutable_output()->mutable_result()->set_value(result);
    }
    TypingLogFixTracker::Step step = NextStep();
    step.reconverted_id = reconverted;
    return tracker_.Observe(command, step);
  }

  absl::Time now_ = absl::FromUnixSeconds(1700000000);
  TypingLogFixTracker tracker_;
};

TEST_F(TypingLogFixTrackerTest, BackspaceThroughTheWordThenANewConversion) {
  EXPECT_THAT(Commit("漢字", {11}), IsEmpty());
  EXPECT_TRUE(tracker_.counting());
  EXPECT_THAT(Backspaces(2), IsEmpty());  // Nothing until the next input.
  EXPECT_THAT(Compose(), ElementsAre(11));
  EXPECT_FALSE(tracker_.counting());  // Nothing logged is left.
  EXPECT_THAT(Commit("感じ"), IsEmpty());
}

TEST_F(TypingLogFixTrackerTest, ACommitAlsoCountsAsTheNextInput) {
  Commit("漢字", {11});
  Backspaces(2);
  EXPECT_THAT(Commit("、"), ElementsAre(11));
}

TEST_F(TypingLogFixTrackerTest, ThroughTheWordAndWhatCameAfterIt) {
  Commit("漢字", {11});
  Commit("を");             // One character: no entry of its own.
  PassedChar('x');          // A plain character the converter passed on.
  Passed(KeyEvent::SPACE);  // So is a space.
  EXPECT_THAT(Backspaces(4), IsEmpty());
  EXPECT_THAT(Compose(), IsEmpty());  // "を", "x", " ", "字" gone; "漢" left.
  EXPECT_TRUE(tracker_.counting());
  EXPECT_THAT(Backspaces(1), IsEmpty());
  EXPECT_THAT(Compose(), ElementsAre(11));
}

TEST_F(TypingLogFixTrackerTest, AllFiveBackspacesAtOnce) {
  Commit("漢字", {11});
  Commit("を");
  PassedChar('x');
  Passed(KeyEvent::SPACE);
  Backspaces(5);
  EXPECT_THAT(Compose(), ElementsAre(11));
}

TEST_F(TypingLogFixTrackerTest, PartlyDeletedWordIsKept) {
  Commit("漢字", {11});
  Backspaces(1);
  EXPECT_THAT(Compose(), IsEmpty());
  EXPECT_THAT(Commit("事"), IsEmpty());
  EXPECT_TRUE(tracker_.counting());
  // "漢事": the rest of the word goes later, with what was typed after it.
  Backspaces(2);
  EXPECT_THAT(Compose(), ElementsAre(11));
}

TEST_F(TypingLogFixTrackerTest, OnlyTheWordsThatAreGone) {
  Commit("今日は", {11});
  Commit("晴れ", {12});
  Commit("です", {13});
  Backspaces(4);  // "です" and "晴れ".
  EXPECT_THAT(Compose(), ElementsAre(13, 12));
  Backspaces(1);
  EXPECT_THAT(Compose(), IsEmpty());  // "今日" is still there.
}

TEST_F(TypingLogFixTrackerTest, DeletingWithoutNewInputKeepsTheEntry) {
  Commit("漢字", {11});
  Backspaces(2);
  EXPECT_THAT(SessionCommandStep(SessionCommand::SUBMIT), IsEmpty());
  EXPECT_FALSE(tracker_.counting());
  EXPECT_THAT(Compose(), IsEmpty());
}

TEST_F(TypingLogFixTrackerTest, CommitsWithoutAnEntryStartNothing) {
  Commit("を");
  EXPECT_FALSE(tracker_.counting());
  Backspaces(1);
  EXPECT_THAT(Compose(), IsEmpty());
}

TEST_F(TypingLogFixTrackerTest, BackspaceInThePreeditIsNotCounted) {
  Commit("漢字", {11});
  Compose("か");
  // Backspace inside the preedit: consumed, the preedit gets shorter.
  Command command;
  command.mutable_input()->mutable_key()->set_special_key(KeyEvent::BACKSPACE);
  command.mutable_output()->set_consumed(true);
  tracker_.Observe(command, NextStep());  // The preedit is empty now.
  EXPECT_THAT(Compose(), IsEmpty());
  EXPECT_TRUE(tracker_.counting());
}

TEST_F(TypingLogFixTrackerTest, ShiftAloneChangesNothing) {
  Commit("漢字", {11});
  Command shift;
  shift.mutable_input()->mutable_key()->add_modifier_keys(KeyEvent::SHIFT);
  shift.mutable_output()->set_consumed(false);
  tracker_.Observe(shift, NextStep());
  EXPECT_TRUE(tracker_.counting());
  Backspaces(2);
  EXPECT_THAT(Compose(), ElementsAre(11));
}

TEST_F(TypingLogFixTrackerTest, LiveConversionTimersAreNotStops) {
  Commit("漢字", {11});
  Backspaces(2);
  EXPECT_THAT(SessionCommandStep(SessionCommand::APPLY_LIVE_CONVERSION),
              IsEmpty());
  EXPECT_TRUE(tracker_.counting());
  EXPECT_THAT(
      SessionCommandStep(SessionCommand::APPLY_LIVE_CONVERSION, true),
      ElementsAre(11));
}

// Every way to stop: the entry is kept even though the word is deleted after.
class TypingLogFixTrackerStopTest : public TypingLogFixTrackerTest {
 public:
  void Stop(SessionCommand::CommandType type) { SessionCommandStep(type); }
  Ids Key(KeyEvent::SpecialKey special, int modifiers, bool consumed) {
    Command command;
    command.mutable_input()->mutable_key()->set_special_key(special);
    if (modifiers != 0) {
      command.mutable_input()->mutable_key()->add_modifier_keys(
          static_cast<KeyEvent::ModifierKey>(modifiers));
    }
    command.mutable_output()->set_consumed(consumed);
    return tracker_.Observe(command, NextStep());
  }
  void Check(const char* name, void (*stop)(TypingLogFixTrackerStopTest*)) {
    SCOPED_TRACE(name);
    tracker_.Reset();
    Commit("漢字", {11});
    stop(this);
    EXPECT_FALSE(tracker_.counting());
    Backspaces(2);
    EXPECT_THAT(Compose(), IsEmpty());
    // Without the stop, the same keys would have written a revert record.
    tracker_.Reset();
    Commit("漢字", {12});
    Backspaces(2);
    EXPECT_THAT(Compose(), ElementsAre(12));
  }
};

TEST_F(TypingLogFixTrackerStopTest, EveryStopKeepsTheEntry) {
  using T = TypingLogFixTrackerStopTest;
  Check("click (client)", [](T* t) {
    t->tracker_.Reset();  // What STOP_TYPING_LOG_FIX_TRACKING does.
  });
  Check("click with a preedit (SUBMIT)",
        [](T* t) { t->Stop(SessionCommand::SUBMIT); });
  Check("RESET_CONTEXT", [](T* t) { t->Stop(SessionCommand::RESET_CONTEXT); });
  Check("mode switch",
        [](T* t) { t->Stop(SessionCommand::SWITCH_COMPOSITION_MODE); });
  Check("IME off", [](T* t) { t->Stop(SessionCommand::TURN_OFF_IME); });
  Check("candidate click",
        [](T* t) { t->Stop(SessionCommand::SELECT_CANDIDATE); });
  Check("Undo", [](T* t) { t->Stop(SessionCommand::UNDO); });
  Check("field type", [](T* t) {
    t->Stop(SessionCommand::SWITCH_INPUT_FIELD_TYPE);
  });
  Check("left arrow",
        [](T* t) { t->Key(KeyEvent::LEFT, 0, /*consumed=*/false); });
  Check("right arrow",
        [](T* t) { t->Key(KeyEvent::RIGHT, 0, /*consumed=*/false); });
  Check("up arrow", [](T* t) { t->Key(KeyEvent::UP, 0, false); });
  Check("down arrow", [](T* t) { t->Key(KeyEvent::DOWN, 0, false); });
  Check("Home", [](T* t) { t->Key(KeyEvent::HOME, 0, false); });
  Check("End", [](T* t) { t->Key(KeyEvent::END, 0, false); });
  Check("Page Up", [](T* t) { t->Key(KeyEvent::PAGE_UP, 0, false); });
  Check("Enter to the app", [](T* t) { t->Key(KeyEvent::ENTER, 0, false); });
  Check("Tab to the app", [](T* t) { t->Key(KeyEvent::TAB, 0, false); });
  Check("Delete to the app", [](T* t) { t->Key(KeyEvent::DEL, 0, false); });
  Check("Escape to the app",
        [](T* t) { t->Key(KeyEvent::ESCAPE, 0, false); });
  Check("Control shortcut", [](T* t) {
    t->Key(KeyEvent::BACKSPACE, KeyEvent::CTRL, /*consumed=*/false);
  });
  Check("Control taken by the converter", [](T* t) {
    t->Key(KeyEvent::SPACE, KeyEvent::CTRL, /*consumed=*/true);
  });
  Check("Option key", [](T* t) {
    Command command;
    command.mutable_input()->mutable_key()->set_key_code('v');
    command.mutable_input()->mutable_key()->add_modifier_keys(KeyEvent::ALT);
    command.mutable_output()->set_consumed(false);
    t->tracker_.Observe(command, t->NextStep());
  });
  Check("kana key passed on", [](T* t) {
    Command command;
    command.mutable_input()->mutable_key()->set_key_string("ち");
    command.mutable_output()->set_consumed(false);
    t->tracker_.Observe(command, t->NextStep());
  });
  Check("control character passed on", [](T* t) {
    Command command;
    command.mutable_input()->mutable_key()->set_key_code(0x7f);
    command.mutable_output()->set_consumed(false);
    t->tracker_.Observe(command, t->NextStep());
  });
  Check("English mode", [](T* t) {
    Command command;
    command.mutable_input()->mutable_key()->set_key_code('a');
    command.mutable_output()->set_consumed(true);
    TypingLogFixTracker::Step step = t->NextStep();
    step.english = true;
    t->tracker_.Observe(command, step);
  });
  Check("private field", [](T* t) {
    Command command;
    command.mutable_input()->mutable_key()->set_key_code('a');
    command.mutable_output()->set_consumed(true);
    TypingLogFixTracker::Step step = t->NextStep();
    step.private_input = true;
    t->tracker_.Observe(command, step);
  });
  Check("idle minute", [](T* t) {
    t->now_ += TypingLogFixTracker::kIdleLimit;
    Command command;
    command.mutable_input()->mutable_key()->add_modifier_keys(KeyEvent::SHIFT);
    command.mutable_output()->set_consumed(false);
    t->tracker_.Observe(command, t->NextStep());
  });
  Check("converter deleted text", [](T* t) {
    Command command;
    command.mutable_input()->mutable_key()->set_special_key(
        KeyEvent::BACKSPACE);
    command.mutable_output()->set_consumed(true);
    command.mutable_output()->mutable_deletion_range()->set_offset(-1);
    command.mutable_output()->mutable_deletion_range()->set_length(1);
    t->tracker_.Observe(command, t->NextStep());
  });
  Check("caret inside a commit", [](T* t) {
    Command command;
    command.mutable_input()->mutable_key()->set_special_key(KeyEvent::ENTER);
    command.mutable_output()->set_consumed(true);
    command.mutable_output()->mutable_result()->set_value("「」");
    command.mutable_output()->mutable_result()->set_cursor_offset(-1);
    t->tracker_.Observe(command, t->NextStep());
  });
  Check("key also passed on", [](T* t) {
    Command command;
    command.mutable_input()->mutable_key()->set_key_code('a');
    command.mutable_output()->set_consumed(true);
    command.mutable_output()->set_pass_key_to_application(true);
    t->tracker_.Observe(command, t->NextStep());
  });
}

TEST_F(TypingLogFixTrackerTest, LessThanAMinuteBetweenKeysKeepsCounting) {
  Commit("漢字", {11});
  now_ += TypingLogFixTracker::kIdleLimit - absl::Seconds(2);
  Backspaces(2);
  EXPECT_THAT(Compose(), ElementsAre(11));
}

TEST_F(TypingLogFixTrackerTest, OnlyTheLastCommitsAreRemembered) {
  Commit("漢字", {11});
  for (size_t i = 0; i < TypingLogFixTracker::kMaxCommits; ++i) {
    Commit("を");
  }
  Backspaces(20);
  EXPECT_THAT(Compose(), IsEmpty());
}

TEST_F(TypingLogFixTrackerTest, ReconvertedLoggedWordIsRevertedAtTheCommit) {
  EXPECT_THAT(SessionCommandStep(SessionCommand::CONVERT_REVERSE, true, 21),
              IsEmpty());
  EXPECT_TRUE(tracker_.reconversion_pending());
  EXPECT_THAT(Compose("かんじ"), IsEmpty());  // Still choosing.
  EXPECT_THAT(Commit("感じ", {22}), ElementsAre(21));
  EXPECT_FALSE(tracker_.reconversion_pending());
  // The new choice is counted like any commit.
  EXPECT_TRUE(tracker_.counting());
}

TEST_F(TypingLogFixTrackerTest, CancelledReconversionKeepsTheEntry) {
  SessionCommandStep(SessionCommand::CONVERT_REVERSE, true, 21);
  Command cancel;
  cancel.mutable_input()->mutable_key()->set_special_key(KeyEvent::ESCAPE);
  cancel.mutable_output()->set_consumed(true);
  EXPECT_THAT(tracker_.Observe(cancel, NextStep()), IsEmpty());
  EXPECT_FALSE(tracker_.reconversion_pending());
  EXPECT_THAT(Commit("漢字"), IsEmpty());
}

TEST_F(TypingLogFixTrackerTest, CancelledReconversionCommitsTheSameText) {
  SessionCommandStep(SessionCommand::CONVERT_REVERSE, true, 21);
  Command cancel;
  cancel.mutable_input()->mutable_key()->set_special_key(KeyEvent::ESCAPE);
  cancel.mutable_output()->set_consumed(true);
  cancel.mutable_output()->mutable_result()->set_value("漢字");
  TypingLogFixTracker::Step step = NextStep();
  step.result_is_reconverted_text = true;  // Nothing new was logged.
  EXPECT_THAT(tracker_.Observe(cancel, step), IsEmpty());
  EXPECT_FALSE(tracker_.reconversion_pending());
}

TEST_F(TypingLogFixTrackerTest, TheSameWordChosenAgainIsLoggedOnce) {
  SessionCommandStep(SessionCommand::CONVERT_REVERSE, true, 21);
  Command command;
  command.mutable_input()->mutable_key()->set_special_key(KeyEvent::ENTER);
  command.mutable_output()->set_consumed(true);
  command.mutable_output()->mutable_result()->set_value("漢字");
  TypingLogFixTracker::Step step = NextStep({22});
  step.result_is_reconverted_text = true;
  EXPECT_THAT(tracker_.Observe(command, step), ElementsAre(21));
}

TEST_F(TypingLogFixTrackerTest, ReconversionOfOtherTextRevertsNothing) {
  SessionCommandStep(SessionCommand::CONVERT_REVERSE, true, 0);
  EXPECT_FALSE(tracker_.reconversion_pending());
  EXPECT_THAT(Commit("感じ"), IsEmpty());
}

// A second reconversion, of text that is not a recent entry, before the first
// one ended: the first entry is not reverted by the commit that follows.
TEST_F(TypingLogFixTrackerTest, ALaterReconversionOfOtherTextReplacesTheFirst) {
  SessionCommandStep(SessionCommand::CONVERT_REVERSE, true, 21);
  EXPECT_TRUE(tracker_.reconversion_pending());
  SessionCommandStep(SessionCommand::CONVERT_REVERSE, true, 0);
  EXPECT_FALSE(tracker_.reconversion_pending());
  EXPECT_THAT(Commit("感じ"), IsEmpty());

  SessionCommandStep(SessionCommand::CONVERT_REVERSE, true, 21);
  SessionCommandStep(SessionCommand::CONVERT_REVERSE, true, 31);
  EXPECT_EQ(tracker_.reconverted_id(), 31);
  EXPECT_THAT(Commit("感じ"), ElementsAre(31));
}

TEST_F(TypingLogFixTrackerTest, ReconversionStopsCounting) {
  Commit("漢字", {11});
  SessionCommandStep(SessionCommand::CONVERT_REVERSE, true, 0);
  EXPECT_FALSE(tracker_.counting());
}

TEST_F(TypingLogFixTrackerTest, ReconversionCommittedByAClickIsAChoiceToo) {
  SessionCommandStep(SessionCommand::CONVERT_REVERSE, true, 21);
  EXPECT_THAT(SessionCommandStep(SessionCommand::SUBMIT, false, 0, "感じ"),
              ElementsAre(21));
  EXPECT_FALSE(tracker_.counting());  // But the click stops counting.
}

TEST_F(TypingLogFixTrackerTest, ReconversionInAPrivateFieldRevertsNothing) {
  SessionCommandStep(SessionCommand::CONVERT_REVERSE, true, 21);
  Command command;
  command.mutable_input()->mutable_key()->set_special_key(KeyEvent::ENTER);
  command.mutable_output()->set_consumed(true);
  command.mutable_output()->mutable_result()->set_value("感じ");
  TypingLogFixTracker::Step step = NextStep();
  step.private_input = true;
  EXPECT_THAT(tracker_.Observe(command, step), IsEmpty());
  EXPECT_FALSE(tracker_.reconversion_pending());
}

}  // namespace
}  // namespace session
}  // namespace mozc

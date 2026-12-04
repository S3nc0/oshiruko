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

// English mode at the session level: switching, settings, passwords and the
// state of the Japanese side.

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/match.h"
#include "absl/strings/string_view.h"
#include "absl/time/civil_time.h"
#include "absl/time/time.h"
#include "base/clock_mock.h"
#include "base/file/temp_dir.h"
#include "base/file_util.h"
#include "composer/table.h"
#include "config/config_handler.h"
#include "engine/engine.h"
#include "engine/mock_data_engine_factory.h"
#include "english/english_engine_loader.h"
#include "english/english_handler.h"
#include "english/learned_words.h"
#include "protocol/candidate_window.pb.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "session/english_next_word_service.h"
#include "session/ime_context.h"
#include "session/session.h"
#include "session/zenz_live_corrector.h"
#include "testing/gmock.h"
#include "testing/gunit.h"
#include "testing/log_capture.h"
#include "testing/mozctest.h"

namespace mozc {
namespace session {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using Key = commands::KeyEvent;
using Cmd = commands::SessionCommand;

// Stands in for the English next-word scorer, so that no test starts one.
class NoModel final : public ZenzClient {
 public:
  bool IsAvailable() const override { return false; }
  ZenzLiveResponse Convert(const ZenzLiveRequest& request) override {
    return ZenzLiveResponse();
  }
};

class SessionEnglishTest : public testing::TestWithTempUserProfile {
 protected:
  SessionEnglishTest()
      : directory_(testing::MakeTempDirectoryOrDie()),
        loader_(FileUtil::JoinPath(directory_.path(), "words.txt"),
                FileUtil::JoinPath(directory_.path(), "personal.txt")),
        learned_(FileUtil::JoinPath(directory_.path(), "learned.db")) {}

  void SetUp() override {
    ASSERT_OK(FileUtil::SetContents(
        FileUtil::JoinPath(directory_.path(), "words.txt"),
        "the 100\nthere 90\nthen 80\n"));
    english::EnglishEngineLoader::SetForTesting(&loader_);
    english::LearnedWords::SetForTesting(&learned_);
    EnglishNextWordService::SetClientForTesting(std::make_unique<NoModel>());
    engine_ = MockDataEngineFactory::Create().value();
    session_ = std::make_unique<Session>(*engine_);
    config::ConfigHandler::GetDefaultConfig(&config_);
    config_.set_use_live_conversion(false);
    SetConfig();
    auto table = std::make_shared<composer::Table>();
    table->InitializeWithRequestAndConfig(commands::Request(), config_);
    session_->SetTable(std::move(table));
  }
  void TearDown() override {
    session_.reset();
    EnglishNextWordService::SetClientForTesting(std::make_unique<NoModel>());
    english::EnglishEngineLoader::SetForTesting(nullptr);
    english::LearnedWords::SetForTesting(nullptr);
  }

  void SetConfig() {
    session_->SetConfig(std::make_shared<const config::Config>(config_));
  }

  const commands::Output& SendKey(const Key& key) {
    command_.Clear();
    command_.mutable_input()->set_type(commands::Input::SEND_KEY);
    *command_.mutable_input()->mutable_key() = key;
    *command_.mutable_input()->mutable_context() = context_;
    session_->SendKey(&command_);
    return command_.output();
  }
  // Sends keys the way the macOS client does, with its current mode.
  const commands::Output& Type(absl::string_view text,
                               commands::CompositionMode mode) {
    for (const char c : text) {
      Key key;
      key.set_mode(mode);
      if (c == ' ') {
        key.set_special_key(Key::SPACE);
      } else {
        key.set_key_code(c);
      }
      SendKey(key);
    }
    return command_.output();
  }
  const commands::Output& TypeEnglish(absl::string_view text) {
    return Type(text, commands::ENGLISH);
  }
  const commands::Output& Special(Key::SpecialKey special) {
    Key key;
    key.set_special_key(special);
    return SendKey(key);
  }
  const commands::Output& Command(Cmd::CommandType type, int id = -1) {
    command_.Clear();
    command_.mutable_input()->set_type(commands::Input::SEND_COMMAND);
    command_.mutable_input()->mutable_command()->set_type(type);
    if (id >= 0) {
      command_.mutable_input()->mutable_command()->set_id(id);
    }
    session_->SendCommand(&command_);
    return command_.output();
  }
  const commands::Output& SwitchTo(commands::CompositionMode mode) {
    command_.Clear();
    command_.mutable_input()->set_type(commands::Input::SEND_COMMAND);
    Cmd* command = command_.mutable_input()->mutable_command();
    command->set_type(Cmd::SWITCH_COMPOSITION_MODE);
    command->set_composition_mode(mode);
    session_->SendCommand(&command_);
    return command_.output();
  }
  void StartEnglish() {
    SwitchTo(commands::ENGLISH);
    ASSERT_EQ(command_.output().mode(), commands::ENGLISH);
    loader_.WaitForTesting();
  }

  std::string Preedit() const {
    std::string text;
    for (const auto& segment : command_.output().preedit().segment()) {
      text += segment.value();
    }
    return text;
  }
  std::vector<std::string> Rows() const {
    std::vector<std::string> rows;
    for (const auto& candidate :
         command_.output().candidate_window().candidate()) {
      rows.push_back(candidate.value());
    }
    return rows;
  }
  std::string Result() const { return command_.output().result().value(); }

  TempDirectory directory_;
  english::EnglishEngineLoader loader_;
  english::LearnedWords learned_;
  std::unique_ptr<Engine> engine_;
  std::unique_ptr<Session> session_;
  config::Config config_;
  commands::Context context_;
  commands::Command command_;
};

TEST_F(SessionEnglishTest, TypeChooseAndCommit) {
  StartEnglish();
  EXPECT_EQ(session_->context().state(), ImeContext::DIRECT);
  EXPECT_EQ(TypeEnglish("th").mode(), commands::ENGLISH);
  EXPECT_TRUE(command_.output().consumed());
  EXPECT_EQ(Preedit(), "th");
  EXPECT_THAT(Rows(), ElementsAre("th", "the", "there", "then"));
  TypeEnglish(" ");
  EXPECT_EQ(Result(), "th ");
  EXPECT_FALSE(command_.output().has_preedit());

  TypeEnglish("th");
  Special(Key::DOWN);
  Special(Key::DOWN);
  EXPECT_EQ(Special(Key::ENTER).consumed(), true);
  EXPECT_EQ(Result(), "the");
  EXPECT_FALSE(command_.output().pass_key_to_application());

  TypeEnglish("th");
  Special(Key::ENTER);
  EXPECT_EQ(Result(), "th");
  EXPECT_TRUE(command_.output().pass_key_to_application());
  EXPECT_FALSE(Special(Key::ENTER).consumed());
}

// Each ↓ moves the highlight one row, starting at the top row the window
// shows, also when the client asks TestSendKey first.
TEST_F(SessionEnglishTest, DownMovesOneRowFromTheTop) {
  StartEnglish();
  TypeEnglish("th");
  ASSERT_THAT(Rows(), ElementsAre("th", "the", "there", "then"));
  ASSERT_FALSE(command_.output().candidate_window().has_focused_index());
  Key down;
  down.set_special_key(Key::DOWN);
  down.set_mode(commands::ENGLISH);
  for (const uint32_t expected : {0, 1, 2}) {
    commands::Command test;
    test.mutable_input()->set_type(commands::Input::TEST_SEND_KEY);
    *test.mutable_input()->mutable_key() = down;
    session_->TestSendKey(&test);
    EXPECT_TRUE(test.output().consumed());
    SendKey(down);
    EXPECT_EQ(command_.output().candidate_window().focused_index(), expected);
    EXPECT_EQ(Preedit(), "th");
  }
  Special(Key::ENTER);
  EXPECT_EQ(Result(), "there");
  EXPECT_FALSE(command_.output().pass_key_to_application());
}

TEST_F(SessionEnglishTest, SwitchFromJapaneseCommitsTheComposition) {
  Type("aki", commands::HIRAGANA);
  EXPECT_EQ(Preedit(), "あき");
  SwitchTo(commands::ENGLISH);
  EXPECT_EQ(Result(), "あき");
  EXPECT_EQ(command_.output().mode(), commands::ENGLISH);
  EXPECT_TRUE(command_.output().consumed());
  EXPECT_FALSE(command_.output().has_preedit());
  EXPECT_EQ(TypeEnglish("a").preedit().segment(0).value(), "a");
}

TEST_F(SessionEnglishTest, SwitchToJapaneseCommitsTheWord) {
  StartEnglish();
  TypeEnglish("th");
  // What the macOS client sends: OFF, ON, then the mode.
  Special(Key::OFF);
  EXPECT_EQ(Result(), "th");
  EXPECT_EQ(command_.output().mode(), commands::DIRECT);
  EXPECT_TRUE(command_.output().consumed());
  Special(Key::ON);
  EXPECT_EQ(SwitchTo(commands::HIRAGANA).mode(), commands::HIRAGANA);
  Type("aki", commands::HIRAGANA);
  EXPECT_EQ(Preedit(), "あき");
}

TEST_F(SessionEnglishTest, SwitchCommandAloneAlsoCommitsTheWord) {
  StartEnglish();
  TypeEnglish("th");
  SwitchTo(commands::HIRAGANA);
  EXPECT_EQ(Result(), "th");
  EXPECT_EQ(command_.output().mode(), commands::HIRAGANA);
  Type("aki", commands::HIRAGANA);
  EXPECT_EQ(Preedit(), "あき");
}

// Keys bound for direct input in the keymap still win.
TEST_F(SessionEnglishTest, DirectInputKeyBindings) {
  StartEnglish();
  TypeEnglish("th");
  Key key;
  key.set_mode(commands::ENGLISH);
  key.set_special_key(Key::KANJI);
  SendKey(key);
  EXPECT_EQ(Result(), "th");
  EXPECT_TRUE(command_.output().consumed());
  EXPECT_EQ(command_.output().mode(), commands::HIRAGANA);
  EXPECT_EQ(session_->context().state(), ImeContext::PRECOMPOSITION);
  Type("aki", commands::HIRAGANA);
  EXPECT_EQ(Preedit(), "あき");
}

TEST_F(SessionEnglishTest, ConverterRestart) {
  // The client replays ON with its last mode to the new session, then the keys
  // of the open word.
  Key on;
  on.set_special_key(Key::ON);
  on.set_mode(commands::ENGLISH);
  EXPECT_EQ(SendKey(on).mode(), commands::ENGLISH);
  EXPECT_TRUE(command_.output().consumed());
  TypeEnglish("th");
  EXPECT_EQ(Preedit(), "th");

  // Even without the replay the next key starts English mode.
  session_ = std::make_unique<Session>(*engine_);
  SetConfig();
  EXPECT_EQ(TypeEnglish("t").mode(), commands::ENGLISH);
  EXPECT_EQ(Preedit(), "t");
}

TEST_F(SessionEnglishTest, SuggestionsOff) {
  config_.set_english_suggestions(false);
  SetConfig();
  EXPECT_EQ(SwitchTo(commands::ENGLISH).mode(), commands::DIRECT);
  EXPECT_EQ(loader_.engine(), nullptr);
  // A client that does not know the new setting yet.
  TypeEnglish("t");
  EXPECT_EQ(command_.output().mode(), commands::DIRECT);
  EXPECT_TRUE(command_.output().pass_key_to_application());
  EXPECT_FALSE(command_.output().has_preedit());
  EXPECT_FALSE(command_.output().has_result());
}

TEST_F(SessionEnglishTest, SuggestionsTurnedOffInsideAWord) {
  StartEnglish();
  TypeEnglish("th");
  config_.set_english_suggestions(false);
  SetConfig();
  TypeEnglish("e");
  EXPECT_EQ(Result(), "th");
  EXPECT_TRUE(command_.output().pass_key_to_application());
  EXPECT_EQ(command_.output().mode(), commands::DIRECT);
}

TEST_F(SessionEnglishTest, PasswordField) {
  StartEnglish();
  context_.set_input_field_type(commands::Context::PASSWORD);
  EXPECT_FALSE(TypeEnglish("t").consumed());
  EXPECT_FALSE(command_.output().has_preedit());
  EXPECT_FALSE(command_.output().has_candidate_window());
}

TEST_F(SessionEnglishTest, CursorBehindALetter) {
  StartEnglish();
  context_.set_cursor_behind_letter(true);
  EXPECT_FALSE(TypeEnglish("t").consumed());
  context_.Clear();
  EXPECT_TRUE(TypeEnglish("t").consumed());
}

// Completion and spelling do not use personal history, so they stay on.
TEST_F(SessionEnglishTest, IncognitoAndHistoryLevels) {
  config_.set_incognito_mode(true);
  config_.set_history_learning_level(config::Config::NO_HISTORY);
  SetConfig();
  context_.set_is_private_input(true);
  StartEnglish();
  TypeEnglish("th");
  EXPECT_THAT(Rows(), ElementsAre("th", "the", "there", "then"));
}

TEST_F(SessionEnglishTest, Commands) {
  StartEnglish();
  TypeEnglish("th");
  Command(Cmd::HIGHLIGHT_CANDIDATE, 2);
  EXPECT_EQ(command_.output().candidate_window().focused_index(), 2);
  Command(Cmd::SELECT_CANDIDATE, 1);
  EXPECT_EQ(command_.output().candidate_window().focused_index(), 1);
  EXPECT_EQ(Preedit(), "th");
  Command(Cmd::SUBMIT_CANDIDATE, 99);
  EXPECT_EQ(Preedit(), "th");
  EXPECT_FALSE(command_.output().has_result());
  Command(Cmd::SUBMIT_CANDIDATE, 2);
  EXPECT_EQ(Result(), "there");

  TypeEnglish("th");
  Command(Cmd::SUBMIT);
  EXPECT_EQ(Result(), "th");

  for (const Cmd::CommandType type : {Cmd::REVERT, Cmd::RESET_CONTEXT}) {
    TypeEnglish("th");
    Command(type);
    EXPECT_FALSE(command_.output().has_result());
    EXPECT_FALSE(command_.output().has_preedit());
    EXPECT_EQ(command_.output().mode(), commands::ENGLISH);
  }
}

// Timers started in Japanese mode may fire after the switch.
TEST_F(SessionEnglishTest, LateJapaneseTimersAreIgnored) {
  StartEnglish();
  TypeEnglish("th");
  for (const Cmd::CommandType type :
       {Cmd::APPLY_LIVE_CONVERSION, Cmd::APPLY_ZENZ_LIVE_CORRECTION,
        Cmd::RESUME_COMMAND_SEQUENCE}) {
    EXPECT_FALSE(Command(type).consumed());
    EXPECT_FALSE(command_.output().has_result());
  }
  TypeEnglish("e");
  EXPECT_EQ(Preedit(), "the");
}

TEST_F(SessionEnglishTest, TestSendKeyChangesNothing) {
  StartEnglish();
  TypeEnglish("t");
  const auto test = [this](const Key& key) {
    commands::Command command;
    command.mutable_input()->set_type(commands::Input::TEST_SEND_KEY);
    *command.mutable_input()->mutable_key() = key;
    session_->TestSendKey(&command);
    return command.output().consumed();
  };
  Key key;
  key.set_key_code('h');
  EXPECT_TRUE(test(key));
  TypeEnglish("h");
  EXPECT_EQ(Preedit(), "th");
  TypeEnglish(" ");
  key.set_key_code('5');
  EXPECT_FALSE(test(key));
}

TEST_F(SessionEnglishTest, LearningIsOffByDefault) {
  StartEnglish();
  TypeEnglish("then then then ");
  EXPECT_THAT(learned_.Complete(""), IsEmpty());
}

TEST_F(SessionEnglishTest, LearnsCommittedWords) {
  config_.set_english_learn_words(true);
  SetConfig();
  StartEnglish();
  TypeEnglish("Then ");
  EXPECT_THAT(learned_.Complete(""), ElementsAre("then"));
  TypeEnglish("th");
  EXPECT_THAT(Rows(), ElementsAre("th", "then", "the", "there"));
  // Every way out of a word counts once.
  Special(Key::ENTER);
  EXPECT_THAT(learned_.Complete(""), ElementsAre("then"));
  TypeEnglish("th");
  Command(Cmd::SUBMIT);
  EXPECT_THAT(learned_.Complete(""), ElementsAre("then"));
  TypeEnglish("th");
  Special(Key::OFF);
  EXPECT_THAT(learned_.Complete(""), ElementsAre("th", "then"));

  // A word that the client cleared was not committed here.
  StartEnglish();
  TypeEnglish("there");
  Command(Cmd::REVERT);
  EXPECT_THAT(learned_.Complete(""), ElementsAre("th", "then"));
}

// Oshiruko: English mode logs no typed or suggested word at --v=2, with
// learning on: complete, fix, learn and commit.
TEST_F(SessionEnglishTest, VerboseLogsHoldNoTypedText) {
  ASSERT_OK(FileUtil::SetContents(
      FileUtil::JoinPath(directory_.path(), "words.txt"),
      "qzxjvalpha 100\nqzxjvbeta 90\n"));
  config_.set_english_learn_words(true);
  SetConfig();
  testing::ScopedLogCapture logs(/*verbose_level=*/2);
  StartEnglish();
  TypeEnglish("qzxjv");
  EXPECT_THAT(Rows(), ElementsAre("qzxjv", "qzxjvalpha", "qzxjvbeta"));
  Special(Key::DOWN);
  Special(Key::DOWN);
  Special(Key::ENTER);
  EXPECT_EQ(Result(), "qzxjvalpha");
  TypeEnglish(" qzxjvgamma ");
  EXPECT_EQ(Result(), "qzxjvgamma ");
  TypeEnglish("qzxjvdelta");
  Special(Key::OFF);
  EXPECT_EQ(Result(), "qzxjvdelta");
  EXPECT_THAT(learned_.Complete("qzxjv"), ::testing::Not(IsEmpty()));
  const std::string logged = logs.text();
  EXPECT_FALSE(absl::StrContains(logged, "qzxjv")) << logged;
}

TEST_F(SessionEnglishTest, LearningFollowsThePrivacySettings) {
  config_.set_english_learn_words(true);
  SetConfig();
  StartEnglish();
  TypeEnglish("then ");
  const auto expect = [&](bool used, absl::string_view name) {
    SCOPED_TRACE(name);
    TypeEnglish("th");
    EXPECT_EQ(Rows()[1], used ? "then" : "the");
    Command(Cmd::REVERT);
    TypeEnglish("there ");
    EXPECT_THAT(learned_.Complete(""), ElementsAre("then"));
  };

  context_.set_is_private_input(true);
  expect(false, "private input");
  context_.Clear();

  config_.set_incognito_mode(true);
  SetConfig();
  expect(false, "incognito");
  config_.set_incognito_mode(false);

  config_.set_history_learning_level(config::Config::READ_ONLY);
  SetConfig();
  expect(true, "read only");

  config_.set_history_learning_level(config::Config::NO_HISTORY);
  SetConfig();
  expect(false, "no history");
  config_.set_history_learning_level(config::Config::DEFAULT_HISTORY);

  config_.set_english_learn_words(false);
  SetConfig();
  expect(false, "learning off");

  // The field turned into a password field inside a word.
  config_.set_english_learn_words(true);
  SetConfig();
  TypeEnglish("there");
  context_.set_input_field_type(commands::Context::PASSWORD);
  TypeEnglish(" ");
  EXPECT_EQ(Result(), "there");
  EXPECT_THAT(learned_.Complete(""), ElementsAre("then"));
}

// Without ENGLISH nothing of English mode exists.
TEST_F(SessionEnglishTest, PlainDirectInputIsUntouched) {
  Special(Key::OFF);
  EXPECT_EQ(command_.output().mode(), commands::DIRECT);
  EXPECT_FALSE(Type("t", commands::DIRECT).consumed());
  EXPECT_EQ(command_.output().mode(), commands::DIRECT);
  EXPECT_EQ(loader_.engine(), nullptr);
}


// Smart rows and the calculator's list follow the same switches as word
// completions, and are never learned. ClockMock is UTC.
class SessionEnglishSmartTest : public SessionEnglishTest {
 protected:
  SessionEnglishSmartTest()
      : clock_(absl::FromCivil(absl::CivilSecond(2026, 12, 4, 7, 45, 30),
                               absl::UTCTimeZone())) {}

  const commands::Output& Poll(uint32_t generation) {
    command_.Clear();
    command_.mutable_input()->set_type(commands::Input::SEND_COMMAND);
    Cmd* command = command_.mutable_input()->mutable_command();
    command->set_type(Cmd::APPLY_ENGLISH_NEXT_WORD);
    command->set_live_conversion_generation(generation);
    session_->SendCommand(&command_);
    return command_.output();
  }

  ScopedClockMock clock_;
};

TEST_F(SessionEnglishSmartTest, RowsAndKeys) {
  StartEnglish();
  TypeEnglish("today");
  EXPECT_THAT(Rows(), ElementsAre("today", "December 4, 2026",
                                  "4 December 2026", "2026-12-04", "12/4/2026",
                                  "2026/12/04"));
  EXPECT_FALSE(command_.output().candidate_window().has_focused_index());
  TypeEnglish(" ");
  EXPECT_EQ(Result(), "today ");
  TypeEnglish("now");
  EXPECT_THAT(Rows(), ElementsAre("now", "7:45 AM", "07:45"));
  // The first Tab highlights the typed word, the second the first smart row.
  Special(Key::TAB);
  Special(Key::TAB);
  Special(Key::ENTER);
  EXPECT_EQ(Result(), "7:45 AM");
  EXPECT_FALSE(command_.output().pass_key_to_application());
  // Mouse.
  TypeEnglish("arrow");
  Command(Cmd::SUBMIT_CANDIDATE, 3);
  EXPECT_EQ(Result(), "↑");
}

TEST_F(SessionEnglishSmartTest, CalculationListClosesLikeNextWords) {
  StartEnglish();
  TypeEnglish("12*3=");
  const commands::Output& output = command_.output();
  EXPECT_TRUE(output.consumed());
  EXPECT_TRUE(output.pass_key_to_application());
  EXPECT_FALSE(output.has_result());
  EXPECT_FALSE(output.has_preedit());
  EXPECT_THAT(Rows(), ElementsAre("36"));
  EXPECT_FALSE(output.candidate_window().candidate(0).ai_chosen());
  EXPECT_EQ(output.mode(), commands::ENGLISH);
  // The 5 s close of an unused list.
  ASSERT_TRUE(output.has_callback());
  EXPECT_EQ(output.callback().session_command().type(),
            Cmd::APPLY_ENGLISH_NEXT_WORD);
  EXPECT_EQ(output.callback().session_command().live_conversion_generation(),
            english::EnglishHandler::kCalculationGeneration);
  EXPECT_EQ(output.callback().delay_millisec(), 5000);
  Poll(english::EnglishHandler::kCalculationGeneration);
  EXPECT_TRUE(command_.output().consumed());
  EXPECT_FALSE(command_.output().has_candidate_window());
  // An entered list stays.
  TypeEnglish(" 2*4=");
  Special(Key::TAB);
  Poll(english::EnglishHandler::kCalculationGeneration);
  EXPECT_FALSE(command_.output().consumed());
  Special(Key::ENTER);
  EXPECT_EQ(Result(), "8");
  // A click elsewhere: the client sends REVERT.
  TypeEnglish(" 2*5=");
  Command(Cmd::REVERT);
  EXPECT_FALSE(command_.output().has_candidate_window());
  TypeEnglish("=");
  EXPECT_FALSE(command_.output().has_candidate_window());
  // No request to the model: "=" is no next-word key.
  Key equals;
  equals.set_key_code('=');
  command_.Clear();
  command_.mutable_input()->set_type(commands::Input::TEST_SEND_KEY);
  *command_.mutable_input()->mutable_key() = equals;
  EXPECT_EQ(session_->EnglishNextWordContextLength(command_.input()), 0);
}

// Oshiruko: the client sends RESET_CONTEXT when the caret may have moved
// without a key (a click, another field or app); "=" then opens nothing.
TEST_F(SessionEnglishSmartTest, CaretMoveForgetsTheExpression) {
  StartEnglish();
  TypeEnglish("12*3");
  Command(Cmd::RESET_CONTEXT);
  EXPECT_FALSE(command_.output().has_candidate_window());
  TypeEnglish("=");
  EXPECT_FALSE(command_.output().has_candidate_window());
  EXPECT_FALSE(command_.output().has_callback());
  // Keys after the move start a new expression.
  TypeEnglish(" 2*3=");
  EXPECT_THAT(Rows(), ElementsAre("6"));
}

// Oshiruko: big results are exact integers, not %.8g.
TEST_F(SessionEnglishSmartTest, CalculationShowsExactIntegers) {
  StartEnglish();
  TypeEnglish("123456789*10=");
  EXPECT_THAT(Rows(), ElementsAre("1234567890"));
  TypeEnglish(" 10^15+1=");
  EXPECT_THAT(Rows(), ElementsAre("1000000000000001"));
}

TEST_F(SessionEnglishSmartTest, FollowTheSwitchesOfWordCompletions) {
  // Setting off: plain direct input, nothing at all.
  config_.set_english_suggestions(false);
  SetConfig();
  TypeEnglish("date");
  EXPECT_EQ(command_.output().mode(), commands::DIRECT);
  EXPECT_FALSE(command_.output().has_candidate_window());
  TypeEnglish("12*3=");
  EXPECT_FALSE(command_.output().has_candidate_window());
  EXPECT_FALSE(command_.output().has_callback());

  // Password field: no word, no list.
  config_.set_english_suggestions(true);
  SetConfig();
  StartEnglish();
  context_.set_input_field_type(commands::Context::PASSWORD);
  EXPECT_FALSE(TypeEnglish("date").consumed());
  EXPECT_FALSE(command_.output().has_candidate_window());
  EXPECT_FALSE(TypeEnglish("12*3=").consumed());
  EXPECT_FALSE(command_.output().has_candidate_window());
  context_.Clear();

  // A field that became a password field by SWITCH_INPUT_FIELD_TYPE.
  TypeEnglish(" 1+2");
  command_.Clear();
  command_.mutable_input()->set_type(commands::Input::SEND_COMMAND);
  command_.mutable_input()->mutable_command()->set_type(
      Cmd::SWITCH_INPUT_FIELD_TYPE);
  command_.mutable_input()->mutable_context()->set_input_field_type(
      commands::Context::PASSWORD);
  session_->SendCommand(&command_);
  EXPECT_FALSE(TypeEnglish("=").consumed());
  EXPECT_FALSE(command_.output().has_candidate_window());
  EXPECT_FALSE(TypeEnglish("now").consumed());
  command_.Clear();
  command_.mutable_input()->set_type(commands::Input::SEND_COMMAND);
  command_.mutable_input()->mutable_command()->set_type(
      Cmd::SWITCH_INPUT_FIELD_TYPE);
  command_.mutable_input()->mutable_context()->set_input_field_type(
      commands::Context::NORMAL);
  session_->SendCommand(&command_);

  // Incognito, private input and no history: shown like completions.
  config_.set_incognito_mode(true);
  config_.set_history_learning_level(config::Config::NO_HISTORY);
  SetConfig();
  context_.set_is_private_input(true);
  Special(Key::ENTER);
  TypeEnglish("now");
  EXPECT_THAT(Rows(), ElementsAre("now", "7:45 AM", "07:45"));
  Command(Cmd::REVERT);
  TypeEnglish("1+1=");
  EXPECT_THAT(Rows(), ElementsAre("2"));
}

TEST_F(SessionEnglishSmartTest, NeverLearned) {
  config_.set_english_learn_words(true);
  SetConfig();
  StartEnglish();
  // Every way to choose a smart row or a result.
  TypeEnglish("today");
  Special(Key::TAB);
  Special(Key::TAB);
  Special(Key::ENTER);
  EXPECT_EQ(Result(), "December 4, 2026");
  TypeEnglish(" month");
  Special(Key::DOWN);
  TypeEnglish("2");
  EXPECT_EQ(Result(), "December");
  TypeEnglish(" year");
  Command(Cmd::SUBMIT_CANDIDATE, 1);
  EXPECT_EQ(Result(), "2026");
  TypeEnglish(" 6*7=");
  Special(Key::TAB);
  Special(Key::ENTER);
  EXPECT_EQ(Result(), "42");
  TypeEnglish(" 6*8=");
  Command(Cmd::SUBMIT_CANDIDATE, 0);
  EXPECT_EQ(Result(), "48");
  EXPECT_THAT(learned_.Complete(""), IsEmpty());
  // The typed word itself is learned as before.
  TypeEnglish(" then ");
  EXPECT_THAT(learned_.Complete(""), ElementsAre("then"));
}

}  // namespace
}  // namespace session
}  // namespace mozc

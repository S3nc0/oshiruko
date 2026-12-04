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


// English next-word suggestions at the session level, with a fake model in
// place of the English scorer: requests, polling, dropping stale answers, the
// keys while the list is open, and the cases where the model must not be
// asked. No process is started and no real text is used.

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/time/clock.h"
#include "absl/time/time.h"
#include "base/file/temp_dir.h"
#include "base/file_util.h"
#include "composer/table.h"
#include "config/config_handler.h"
#include "engine/engine.h"
#include "engine/mock_data_engine_factory.h"
#include "english/english_engine_loader.h"
#include "english/learned_words.h"
#include "protocol/candidate_window.pb.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "session/english_next_word_service.h"
#include "session/session.h"
#include "session/zenz_text_privacy_analyzer.h"
#include "session/zenz_live_corrector.h"
#include "testing/gmock.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc {
namespace session {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using Key = commands::KeyEvent;
using Cmd = commands::SessionCommand;

// What the fake model saw and how it answers.
struct FakeModel {
  std::mutex mu;
  std::condition_variable cv;
  std::vector<std::string> prompts;
  std::string answer = " much\n well\nly\n so\n more";
  // Holds every answer until `released`, or until the request is cancelled.
  bool block = false;
  bool released = false;
  int cancelled = 0;

  std::vector<std::string> Prompts() {
    std::lock_guard<std::mutex> lock(mu);
    return prompts;
  }
  void Release() {
    std::lock_guard<std::mutex> lock(mu);
    released = true;
    cv.notify_all();
  }
};

class FakeClient final : public ZenzClient {
 public:
  explicit FakeClient(std::shared_ptr<FakeModel> model)
      : model_(std::move(model)) {}

  bool IsAvailable() const override { return true; }

  ZenzLiveResponse Convert(const ZenzLiveRequest& request) override {
    ScopedInterrupt interrupt(*this, [model = model_] {
      std::lock_guard<std::mutex> lock(model->mu);
      model->cv.notify_all();
    });
    std::unique_lock<std::mutex> lock(model_->mu);
    model_->prompts.push_back(request.prompt);
    ZenzLiveResponse response;
    response.generation = request.generation;
    if (model_->block) {
      model_->cv.wait(lock, [this] {
        return model_->released || IsCancelRequested() || IsStopRequested();
      });
      if (!model_->released) {
        ++model_->cancelled;
        response.debug = "cancelled";
        return response;
      }
    }
    response.ok = true;
    response.value = model_->answer;
    return response;
  }

 private:
  std::shared_ptr<FakeModel> model_;
};

class SessionEnglishNextWordTest : public testing::TestWithTempUserProfile {
 protected:
  SessionEnglishNextWordTest()
      : directory_(testing::MakeTempDirectoryOrDie()),
        loader_(FileUtil::JoinPath(directory_.path(), "words.txt"),
                FileUtil::JoinPath(directory_.path(), "personal.txt")),
        learned_(FileUtil::JoinPath(directory_.path(), "learned.db")),
        model_(std::make_shared<FakeModel>()) {}

  void SetUp() override {
    ASSERT_OK(FileUtil::SetContents(
        FileUtil::JoinPath(directory_.path(), "words.txt"),
        "the 100\nmuch 90\nwell 80\nso 70\nmore 60\nvery 50\nhow 40\n"));
    english::EnglishEngineLoader::SetForTesting(&loader_);
    english::LearnedWords::SetForTesting(&learned_);
    EnglishNextWordService::SetClientForTesting(
        std::make_unique<FakeClient>(model_));
    engine_ = MockDataEngineFactory::Create().value();
    session_ = std::make_unique<Session>(*engine_);
    config::ConfigHandler::GetDefaultConfig(&config_);
    config_.set_use_live_conversion(false);
    SetConfig();
    auto table = std::make_shared<composer::Table>();
    table->InitializeWithRequestAndConfig(commands::Request(), config_);
    session_->SetTable(std::move(table));
    SwitchToEnglish();
    loader_.WaitForTesting();
  }
  void TearDown() override {
    model_->Release();
    session_.reset();
    // Joins the worker before the fake model goes away.
    EnglishNextWordService::SetClientForTesting(
        std::make_unique<FakeClient>(std::make_shared<FakeModel>()));
    english::EnglishEngineLoader::SetForTesting(nullptr);
    english::LearnedWords::SetForTesting(nullptr);
  }

  void SetConfig() {
    session_->SetConfig(std::make_shared<const config::Config>(config_));
  }
  void SwitchToEnglish() {
    command_.Clear();
    command_.mutable_input()->set_type(commands::Input::SEND_COMMAND);
    Cmd* command = command_.mutable_input()->mutable_command();
    command->set_type(Cmd::SWITCH_COMPOSITION_MODE);
    command->set_composition_mode(commands::ENGLISH);
    session_->SendCommand(&command_);
  }

  const commands::Output& SendKey(const Key& key) {
    command_.Clear();
    command_.mutable_input()->set_type(commands::Input::SEND_KEY);
    *command_.mutable_input()->mutable_key() = key;
    command_.mutable_input()->mutable_key()->set_mode(commands::ENGLISH);
    *command_.mutable_input()->mutable_context() = context_;
    session_->SendKey(&command_);
    return command_.output();
  }
  const commands::Output& Type(absl::string_view text) {
    for (const char c : text) {
      Key key;
      if (c == ' ') {
        key.set_special_key(Key::SPACE);
      } else {
        key.set_key_code(c);
      }
      SendKey(key);
    }
    return command_.output();
  }
  const commands::Output& Special(Key::SpecialKey special,
                                  std::vector<Key::ModifierKey> modifiers = {}) {
    Key key;
    key.set_special_key(special);
    for (const Key::ModifierKey modifier : modifiers) {
      key.add_modifier_keys(modifier);
    }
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
  // Sends `callback` the way the client's timer does.
  const commands::Output& RunCallback(const Cmd& callback) {
    command_.Clear();
    command_.mutable_input()->set_type(commands::Input::SEND_COMMAND);
    *command_.mutable_input()->mutable_command() = callback;
    session_->SendCommand(&command_);
    return command_.output();
  }
  // The poll command of the last output.
  Cmd PollCommand() const {
    EXPECT_TRUE(command_.output().has_callback());
    const Cmd& callback = command_.output().callback().session_command();
    EXPECT_EQ(callback.type(), Cmd::APPLY_ENGLISH_NEXT_WORD);
    return callback;
  }
  // Polls like the client until the list or the end of the request.
  const commands::Output& Poll() {
    for (int i = 0; i < 400; ++i) {
      if (!command_.output().consumed() || !command_.output().has_callback()) {
        break;
      }
      RunCallback(PollCommand());
      if (command_.output().has_candidate_window()) {
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return command_.output();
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
  // Types `text` behind `before` (what the app reports before the cursor)
  // and waits for the list.
  void ShowList(absl::string_view before, absl::string_view text) {
    context_.set_zenz_preceding_text(std::string(before));
    Type(text);
    context_.clear_zenz_preceding_text();
    Poll();
    ASSERT_THAT(Rows(), ElementsAre("much", "well", "so"));
  }

  TempDirectory directory_;
  english::EnglishEngineLoader loader_;
  english::LearnedWords learned_;
  std::shared_ptr<FakeModel> model_;
  std::unique_ptr<Engine> engine_;
  std::unique_ptr<Session> session_;
  config::Config config_;
  commands::Context context_;
  commands::Command command_;
};

TEST_F(SessionEnglishNextWordTest, SuggestsAfterASpace) {
  context_.set_zenz_preceding_text("Thank you ");
  Type("very");
  EXPECT_THAT(model_->Prompts(), IsEmpty());
  Type(" ");
  // The word goes in at once; the model is asked on the side.
  EXPECT_EQ(Result(), "very ");
  EXPECT_TRUE(command_.output().consumed());
  EXPECT_FALSE(command_.output().has_candidate_window());
  EXPECT_EQ(command_.output().callback().delay_millisec(), 24);

  Poll();
  EXPECT_THAT(model_->Prompts(), ElementsAre("Thank you very"));
  EXPECT_THAT(Rows(), ElementsAre("much", "well", "so"));
  const commands::CandidateWindow& window = command_.output().candidate_window();
  for (const auto& candidate : window.candidate()) {
    EXPECT_TRUE(candidate.ai_chosen());
    EXPECT_FALSE(candidate.annotation().has_shortcut());
  }
  EXPECT_FALSE(window.has_focused_index());
  EXPECT_EQ(window.category(), commands::SUGGESTION);
  EXPECT_FALSE(command_.output().has_preedit());
  EXPECT_FALSE(command_.output().has_result());
  EXPECT_EQ(command_.output().mode(), commands::ENGLISH);
  // The list closes by itself later.
  EXPECT_EQ(command_.output().callback().delay_millisec(), 5000);
}

TEST_F(SessionEnglishNextWordTest, SpaceWithNothingTypedStillGoesToTheApp) {
  context_.set_zenz_preceding_text("Thank you very");
  Type(" ");
  // The client must see the callback, so the output is consumed; the space
  // itself is the application's.
  EXPECT_TRUE(command_.output().consumed());
  EXPECT_TRUE(command_.output().pass_key_to_application());
  EXPECT_FALSE(command_.output().has_result());
  Poll();
  EXPECT_THAT(model_->Prompts(), ElementsAre("Thank you very"));
  EXPECT_THAT(Rows(), ElementsAre("much", "well", "so"));
}

TEST_F(SessionEnglishNextWordTest, AfterPunctuationTheSpaceComesWithTheWord) {
  model_->answer = " how\nhow\n so";
  Type("well,");
  EXPECT_EQ(Result(), "well,");
  Poll();
  EXPECT_THAT(model_->Prompts(), ElementsAre("well,"));
  EXPECT_THAT(Rows(), ElementsAre("how", "so"));
  Special(Key::TAB);
  Special(Key::ENTER);
  EXPECT_EQ(Result(), " how");
}

TEST_F(SessionEnglishNextWordTest, WithoutAppTextOnlyTheTypedWord) {
  Type("very ");
  Poll();
  EXPECT_THAT(model_->Prompts(), ElementsAre("very"));
}

TEST_F(SessionEnglishNextWordTest, ChooseWithTabOrDownThenEnterOrNumber) {
  ShowList("Thank you ", "very ");
  Special(Key::TAB);
  EXPECT_EQ(command_.output().candidate_window().focused_index(), 0);
  EXPECT_EQ(command_.output().candidate_window().category(),
            commands::PREDICTION);
  EXPECT_EQ(
      command_.output().candidate_window().candidate(2).annotation().shortcut(),
      "3");
  Special(Key::TAB);
  Special(Key::ENTER);
  EXPECT_EQ(Result(), "well");
  // No space after it, and Enter is not passed on.
  EXPECT_FALSE(command_.output().pass_key_to_application());
  EXPECT_FALSE(command_.output().has_candidate_window());

  ShowList("Thank you ", "very ");
  Special(Key::DOWN);
  Type("3");
  EXPECT_EQ(Result(), "so");

  ShowList("Thank you ", "very ");
  Special(Key::DOWN);
  Type("7");  // No such row.
  EXPECT_FALSE(command_.output().has_result());
  EXPECT_THAT(Rows(), ElementsAre("much", "well", "so"));
  Special(Key::UP);
  EXPECT_EQ(command_.output().candidate_window().focused_index(), 2);
}

TEST_F(SessionEnglishNextWordTest, Click) {
  ShowList("Thank you ", "very ");
  Command(Cmd::SUBMIT_CANDIDATE, 1);
  EXPECT_EQ(Result(), "well");

  ShowList("Thank you ", "very ");
  Command(Cmd::SELECT_CANDIDATE, 2);
  EXPECT_EQ(command_.output().candidate_window().focused_index(), 2);
  EXPECT_FALSE(command_.output().has_result());
}

// Letter, Space, Enter with nothing highlighted, Esc: never a suggestion, and
// the key does what it does without a list.
TEST_F(SessionEnglishNextWordTest, OtherKeysNeverCommitASuggestion) {
  ShowList("Thank you ", "very ");
  Type("s");
  EXPECT_FALSE(command_.output().has_result());
  EXPECT_EQ(command_.output().preedit().segment(0).value(), "s");
  EXPECT_THAT(Rows(), ElementsAre("s", "so"));  // The word's own rows.
  Type("o ");
  EXPECT_EQ(Result(), "so ");

  for (const Key::SpecialKey special :
       {Key::ENTER, Key::ESCAPE, Key::BACKSPACE, Key::LEFT, Key::UP}) {
    ShowList("Thank you ", "very ");
    Special(special);
    EXPECT_FALSE(command_.output().has_result()) << special;
    EXPECT_TRUE(command_.output().consumed()) << special;
    EXPECT_TRUE(command_.output().pass_key_to_application()) << special;
    EXPECT_FALSE(command_.output().has_candidate_window()) << special;
    EXPECT_FALSE(command_.output().has_preedit()) << special;
  }

  ShowList("Thank you ", "very ");
  Type(" ");
  EXPECT_FALSE(command_.output().has_result());
  EXPECT_TRUE(command_.output().pass_key_to_application());
  EXPECT_FALSE(command_.output().has_candidate_window());

  // Digits are text until the list is entered.
  ShowList("Thank you ", "very ");
  Type("2");
  EXPECT_FALSE(command_.output().has_result());
  EXPECT_TRUE(command_.output().pass_key_to_application());
  // A word right behind the digit would be part of it ("2very"): no request.
  Type("very ");
  EXPECT_FALSE(command_.output().has_callback());
  Type(" ");

  // Shift+Tab before entering goes to the application too.
  ShowList("Thank you ", "very ");
  Special(Key::TAB, {Key::SHIFT});
  EXPECT_FALSE(command_.output().has_result());
  EXPECT_TRUE(command_.output().pass_key_to_application());

  // In the list, Esc only leaves it.
  ShowList("Thank you ", "very ");
  Special(Key::TAB);
  Special(Key::ESCAPE);
  EXPECT_FALSE(command_.output().has_result());
  EXPECT_FALSE(command_.output().pass_key_to_application());
  EXPECT_FALSE(command_.output().has_candidate_window());
}

TEST_F(SessionEnglishNextWordTest, ModifierAloneKeepsTheList) {
  ShowList("Thank you ", "very ");
  Key shift;
  shift.add_modifier_keys(Key::SHIFT);
  SendKey(shift);
  EXPECT_FALSE(command_.output().consumed());
  Special(Key::TAB);
  EXPECT_EQ(command_.output().candidate_window().focused_index(), 0);
}

TEST_F(SessionEnglishNextWordTest, AnswerAfterTheTextChangedIsDropped) {
  model_->block = true;
  context_.set_zenz_preceding_text("Thank you ");
  Type("very ");
  const Cmd poll = PollCommand();
  RunCallback(poll);
  EXPECT_TRUE(command_.output().consumed());  // Still waiting.
  EXPECT_FALSE(command_.output().has_candidate_window());

  // A key before the answer: the request is stale and cancelled.
  Type("s");
  model_->Release();
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  RunCallback(poll);
  EXPECT_FALSE(command_.output().consumed());
  EXPECT_FALSE(command_.output().has_candidate_window());
  EXPECT_EQ(command_.output().preedit().segment_size(), 0);
}

TEST_F(SessionEnglishNextWordTest, LateAnswerOfAReplacedRequestIsDropped) {
  context_.set_zenz_preceding_text("Thank you ");
  Type("very ");
  const Cmd first = PollCommand();
  Type("much ");
  const Cmd second = PollCommand();
  EXPECT_NE(first.live_conversion_generation(),
            second.live_conversion_generation());
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  RunCallback(first);
  EXPECT_FALSE(command_.output().consumed());
  EXPECT_FALSE(command_.output().has_candidate_window());
  RunCallback(second);
  if (!command_.output().has_candidate_window()) {
    Poll();
  }
  EXPECT_THAT(Rows(), ElementsAre("much", "well", "so"));
}

TEST_F(SessionEnglishNextWordTest, CommandsDropThePendingRequest) {
  for (const Cmd::CommandType type :
       {Cmd::RESET_CONTEXT, Cmd::REVERT, Cmd::SUBMIT, Cmd::TURN_OFF_IME}) {
    model_->block = true;
    Type("very ");
    const Cmd poll = PollCommand();
    Command(type);
    model_->Release();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    if (type == Cmd::TURN_OFF_IME) {
      // Out of English mode the poll is not English mode's any more.
      EXPECT_FALSE(RunCallback(poll).has_candidate_window());
      SwitchToEnglish();
    } else {
      EXPECT_FALSE(RunCallback(poll).consumed()) << type;
    }
    std::lock_guard<std::mutex> lock(model_->mu);
    model_->block = false;
    model_->released = false;
  }
}

TEST_F(SessionEnglishNextWordTest, KeysDoNotWaitForTheModel) {
  model_->block = true;
  context_.set_zenz_preceding_text("Thank you ");
  const absl::Time start = absl::Now();
  Type("very ");
  Type("much ");
  Type("so ");
  EXPECT_LT(absl::Now() - start, absl::Milliseconds(200));
  EXPECT_EQ(Result(), "so ");
}

TEST_F(SessionEnglishNextWordTest, GivesUpAfterOneSecond) {
  model_->block = true;
  Type("very ");
  const absl::Time start = absl::Now();
  Poll();
  EXPECT_GE(absl::Now() - start, absl::Milliseconds(990));
  EXPECT_LT(absl::Now() - start, absl::Seconds(3));
  EXPECT_FALSE(command_.output().consumed());
  EXPECT_FALSE(command_.output().has_candidate_window());
  EXPECT_FALSE(command_.output().has_callback());
}

TEST_F(SessionEnglishNextWordTest, UnusedListClosesAndEnteredListStays) {
  ShowList("Thank you ", "very ");
  const Cmd close = PollCommand();
  RunCallback(close);
  EXPECT_TRUE(command_.output().consumed());
  EXPECT_FALSE(command_.output().has_candidate_window());

  ShowList("Thank you ", "very ");
  const Cmd keep = PollCommand();
  Special(Key::TAB);
  RunCallback(keep);
  EXPECT_FALSE(command_.output().consumed());
  Special(Key::ENTER);
  EXPECT_EQ(Result(), "much");
}

TEST_F(SessionEnglishNextWordTest, NoRowsNoWindow) {
  model_->answer = " zzz\nly\n";
  Type("very ");
  Poll();
  EXPECT_FALSE(command_.output().consumed());
  EXPECT_FALSE(command_.output().has_candidate_window());
}

TEST_F(SessionEnglishNextWordTest, NoRequestWhereNoWordFollows) {
  context_.set_zenz_preceding_text("Thank you ");
  Type(" ");  // Two spaces.
  context_.clear_zenz_preceding_text();
  Type("3 ");  // After a digit.
  Type("x");
  Special(Key::ENTER);
  Type("name@there.");  // An address.
  Type("a/b ");         // A path.
  EXPECT_THAT(model_->Prompts(), IsEmpty());
  EXPECT_FALSE(command_.output().has_callback());
}

// Password fields, incognito and private input, and the setting: the model
// gets nothing, and the client is not asked for text.
TEST_F(SessionEnglishNextWordTest, PrivacyNothingReachesTheModel) {
  Key space;
  space.set_special_key(Key::SPACE);
  space.set_mode(commands::ENGLISH);
  commands::Input input;
  *input.mutable_key() = space;

  const auto expect_nothing = [&](absl::string_view what) {
    *input.mutable_context() = context_;
    EXPECT_EQ(session_->EnglishNextWordContextLength(input), 0) << what;
    context_.set_zenz_preceding_text("Thank you ");
    Type("very ");
    context_.clear_zenz_preceding_text();
    EXPECT_FALSE(command_.output().has_callback()) << what;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_THAT(model_->Prompts(), IsEmpty()) << what;
  };

  *input.mutable_context() = context_;
  EXPECT_EQ(session_->EnglishNextWordContextLength(input), 128);

  context_.set_input_field_type(commands::Context::PASSWORD);
  expect_nothing("password");
  context_.clear_input_field_type();

  context_.set_is_private_input(true);
  expect_nothing("private");
  context_.clear_is_private_input();

  config_.set_incognito_mode(true);
  SetConfig();
  expect_nothing("incognito");
  config_.set_incognito_mode(false);
  SetConfig();

  // Text the Zenz filter calls sensitive: no request at all.
  context_.set_zenz_preceding_text("mail me at someone@example.com ");
  Type("then ");
  context_.clear_zenz_preceding_text();
  EXPECT_FALSE(command_.output().has_callback());
  EXPECT_THAT(model_->Prompts(), IsEmpty());

  // Only Space and punctuation ask for text.
  Key letter;
  letter.set_key_code('a');
  letter.set_mode(commands::ENGLISH);
  *input.mutable_key() = letter;
  EXPECT_EQ(session_->EnglishNextWordContextLength(input), 0);

  config_.set_english_suggestions(false);
  SetConfig();
  *input.mutable_key() = space;
  Type("very ");
  EXPECT_FALSE(command_.output().has_callback());
  EXPECT_EQ(session_->EnglishNextWordContextLength(input), 0);
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  EXPECT_THAT(model_->Prompts(), IsEmpty());
}

// The filter sees the typed word and the text across the boundary too, not
// only the app text before it.
TEST_F(SessionEnglishNextWordTest, PrivacySensitiveTypedWordOrBoundary) {
  struct TestCase {
    const char* before;
    const char* typed;
  };
  const TestCase cases[] = {
      // Only the typed word is sensitive; the app text is clean or missing.
      {"Here is my ", "password "},
      {"", "password "},
      {"Here is the ", "apikey "},
      {"This is a ", "secret "},
      // Sensitive only across the boundary.
      {"Send it with Bearer", " "},
      {"Visit example.", "com "},
  };
  for (const TestCase& test : cases) {
    SCOPED_TRACE(absl::StrCat(test.before, "|", test.typed));
    // The app text alone passes the filter.
    EXPECT_FALSE(ZenzTextPrivacyAnalyzer()
                     .Analyze(test.before, ZenzTextPrivacyPolicy::kContext)
                     .sensitive());
    context_.set_zenz_preceding_text(test.before);
    Type(test.typed);
    context_.clear_zenz_preceding_text();
    EXPECT_FALSE(command_.output().has_callback());
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_THAT(model_->Prompts(), IsEmpty());
    Command(Cmd::REVERT);
  }
}

// A typed word with a digit never asks, as it never gets completions.
TEST_F(SessionEnglishNextWordTest, NoRequestAfterAWordWithADigit) {
  for (const char* typed : {"route66 ", "abc1,", "3rd "}) {
    SCOPED_TRACE(typed);
    context_.set_zenz_preceding_text("Take the ");
    Type(typed);
    context_.clear_zenz_preceding_text();
    EXPECT_FALSE(command_.output().has_callback());
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_THAT(model_->Prompts(), IsEmpty());
    Command(Cmd::REVERT);
  }
  // A clean word still asks.
  context_.set_zenz_preceding_text("Take the ");
  Type("route ");
  EXPECT_TRUE(command_.output().has_callback());
}

// A field that became a password field by command, not only by the key's
// context, gets no request either.
TEST_F(SessionEnglishNextWordTest, PasswordFieldFromSwitchInputFieldType) {
  command_.Clear();
  command_.mutable_input()->set_type(commands::Input::SEND_COMMAND);
  command_.mutable_input()->mutable_command()->set_type(
      Cmd::SWITCH_INPUT_FIELD_TYPE);
  command_.mutable_input()->mutable_context()->set_input_field_type(
      commands::Context::PASSWORD);
  session_->SendCommand(&command_);

  Key space;
  space.set_special_key(Key::SPACE);
  space.set_mode(commands::ENGLISH);
  commands::Input input;
  *input.mutable_key() = space;
  EXPECT_EQ(session_->EnglishNextWordContextLength(input), 0);
  context_.set_zenz_preceding_text("Thank you ");
  Type("very ");
  EXPECT_FALSE(command_.output().has_callback());
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  EXPECT_THAT(model_->Prompts(), IsEmpty());

  // Back to a normal field.
  command_.Clear();
  command_.mutable_input()->set_type(commands::Input::SEND_COMMAND);
  command_.mutable_input()->mutable_command()->set_type(
      Cmd::SWITCH_INPUT_FIELD_TYPE);
  command_.mutable_input()->mutable_context()->set_input_field_type(
      commands::Context::NORMAL);
  session_->SendCommand(&command_);
  EXPECT_EQ(session_->EnglishNextWordContextLength(input), 128);
}

// Shortcuts never ask for the text before the cursor; Shift does.
TEST_F(SessionEnglishNextWordTest, ShortcutsDoNotAsk) {
  commands::Input input;
  Key* key = input.mutable_key();
  key->set_mode(commands::ENGLISH);
  key->set_special_key(Key::SPACE);
  key->add_modifier_keys(Key::CTRL);
  EXPECT_EQ(session_->EnglishNextWordContextLength(input), 0);
  key->clear_modifier_keys();
  key->add_modifier_keys(Key::ALT);
  EXPECT_EQ(session_->EnglishNextWordContextLength(input), 0);
  key->clear_special_key();
  key->set_key_code(',');
  EXPECT_EQ(session_->EnglishNextWordContextLength(input), 0);
  key->clear_modifier_keys();
  key->set_key_code('!');
  key->add_modifier_keys(Key::SHIFT);
  EXPECT_EQ(session_->EnglishNextWordContextLength(input), 128);
  key->clear_modifier_keys();
  key->clear_key_code();
  key->set_special_key(Key::SPACE);
  key->add_modifier_keys(Key::SHIFT);
  EXPECT_EQ(session_->EnglishNextWordContextLength(input), 128);
}

// Leaving English mode with OFF, or turning the setting off, stops the
// running request at once.
TEST_F(SessionEnglishNextWordTest, OffAndSettingOffCancelThePendingRequest) {
  const auto wait_for_cancel = [&](int expected) {
    for (int i = 0; i < 200; ++i) {
      {
        std::lock_guard<std::mutex> lock(model_->mu);
        if (model_->cancelled >= expected) {
          return true;
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
  };
  model_->block = true;
  Type("very ");
  ASSERT_TRUE(command_.output().has_callback());
  for (int i = 0; i < 200 && model_->Prompts().empty(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  Special(Key::OFF);
  EXPECT_TRUE(wait_for_cancel(1));

  SwitchToEnglish();
  Type("very ");
  ASSERT_TRUE(command_.output().has_callback());
  for (int i = 0; i < 200 && model_->Prompts().size() < 2; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  config_.set_english_suggestions(false);
  SetConfig();
  Type("a");
  EXPECT_TRUE(wait_for_cancel(2));
}

TEST(EnglishNextWordServiceTest, OnlyTheLatestGenerationGetsAnAnswer) {
  auto model = std::make_shared<FakeModel>();
  EnglishNextWordService::SetClientForTesting(
      std::make_unique<FakeClient>(model));
  EnglishNextWordService& service = EnglishNextWordService::Get();
  model->block = true;
  const uint32_t first = service.Submit("one");
  const uint32_t second = service.Submit("two");
  EXPECT_NE(first, second);
  model->Release();
  for (int i = 0; i < 200; ++i) {
    // An older poll must neither get the answer nor take it away.
    EXPECT_FALSE(service.TakeResult(first).has_value());
    if (std::optional<ZenzLiveResponse> response = service.TakeResult(second);
        response.has_value()) {
      EXPECT_TRUE(response->ok);
      EXPECT_EQ(response->generation, second);
      EnglishNextWordService::SetClientForTesting(
          std::make_unique<FakeClient>(std::make_shared<FakeModel>()));
      return;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  FAIL() << "no answer";
}

TEST(EnglishNextWordServiceTest, CancelDropsTheAnswer) {
  auto model = std::make_shared<FakeModel>();
  model->block = true;
  EnglishNextWordService::SetClientForTesting(
      std::make_unique<FakeClient>(model));
  EnglishNextWordService& service = EnglishNextWordService::Get();
  const uint32_t generation = service.Submit("one");
  for (int i = 0; i < 200 && model->Prompts().empty(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  service.Cancel(generation);
  for (int i = 0; i < 200; ++i) {
    {
      std::lock_guard<std::mutex> lock(model->mu);
      if (model->cancelled > 0) {
        break;
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  {
    std::lock_guard<std::mutex> lock(model->mu);
    EXPECT_EQ(model->cancelled, 1);
  }
  EXPECT_FALSE(service.TakeResult(generation).has_value());
  EnglishNextWordService::SetClientForTesting(
      std::make_unique<FakeClient>(std::make_shared<FakeModel>()));
}

}  // namespace
}  // namespace session
}  // namespace mozc

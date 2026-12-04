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

// Time of one whole key in English mode: SessionHandler::EvalCommand with the
// real word list and the OSS dictionary, without the connection between the
// processes and without drawing. Prints percentiles. Not part of the regression
// run: a busy Mac would make it fail.
//
//   bazelisk test --config=oss_macos --macos_cpus=arm64 -c opt \
//     --test_output=all //session:session_english_benchmark_test

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/string_view.h"
#include "absl/time/clock.h"
#include "absl/time/time.h"
#include "base/file_util.h"
#include "data_manager/oss/oss_data_manager.h"
#include "engine/engine.h"
#include "english/english_engine.h"
#include "english/english_engine_loader.h"
#include "english/word_index.h"
#include "ipc/ipc.h"
#include "ipc/ipc_test_util.h"
#include "protocol/commands.pb.h"
#include "session/english_next_word_service.h"
#include "session/session_handler.h"
#include "session/zenz_live_corrector.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc {
namespace {

// No next-word model: Space must never reach the installed English scorer.
class NoModel final : public session::ZenzClient {
 public:
  bool IsAvailable() const override { return false; }
  session::ZenzLiveResponse Convert(
      const session::ZenzLiveRequest& request) override {
    return session::ZenzLiveResponse();
  }
};

class SessionEnglishBenchmark : public testing::TestWithTempUserProfile {
 protected:
  void SetUp() override {
    session::EnglishNextWordService::SetClientForTesting(
        std::make_unique<NoModel>());
  }
  void TearDown() override {
    session::EnglishNextWordService::SetClientForTesting(
        std::make_unique<NoModel>());
  }
};

// Prints the percentiles and returns the 99th.
absl::Duration Report(absl::string_view name,
                      std::vector<absl::Duration> times) {
  std::sort(times.begin(), times.end());
  const absl::Duration percentile_99 = times[times.size() * 99 / 100];
  std::cout << name << ": " << times.size() << " times, typical "
            << times[times.size() / 2] << ", 99% under " << percentile_99
            << ", slowest " << times.back() << std::endl;
  return percentile_99;
}

TEST_F(SessionEnglishBenchmark, EveryKey) {
  const absl::StatusOr<std::string> path = testing::GetSourceFile(
      {"data", "english", "generated", "frequency_dictionary_en_82_765.txt"});
  if (!path.ok()) {
    GTEST_SKIP() << "Run tools/english/prepare_word_list.sh first.";
  }
  const absl::StatusOr<std::string> data = FileUtil::GetContents(*path);
  ASSERT_TRUE(data.ok());
  std::vector<english::Word> words = english::ParseFrequencyList(*data);
  std::sort(words.begin(), words.end(),
            [](const auto& a, const auto& b) { return a.count > b.count; });
  words.resize(std::min<size_t>(words.size(), 20000));

  english::EnglishEngineLoader loader(*path, "");
  english::EnglishEngineLoader::SetForTesting(&loader);
  auto engine = Engine::CreateEngine(std::make_unique<oss::OssDataManager>());
  ASSERT_TRUE(engine.ok());
  {
    SessionHandler handler(*std::move(engine));
    commands::Command command;
    command.mutable_input()->set_type(commands::Input::CREATE_SESSION);
    ASSERT_TRUE(handler.EvalCommand(&command));
    const uint64_t id = command.output().id();

    const auto send = [&](const commands::KeyEvent& key) {
      command.Clear();
      command.mutable_input()->set_type(commands::Input::SEND_KEY);
      command.mutable_input()->set_id(id);
      *command.mutable_input()->mutable_key() = key;
      const absl::Time begin = absl::Now();
      const bool ok = handler.EvalCommand(&command);
      const absl::Duration time = absl::Now() - begin;
      EXPECT_TRUE(ok);
      EXPECT_EQ(command.output().mode(), commands::ENGLISH);
      return time;
    };

    commands::KeyEvent key;
    key.set_mode(commands::ENGLISH);
    key.set_special_key(commands::KeyEvent::ON);
    std::cout << "first key (starts loading): " << send(key) << std::endl;
    const absl::Time begin = absl::Now();
    loader.WaitForTesting();
    std::cout << "word list ready after " << absl::Now() - begin << std::endl;

    std::vector<absl::Duration> times;
    size_t windows = 0;
    // Every prefix of each word, then a typo of every fourth word.
    for (size_t i = 0; i < words.size() * 5 / 4; ++i) {
      std::string typed =
          i < words.size() ? words[i].text : words[(i - words.size()) * 4].text;
      if (i >= words.size() && typed.size() >= 4) {
        std::swap(typed[1], typed[2]);
      }
      for (const char c : typed) {
        key.clear_special_key();
        key.set_key_code(c);
        times.push_back(send(key));
        windows += command.output().has_candidate_window();
      }
      key.clear_key_code();
      key.set_special_key(commands::KeyEvent::SPACE);
      times.push_back(send(key));
      EXPECT_EQ(command.output().result().value(), typed + " ");
    }
    std::cout << windows << " keys with a list" << std::endl;
    EXPECT_GT(windows, times.size() / 2);
    EXPECT_LT(Report("SendKey", std::move(times)), absl::Milliseconds(10));
  }
  english::EnglishEngineLoader::SetForTesting(nullptr);
}

// The words that bring smart rows (docs/design/english-mode.md) and arithmetic
// expressions ending in "=", typed key by key, each followed by Space. It
// uses no smart-row interface, so the same keys can be timed on a tree
// without them for a comparison.
TEST_F(SessionEnglishBenchmark, SmartRowsAndCalculation) {
  const absl::StatusOr<std::string> path = testing::GetSourceFile(
      {"data", "english", "generated", "frequency_dictionary_en_82_765.txt"});
  if (!path.ok()) {
    GTEST_SKIP() << "Run tools/english/prepare_word_list.sh first.";
  }
  english::EnglishEngineLoader loader(*path, "");
  english::EnglishEngineLoader::SetForTesting(&loader);
  auto engine = Engine::CreateEngine(std::make_unique<oss::OssDataManager>());
  ASSERT_TRUE(engine.ok());
  {
    SessionHandler handler(*std::move(engine));
    commands::Command command;
    command.mutable_input()->set_type(commands::Input::CREATE_SESSION);
    ASSERT_TRUE(handler.EvalCommand(&command));
    const uint64_t id = command.output().id();
    const auto send = [&](const commands::KeyEvent& key) {
      command.Clear();
      command.mutable_input()->set_type(commands::Input::SEND_KEY);
      command.mutable_input()->set_id(id);
      *command.mutable_input()->mutable_key() = key;
      const absl::Time begin = absl::Now();
      EXPECT_TRUE(handler.EvalCommand(&command));
      return absl::Now() - begin;
    };

    commands::KeyEvent key;
    key.set_mode(commands::ENGLISH);
    key.set_special_key(commands::KeyEvent::ON);
    send(key);
    loader.WaitForTesting();

    constexpr absl::string_view kTexts[] = {
        "date",     "today",    "tomorrow",  "yesterday", "time",
        "now",      "day",      "weekday",   "month",     "year",
        "arrow",    "degree",   "copyright", "trademark", "tm",
        "registered", "euro",   "yen",       "pound",     "plusminus",
        "times",    "divide",   "check",     "dash",      "ellipsis",
        "section",  "bullet",   "12*3=",     "(2+3)/4=",  "1+2*3-4/5="};
    std::vector<absl::Duration> times;
    std::vector<absl::Duration> last_letters;
    std::vector<absl::Duration> equals;
    size_t windows = 0;
    for (int round = 0; round < 200; ++round) {
      for (const absl::string_view text : kTexts) {
        for (size_t i = 0; i < text.size(); ++i) {
          const char c = text[i];
          key.clear_special_key();
          key.set_key_code(c);
          const absl::Duration time = send(key);
          times.push_back(time);
          if (i + 1 == text.size()) {
            (c == '=' ? equals : last_letters).push_back(time);
            windows += command.output().has_candidate_window();
          }
        }
        key.clear_key_code();
        key.set_special_key(commands::KeyEvent::SPACE);
        times.push_back(send(key));
      }
    }
    std::cout << windows << " of " << last_letters.size() + equals.size()
              << " last keys with a list" << std::endl;
    EXPECT_LT(Report("SendKey, trigger words and expressions", std::move(times)),
              absl::Milliseconds(10));
    EXPECT_LT(Report("last letter of a trigger word", std::move(last_letters)),
              absl::Milliseconds(10));
    EXPECT_LT(Report("\"=\" after an expression", std::move(equals)),
              absl::Milliseconds(10));
  }
  english::EnglishEngineLoader::SetForTesting(nullptr);
}

// Stands in for the English scorer: answers after `delay` unless the request
// is cancelled first, like the real one waiting on its socket.
class SlowModel final : public session::ZenzClient {
 public:
  explicit SlowModel(absl::Duration delay) : delay_(delay) {}
  bool IsAvailable() const override { return true; }
  session::ZenzLiveResponse Convert(
      const session::ZenzLiveRequest& request) override {
    session::ZenzLiveResponse response;
    response.generation = request.generation;
    const absl::Time end = absl::Now() + delay_;
    while (absl::Now() < end) {
      if (IsCancelRequested() || IsStopRequested()) {
        return response;
      }
      absl::SleepFor(absl::Milliseconds(1));
    }
    response.ok = true;
    response.value = " the\n of\n and\n to";
    return response;
  }

 private:
  const absl::Duration delay_;
};

// SendKey while next-word requests are on their way: every Space asks the
// model (30 ms per answer here), and the next letters arrive before it
// answers. For every 50th word the list is waited for, entered and used.
TEST_F(SessionEnglishBenchmark, KeysWhileASuggestionIsPending) {
  const absl::StatusOr<std::string> path = testing::GetSourceFile(
      {"data", "english", "generated", "frequency_dictionary_en_82_765.txt"});
  if (!path.ok()) {
    GTEST_SKIP() << "Run tools/english/prepare_word_list.sh first.";
  }
  const absl::StatusOr<std::string> data = FileUtil::GetContents(*path);
  ASSERT_TRUE(data.ok());
  std::vector<english::Word> words = english::ParseFrequencyList(*data);
  std::sort(words.begin(), words.end(),
            [](const auto& a, const auto& b) { return a.count > b.count; });
  words.resize(std::min<size_t>(words.size(), 5000));

  session::EnglishNextWordService::SetClientForTesting(
      std::make_unique<SlowModel>(absl::Milliseconds(30)));
  english::EnglishEngineLoader loader(*path, "");
  english::EnglishEngineLoader::SetForTesting(&loader);
  auto engine = Engine::CreateEngine(std::make_unique<oss::OssDataManager>());
  ASSERT_TRUE(engine.ok());
  {
    SessionHandler handler(*std::move(engine));
    commands::Command command;
    command.mutable_input()->set_type(commands::Input::CREATE_SESSION);
    ASSERT_TRUE(handler.EvalCommand(&command));
    const uint64_t id = command.output().id();

    std::string text;  // What the app would hold before the cursor.
    const auto send = [&](const commands::KeyEvent& key) {
      command.Clear();
      command.mutable_input()->set_type(commands::Input::SEND_KEY);
      command.mutable_input()->set_id(id);
      *command.mutable_input()->mutable_key() = key;
      if (key.special_key() == commands::KeyEvent::SPACE) {
        command.mutable_input()->mutable_context()->set_zenz_preceding_text(
            text.size() > 128 ? text.substr(text.size() - 128) : text);
      }
      const absl::Time begin = absl::Now();
      EXPECT_TRUE(handler.EvalCommand(&command));
      return absl::Now() - begin;
    };
    const auto run = [&](const commands::SessionCommand& session_command) {
      command.Clear();
      command.mutable_input()->set_type(commands::Input::SEND_COMMAND);
      command.mutable_input()->set_id(id);
      *command.mutable_input()->mutable_command() = session_command;
      const absl::Time begin = absl::Now();
      EXPECT_TRUE(handler.EvalCommand(&command));
      return absl::Now() - begin;
    };

    commands::KeyEvent key;
    key.set_mode(commands::ENGLISH);
    key.set_special_key(commands::KeyEvent::ON);
    send(key);
    loader.WaitForTesting();

    std::vector<absl::Duration> times;
    std::vector<absl::Duration> list_times;
    size_t requests = 0;
    size_t lists = 0;
    for (size_t i = 0; i < words.size(); ++i) {
      const std::string& word = words[i].text;
      for (const char c : word) {
        key.clear_special_key();
        key.set_key_code(c);
        times.push_back(send(key));
      }
      key.clear_key_code();
      key.set_special_key(commands::KeyEvent::SPACE);
      times.push_back(send(key));
      text += word + " ";
      if (!command.output().has_callback()) {
        continue;
      }
      ++requests;
      if (i % 50 != 0) {
        continue;  // The next letter comes before the answer.
      }
      // Wait for the answer the way the client polls.
      commands::SessionCommand poll = command.output().callback().session_command();
      for (int n = 0; n < 100; ++n) {
        absl::SleepFor(absl::Milliseconds(24));
        list_times.push_back(run(poll));
        if (command.output().has_candidate_window() ||
            !command.output().has_callback()) {
          break;
        }
        poll = command.output().callback().session_command();
      }
      if (!command.output().has_candidate_window()) {
        continue;
      }
      ++lists;
      key.set_special_key(commands::KeyEvent::TAB);
      list_times.push_back(send(key));
      key.set_special_key(commands::KeyEvent::ENTER);
      list_times.push_back(send(key));
      EXPECT_EQ(command.output().result().value(), "the");
      key.set_special_key(commands::KeyEvent::SPACE);
      times.push_back(send(key));  // Asks again, after "the".
      text += "the ";
    }
    std::cout << requests << " requests, " << lists << " lists shown"
              << std::endl;
    EXPECT_GT(requests, words.size() / 2);
    EXPECT_GT(lists, 0);
    EXPECT_LT(Report("SendKey with a request pending", std::move(times)),
              absl::Milliseconds(10));
    EXPECT_LT(Report("poll, Tab and Enter of the list", std::move(list_times)),
              absl::Milliseconds(10));
  }
  english::EnglishEngineLoader::SetForTesting(nullptr);
  session::EnglishNextWordService::SetClientForTesting(
      std::make_unique<NoModel>());
}

#ifdef __APPLE__
class AnswerServer : public IPCServer {
 public:
  AnswerServer() : IPCServer("english_benchmark", 10, absl::Seconds(1)) {}
  bool Process(absl::string_view input, std::string* output) override {
    output->assign(1000, 'x');  // About the size of an output with 9 rows.
    return input != "kill";
  }
};

// The connection alone: a new IPCClient for each key, as the real client does,
// over a Mach port. Server and client are threads of this test, so it shows the
// cost of the messages and not of two separately scheduled processes.
TEST_F(SessionEnglishBenchmark, MessageRoundTrip) {
  TestMachPortManager manager;
  AnswerServer server;
  server.SetMachPortManager(&manager);
  server.LoopAndReturn();
  absl::SleepFor(absl::Milliseconds(100));

  const auto call = [&](const std::string& input) {
    IPCClient client("english_benchmark", "");
    client.SetMachPortManager(&manager);
    std::string output;
    return client.Call(input, &output, absl::Seconds(1));
  };
  std::vector<absl::Duration> times;
  for (int i = 0; i < 5000; ++i) {
    const absl::Time begin = absl::Now();
    ASSERT_TRUE(call(std::string(100, 'k')));
    times.push_back(absl::Now() - begin);
  }
  Report("message round trip between two threads", std::move(times));
  call("kill");
  server.Wait();
}
#endif  // __APPLE__

}  // namespace
}  // namespace mozc

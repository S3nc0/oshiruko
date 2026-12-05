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

// Input-flow regression tests for Oshiruko.
//
// Each scenario file in data/test/session/input_flow/ is a key sequence with
// assertions on the preedit, the candidates and the committed text. The
// scenarios run against the real OSS dictionary (the data the installed IME
// uses), not the small mock dictionary of session_handler_scenario_test.
// The scenario syntax is the one of session_handler_tool.h.

#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "absl/flags/declare.h"
#include "absl/flags/flag.h"
#include "absl/flags/reflection.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "base/file_stream.h"
#include "base/file_util.h"
#include "base/system_util.h"
#include "config/config_handler.h"
#include "data_manager/data_manager.h"
#include "engine/engine.h"
#include "engine/engine_interface.h"
#include "protocol/candidate_window.pb.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "rewriter/typing_log_fake_key_store.h"
#include "rewriter/typing_log_key_chooser.h"
#include "rewriter/typing_log_reader.h"
#include "rewriter/typing_log_writer.h"
#include "session/session_handler_test_util.h"
#include "session/session_handler_tool.h"
#include "testing/gmock.h"
#include "testing/gunit.h"
#include "testing/log_capture.h"
#include "testing/mozctest.h"

ABSL_DECLARE_FLAG(bool, use_history_rewriter);

namespace mozc {
namespace {

using ::mozc::session::SessionHandlerInterpreter;
using ::mozc::session::testing::SessionHandlerTestBase;
using ::testing::TestParamInfo;
using ::testing::WithParamInterface;

// The defaults a user gets on a fresh install, except for the AI features:
// the tests must not depend on a running Zenz scorer or on learned history.
void SetFlowTestConfig() {
  config::Config config;
  config::ConfigHandler::GetDefaultConfig(&config);
  config.set_session_keymap(config::Config::KOTOERI);
  config.set_use_live_conversion(false);
  config.set_use_direct_commit(false);
  config.set_direct_commit_key(0);
  config.set_use_zenz_live_correction(false);
  config.set_use_zenz_feedback_learning(false);
  config.set_enable_english_input_exceptions(false);
  // Keep conversion deterministic across runs: no learning from earlier lines.
  config.set_history_learning_level(config::Config::NO_HISTORY);
  config::ConfigHandler::SetConfig(config);
}

absl::StatusOr<std::unique_ptr<EngineInterface>> CreateOssEngine() {
  const std::string data_path =
      testing::GetSourcePath({"data_manager", "oss", "mozc.data"});
  auto data = DataManager::CreateFromFile(data_path, "\xEFMOZC\r\n");
  if (!data.ok()) {
    return data.status();
  }
  auto engine = Engine::CreateEngine(std::move(*data));
  if (!engine.ok()) {
    return engine.status();
  }
  return std::unique_ptr<EngineInterface>(std::move(*engine));
}

// Describes the last server reply in plain text. Release builds redact
// protobuf DebugString(), so a failing scenario would otherwise show nothing.
std::string DescribeOutput(const commands::Output& output) {
  std::string preedit;
  for (const auto& segment : output.preedit().segment()) {
    absl::StrAppend(&preedit, segment.value());
  }
  std::string candidates;
  for (const auto& candidate : output.candidate_window().candidate()) {
    absl::StrAppend(&candidates, candidate.index(), ":", candidate.value(),
                    " ");
  }
  return absl::StrCat("preedit=[", preedit, "] result=[",
                      output.result().value(), "] consumed=",
                      output.has_consumed() ? (output.consumed() ? "true" : "false")
                                            : "unset",
                      " candidates=[", candidates, "]");
}

class InputFlowBase : public SessionHandlerTestBase {
 protected:
  void SetUp() override {
    flagsaver_ = std::make_unique<absl::FlagSaver>();
    absl::SetFlag(&FLAGS_use_history_rewriter, true);
    SessionHandlerTestBase::SetUp();
    SetFlowTestConfig();
    auto engine = CreateOssEngine();
    ASSERT_TRUE(engine.ok()) << engine.status();
    handler_ = std::make_unique<SessionHandlerInterpreter>(std::move(*engine));
  }

  void TearDown() override {
    handler_.reset();
    SessionHandlerTestBase::TearDown();
    flagsaver_.reset();
  }

  // Runs one scenario line, e.g. "SEND_KEY\tSPACE".
  absl::Status Run(const std::string& line) {
    std::vector<std::string> args = handler_->Parse(line);
    if (args.empty()) {
      return absl::OkStatus();
    }
    return handler_->Eval(args);
  }

  std::string Preedit() const {
    std::string preedit;
    for (const auto& segment : handler_->LastOutput().preedit().segment()) {
      absl::StrAppend(&preedit, segment.value());
    }
    return preedit;
  }

  std::unique_ptr<SessionHandlerInterpreter> handler_;
  std::unique_ptr<absl::FlagSaver> flagsaver_;
};

class InputFlowTest : public InputFlowBase,
                      public WithParamInterface<const char*> {
 public:
  static std::string GetTestName(const TestParamInfo<ParamType>& info) {
    return absl::StrReplaceAll(FileUtil::Basename(info.param), {{".", "_"}});
  }
};

// Every file here is one flow. Add new files to the list and to the
// filegroup in data/test/session/input_flow/BUILD.bazel.
const char* kFlowFiles[] = {
#define DATA_DIR "test/session/input_flow/"
    DATA_DIR "japanese_conversion.txt",
    DATA_DIR "mode_switching.txt",
    DATA_DIR "enter.txt",
    DATA_DIR "escape.txt",
    DATA_DIR "space.txt",
    DATA_DIR "undo.txt",
    DATA_DIR "empty_input.txt",
    DATA_DIR "long_input.txt",
#undef DATA_DIR
};

INSTANTIATE_TEST_SUITE_P(InputFlows, InputFlowTest,
                         ::testing::ValuesIn(kFlowFiles),
                         InputFlowTest::GetTestName);

TEST_P(InputFlowTest, RunsScenario) {
  const absl::StatusOr<std::string> path =
      mozc::testing::GetSourceFile({"data", GetParam()});
  ASSERT_TRUE(path.ok()) << path.status();
  handler_->ClearAll();
  InputFileStream input(*path);
  ASSERT_TRUE(input.is_open()) << "cannot open " << *path;
  std::string line;
  int line_number = 0;
  int executed = 0;
  while (std::getline(input, line)) {
    ++line_number;
    SCOPED_TRACE(absl::StrFormat("Scenario: %s [%s:%d]", line, *path,
                                 line_number));
    std::vector<std::string> args = handler_->Parse(line);
    if (args.empty()) {
      continue;
    }
    ++executed;
    const absl::Status status = handler_->Eval(args);
    ASSERT_TRUE(status.ok()) << line << "\n"
                             << status.message() << "\nlast reply: "
                             << DescribeOutput(handler_->LastOutput());
  }
  EXPECT_GE(executed, 10) << *path << " has too few commands to be a flow";
}

// With the candidate window open, the number key N moves the focus to row N of
// the page; Enter then commits that row. This does not hard-code any candidate:
// it compares the key's effect with the candidate list the server sent.
TEST_F(InputFlowBase, NumberKeyFocusesTheMatchingCandidateRow) {
  ASSERT_TRUE(Run("SEND_KEY\tON").ok());
  for (int digit = 1; digit <= 9; ++digit) {
    SCOPED_TRACE(absl::StrCat("digit ", digit));
    ASSERT_TRUE(Run("RESET_CONTEXT").ok());
    ASSERT_TRUE(Run("SWITCH_COMPOSITION_MODE\tHIRAGANA").ok());
    ASSERT_TRUE(Run("SEND_KEYS\tkousei").ok());
    ASSERT_TRUE(Run("SEND_KEY\tSPACE").ok());
    ASSERT_TRUE(Run("SEND_KEY\tSPACE").ok());
    const commands::Output& window = handler_->LastOutput();
    ASSERT_GE(window.candidate_window().candidate_size(), digit)
        << DescribeOutput(window);
    const std::string expected =
        window.candidate_window().candidate(digit - 1).value();

    ASSERT_TRUE(Run(absl::StrCat("SEND_KEYS\t", digit)).ok());
    EXPECT_EQ(Preedit(), expected) << DescribeOutput(handler_->LastOutput());
    EXPECT_TRUE(handler_->LastOutput().result().value().empty())
        << "a number key must not commit by itself";

    ASSERT_TRUE(Run("SEND_KEY\tENTER").ok());
    EXPECT_EQ(handler_->LastOutput().result().value(), expected);
    EXPECT_EQ(Preedit(), "");
  }
}

// A number key outside the candidate window is an ordinary character.
TEST_F(InputFlowBase, NumberKeyWithoutCandidateWindowTypesADigit) {
  ASSERT_TRUE(Run("SEND_KEY\tON").ok());
  ASSERT_TRUE(Run("SWITCH_COMPOSITION_MODE\tHIRAGANA").ok());
  ASSERT_TRUE(Run("SEND_KEYS\t7").ok());
  EXPECT_EQ(Preedit(), "７");
  EXPECT_FALSE(handler_->LastOutput().has_candidate_window());
}

// No log line carries typed text, also at --v=2: type, convert, resize,
// move through the candidates, commit, undo and predict with the real
// dictionary and history learning on, and look for the typed text in
// everything that was logged. The candidate window client and server are
// tested in renderer/renderer_server_test.cc, English mode in
// session_english_test.cc; tools/check_log_privacy.py checks the code.
TEST_F(InputFlowBase, VerboseLogsHoldNoTypedText) {
  testing::ScopedLogCapture logs(/*verbose_level=*/2);
  for (const char* line : {
           // With history learning on, so that the learning code runs too.
           "SET_CONFIG\thistory_learning_level\tDEFAULT_HISTORY",
           "SEND_KEY\tON",
           "SWITCH_COMPOSITION_MODE\tHIRAGANA",
           "SEND_KEYS\tkishanokishagakishadekita",
           "SEND_KEY\tSPACE",
           "SEND_KEY\tShift Right",
           "SEND_KEY\tShift Left",
           "SEND_KEY\tRight",
           "SEND_KEY\tSPACE",
           "SEND_KEY\tDOWN",
           "SEND_KEY\tENTER",
           "UNDO_OR_REWIND",
           "SEND_KEY\tENTER",
           "SEND_KEYS\tkishano",
           "SEND_KEY\tTAB",
           "SEND_KEY\tENTER",
           "SEND_KEYS\tnihyakugojuu",
           "SEND_KEY\tSPACE",
           "SEND_KEY\tENTER",
       }) {
    ASSERT_TRUE(Run(line).ok()) << line;
  }
  const std::string logged = logs.text();
  // --v=2 was on: the converter logs sizes, and learning ran.
  EXPECT_TRUE(absl::StrContains(logged, "key chars")) << logged;
  EXPECT_TRUE(absl::StrContains(logged, "An entry has been inserted"))
      << logged;
  for (const absl::string_view typed :
       {"kisha", "きしゃ", "貴社", "記者", "汽車", "できた", "出来た",
        "にひゃく", "二百五十"}) {
    EXPECT_FALSE(absl::StrContains(logged, typed)) << typed << "\n" << logged;
  }
}

// The opt-in typing log, from key presses to the file in the (temporary)
// profile. The filters are tested in rewriter/typing_log_rewriter_test.cc.
class TypingLogFlowTest : public InputFlowBase {
 protected:
  void SetUp() override {
    InputFlowBase::SetUp();
    handler_.reset();  // This fixture talks to the session handler directly.
    // The engine's typing log keeps its keys here, never in a keychain.
    typing_log::SetDefaultKeyStoreFactoryForTesting([keys = keys_] {
      return std::make_unique<typing_log::FakeKeyStore>(keys);
    });
    auto engine = CreateOssEngine();
    ASSERT_TRUE(engine.ok()) << engine.status();
    client_ =
        std::make_unique<session::SessionHandlerTool>(std::move(*engine));
    ASSERT_TRUE(client_->CreateSession());
    dir_ = FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(),
                              "typing_log");
    SetLearning(config::Config::DEFAULT_HISTORY, /*incognito=*/false);
    SendSpecialKey(commands::KeyEvent::ON);
  }

  void TearDown() override {
    client_.reset();
    typing_log::SetDefaultKeyStoreFactoryForTesting(nullptr);
    InputFlowBase::TearDown();
  }

  void Enable() {
    ASSERT_TRUE(FileUtil::CreateDirectory(dir_).ok());
    ASSERT_TRUE(
        FileUtil::SetContents(FileUtil::JoinPath(dir_, "ENABLED"), "").ok());
  }

  void SetLearning(config::Config::HistoryLearningLevel level,
                   bool incognito) {
    config::Config config = config::ConfigHandler::GetCopiedConfig();
    config.set_history_learning_level(level);
    config.set_incognito_mode(incognito);
    commands::Output output;
    ASSERT_TRUE(client_->SetConfig(config, &output));
  }

  // The "keep learning after undo" setting.
  void SetKeepLearningAfterUndo(bool keep) {
    config::Config config = config::ConfigHandler::GetCopiedConfig();
    config.set_preserve_learning_on_commit_undo(keep);
    commands::Output output;
    ASSERT_TRUE(client_->SetConfig(config, &output));
  }

  void SendSpecialKey(commands::KeyEvent::SpecialKey special,
                      const commands::Input& option = {}) {
    commands::KeyEvent key;
    key.set_special_key(special);
    ASSERT_TRUE(client_->SendKeyWithOption(key, option, &output_));
  }

  // Types "kisha", converts it and commits. `context` goes with every key.
  void TypeKisha(const commands::Context& context = {}) {
    commands::Input option;
    *option.mutable_context() = context;
    for (const char c : absl::string_view("kisha")) {
      commands::KeyEvent key;
      key.set_key_code(c);
      ASSERT_TRUE(client_->SendKeyWithOption(key, option, &output_));
    }
    SendSpecialKey(commands::KeyEvent::SPACE, option);
    SendSpecialKey(commands::KeyEvent::ENTER, option);
    ASSERT_FALSE(output_.result().value().empty());
  }

  // All log files together, decrypted. Every line on disk must be a record.
  std::string Log() const {
    TypingLogWriter::FlushAllForTesting();
    typing_log::FakeKeyStore store(keys_);
    typing_log::LogReader reader(&store);
    std::string log;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir_, ec)) {
      if (absl::StartsWith(entry.path().filename().string(), "typing-")) {
        reader.Read(FileUtil::GetContents(entry.path().string()).value_or("?"),
                    &log);
      }
    }
    EXPECT_EQ(reader.counts().plain, 0) << "plain text on disk";
    EXPECT_EQ(reader.counts().damaged, 0);
    return log;
  }

  // Ids of the logged entries and of the revert records, in log order.
  void LoggedIds(std::vector<std::string>* entries,
                 std::vector<std::string>* reverts) const {
    for (absl::string_view line : absl::StrSplit(Log(), '\n')) {
      for (const auto& [prefix, ids] :
           {std::pair{absl::string_view("\"id\":"), entries},
            std::pair{absl::string_view("{\"revert\":"), reverts}}) {
        const size_t pos = line.find(prefix);
        if (pos == absl::string_view::npos) {
          continue;
        }
        absl::string_view rest = line.substr(pos + prefix.size());
        ids->emplace_back(rest.substr(0, rest.find_first_not_of("0123456789")));
      }
    }
  }

  enum class TakeBack { kUndo, kBackspace };

  // Commits, takes the commit back and checks that the log has the entry and
  // exactly one revert record for it.
  void ExpectUndoIsLogged(TakeBack take_back) {
    TypeKisha();
    std::vector<std::string> entries, reverts;
    LoggedIds(&entries, &reverts);
    ASSERT_EQ(entries.size(), 1) << Log();
    EXPECT_TRUE(reverts.empty()) << Log();

    if (take_back == TakeBack::kUndo) {
      Undo();
    } else {
      Backspace();
    }
    entries.clear();
    LoggedIds(&entries, &reverts);
    ASSERT_EQ(entries.size(), 1) << Log();
    EXPECT_THAT(reverts, ::testing::ElementsAre(entries[0])) << Log();
  }

  void Undo() { ASSERT_TRUE(client_->UndoOrRewind(&output_)); }
  // Backspace right after a commit is the Revert command in every keymap.
  void Backspace() { SendSpecialKey(commands::KeyEvent::BACKSPACE); }

  std::shared_ptr<typing_log::FakeKeys> keys_ =
      std::make_shared<typing_log::FakeKeys>();
  std::unique_ptr<session::SessionHandlerTool> client_;
  commands::Output output_;
  std::string dir_;
};

TEST_F(TypingLogFlowTest, OffWithoutEnabledFile) {
  TypeKisha();
  EXPECT_FALSE(FileUtil::FileExists(dir_).ok());
}

TEST_F(TypingLogFlowTest, LogsCommitUndoAndClear) {
  Enable();
  TypeKisha();
  EXPECT_TRUE(absl::StrContains(
      Log(), absl::StrCat("\"reading\":\"きしゃ\",\"output\":\"",
                          output_.result().value(), "\"")))
      << Log();
  EXPECT_FALSE(absl::StrContains(Log(), "revert"));

  ASSERT_TRUE(client_->UndoOrRewind(&output_));
  EXPECT_TRUE(absl::StrContains(Log(), "{\"revert\":")) << Log();

  ASSERT_TRUE(client_->ClearUserHistory());
  EXPECT_EQ(Log(), "");
}

TEST_F(TypingLogFlowTest, UndoIsLoggedWithoutKeptLearning) {
  Enable();
  SetKeepLearningAfterUndo(false);
  ExpectUndoIsLogged(TakeBack::kUndo);
}

TEST_F(TypingLogFlowTest, UndoIsLoggedWithKeptLearning) {
  Enable();
  SetKeepLearningAfterUndo(true);
  ExpectUndoIsLogged(TakeBack::kUndo);
}

TEST_F(TypingLogFlowTest, RevertIsLoggedWithoutKeptLearning) {
  Enable();
  SetKeepLearningAfterUndo(false);
  ExpectUndoIsLogged(TakeBack::kBackspace);
}

TEST_F(TypingLogFlowTest, RevertIsLoggedWithKeptLearning) {
  Enable();
  SetKeepLearningAfterUndo(true);
  ExpectUndoIsLogged(TakeBack::kBackspace);
}

// With "keep learning after undo" on, an undo in a private mode or with the
// log off adds nothing either.
TEST_F(TypingLogFlowTest, PrivateModesWriteNothingWhenKeepingLearning) {
  SetKeepLearningAfterUndo(true);
  TypeKisha();
  Undo();
  TypeKisha();
  Backspace();
  EXPECT_FALSE(FileUtil::FileExists(dir_).ok());  // Off: not even the folder.

  Enable();
  SetLearning(config::Config::DEFAULT_HISTORY, /*incognito=*/true);
  TypeKisha();
  Undo();
  TypeKisha();
  Backspace();
  EXPECT_EQ(Log(), "");

  SetLearning(config::Config::DEFAULT_HISTORY, /*incognito=*/false);
  for (const auto& set_private : {
           +[](commands::Context* c) {
             c->set_input_field_type(commands::Context::PASSWORD);
           },
           +[](commands::Context* c) { c->set_is_private_input(true); },
       }) {
    ASSERT_TRUE(client_->ResetContext());
    commands::Context context;
    set_private(&context);
    commands::Input option;
    *option.mutable_context() = context;
    TypeKisha(context);
    ASSERT_TRUE(client_->UndoOrRewind(&output_));
    TypeKisha(context);
    commands::KeyEvent backspace;
    backspace.set_special_key(commands::KeyEvent::BACKSPACE);
    ASSERT_TRUE(client_->SendKeyWithOption(backspace, option, &output_));
    EXPECT_EQ(Log(), "");
  }

  ASSERT_TRUE(client_->ResetContext());
  TypeKisha();
  EXPECT_NE(Log(), "");  // The steps above would have been logged.
}

TEST_F(TypingLogFlowTest, PrivateModesWriteNothing) {
  Enable();
  SetLearning(config::Config::DEFAULT_HISTORY, /*incognito=*/true);
  TypeKisha();
  ASSERT_TRUE(client_->UndoOrRewind(&output_));
  EXPECT_EQ(Log(), "");

  ASSERT_TRUE(client_->ResetContext());
  SetLearning(config::Config::NO_HISTORY, /*incognito=*/false);
  TypeKisha();
  EXPECT_EQ(Log(), "");

  // What the macOS client sends while Secure Event Input is on.
  ASSERT_TRUE(client_->ResetContext());
  SetLearning(config::Config::DEFAULT_HISTORY, /*incognito=*/false);
  commands::Context context;
  context.set_input_field_type(commands::Context::PASSWORD);
  TypeKisha(context);
  EXPECT_EQ(Log(), "");

  ASSERT_TRUE(client_->ResetContext());
  TypeKisha();
  EXPECT_NE(Log(), "");  // The steps above would have been logged.
}

}  // namespace
}  // namespace mozc

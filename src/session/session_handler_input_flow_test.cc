// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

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
#include "base/clock_mock.h"
#include "base/file_util.h"
#include "base/system_util.h"
#include "base/util.h"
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

  // Later fixes (session/typing_log_fix_tracker.h).

  void SendChar(char c, const commands::Input& option = {}) {
    commands::KeyEvent key;
    key.set_key_code(c);
    ASSERT_TRUE(client_->SendKeyWithOption(key, option, &output_));
  }

  void SendSessionCommand(commands::SessionCommand::CommandType type,
                          absl::string_view text = "") {
    commands::SessionCommand command;
    command.set_type(type);
    if (!text.empty()) {
      command.set_text(text);
    }
    ASSERT_TRUE(client_->SendCommand(command, &output_));
  }

  // The logged word (きしゃ, converted), then "が" committed as typed: one
  // character, so no entry of its own.
  void WordAndOneMore() {
    TypeKisha();
    word_ = output_.result().value();
    for (const char c : absl::string_view("ga")) {
      SendChar(c);
    }
    SendSpecialKey(commands::KeyEvent::ENTER);
    ASSERT_EQ(output_.result().value(), "が");
  }

  // Backspaces that the converter passes on to the app.
  void Backspaces(size_t n) {
    for (size_t i = 0; i < n; ++i) {
      Backspace();
      ASSERT_FALSE(output_.consumed());
    }
  }

  size_t WordChars() const { return Util::CharsLen(word_); }

  // The first key of a new conversion.
  void StartNewConversion() {
    SendChar('k');
    ASSERT_TRUE(output_.consumed());
  }

  std::vector<std::string> Entries() const {
    std::vector<std::string> entries, reverts;
    LoggedIds(&entries, &reverts);
    return entries;
  }
  std::vector<std::string> Reverts() const {
    std::vector<std::string> entries, reverts;
    LoggedIds(&entries, &reverts);
    return reverts;
  }

  // Starts again with an empty log and nothing counted.
  void Restart() {
    ASSERT_TRUE(client_->ClearUserHistory());
    ASSERT_TRUE(client_->ResetContext());
    ASSERT_EQ(Log(), "");
  }

  std::string word_;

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

// Backspace through the logged word alone. (The first Backspace after a commit
// is the Revert command, which already wrote the record before; it is not
// written twice.)
TEST_F(TypingLogFlowTest, BackspaceThroughTheWordRevertsItOnce) {
  Enable();
  TypeKisha();
  word_ = output_.result().value();
  Backspaces(WordChars());
  StartNewConversion();
  ASSERT_EQ(Entries().size(), 1) << Log();
  EXPECT_THAT(Reverts(), ::testing::ElementsAre(Entries()[0])) << Log();
}

TEST_F(TypingLogFlowTest, BackspaceThroughTheWordAndWhatCameAfterIt) {
  Enable();
  WordAndOneMore();
  EXPECT_TRUE(output_.typing_log_fix_tracking());
  Backspaces(WordChars() + 1);
  EXPECT_THAT(Reverts(), ::testing::IsEmpty()) << "not before new input";
  StartNewConversion();
  ASSERT_EQ(Entries().size(), 1) << Log();
  EXPECT_THAT(Reverts(), ::testing::ElementsAre(Entries()[0])) << Log();
  EXPECT_FALSE(output_.typing_log_fix_tracking());

  // The new choice is logged as usual and the old one stays dropped.
  for (const char c : absl::string_view("ana")) {  // かな
    SendChar(c);
  }
  SendSpecialKey(commands::KeyEvent::SPACE);
  SendSpecialKey(commands::KeyEvent::ENTER);
  EXPECT_EQ(Entries().size(), 2) << Log();
  EXPECT_EQ(Reverts().size(), 1) << Log();
}

// A partly deleted word keeps its entry: only part of it may have been wrong.
// It is dropped once the rest of it is gone too.
TEST_F(TypingLogFlowTest, PartlyDeletedWordKeepsItsEntry) {
  Enable();
  WordAndOneMore();
  Backspaces(2);  // "が" and the word's last character.
  StartNewConversion();
  SendChar('a');
  SendSpecialKey(commands::KeyEvent::ENTER);  // "か", typed in its place.
  ASSERT_EQ(output_.result().value(), "か");
  EXPECT_THAT(Reverts(), ::testing::IsEmpty()) << Log();

  Backspaces(1 + (WordChars() - 1));  // "か", then the rest of the word.
  StartNewConversion();
  ASSERT_EQ(Entries().size(), 1) << Log();
  EXPECT_THAT(Reverts(), ::testing::ElementsAre(Entries()[0])) << Log();
}

TEST_F(TypingLogFlowTest, ReconvertedLoggedWordIsReverted) {
  Enable();
  TypeKisha();
  word_ = output_.result().value();
  // Selected and reconverted (かな twice, or the Reconvert key).
  SendSessionCommand(commands::SessionCommand::CONVERT_REVERSE, word_);
  ASSERT_TRUE(output_.has_preedit()) << DescribeOutput(output_);
  EXPECT_THAT(Reverts(), ::testing::IsEmpty()) << "not before the choice";
  SendSpecialKey(commands::KeyEvent::ENTER);
  ASSERT_FALSE(output_.result().value().empty());
  const std::vector<std::string> entries = Entries();
  ASSERT_EQ(entries.size(), 2) << Log();  // The new choice is logged.
  EXPECT_THAT(Reverts(), ::testing::ElementsAre(entries[0])) << Log();
}

TEST_F(TypingLogFlowTest, ReconversionKeepsOtherEntries) {
  Enable();
  TypeKisha();
  word_ = output_.result().value();
  ASSERT_EQ(Entries().size(), 1) << Log();
  // Other text.
  SendSessionCommand(commands::SessionCommand::CONVERT_REVERSE, "東京");
  SendSpecialKey(commands::KeyEvent::ENTER);
  EXPECT_THAT(Reverts(), ::testing::IsEmpty()) << Log();

  // A cancelled reconversion of the logged word.
  Restart();
  TypeKisha();
  SendSessionCommand(commands::SessionCommand::CONVERT_REVERSE, word_);
  ASSERT_TRUE(output_.has_preedit());
  SendSpecialKey(commands::KeyEvent::ESCAPE);
  SendSpecialKey(commands::KeyEvent::ESCAPE);
  ASSERT_FALSE(output_.has_preedit()) << DescribeOutput(output_);
  StartNewConversion();
  SendSpecialKey(commands::KeyEvent::ENTER);
  EXPECT_THAT(Reverts(), ::testing::IsEmpty()) << Log();

  // Reconverted again and changed: now it goes.
  SendSessionCommand(commands::SessionCommand::CONVERT_REVERSE, word_);
  SendSpecialKey(commands::KeyEvent::SPACE);
  SendSpecialKey(commands::KeyEvent::ENTER);
  EXPECT_EQ(Reverts().size(), 1) << Log();
}

// Anything that makes the count unreliable keeps every entry. Each case runs
// the keys that would otherwise write a revert record.
TEST_F(TypingLogFlowTest, EveryStopKeepsTheEntry) {
  Enable();
  auto run = [&](absl::string_view name, auto stop) {
    SCOPED_TRACE(name);
    Restart();
    WordAndOneMore();
    stop();
    Backspaces(WordChars() + 1);
    StartNewConversion();
    SendSpecialKey(commands::KeyEvent::ESCAPE);
    EXPECT_EQ(Entries().size(), 1) << Log();
    EXPECT_THAT(Reverts(), ::testing::IsEmpty()) << Log();
  };
  {
    // Without a stop, the same keys revert the entry.
    SCOPED_TRACE("no stop");
    Restart();
    WordAndOneMore();
    Backspaces(WordChars() + 1);
    StartNewConversion();
    ASSERT_EQ(Reverts().size(), 1) << Log();
  }
  auto key = [&](commands::KeyEvent::SpecialKey special,
                 commands::KeyEvent::ModifierKey modifier =
                     commands::KeyEvent::ModifierKey{}) {
    commands::KeyEvent event;
    event.set_special_key(special);
    if (modifier != commands::KeyEvent::ModifierKey{}) {
      event.add_modifier_keys(modifier);
    }
    ASSERT_TRUE(client_->SendKey(event, &output_));
  };
  using commands::KeyEvent;
  using commands::SessionCommand;
  run("click, shortcut or field change reported by the client", [&] {
    SendSessionCommand(SessionCommand::STOP_TYPING_LOG_FIX_TRACKING);
  });
  run("click with a preedit (SUBMIT)",
      [&] { SendSessionCommand(SessionCommand::SUBMIT); });
  run("RESET_CONTEXT",
      [&] { SendSessionCommand(SessionCommand::RESET_CONTEXT); });
  run("mode switch", [&] {
    ASSERT_TRUE(client_->SwitchCompositionMode(commands::FULL_KATAKANA));
    ASSERT_TRUE(client_->SwitchCompositionMode(commands::HIRAGANA));
  });
  run("direct input", [&] {
    key(KeyEvent::OFF);
    SendChar('x');  // Typed in direct input: the converter passes it on.
    key(KeyEvent::ON);
  });
  run("left arrow", [&] { key(KeyEvent::LEFT); });
  run("right arrow", [&] { key(KeyEvent::RIGHT); });
  run("up arrow", [&] { key(KeyEvent::UP); });
  run("Home", [&] { key(KeyEvent::HOME); });
  run("End", [&] { key(KeyEvent::END); });
  run("Enter passed on", [&] { key(KeyEvent::ENTER); });
  run("Tab passed on", [&] { key(KeyEvent::TAB); });
  run("Delete passed on", [&] { key(KeyEvent::DEL); });
  run("Escape passed on", [&] { key(KeyEvent::ESCAPE); });
  run("Control shortcut", [&] { key(KeyEvent::LEFT, KeyEvent::CTRL); });
  run("Option key", [&] {
    commands::KeyEvent event;
    event.set_key_code('v');
    event.add_modifier_keys(KeyEvent::ALT);
    ASSERT_TRUE(client_->SendKey(event, &output_));
  });
}

TEST_F(TypingLogFlowTest, PrivateInputStopsCounting) {
  Enable();
  for (const auto& set_private : {
           +[](commands::Context* c) {
             c->set_input_field_type(commands::Context::PASSWORD);
           },
           +[](commands::Context* c) { c->set_is_private_input(true); },
       }) {
    Restart();
    WordAndOneMore();
    ASSERT_TRUE(output_.typing_log_fix_tracking());  // Counting until now.
    commands::Input option;
    set_private(option.mutable_context());
    commands::KeyEvent backspace;
    backspace.set_special_key(commands::KeyEvent::BACKSPACE);
    ASSERT_TRUE(client_->SendKeyWithOption(backspace, option, &output_));
    EXPECT_FALSE(output_.typing_log_fix_tracking());
    Backspaces(WordChars());
    StartNewConversion();
    EXPECT_THAT(Reverts(), ::testing::IsEmpty()) << Log();
  }

  // Incognito mode turned on in the middle.
  Restart();
  WordAndOneMore();
  SetLearning(config::Config::DEFAULT_HISTORY, /*incognito=*/true);
  Backspaces(WordChars() + 1);
  SetLearning(config::Config::DEFAULT_HISTORY, /*incognito=*/false);
  StartNewConversion();
  EXPECT_THAT(Reverts(), ::testing::IsEmpty()) << Log();
}

TEST_F(TypingLogFlowTest, AnIdleMinuteStopsCounting) {
  ScopedClockMock clock(absl::FromUnixSeconds(1767225600));
  Enable();
  WordAndOneMore();
  Backspaces(WordChars() + 1);
  clock->Advance(absl::Seconds(61));
  StartNewConversion();
  EXPECT_THAT(Reverts(), ::testing::IsEmpty()) << Log();

  Restart();
  WordAndOneMore();
  clock->Advance(absl::Seconds(59));
  Backspaces(WordChars() + 1);
  clock->Advance(absl::Seconds(59));
  StartNewConversion();
  EXPECT_EQ(Reverts().size(), 1) << Log();
}

TEST_F(TypingLogFlowTest, TurningTheLogOffStopsCounting) {
  Enable();
  WordAndOneMore();
  ASSERT_TRUE(output_.typing_log_fix_tracking());  // Counting until now.
  ASSERT_TRUE(FileUtil::Unlink(FileUtil::JoinPath(dir_, "ENABLED")).ok());
  Backspace();
  EXPECT_FALSE(output_.typing_log_fix_tracking());
  Backspaces(WordChars());
  Enable();
  StartNewConversion();
  EXPECT_THAT(Reverts(), ::testing::IsEmpty()) << Log();

  // With the log off from the start nothing is counted at all.
  ASSERT_TRUE(FileUtil::Unlink(FileUtil::JoinPath(dir_, "ENABLED")).ok());
  TypeKisha();
  EXPECT_FALSE(output_.typing_log_fix_tracking());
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

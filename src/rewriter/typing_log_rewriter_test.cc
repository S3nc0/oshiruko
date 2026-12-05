// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause


#include "rewriter/typing_log_rewriter.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "absl/synchronization/mutex.h"
#include "absl/time/time.h"
#include "base/clock_mock.h"
#include "base/file_util.h"
#include "base/system_util.h"
#include "converter/attribute.h"
#include "converter/segments.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "rewriter/typing_log_crypto.h"
#include "rewriter/typing_log_fake_key_store.h"
#include "rewriter/typing_log_reader.h"
#include "testing/gmock.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif  // !_WIN32

namespace mozc {
namespace {

using KeyValues = std::vector<std::pair<std::string, std::string>>;

// All text here is made up, and the profile is a temporary folder.
class TypingLogRewriterTest : public testing::TestWithTempUserProfile {
 protected:
  TypingLogRewriterTest()
      : clock_(absl::FromCivil(absl::CivilSecond(2026, 12, 3, 8, 40, 1),
                               absl::UTCTimeZone())),
        dir_(FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(),
                                "typing_log")) {}

  void Enable() {
    ASSERT_OK(FileUtil::CreateDirectory(dir_));
    ASSERT_OK(FileUtil::SetContents(Path("ENABLED"), ""));
  }

  std::string Path(absl::string_view name) const {
    return FileUtil::JoinPath(dir_, name);
  }

  std::string LogPath() const { return Path("typing-2026-12.jsonl"); }

  // The log file as it is on disk. Returns "" if there is no log.
  std::string RawLog() {
    rewriter_.writer_for_testing().Flush();
    return FileUtil::GetContents(LogPath()).value_or("");
  }

  // The log decrypted. Returns "" if there is no log.
  std::string Log() {
    typing_log::FakeKeyStore store(keys_);
    typing_log::LogReader reader(&store);
    std::string plain;
    reader.Read(RawLog(), &plain);
    EXPECT_EQ(reader.counts().plain, 0) << "plain text on disk";
    EXPECT_EQ(reader.counts().damaged, 0);
    EXPECT_TRUE(reader.counts().no_key.empty());
    return plain;
  }

  static Segments MakeSegments(const KeyValues& history,
                               const KeyValues& conversion, uint64_t id) {
    Segments segments;
    auto add = [&segments](const auto& kv, Segment::SegmentType type) {
      Segment* segment = segments.push_back_segment();
      segment->set_key(kv.first);
      segment->set_segment_type(type);
      converter::Candidate* candidate = segment->add_candidate();
      candidate->key = kv.first;
      candidate->value = kv.second;
    };
    for (const auto& kv : history) {
      add(kv, Segment::HISTORY);
    }
    for (const auto& kv : conversion) {
      add(kv, Segment::FIXED_VALUE);
    }
    segments.set_revert_id(id);
    return segments;
  }

  void Commit(const KeyValues& history, const KeyValues& conversion,
              uint64_t id = 1) {
    rewriter_.Finish(ConversionRequestBuilder().SetConfig(config_)
                         .SetContext(context_).SetRequest(request_).Build(),
                     MakeSegments(history, conversion, id));
    rewriter_.writer_for_testing().Flush();
  }

  // Commits `output` and returns whether anything was written.
  bool IsLogged(absl::string_view reading, absl::string_view output) {
    const std::string before = Log();
    Commit({}, {{std::string(reading), std::string(output)}});
    return Log() != before;
  }

  ScopedClockMock clock_;
  const std::string dir_;
  config::Config config_;
  commands::Context context_;
  commands::Request request_;
  // Keys live here; the login keychain is never used.
  std::shared_ptr<typing_log::FakeKeys> keys_ =
      std::make_shared<typing_log::FakeKeys>();
  TypingLogRewriter rewriter_{dir_,
                              std::make_unique<typing_log::FakeKeyStore>(keys_)};
};

TEST_F(TypingLogRewriterTest, WritesNothingWithoutEnabledFile) {
  Commit({}, {{"きしゃ", "貴社"}});
  rewriter_.Revert(MakeSegments({}, {}, 1));
  EXPECT_FALSE(FileUtil::FileExists(dir_).ok());  // Not even the folder.

  ASSERT_OK(FileUtil::CreateDirectory(dir_));
  Commit({}, {{"きしゃ", "貴社"}});
  EXPECT_FALSE(FileUtil::FileExists(LogPath()).ok());
}

TEST_F(TypingLogRewriterTest, EnabledFileIsCheckedOnEveryCommit) {
  EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
  Enable();
  EXPECT_TRUE(IsLogged("きしゃ", "貴社"));
  ASSERT_OK(FileUtil::Unlink(Path("ENABLED")));
  EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
  rewriter_.Revert(MakeSegments({}, {}, 1));
  EXPECT_FALSE(absl::StrContains(Log(), "revert"));
}

// tools/ai/tests/test_typing_log_format.py reads the same lines.
TEST_F(TypingLogRewriterTest, LineFormat) {
  Enable();
  Commit({}, {{"ぐりーんりーふ", "グリーンリーフ"}}, 100);
  ASSERT_OK(FileUtil::Unlink(LogPath()));
  Commit({{"ぐりーんりーふ", "グリーンリーフ"}},
         {{"せんじつは", "先日は"}, {"きしゃの", "貴社の"}}, 101);
  rewriter_.Revert(MakeSegments({}, {}, 101));
  rewriter_.Revert(MakeSegments({}, {}, 101));  // Written only once.
  EXPECT_EQ(Log(),
            "{\"t\":\"2026-12-03T08:40:01+00:00\",\"id\":101,"
            "\"context\":\"グリーンリーフ\","
            "\"reading\":\"せんじつはきしゃの\",\"output\":\"先日は貴社の\","
            "\"segs\":[[\"せんじつは\",\"先日は\"],[\"きしゃの\",\"貴社の\"]]}\n"
            "{\"revert\":101}\n");
}

TEST_F(TypingLogRewriterTest, OneFilePerMonth) {
  Enable();
  Commit({}, {{"きしゃ", "貴社"}});
  clock_->Advance(absl::Hours(24 * 31));
  Commit({}, {{"きしゃ", "記者"}});
  EXPECT_OK(FileUtil::FileExists(LogPath()));
  EXPECT_OK(FileUtil::FileExists(Path("typing-2027-01.jsonl")));
}

TEST_F(TypingLogRewriterTest, SkipsIncognito) {
  Enable();
  config_.set_incognito_mode(true);
  EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
  rewriter_.Revert(MakeSegments({}, {}, 1));  // No trace of the undo either.
  EXPECT_EQ(Log(), "");
  config_.set_incognito_mode(false);

  request_.set_is_incognito_mode(true);
  EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
  request_.set_is_incognito_mode(false);
  EXPECT_TRUE(IsLogged("きしゃ", "貴社"));
}

TEST_F(TypingLogRewriterTest, SkipsNoHistoryAndReadOnly) {
  Enable();
  config_.set_history_learning_level(config::Config::NO_HISTORY);
  EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
  config_.set_history_learning_level(config::Config::READ_ONLY);
  EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
}

TEST_F(TypingLogRewriterTest, SkipsPasswordAndPrivateInput) {
  Enable();
  context_.set_input_field_type(commands::Context::PASSWORD);
  EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
  context_.Clear();
  context_.set_is_private_input(true);
  EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
}

TEST_F(TypingLogRewriterTest, SkipsNoLearningCandidates) {
  Enable();
  Segments segments = MakeSegments({}, {{"きしゃ", "貴社"}}, 1);
  segments.mutable_conversion_segment(0)->mutable_candidate(0)->attributes |=
      converter::Attribute::NO_HISTORY_LEARNING;
  rewriter_.Finish(ConversionRequest(), segments);
  EXPECT_EQ(Log(), "");
}

TEST_F(TypingLogRewriterTest, SkipsEmails) {
  Enable();
  EXPECT_FALSE(IsLogged("めーる", "taro@example.com"));
  EXPECT_FALSE(IsLogged("めーる", "宛先はtaro@example.comです"));
  EXPECT_FALSE(IsLogged("めーる", "宛先はｔａｒｏ＠ｅｘａｍｐｌｅ．ｃｏｍです"));
  EXPECT_FALSE(IsLogged("たろう@example.com", "太郎"));
}

TEST_F(TypingLogRewriterTest, SkipsLongNumbers) {
  Enable();
  EXPECT_FALSE(IsLogged("ばんごう", "番号は123456です"));
  EXPECT_FALSE(IsLogged("ばんごう", "番号は１２３４５６です"));
  EXPECT_FALSE(IsLogged("ばんごう", "番号は123４５６です"));
  EXPECT_FALSE(IsLogged("ばんごう", "電話090-1234-5678"));
  EXPECT_FALSE(IsLogged("ばんごう", "電話０９０ー１２３４ー５６７８"));
  EXPECT_FALSE(
      IsLogged("でんわ", "私の携帯の電話番号は090-1234-5678です。よろしく"));
  EXPECT_FALSE(
      IsLogged("でんわ", "私の携帯の電話番号は０９０−１２３４−５６７８です。"));
  EXPECT_TRUE(IsLogged("ひづけ", "締め切りは2026-12-31です"));
  EXPECT_FALSE(IsLogged("０９０１２３４５６７８", "九〇一二三四五六七八"));
  EXPECT_TRUE(IsLogged("ひづけ", "2026年12月31日"));
  EXPECT_TRUE(IsLogged("ひづけ", "２０２６年１２月３１日"));
}

TEST_F(TypingLogRewriterTest, SkipsNumbersWithFullWidthHyphen) {
  Enable();
  // U+FF0D FULLWIDTH HYPHEN-MINUS, offered by the symbol dictionary for "-".
  EXPECT_FALSE(IsLogged(
      "でんわ", "私の携帯の電話番号は０９０－１２３４－５６７８です。よろしく"));
  EXPECT_FALSE(IsLogged("でんわ", "電話は090－1234－5678です。よろしくお願いします。"));
  // U+3000 IDEOGRAPHIC SPACE between the groups.
  EXPECT_FALSE(IsLogged(
      "でんわ", "私の携帯の電話番号は０９０　１２３４　５６７８です。よろしく"));
}

TEST_F(TypingLogRewriterTest, SkipsKanjiAndCircledDigits) {
  Enable();
  EXPECT_FALSE(IsLogged("きゅうぜろいちにさんし", "九〇一二三四"));
  EXPECT_FALSE(IsLogged("ばんごう", "番号は一二三四五六です"));
  EXPECT_FALSE(IsLogged("ばんごう", "番号は零一二三四五です"));
  EXPECT_FALSE(IsLogged("まるいち", "①②③④⑤⑥"));
  EXPECT_FALSE(IsLogged("まるいち", "番号は⓪①②③④⑤です"));
  EXPECT_FALSE(IsLogged("まるじゅう", "番号は⑩⑪⑫⑬⑭⑮です"));
  // Mixed with other digits.
  EXPECT_FALSE(IsLogged("ばんごう", "番号は12三四56です"));
  // Separated, in a long sentence.
  EXPECT_FALSE(IsLogged(
      "でんわ", "私の携帯の電話番号は〇九〇ー一二三四ー五六七八です。よろしく"));
  EXPECT_TRUE(IsLogged("いちにさん", "一二三"));
  EXPECT_TRUE(IsLogged("ひづけ", "二〇二六年一二月三一日"));
  EXPECT_TRUE(IsLogged("ひゃくまん", "百万円"));
}

TEST_F(TypingLogRewriterTest, SkipsNumbersWithMoreSeparators) {
  Enable();
  for (const absl::string_view separator :
       {"・", "･", "_", ":", "\t", "\n", "\r\n", "：", "＿"}) {
    const std::string output =
        absl::StrCat("カード番号は1234", separator, "5678", separator,
                     "9012です。明日までにお願いします。");
    EXPECT_FALSE(IsLogged("かーど", output)) << output;
  }
  EXPECT_TRUE(IsLogged("じこく", "会議は12:30からです"));
}

TEST_F(TypingLogRewriterTest, ChecksNumbersPerSegment) {
  Enable();
  // The whole text is mostly words, but one segment is a phone number.
  Commit({}, {{"わたしのでんわばんごうは", "私の電話番号は"},
              {"ぜろきゅうぜろのいちにさんよんのごろくななはち",
               "090の1234の5678"},
              {"です。あしたのかいぎでおあいしましょう",
               "です。明日の会議でお会いしましょう"}});
  EXPECT_EQ(Log(), "");
  // ASCII-only stays a check of the whole text.
  Commit({}, {{"ぱいそん", "Python"}, {"で", "で"}});
  EXPECT_TRUE(absl::StrContains(Log(), "Python")) << Log();
}

TEST_F(TypingLogRewriterTest, DigitRunsResetOnLetters) {
  Enable();
  EXPECT_TRUE(IsLogged("きごう", "記号１２３abc４５６です"));
}

TEST_F(TypingLogRewriterTest, SkipsAsciiOnlyText) {
  Enable();
  EXPECT_FALSE(IsLogged("ぱすわーど", "hunter2!"));
  EXPECT_FALSE(IsLogged("ぱすわーど", "ｈｕｎｔｅｒ２！"));
  EXPECT_FALSE(IsLogged("hunter", "ハンター"));
  EXPECT_FALSE(IsLogged("えーびー", "ab"));
  EXPECT_FALSE(IsLogged("いちに", "１２"));
  EXPECT_FALSE(IsLogged("ゆーあーるえる", "https://example.com/a"));
  // Full-width forms outside the conversion table.
  for (const absl::string_view text :
       {"ｈｕｎｔｅｒ－２！", "ｐａｓｓ～１２３", "ｃ：＼ｕｓｅｒｓ",
        "ｓａｙ＂ｈｉ＂", "ｉｔ＇ｓ", "ａ　ｂ"}) {
    EXPECT_FALSE(IsLogged("ぱすわーど", text)) << text;
  }
  EXPECT_TRUE(IsLogged("ぱいそんで", "Pythonで"));
}

TEST_F(TypingLogRewriterTest, IgnoresContextFromTheApp) {
  Enable();
  for (const absl::string_view text :
       {"他人の文章", "連絡先はtaro@example.comです", "番号は1234567です",
        "in.example.co.jp です"}) {
    context_.set_preceding_text(text);
    context_.set_following_text(text);
    ASSERT_TRUE(IsLogged("きしゃ", "貴社"));
    EXPECT_TRUE(absl::StrContains(Log(), "\"context\":\"\"")) << Log();
    for (const absl::string_view part :
         {"文章", "連絡先", "example", "番号", "1234567"}) {
      EXPECT_FALSE(absl::StrContains(Log(), part)) << Log();
    }
  }
}

TEST_F(TypingLogRewriterTest, DropsNumberThatSpansTheContext) {
  Enable();
  // Each part is allowed alone; together they are a phone number.
  Commit({}, {{"でんわは０９０", "電話は090"}});
  Commit({{"でんわは０９０", "電話は090"}}, {{"ー１２３４ー", "ー1234ー"}});
  Commit({{"でんわは０９０", "電話は090"}, {"ー１２３４ー", "ー1234ー"}},
         {{"５６７８です", "5678です"}});
  Commit({{"でんわは０９０", "電話は090"},
          {"ー１２３４ー", "ー1234ー"},
          {"５６７８です", "5678です"}},
         {{"きしゃ", "貴社"}});
  EXPECT_TRUE(absl::StrContains(Log(), "\"context\":\"\",\"reading\":\"きしゃ\""))
      << Log();
}

TEST_F(TypingLogRewriterTest, HistoryContextHoldsOnlyLoggedText) {
  Enable();
  Commit({}, {{"きょうは", "今日は"}});
  Commit({{"きょうは", "今日は"}}, {{"はれ", "晴れ"}});
  EXPECT_TRUE(absl::StrContains(Log(), "\"context\":\"今日は\""));

  // Text typed in incognito mode stays in the history segments.
  config_.set_incognito_mode(true);
  Commit({}, {{"ひみつの", "秘密の"}});
  config_.set_incognito_mode(false);
  Commit({{"ひみつの", "秘密の"}}, {{"はなし", "話"}});
  // So does a password that was skipped as ASCII-only text.
  Commit({}, {{"ぱすわーどは", "パスワードは"}});
  Commit({{"ぱすわーどは", "パスワードは"}}, {{"hunter2", "hunter2"}});
  Commit({{"ぱすわーどは", "パスワードは"}, {"hunter2", "hunter2"}},
         {{"です", "です"}});
  // And a number that was skipped.
  Commit({}, {{"でんわは", "電話は"}});
  Commit({{"でんわは", "電話は"}}, {{"ばんごう", "090-1234-5678へ"}});
  Commit({{"でんわは", "電話は"}, {"ばんごう", "090-1234-5678へ"}},
         {{"どうぞ", "どうぞ"}});
  EXPECT_FALSE(absl::StrContains(Log(), "5678")) << Log();
  EXPECT_FALSE(absl::StrContains(Log(), "秘密")) << Log();
  EXPECT_FALSE(absl::StrContains(Log(), "hunter2")) << Log();
}

TEST_F(TypingLogRewriterTest, UndoneTextIsNotContext) {
  Enable();
  Commit({}, {{"ひみつの", "秘密の"}}, 1);
  rewriter_.Revert(MakeSegments({}, {}, 1));
  Commit({{"ひみつの", "秘密の"}}, {{"はなし", "話"}}, 2);
  EXPECT_FALSE(absl::StrContains(Log(), "\"context\":\"秘密の\"")) << Log();
  EXPECT_TRUE(absl::StrContains(Log(), "\"context\":\"\",\"reading\":\"はなし\""))
      << Log();
}

// "Keep learning after undo": the learning stays (DiscardRevert), but the
// undo is still in the log.
TEST_F(TypingLogRewriterTest, UndoWithKeptLearningWritesRevert) {
  Enable();
  Commit({}, {{"ひみつの", "秘密の"}}, 7);
  const Segments undone = MakeSegments({}, {}, 7);
  rewriter_.NotifyUndone(undone);
  rewriter_.DiscardRevert(undone);
  const std::string expected_end =
      "\"segs\":[[\"ひみつの\",\"秘密の\"]]}\n{\"revert\":7}\n";
  EXPECT_TRUE(absl::EndsWith(Log(), expected_end)) << Log();
  rewriter_.NotifyUndone(undone);  // Written only once.
  rewriter_.Revert(undone);
  EXPECT_TRUE(absl::EndsWith(Log(), expected_end)) << Log();

  // The undone text is not context either.
  Commit({{"ひみつの", "秘密の"}}, {{"はなし", "話"}}, 8);
  EXPECT_FALSE(absl::StrContains(Log(), "\"context\":\"秘密の\"")) << Log();
}

// Later fixes (session/typing_log_fix_tracker.h): the session learns which
// entries a commit wrote, and which recent entry a reconverted text is.
TEST_F(TypingLogRewriterTest, NewIdsAreHandedOutOnce) {
  Commit({}, {{"きしゃ", "貴社"}}, 1);  // Off.
  EXPECT_THAT(rewriter_.TakeNewTypingLogIds(), ::testing::IsEmpty());
  Enable();
  Commit({}, {{"きしゃ", "貴社"}}, 2);
  Commit({}, {{"。", "。"}}, 3);  // One character: no entry.
  EXPECT_THAT(rewriter_.TakeNewTypingLogIds(), ::testing::ElementsAre(2));
  EXPECT_THAT(rewriter_.TakeNewTypingLogIds(), ::testing::IsEmpty());
  config_.set_incognito_mode(true);
  Commit({}, {{"きしゃ", "貴社"}}, 4);
  EXPECT_THAT(rewriter_.TakeNewTypingLogIds(), ::testing::IsEmpty());
}

TEST_F(TypingLogRewriterTest, FindsRecentEntriesByTheirText) {
  Enable();
  EXPECT_TRUE(rewriter_.IsTypingLogOn());
  Commit({}, {{"きしゃ", "貴社"}}, 1);
  Commit({}, {{"きしゃ", "記者"}}, 2);
  Commit({}, {{"きしゃ", "貴社"}}, 3);
  EXPECT_THAT(rewriter_.FindRecentTypingLogIds("貴社"),
              ::testing::ElementsAre(3, 1));
  EXPECT_THAT(rewriter_.FindRecentTypingLogIds("貴"), ::testing::IsEmpty());
  EXPECT_THAT(rewriter_.FindRecentTypingLogIds(""), ::testing::IsEmpty());

  // A reverted entry is not found again.
  rewriter_.NotifyUndone(MakeSegments({}, {}, 3));
  EXPECT_THAT(rewriter_.FindRecentTypingLogIds("貴社"),
              ::testing::ElementsAre(1));

  // Only the last five.
  for (uint64_t id = 10; id < 15; ++id) {
    Commit({}, {{"はなし", "話"}}, id);
  }
  EXPECT_THAT(rewriter_.FindRecentTypingLogIds("貴社"), ::testing::IsEmpty());
  EXPECT_THAT(rewriter_.FindRecentTypingLogIds("話"), ::testing::SizeIs(5));

  // Nothing with the log off, nothing after clearing.
  ASSERT_OK(FileUtil::Unlink(Path("ENABLED")));
  EXPECT_FALSE(rewriter_.IsTypingLogOn());
  EXPECT_THAT(rewriter_.FindRecentTypingLogIds("話"), ::testing::IsEmpty());
  Enable();
  rewriter_.Clear();
  EXPECT_THAT(rewriter_.FindRecentTypingLogIds("話"), ::testing::IsEmpty());
  EXPECT_THAT(rewriter_.TakeNewTypingLogIds(), ::testing::IsEmpty());
}

TEST_F(TypingLogRewriterTest, DiscardRevertAloneWritesNothing) {
  Enable();
  Commit({}, {{"きしゃ", "貴社"}}, 3);
  const std::string before = Log();
  rewriter_.DiscardRevert(MakeSegments({}, {}, 3));  // A normal confirm.
  EXPECT_EQ(Log(), before);
}

TEST_F(TypingLogRewriterTest, UndoOfUnloggedTextWritesNothing) {
  // Off: nothing at all.
  Commit({}, {{"きしゃ", "貴社"}}, 1);
  rewriter_.NotifyUndone(MakeSegments({}, {}, 1));
  EXPECT_FALSE(FileUtil::FileExists(dir_).ok());

  Enable();
  config_.set_incognito_mode(true);
  Commit({}, {{"きしゃ", "貴社"}}, 2);
  rewriter_.NotifyUndone(MakeSegments({}, {}, 2));
  config_.set_incognito_mode(false);

  context_.set_input_field_type(commands::Context::PASSWORD);
  Commit({}, {{"ひみつ", "秘密"}}, 3);
  rewriter_.NotifyUndone(MakeSegments({}, {}, 3));
  context_.Clear();

  context_.set_is_private_input(true);
  Commit({}, {{"ひみつ", "秘密"}}, 4);
  rewriter_.NotifyUndone(MakeSegments({}, {}, 4));
  context_.Clear();

  rewriter_.NotifyUndone(MakeSegments({}, {}, 5));  // Never committed.
  EXPECT_EQ(Log(), "");

  // Turned off after the commit: the undo is not written either.
  Commit({}, {{"きしゃ", "記者"}}, 6);
  const std::string before = Log();
  ASSERT_NE(before, "");
  ASSERT_OK(FileUtil::Unlink(Path("ENABLED")));
  rewriter_.NotifyUndone(MakeSegments({}, {}, 6));
  EXPECT_EQ(Log(), before);
}

TEST_F(TypingLogRewriterTest, RebuiltHistoryIsNotContext) {
  Enable();
  Commit({}, {{"きょうは", "今日は"}}, 1);
  // After the cursor moves, the converter rebuilds history from the app's text
  // and marks it NO_LEARNING. Equal text is still not the logger's own entry.
  Segments segments = MakeSegments({{"きょうは", "今日は"}}, {{"はれ", "晴れ"}}, 2);
  segments.mutable_history_segment(0)->mutable_candidate(0)->attributes =
      converter::Attribute::NO_LEARNING;
  rewriter_.Finish(ConversionRequestBuilder().SetConfig(config_).Build(),
                   segments);
  EXPECT_TRUE(absl::StrContains(Log(), "\"context\":\"\",\"reading\":\"はれ\""))
      << Log();

  // A history segment without candidates.
  Segments empty = MakeSegments({{"きょうは", "今日は"}}, {{"あめ", "雨"}}, 3);
  empty.mutable_history_segment(0)->clear_candidates();
  rewriter_.Finish(ConversionRequestBuilder().SetConfig(config_).Build(), empty);
  EXPECT_TRUE(absl::StrContains(Log(), "\"context\":\"\",\"reading\":\"あめ\""))
      << Log();
}

TEST_F(TypingLogRewriterTest, ClearDeletesLogsAndKeepsTheSwitch) {
  Enable();
  Commit({}, {{"きしゃ", "貴社"}});
  ASSERT_OK(FileUtil::SetContents(Path("typing-2026-11.jsonl"), "{}\n"));
  ASSERT_OK(FileUtil::SetContents(Path("other.txt"), ""));
  ASSERT_OK(FileUtil::SetContents(Path("typing-notes.txt"), ""));
  ASSERT_OK(FileUtil::CreateDirectory(Path("typing-2026-10.jsonl")));
  ASSERT_OK(FileUtil::Unlink(Path("ENABLED")));  // Also works when off.
  rewriter_.Clear();
  EXPECT_FALSE(FileUtil::FileExists(LogPath()).ok());
  EXPECT_FALSE(FileUtil::FileExists(Path("typing-2026-11.jsonl")).ok());
  EXPECT_OK(FileUtil::FileExists(Path("other.txt")));
  EXPECT_OK(FileUtil::FileExists(Path("typing-notes.txt")));
  EXPECT_OK(FileUtil::DirectoryExists(Path("typing-2026-10.jsonl")));

  Enable();
  rewriter_.Clear();
  EXPECT_OK(FileUtil::FileExists(Path("ENABLED")));
  rewriter_.Revert(MakeSegments({}, {}, 1));
  EXPECT_EQ(Log(), "");  // Nothing left to undo.
}

// The file on disk holds records only: no reading, result, context or id in
// plain text, for entries and revert lines alike.
TEST_F(TypingLogRewriterTest, NeverWritesPlainText) {
  Enable();
  Commit({}, {{"ひみつのあいことば", "秘密の合言葉"}}, 41);
  Commit({{"ひみつのあいことば", "秘密の合言葉"}}, {{"きしゃの", "貴社の"}}, 42);
  rewriter_.Revert(MakeSegments({}, {}, 42));
  const std::string raw = RawLog();
  ASSERT_FALSE(raw.empty());
  for (const absl::string_view text :
       {"ひみつ", "秘密", "合言葉", "貴社", "きしゃ", "revert", "reading",
        "context", "\"t\""}) {
    EXPECT_FALSE(absl::StrContains(raw, text)) << text << "\n" << raw;
  }
  int lines = 0;
  for (const absl::string_view line :
       absl::StrSplit(raw, '\n', absl::SkipEmpty())) {
    typing_log::Record record;
    EXPECT_TRUE(typing_log::ParseRecord(line, &record)) << line;
    EXPECT_EQ(record.key_id, keys_->Ids()[0]);
    ++lines;
  }
  EXPECT_EQ(lines, 3);
  EXPECT_TRUE(absl::EndsWith(Log(), "{\"revert\":42}\n")) << Log();
}

// Without a key nothing is written, not even in plain text, and the undo of
// such an entry adds nothing either.
TEST_F(TypingLogRewriterTest, WritesNothingWithoutAKey) {
  Enable();
  {
    absl::MutexLock lock(keys_->mutex);
    keys_->locked = true;
  }
  Commit({}, {{"きしゃ", "貴社"}}, 7);
  rewriter_.Revert(MakeSegments({}, {}, 7));
  EXPECT_FALSE(FileUtil::FileExists(LogPath()).ok());
  EXPECT_EQ(rewriter_.writer_for_testing().counts().no_key, 1);
}

// The plain log of an earlier version becomes encrypted at the first write.
TEST_F(TypingLogRewriterTest, ConvertsAnEarlierPlainLog) {
  Enable();
  const std::string earlier =
      "{\"t\":\"2026-12-01T08:00:00+00:00\",\"id\":5,\"context\":\"\","
      "\"reading\":\"せんじつは\",\"output\":\"先日は\","
      "\"segs\":[[\"せんじつは\",\"先日は\"]]}\n{\"revert\":5}\n";
  ASSERT_OK(FileUtil::SetContents(LogPath(), earlier));
  Commit({}, {{"きしゃ", "貴社"}}, 6);
  EXPECT_FALSE(absl::StrContains(RawLog(), "先日")) << RawLog();
  const std::string log = Log();
  EXPECT_TRUE(absl::StartsWith(log, earlier)) << log;
  EXPECT_TRUE(absl::StrContains(log, "\"output\":\"貴社\"")) << log;
}

TEST_F(TypingLogRewriterTest, JsonEscape) {
  EXPECT_EQ(TypingLogRewriter::JsonEscape("a\"b\\c\n\r\t\x01あ"),
            "a\\\"b\\\\c\\n\\r\\t\\u0001あ");
}

#ifndef _WIN32
mode_t Mode(const std::string& path) {
  struct stat st;
  return ::stat(path.c_str(), &st) == 0 ? (st.st_mode & 0777) : 0;
}

TEST_F(TypingLogRewriterTest, OwnerOnlyPermissions) {
  Enable();
  ASSERT_EQ(::chmod(dir_.c_str(), 0755), 0);
  const mode_t old_umask = ::umask(0);
  Commit({}, {{"きしゃ", "貴社"}});  // Waits for the writer thread.
  ::umask(old_umask);
  EXPECT_EQ(Mode(dir_), 0700);
  EXPECT_EQ(Mode(LogPath()), 0600);

  ASSERT_EQ(::chmod(LogPath().c_str(), 0644), 0);
  Commit({}, {{"きしゃ", "記者"}});
  EXPECT_EQ(Mode(LogPath()), 0600);
}

TEST_F(TypingLogRewriterTest, RefusesLinkedLogFiles) {
  Enable();
  const std::string target =
      FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(), "target");
  ASSERT_OK(FileUtil::SetContents(target, "x"));
  ASSERT_EQ(::symlink(target.c_str(), LogPath().c_str()), 0);
  Commit({}, {{"きしゃ", "貴社"}});
  ASSERT_OK(FileUtil::Unlink(LogPath()));
  ASSERT_EQ(::link(target.c_str(), LogPath().c_str()), 0);
  Commit({}, {{"きしゃ", "貴社"}});
  ASSERT_OK(FileUtil::Unlink(LogPath()));
  ASSERT_EQ(::mkfifo(LogPath().c_str(), 0600), 0);
  Commit({}, {{"きしゃ", "貴社"}});  // Must not block.
  EXPECT_EQ(FileUtil::GetContents(target).value_or(""), "x");
}

TEST_F(TypingLogRewriterTest, RefusesLinkedFolderAndSwitch) {
  const std::string target =
      FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(), "synced");
  ASSERT_OK(FileUtil::CreateDirectory(target));
  ASSERT_OK(FileUtil::SetContents(FileUtil::JoinPath(target, "ENABLED"), ""));
  ASSERT_EQ(::symlink(target.c_str(), dir_.c_str()), 0);
  EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
  ASSERT_EQ(::unlink(dir_.c_str()), 0);

  ASSERT_OK(FileUtil::CreateDirectory(dir_));
  ASSERT_EQ(::symlink(FileUtil::JoinPath(target, "ENABLED").c_str(),
                      Path("ENABLED").c_str()),
            0);
  EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
}

// ENABLED must be a plain file of the user, with no other name.
TEST_F(TypingLogRewriterTest, RefusesOddSwitchFiles) {
  ASSERT_OK(FileUtil::CreateDirectory(dir_));
  const std::string other =
      FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(), "other");
  ASSERT_OK(FileUtil::SetContents(other, ""));
  ASSERT_EQ(::link(other.c_str(), Path("ENABLED").c_str()), 0);
  EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
  ASSERT_EQ(::unlink(Path("ENABLED").c_str()), 0);

  // Also inside the folder: the second name is what counts.
  ASSERT_OK(FileUtil::SetContents(Path("ENABLED"), ""));
  ASSERT_EQ(::link(Path("ENABLED").c_str(), Path("copy").c_str()), 0);
  EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
  ASSERT_EQ(::unlink(Path("copy").c_str()), 0);
  EXPECT_TRUE(IsLogged("きしゃ", "貴社"));
  ASSERT_EQ(::unlink(Path("ENABLED").c_str()), 0);

  ASSERT_OK(FileUtil::CreateDirectory(Path("ENABLED")));
  EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
  ASSERT_EQ(::rmdir(Path("ENABLED").c_str()), 0);

  ASSERT_EQ(::mkfifo(Path("ENABLED").c_str(), 0600), 0);
  EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
  ASSERT_EQ(::unlink(Path("ENABLED").c_str()), 0);

  // A file of another user. Only root can make one, so this part runs only
  // when the test runs as root.
  if (::geteuid() == 0) {
    ASSERT_OK(FileUtil::SetContents(Path("ENABLED"), ""));
    ASSERT_EQ(::chown(Path("ENABLED").c_str(), 1, 1), 0);
    EXPECT_FALSE(IsLogged("きしゃ", "貴社"));
  }
}

TEST_F(TypingLogRewriterTest, ClearDoesNotFollowALinkedFolder) {
  const std::string target =
      FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(), "synced");
  ASSERT_OK(FileUtil::CreateDirectory(target));
  const std::string kept = FileUtil::JoinPath(target, "typing-2026-11.jsonl");
  ASSERT_OK(FileUtil::SetContents(kept, "{}\n"));
  ASSERT_EQ(::symlink(target.c_str(), dir_.c_str()), 0);
  rewriter_.Clear();
  EXPECT_OK(FileUtil::FileExists(kept));
}

TEST_F(TypingLogRewriterTest, ClearKeepsLinkedLogFiles) {
  Enable();
  const std::string target =
      FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(), "target.jsonl");
  ASSERT_OK(FileUtil::SetContents(target, "x"));
  ASSERT_EQ(::symlink(target.c_str(), Path("typing-2026-09.jsonl").c_str()), 0);
  rewriter_.Clear();
  EXPECT_OK(FileUtil::FileExists(target));
  struct stat st;
  EXPECT_EQ(::lstat(Path("typing-2026-09.jsonl").c_str(), &st), 0);
}
#endif  // !_WIN32

}  // namespace
}  // namespace mozc

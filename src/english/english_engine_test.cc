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

#include "english/english_engine.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "english/word_index.h"
#include "testing/gmock.h"
#include "testing/gunit.h"

namespace mozc {
namespace english {
namespace {

using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::SizeIs;

std::shared_ptr<const WordIndex> Index(std::vector<Word> words) {
  return std::make_shared<const WordIndex>(std::move(words));
}

EnglishEngine Engine(absl::string_view dictionary,
                     absl::string_view personal = "") {
  return EnglishEngine(Index(ParseFrequencyList(dictionary)),
                       Index(ParsePersonalList(personal)));
}

// Completions as they are, fixes with a leading "~".
std::vector<std::string> Rows(const EnglishEngine& engine,
                              absl::string_view typed,
                              const std::vector<std::string>& learned = {}) {
  std::vector<std::string> rows;
  for (const EnglishEngine::Suggestion& s : engine.Suggest(typed, learned)) {
    rows.push_back(
        s.kind == EnglishEngine::Suggestion::kSpellingFix
            ? absl::StrCat("~", s.text)
            : s.text);
  }
  return rows;
}

TEST(ParseFrequencyListTest, StripsBomAndSkipsBrokenLines) {
  const std::vector<Word> words = ParseFrequencyList(
      "\xEF\xBB\xBFthe 100\r\nof 50\n\nbroken\nthree fields 3\nbad x\nlast 1");
  ASSERT_THAT(words, SizeIs(3));
  EXPECT_EQ(words[0].text, "the");
  EXPECT_EQ(words[0].count, 100);
  EXPECT_EQ(words[1].text, "of");
  EXPECT_EQ(words[2].text, "last");
}

TEST(ParseFrequencyListTest, RepairsContractions) {
  const std::vector<Word> words =
      ParseFrequencyList("i 900\ni'm 300000\nyou'v 300000\ndon't 300000\n");
  ASSERT_THAT(words, SizeIs(4));
  EXPECT_EQ(words[0].text, "I");
  EXPECT_EQ(words[1].text, "I'm");
  EXPECT_EQ(words[2].text, "you've");
  EXPECT_EQ(words[3].text, "don't");
  EXPECT_GT(words[3].count, 300000);
}

TEST(ParsePersonalListTest, SkipsCommentsAndPhrases) {
  const std::vector<Word> words = ParsePersonalList(
      "\xEF\xBB\xBF# comment\niPhone\n\n two words \n  Oshiruko \ncaf\xFF\n");
  ASSERT_THAT(words, SizeIs(2));
  EXPECT_EQ(words[0].text, "iPhone");
  EXPECT_EQ(words[1].text, "Oshiruko");
  EXPECT_GT(words[0].count, words[1].count);
}

TEST(ApplyCaseTest, FollowsTypedCapitals) {
  EXPECT_EQ(ApplyCase("th", "the"), "the");
  EXPECT_EQ(ApplyCase("Th", "the"), "The");
  EXPECT_EQ(ApplyCase("T", "the"), "The");
  EXPECT_EQ(ApplyCase("TH", "the"), "THE");
  EXPECT_EQ(ApplyCase("tH", "the"), "the");
  EXPECT_EQ(ApplyCase("DON'", "don't"), "DON'T");
  EXPECT_EQ(ApplyCase("IPH", "iPhone"), "iPhone");
  EXPECT_EQ(ApplyCase("", "the"), "the");
}

TEST(EnglishEngineTest, WorksWithoutLists) {
  const EnglishEngine engine(nullptr, nullptr);
  EXPECT_THAT(engine.Suggest("the"), IsEmpty());
  EXPECT_FALSE(engine.IsKnown("the"));
}

TEST(EnglishEngineTest, CompletionsLeaveOutTypedWord) {
  const EnglishEngine engine = Engine("the 100\nthen 50\nthere 70\n");
  EXPECT_THAT(Rows(engine, "the"), ElementsAre("there", "then"));
  EXPECT_THAT(Rows(engine, "THE"), ElementsAre("THERE", "THEN"));
  EXPECT_THAT(engine.Suggest(""), IsEmpty());
}

TEST(EnglishEngineTest, FixesOnlyForUnknownWords) {
  const EnglishEngine engine = Engine("receive 100\nrelieve 50\ncat 9\ncar 8\n");
  EXPECT_THAT(Rows(engine, "recieve"), ElementsAre("~receive", "~relieve"));
  EXPECT_THAT(Rows(engine, "Recieve"), ElementsAre("~Receive", "~Relieve"));
  EXPECT_THAT(Rows(engine, "cat"), IsEmpty());
  EXPECT_THAT(Rows(engine, "cat's"), IsEmpty());
  EXPECT_THAT(Rows(engine, "cax"), ElementsAre("~cat", "~car"));
}

TEST(EnglishEngineTest, ShortWordsGetNoDistantFixes) {
  const EnglishEngine engine = Engine("the 100\nare 50\nto 40\n");
  EXPECT_THAT(Rows(engine, "x"), IsEmpty());
  EXPECT_THAT(Rows(engine, "ot"), ElementsAre("~to"));
  EXPECT_THAT(Rows(engine, "teh"), ElementsAre("~the"));
}

TEST(EnglishEngineTest, RowLimits) {
  std::string list;
  for (const char c : absl::string_view("abcdefghij")) {
    absl::StrAppend(&list, "prefix", std::string(1, c), " 10\n");
    absl::StrAppend(&list, "refix", std::string(1, c), " 10\n");
  }
  const EnglishEngine engine = Engine(list);
  // "prefix" is unknown: 10 completions and more than 3 fixes exist.
  const std::vector<EnglishEngine::Suggestion> both = engine.Suggest("prefix");
  ASSERT_THAT(both, SizeIs(8));
  EXPECT_EQ(both[4].kind, EnglishEngine::Suggestion::kCompletion);
  EXPECT_EQ(both[5].kind, EnglishEngine::Suggestion::kSpellingFix);
  // Only fixes: they use the places of the completions.
  EXPECT_THAT(engine.Suggest("prfixa"), SizeIs(8));
}

TEST(EnglishEngineTest, ApostropheIsOptional) {
  const EnglishEngine engine =
      Engine("cant 900\ncantor 5\ncan't 300000\ndon't 300000\ni'm 300000\n"
             "i 999\nim 1\n");
  EXPECT_THAT(Rows(engine, "cant"), ElementsAre("can't", "cantor"));
  EXPECT_THAT(Rows(engine, "dont"), ElementsAre("don't", "~cant"));
  EXPECT_THAT(Rows(engine, "Dont"), ElementsAre("Don't", "~Cant"));
  EXPECT_THAT(Rows(engine, "im"), ElementsAre("I'm"));
  EXPECT_THAT(Rows(engine, "i"), Contains("I"));
}

TEST(EnglishEngineTest, PersonalWords) {
  const EnglishEngine engine =
      Engine("iphigenia 5\noshkosh 7\n", "iPhone\nOshiruko\n");
  EXPECT_THAT(Rows(engine, "iph"), ElementsAre("iPhone", "iphigenia"));
  EXPECT_THAT(Rows(engine, "iphone"), ElementsAre("iPhone"));
  EXPECT_TRUE(engine.IsKnown("oshiruko"));
  EXPECT_THAT(Rows(engine, "Oshiruco"), ElementsAre("~Oshiruko"));
}

TEST(EnglishEngineTest, OwnWordsLeaveRoomForCommonWords) {
  const EnglishEngine engine =
      Engine("to 9\nthe 10\n", "taa\ntbb\ntcc\ntdd\ntee\n");
  EXPECT_THAT(Rows(engine, "t"),
              ElementsAre("taa", "tbb", "tcc", "the", "to"));
}

TEST(EnglishEngineTest, LearnedWords) {
  const EnglishEngine engine = Engine("cat 9\ncar 8\n");
  EXPECT_THAT(Rows(engine, "ca", {"cazoo"}),
              ElementsAre("cazoo", "cat", "car"));
  // A learned word is known, so it gets no fixes.
  EXPECT_THAT(Rows(engine, "caz", {"caz"}), IsEmpty());
  EXPECT_THAT(Rows(engine, "caz"), Not(IsEmpty()));
}

TEST(EnglishEngineTest, TooLongWord) {
  const EnglishEngine engine = Engine("the 100\n");
  EXPECT_THAT(engine.Suggest(std::string(100, 'a')), IsEmpty());
}

TEST(EnglishEngineTest, ListedForm) {
  const EnglishEngine engine(
      std::make_shared<const WordIndex>(
          ParseFrequencyList("the 10\niphone 5\n")),
      std::make_shared<const WordIndex>(ParsePersonalList("iPhone\n")));
  EXPECT_EQ(engine.ListedForm("THE"), "the");
  EXPECT_EQ(engine.ListedForm("iphone"), "iPhone");
  EXPECT_EQ(engine.ListedForm("iPhone's"), "iPhone");
  EXPECT_EQ(engine.ListedForm("thx"), "");
  EXPECT_EQ(engine.ListedForm("'s"), "");
}

}  // namespace
}  // namespace english
}  // namespace mozc

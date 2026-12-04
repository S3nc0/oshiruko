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


#include "english/next_word.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "absl/strings/str_cat.h"
#include "english/english_engine.h"
#include "english/word_index.h"
#include "testing/gunit.h"

namespace mozc {
namespace english {
namespace {

std::vector<std::string> Texts(const std::vector<NextWord>& rows) {
  std::vector<std::string> texts;
  for (const NextWord& row : rows) {
    texts.push_back(row.text);
  }
  return texts;
}

TEST(BuildNextWordPromptTest, AfterASpaceTheSpaceIsLeftForTheModel) {
  const std::optional<NextWordPrompt> prompt =
      BuildNextWordPrompt("Thank you very ");
  ASSERT_TRUE(prompt.has_value());
  EXPECT_EQ(prompt->text, "Thank you very");
  EXPECT_TRUE(prompt->after_space);
}

TEST(BuildNextWordPromptTest, AfterPunctuationBehindAWord) {
  for (const char* text : {"Hello,", "Done.", "Really?", "Wow!", "Note:",
                           "first;"}) {
    const std::optional<NextWordPrompt> prompt = BuildNextWordPrompt(text);
    ASSERT_TRUE(prompt.has_value()) << text;
    EXPECT_EQ(prompt->text, text);
    EXPECT_FALSE(prompt->after_space);
  }
}

TEST(BuildNextWordPromptTest, NoPromptWhereNoWordFollows) {
  for (const char* text :
       {"", " ", "word", "two  ", "?? ", "3 ", ",,", "end ,", "a/", "x@", "a-",
        "こんにちは "}) {
    EXPECT_FALSE(BuildNextWordPrompt(text).has_value()) << text;
  }
}

TEST(BuildNextWordPromptTest, KeepsOnlyTheEnd) {
  const std::string old(500, 'x');
  const std::string recent = " and the last words are ";
  const std::optional<NextWordPrompt> prompt =
      BuildNextWordPrompt(absl::StrCat(old, recent));
  ASSERT_TRUE(prompt.has_value());
  EXPECT_EQ(prompt->text.size(), kNextWordContextChars - 1);
  EXPECT_TRUE(prompt->text.ends_with(" and the last words are"));
}

TEST(BuildNextWordPromptTest, CountsCharactersNotBytes) {
  const std::string old = "日本語のテキスト。";  // 9 characters, 27 bytes
  std::string text;
  for (int i = 0; i < 20; ++i) {
    text += old;
  }
  text += " Hello ";
  const std::optional<NextWordPrompt> prompt = BuildNextWordPrompt(text);
  ASSERT_TRUE(prompt.has_value());
  EXPECT_TRUE(prompt->text.ends_with(" Hello"));
  // Not cut inside a character: the whole prompt is valid UTF-8 of the end.
  EXPECT_TRUE(text.find(prompt->text) != std::string::npos);
}

TEST(BuildNextWordPromptTest, ControlCharactersAndModelCommands) {
  const std::optional<NextWordPrompt> prompt =
      BuildNextWordPrompt("a\x01<|endoftext|>b ");
  ASSERT_TRUE(prompt.has_value());
  EXPECT_EQ(prompt->text, "a < endoftext|>b");
}

class PickNextWordsTest : public ::testing::Test {
 protected:
  PickNextWordsTest()
      : engine_(std::make_shared<const WordIndex>(ParseFrequencyList(
                    "the 100\nmuch 90\nwell 80\nhow 70\nfor 60\nI'm 50\n"
                    "o 40\nmore 30\n")),
                nullptr) {}

  EnglishEngine engine_;
};

TEST_F(PickNextWordsTest, AfterASpaceOnlyTokensWithTheirOwnSpace) {
  const std::vector<NextWord> rows = PickNextWords(
      " much\nly\n well\n unfortun\n the\n more", /*after_space=*/true,
      &engine_);
  EXPECT_EQ(Texts(rows), (std::vector<std::string>{"much", "well", "the"}));
  for (const NextWord& row : rows) {
    // The space is already there.
    EXPECT_EQ(row.insert, row.text);
  }
}

TEST_F(PickNextWordsTest, AfterPunctuationTheModelsSpaceIsKept) {
  const std::vector<NextWord> rows =
      PickNextWords(" how\nhow\n For", /*after_space=*/false, &engine_);
  ASSERT_EQ(rows.size(), 2);
  EXPECT_EQ(rows[0].text, "how");
  EXPECT_EQ(rows[0].insert, " how");
  // "how" again, without the space: a duplicate.
  EXPECT_EQ(rows[1].text, "For");
  EXPECT_EQ(rows[1].insert, " For");
}

TEST_F(PickNextWordsTest, OnlyWholeKnownWords) {
  const std::vector<NextWord> rows = PickNextWords(
      " 3\n ...\n o'\n I'm\n  the\n The\n THE\n\n th e\n ", true, &engine_);
  // "o'" ends in an apostrophe; "  the" has two spaces; "THE" repeats "The".
  EXPECT_EQ(Texts(rows), (std::vector<std::string>{"I'm", "The"}));
}

TEST_F(PickNextWordsTest, NoEngineNoRows) {
  EXPECT_TRUE(PickNextWords(" the\n much", true, nullptr).empty());
}

}  // namespace
}  // namespace english
}  // namespace mozc

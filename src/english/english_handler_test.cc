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

#include "english/english_handler.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/time/civil_time.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "base/file/temp_dir.h"
#include "base/file_util.h"
#include "english/english_engine.h"
#include "english/learned_words.h"
#include "english/word_index.h"
#include "protocol/candidate_window.pb.h"
#include "protocol/commands.pb.h"
#include "testing/gmock.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc {
namespace english {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using Key = commands::KeyEvent;

class EnglishHandlerTest : public ::testing::Test {
 protected:
  EnglishHandlerTest()
      : engine_(std::make_shared<const WordIndex>(ParseFrequencyList(
                    "the 100\nthere 90\nthen 80\nreceive 70\nhello 60\n")),
                nullptr) {
    environment_.engine = &engine_;
  }

  const commands::Output& Send(const Key& key) {
    output_.Clear();
    const bool expected = handler_.WouldConsume(key, environment_);
    handler_.SendKey(key, environment_, &output_);
    EXPECT_EQ(output_.consumed(), expected);
    return output_;
  }
  const commands::Output& Special(Key::SpecialKey special,
                                  std::vector<Key::ModifierKey> modifiers = {}) {
    Key key;
    key.set_special_key(special);
    for (const Key::ModifierKey modifier : modifiers) {
      key.add_modifier_keys(modifier);
    }
    return Send(key);
  }
  const commands::Output& Type(absl::string_view text) {
    for (const char c : text) {
      Key key;
      if (c == ' ') {
        key.set_special_key(Key::SPACE);
      } else {
        key.set_key_code(c);
      }
      Send(key);
    }
    return output_;
  }

  std::string Preedit() const {
    std::string text;
    for (const auto& segment : output_.preedit().segment()) {
      text += segment.value();
    }
    return text;
  }
  std::vector<std::string> Rows() const {
    std::vector<std::string> rows;
    for (const auto& candidate : output_.candidate_window().candidate()) {
      rows.push_back(candidate.value());
    }
    return rows;
  }
  int Focus() const {
    return output_.candidate_window().has_focused_index()
               ? output_.candidate_window().focused_index()
               : -1;
  }
  // The committed text, "+" if the key also goes to the application, and
  // "pass" if the handler did not take the key.
  std::string Effect() const {
    if (!output_.consumed()) {
      return "pass";
    }
    return absl::StrCat(output_.result().value(),
                        output_.pass_key_to_application() ? "+" : "");
  }
  // Types "the" (rows: the, there, then).
  void StartWord() {
    handler_.Clear();
    Type("the");
    ASSERT_THAT(Rows(), ElementsAre("the", "there", "then"));
    ASSERT_EQ(Focus(), -1);
  }
  // ... and enters the list.
  void EnterList() {
    StartWord();
    Special(Key::TAB);
    ASSERT_EQ(Focus(), 0);
  }

  EnglishEngine engine_;
  EnglishHandler::Environment environment_;
  EnglishHandler handler_;
  commands::Output output_;
};

TEST_F(EnglishHandlerTest, NothingTyped) {
  for (const Key::SpecialKey key :
       {Key::SPACE, Key::ENTER, Key::TAB, Key::BACKSPACE, Key::ESCAPE, Key::UP,
        Key::DOWN, Key::LEFT, Key::RIGHT, Key::DEL, Key::NUMPAD1}) {
    Special(key);
    EXPECT_EQ(Effect(), "pass") << key;
    EXPECT_FALSE(output_.has_preedit());
  }
  for (const char c : absl::string_view("0123456789'-.,!?@/_\\(")) {
    Type(std::string(1, c));
    EXPECT_EQ(Effect(), "pass") << c;
  }
}

TEST_F(EnglishHandlerTest, TypingShowsRows) {
  Type("th");
  EXPECT_EQ(Preedit(), "th");
  EXPECT_EQ(output_.preedit().cursor(), 2);
  EXPECT_EQ(output_.preedit().segment_size(), 1);
  EXPECT_EQ(output_.preedit().segment(0).annotation(),
            commands::Preedit::Segment::UNDERLINE);
  EXPECT_THAT(Rows(), ElementsAre("th", "the", "there", "then"));
  const commands::CandidateWindow& window = output_.candidate_window();
  EXPECT_EQ(window.category(), commands::SUGGESTION);
  EXPECT_EQ(window.size(), 4);
  EXPECT_FALSE(window.has_focused_index());
  for (const auto& candidate : window.candidate()) {
    EXPECT_FALSE(candidate.annotation().has_shortcut());
    EXPECT_FALSE(candidate.ai_chosen());
  }
}

TEST_F(EnglishHandlerTest, NoWindowWithoutSuggestions) {
  Type("zzzzzz");
  EXPECT_EQ(Preedit(), "zzzzzz");
  EXPECT_FALSE(output_.has_candidate_window());
}

TEST_F(EnglishHandlerTest, TypingWorksWithoutEngine) {
  environment_.engine = nullptr;
  Type("the");
  EXPECT_EQ(Preedit(), "the");
  EXPECT_FALSE(output_.has_candidate_window());
  Type(" ");
  EXPECT_EQ(Effect(), "the ");
}

TEST_F(EnglishHandlerTest, KeysWhileTyping) {
  StartWord();
  Type("'");
  EXPECT_EQ(Preedit(), "the'");
  StartWord();
  Type("-");
  EXPECT_EQ(Preedit(), "the-");
  StartWord();
  Type("3");
  EXPECT_EQ(Preedit(), "the3");
  EXPECT_FALSE(output_.has_candidate_window());
  StartWord();
  Special(Key::NUMPAD4);
  EXPECT_EQ(Preedit(), "the4");
  StartWord();
  Special(Key::DOWN);
  EXPECT_EQ(Focus(), 0);
  EXPECT_EQ(Preedit(), "the");
  StartWord();
  Type(" ");
  EXPECT_EQ(Effect(), "the ");
  EXPECT_FALSE(output_.has_preedit());
  EXPECT_FALSE(output_.has_candidate_window());
  StartWord();
  Special(Key::SPACE, {Key::SHIFT});
  EXPECT_EQ(Effect(), "the ");
  StartWord();
  Special(Key::ENTER);
  EXPECT_EQ(Effect(), "the+");
  StartWord();
  Special(Key::SEPARATOR);
  EXPECT_EQ(Effect(), "the+");
  StartWord();
  Type(",");
  EXPECT_EQ(Effect(), "the,");
  StartWord();
  Type("\\");
  EXPECT_EQ(Effect(), "the+");
  StartWord();
  Special(Key::BACKSPACE);
  EXPECT_EQ(Effect(), "");
  EXPECT_EQ(Preedit(), "th");
  for (const Key::SpecialKey key :
       {Key::LEFT, Key::RIGHT, Key::UP, Key::HOME, Key::DEL, Key::F1}) {
    StartWord();
    Special(key);
    EXPECT_EQ(Effect(), "the+") << key;
  }
}

TEST_F(EnglishHandlerTest, KeysInTheList) {
  EnterList();
  EXPECT_EQ(output_.candidate_window().category(), commands::PREDICTION);
  EXPECT_EQ(output_.candidate_window().candidate(1).annotation().shortcut(),
            "2");
  EXPECT_EQ(Preedit(), "the");
  Special(Key::TAB);
  EXPECT_EQ(Focus(), 1);
  Special(Key::TAB);
  EXPECT_EQ(Focus(), 2);
  Special(Key::TAB);
  EXPECT_EQ(Focus(), 0);  // Round.
  Special(Key::TAB, {Key::SHIFT});
  EXPECT_EQ(Focus(), 2);  // Round.
  Special(Key::UP);
  EXPECT_EQ(Focus(), 1);
  Special(Key::DOWN);
  EXPECT_EQ(Focus(), 2);
  EXPECT_EQ(Preedit(), "the");

  Type("r");
  EXPECT_EQ(Preedit(), "ther");
  EXPECT_EQ(Focus(), -1);

  EnterList();
  Type("2");
  EXPECT_EQ(Effect(), "there");
  EXPECT_FALSE(output_.has_preedit());
  EnterList();
  Type("1");
  EXPECT_EQ(Effect(), "the");
  for (const absl::string_view no_row : {"0", "4", "9"}) {
    EnterList();
    Type(no_row);
    EXPECT_EQ(Effect(), "");
    EXPECT_EQ(Preedit(), "the");
    EXPECT_EQ(Focus(), 0);
  }

  EnterList();
  Special(Key::ENTER);
  EXPECT_EQ(Effect(), "the");
  EnterList();
  Special(Key::TAB);
  Special(Key::ENTER);
  EXPECT_EQ(Effect(), "there");
  EnterList();
  Type(" ");
  EXPECT_EQ(Effect(), "the ");
  EnterList();
  Type(".");
  EXPECT_EQ(Effect(), "the.");
  EnterList();
  Special(Key::BACKSPACE);
  EXPECT_EQ(Preedit(), "th");
  EXPECT_EQ(Focus(), -1);
  EnterList();
  Special(Key::LEFT);
  EXPECT_EQ(Effect(), "the+");
}

// The owner's report: the first ↓ skipped the top row of the window. ↓ and
// Tab enter the list at the top row (the typed word), each later ↓, ↑, Tab or
// Shift+Tab moves one row, and Enter and the numbers commit the row as shown.
TEST_F(EnglishHandlerTest, DownAndTabEnterTheListAtTheTopRow) {
  StartWord();
  Special(Key::DOWN);
  EXPECT_EQ(Focus(), 0);
  EXPECT_EQ(output_.candidate_window().candidate(0).value(), "the");
  EXPECT_EQ(output_.candidate_window().candidate(0).annotation().shortcut(),
            "1");
  EXPECT_EQ(output_.candidate_window().category(), commands::PREDICTION);
  Special(Key::DOWN);
  EXPECT_EQ(Focus(), 1);
  Special(Key::DOWN);
  EXPECT_EQ(Focus(), 2);
  Special(Key::DOWN);
  EXPECT_EQ(Focus(), 0);  // Round.
  Special(Key::UP);
  EXPECT_EQ(Focus(), 2);  // Round.
  Special(Key::UP);
  EXPECT_EQ(Focus(), 1);
  EXPECT_THAT(Rows(), ElementsAre("the", "there", "then"));
  EXPECT_EQ(Preedit(), "the");

  // Enter commits the highlighted row, with no newline.
  StartWord();
  Special(Key::DOWN);
  Special(Key::ENTER);
  EXPECT_EQ(Effect(), "the");
  StartWord();
  Special(Key::DOWN);
  Special(Key::DOWN);
  Special(Key::ENTER);
  EXPECT_EQ(Effect(), "there");
  // Numbers choose the row they are shown on.
  StartWord();
  Special(Key::DOWN);
  Type("3");
  EXPECT_EQ(Effect(), "then");

  // Tab works like ↓.
  StartWord();
  Special(Key::TAB);
  EXPECT_EQ(Focus(), 0);
  EXPECT_EQ(output_.candidate_window().candidate(0).value(), "the");
  EXPECT_EQ(output_.candidate_window().category(), commands::PREDICTION);
  Special(Key::TAB);
  EXPECT_EQ(Focus(), 1);
  Special(Key::DOWN);
  EXPECT_EQ(Focus(), 2);
  StartWord();
  Special(Key::TAB);
  Special(Key::ENTER);
  EXPECT_EQ(Effect(), "the");
  StartWord();
  Special(Key::TAB);
  Type("2");
  EXPECT_EQ(Effect(), "there");

  // With nothing highlighted, Shift+Tab and ↑ commit the typed word and go to
  // the application, as before.
  StartWord();
  Special(Key::TAB, {Key::SHIFT});
  EXPECT_EQ(Effect(), "the+");
  StartWord();
  Special(Key::UP);
  EXPECT_EQ(Effect(), "the+");

  // The next-word list: ↓ and Tab enter at the top row.
  for (const Key::SpecialKey enter : {Key::DOWN, Key::TAB}) {
    handler_.Clear();
    handler_.ShowNextWords(7, {{"much", "much"}, {"well", "well"}});
    Special(enter);
    EXPECT_EQ(Focus(), 0) << enter;
    Special(Key::DOWN);
    EXPECT_EQ(Focus(), 1) << enter;
    Special(Key::UP);
    EXPECT_EQ(Focus(), 0) << enter;
    Special(Key::ENTER);
    EXPECT_EQ(Effect(), "much") << enter;
  }
}

TEST_F(EnglishHandlerTest, Escape) {
  EnterList();
  Special(Key::ESCAPE);
  EXPECT_EQ(Focus(), -1);
  EXPECT_THAT(Rows(), ElementsAre("the", "there", "then"));
  Special(Key::ESCAPE);
  EXPECT_FALSE(output_.has_candidate_window());
  EXPECT_EQ(Preedit(), "the");
  Special(Key::ESCAPE);
  EXPECT_EQ(Effect(), "the+");

  // The next letter opens the window again.
  StartWord();
  Special(Key::ESCAPE);
  Type("r");
  EXPECT_THAT(Rows(), ElementsAre("ther", "there", "the", "then"));
}

TEST_F(EnglishHandlerTest, TabAndDownWithoutListGoToTheApplication) {
  Type("zzzzzz");
  Special(Key::TAB);
  EXPECT_EQ(Effect(), "zzzzzz+");
  Type("zzzzzz");
  Special(Key::DOWN);
  EXPECT_EQ(Effect(), "zzzzzz+");
}

TEST_F(EnglishHandlerTest, ShortcutsCommitAndPass) {
  for (const Key::ModifierKey modifier : {Key::CTRL, Key::ALT}) {
    for (const bool in_list : {false, true}) {
      in_list ? EnterList() : StartWord();
      Key key;
      key.set_key_code('a');
      key.add_modifier_keys(modifier);
      Send(key);
      EXPECT_EQ(Effect(), "the+");
      Send(key);
      EXPECT_EQ(Effect(), "pass");

      in_list ? EnterList() : StartWord();
      Special(Key::BACKSPACE, {modifier});
      EXPECT_EQ(Effect(), "the+");
    }
  }
  EnterList();
  Special(Key::ENTER, {Key::SHIFT});
  EXPECT_EQ(Effect(), "the+");
}

TEST_F(EnglishHandlerTest, ModifierAloneChangesNothing) {
  EnterList();
  Key key;
  key.add_modifier_keys(Key::SHIFT);
  Send(key);
  EXPECT_EQ(Effect(), "pass");
  output_.Clear();
  handler_.FillOutput(&output_);
  EXPECT_EQ(Preedit(), "the");
  EXPECT_EQ(Focus(), 0);
}

TEST_F(EnglishHandlerTest, BackspaceToEmpty) {
  Type("t");
  Special(Key::BACKSPACE);
  EXPECT_EQ(Effect(), "");
  EXPECT_FALSE(output_.has_preedit());
  EXPECT_FALSE(output_.has_candidate_window());
  EXPECT_FALSE(handler_.is_composing());
  Special(Key::BACKSPACE);
  EXPECT_EQ(Effect(), "pass");
}

TEST_F(EnglishHandlerTest, NoRowsInAddressesPathsAndNumbers) {
  for (const char c : absl::string_view(".@/_\\5")) {
    handler_.Clear();
    Type(std::string(1, c));
    Type("the");
    EXPECT_EQ(Preedit(), "the") << c;
    EXPECT_FALSE(output_.has_candidate_window()) << c;
    Type(" the");
    EXPECT_TRUE(output_.has_candidate_window()) << c;
  }
  // The mark that ended the word before counts too.
  handler_.Clear();
  Type("the.the");
  EXPECT_FALSE(output_.has_candidate_window());
  handler_.Clear();
  Type("the,the");
  EXPECT_TRUE(output_.has_candidate_window());
  handler_.Clear();
  Type("the\\the");
  EXPECT_FALSE(output_.has_candidate_window());
}

TEST_F(EnglishHandlerTest, NoWordDirectlyBehindALetter) {
  environment_.behind_letter = true;
  Type("a");
  EXPECT_EQ(Effect(), "pass");
  environment_.behind_letter = false;
  Type("t");
  // Only the start of a word is checked.
  environment_.behind_letter = true;
  Type("h");
  EXPECT_EQ(Preedit(), "th");
}

TEST_F(EnglishHandlerTest, PasswordField) {
  environment_.password_field = true;
  Type("a");
  EXPECT_EQ(Effect(), "pass");
  EXPECT_FALSE(output_.has_preedit());

  environment_.password_field = false;
  Type("th");
  environment_.password_field = true;
  Type("e");
  EXPECT_EQ(Effect(), "th+");
  EXPECT_FALSE(handler_.is_composing());
}

TEST_F(EnglishHandlerTest, SpellingFix) {
  Type("recieve");
  EXPECT_THAT(Rows(), ElementsAre("recieve", "receive"));
  Type(" ");
  EXPECT_EQ(Effect(), "recieve ");
  Type("recieve");
  Special(Key::TAB);
  Special(Key::TAB);
  Special(Key::ENTER);
  EXPECT_EQ(Effect(), "receive");
}

TEST_F(EnglishHandlerTest, KanaInputMethodTypesLetters) {
  Key key;
  key.set_key_code('t');
  key.set_key_string("か");
  Send(key);
  EXPECT_EQ(Preedit(), "t");
}

TEST_F(EnglishHandlerTest, Mouse) {
  commands::Output output;
  EXPECT_FALSE(handler_.CommitRow(0, &output));
  EXPECT_FALSE(handler_.HighlightRow(0, &output));
  StartWord();
  EXPECT_FALSE(handler_.HighlightRow(3, &output));
  EXPECT_FALSE(handler_.HighlightRow(-1, &output));
  EXPECT_TRUE(handler_.HighlightRow(2, &output));
  EXPECT_EQ(output.candidate_window().focused_index(), 2);
  EXPECT_EQ(output.preedit().segment(0).value(), "the");
  output.Clear();
  EXPECT_FALSE(handler_.CommitRow(3, &output));
  EXPECT_TRUE(handler_.CommitRow(2, &output));
  EXPECT_EQ(output.result().value(), "then");
  EXPECT_FALSE(handler_.is_composing());
}

TEST_F(EnglishHandlerTest, CommitTypedIgnoresHighlight) {
  EnterList();
  Special(Key::TAB);
  ASSERT_EQ(Focus(), 1);
  commands::Output output;
  handler_.CommitTyped(&output);
  EXPECT_EQ(output.result().value(), "the");
  output.Clear();
  handler_.CommitTyped(&output);
  EXPECT_FALSE(output.has_result());
}

// Whatever the keys are, the text that reaches the application is what was
// typed, unless a row was chosen with Enter or a number in the list.
TEST_F(EnglishHandlerTest, NothingIsCommittedThatWasNotTypedOrChosen) {
  std::mt19937 random(1);
  // Mostly letters and keys that lead into the list, so that rows are often
  // chosen.
  constexpr absl::string_view kCharacters = "ttthhheeernlo'-.,333";
  constexpr Key::SpecialKey kKeys[] = {
      Key::SPACE, Key::TAB,       Key::TAB,    Key::DOWN, Key::UP,
      Key::ENTER, Key::BACKSPACE, Key::ESCAPE, Key::LEFT};
  int chosen = 0;
  for (int i = 0; i < 200000; ++i) {
    output_.Clear();
    handler_.FillOutput(&output_);
    const std::string typed = Preedit();
    const int focus = Focus();
    const std::vector<std::string> rows = Rows();

    std::string character;
    Key::SpecialKey special = Key::NO_SPECIALKEY;
    if (random() % 2 != 0) {
      character = kCharacters[random() % kCharacters.size()];
      Type(character);
    } else {
      special = kKeys[random() % std::size(kKeys)];
      character = special == Key::SPACE ? " " : "";
      Special(special);
    }
    if (!output_.has_result()) {
      continue;
    }
    const std::string& result = output_.result().value();
    if (focus >= 0 && special == Key::ENTER) {
      ASSERT_EQ(result, rows[focus]);
      ++chosen;
    } else if (focus >= 0 && character == "3") {
      ASSERT_EQ(result, rows[2]);
      ++chosen;
    } else {
      ASSERT_EQ(result, absl::StrCat(typed, character));
    }
  }
  EXPECT_GT(chosen, 100);
}

TEST_F(EnglishHandlerTest, CommittedWord) {
  Type("helo ");
  EXPECT_EQ(handler_.TakeCommittedWord(), "helo");
  EXPECT_EQ(handler_.TakeCommittedWord(), "");
  Type("hello.");
  EXPECT_EQ(handler_.TakeCommittedWord(), "hello");
  // Parts of an address or a path are no words.
  Type("com ");
  EXPECT_EQ(handler_.TakeCommittedWord(), "");
  for (const char* text : {"name@", "folder/", "my_", "disk\\"}) {
    Special(Key::ENTER);  // Not behind a joiner any more.
    Type(text);
    EXPECT_EQ(handler_.TakeCommittedWord(), "") << text;
  }
  Special(Key::ENTER);
  Type("th");
  Special(Key::TAB);
  Special(Key::TAB);
  Special(Key::ENTER);
  EXPECT_EQ(handler_.TakeCommittedWord(), "the");
  Type("th");
  Special(Key::BACKSPACE);
  Special(Key::BACKSPACE);
  EXPECT_EQ(handler_.TakeCommittedWord(), "");
}

TEST_F(EnglishHandlerTest, LearnedWordsComeFirst) {
  const TempDirectory directory = testing::MakeTempDirectoryOrDie();
  LearnedWords words(FileUtil::JoinPath(directory.path(), "words.db"));
  words.Learn("then", /*known=*/true);
  Type("th");
  EXPECT_THAT(Rows(), ElementsAre("th", "the", "there", "then"));
  Type(" ");
  environment_.learned_words = &words;
  Type("th");
  EXPECT_THAT(Rows(), ElementsAre("th", "then", "the", "there"));
}

TEST_F(EnglishHandlerTest, NextWordTriggers) {
  const auto trigger = [this](absl::string_view keys) {
    handler_.Clear();
    Type(keys);
    return handler_.TakeNextWordTrigger().value_or("(none)");
  };
  EXPECT_EQ(trigger("hello "), "hello ");
  EXPECT_EQ(trigger("hello,"), "hello,");
  EXPECT_EQ(trigger("hello."), "hello.");
  EXPECT_EQ(trigger("hello?"), "hello?");
  // Nothing typed: the key goes to the application and is the text.
  EXPECT_EQ(trigger(" "), " ");
  EXPECT_EQ(trigger(";"), ";");
  // Taken once.
  EXPECT_FALSE(handler_.TakeNextWordTrigger().has_value());
  // Not after other keys, and not behind an address, a path or code.
  EXPECT_EQ(trigger("hello"), "(none)");
  EXPECT_EQ(trigger("hello-"), "(none)");
  EXPECT_EQ(trigger("a@b "), "(none)");
  EXPECT_EQ(trigger("a/b,"), "(none)");
  EXPECT_EQ(trigger("3rd "), "(none)");
  Special(Key::ENTER);
  EXPECT_FALSE(handler_.TakeNextWordTrigger().has_value());
}

TEST_F(EnglishHandlerTest, NextWordListKeys) {
  const auto show = [this] {
    handler_.Clear();
    handler_.ShowNextWords(7, {{"much", "much"}, {"well", "well"}});
    output_.Clear();
    handler_.FillOutput(&output_);
    ASSERT_THAT(Rows(), ElementsAre("much", "well"));
    ASSERT_TRUE(handler_.ShowsIdleNextWords(7));
    ASSERT_FALSE(handler_.ShowsIdleNextWords(8));
  };
  show();
  EXPECT_TRUE(output_.candidate_window().candidate(0).ai_chosen());
  // Not shown while a word is typed.
  Type("t");
  handler_.ShowNextWords(8, {{"much", "much"}});
  EXPECT_FALSE(handler_.shows_next_words());

  show();
  Special(Key::TAB);
  EXPECT_EQ(Focus(), 0);
  EXPECT_FALSE(handler_.ShowsIdleNextWords(7));
  Special(Key::TAB);
  Special(Key::TAB);
  EXPECT_EQ(Focus(), 0);  // Round.
  Special(Key::TAB, {Key::SHIFT});
  EXPECT_EQ(Focus(), 1);
  Special(Key::ENTER);
  EXPECT_EQ(Effect(), "well");
  EXPECT_EQ(handler_.TakeCommittedWord(), "well");
  EXPECT_FALSE(handler_.shows_next_words());

  show();
  Special(Key::DOWN);
  Type("1");
  EXPECT_EQ(Effect(), "much");

  show();
  Type("1");  // Not entered: a digit is text.
  EXPECT_EQ(Effect(), "+");

  show();
  Special(Key::ESCAPE);
  EXPECT_EQ(Effect(), "+");
  EXPECT_FALSE(handler_.shows_next_words());

  show();
  Special(Key::DOWN);
  Special(Key::ESCAPE);
  EXPECT_EQ(Effect(), "");
  EXPECT_FALSE(handler_.shows_next_words());

  show();
  Type("w");
  EXPECT_EQ(Preedit(), "w");
  EXPECT_FALSE(output_.has_result());

  // A letter that cannot start a word still closes the list.
  show();
  environment_.behind_letter = true;
  Type("w");
  EXPECT_EQ(Effect(), "+");
  EXPECT_FALSE(output_.has_candidate_window());
  environment_.behind_letter = false;

  show();
  EXPECT_TRUE(handler_.CommitRow(1, &output_));
  EXPECT_EQ(output_.result().value(), "well");
  show();
  output_.Clear();
  EXPECT_TRUE(handler_.HighlightRow(1, &output_));
  EXPECT_EQ(Focus(), 1);
  EXPECT_FALSE(handler_.HighlightRow(2, &output_));
}

TEST_F(EnglishHandlerTest, EveryKeyEndsAPendingRequest) {
  handler_.SetNextWordPending(5, true, 0);
  EXPECT_TRUE(handler_.IsNextWordPending(5));
  Key shift;
  shift.add_modifier_keys(Key::SHIFT);
  Send(shift);
  EXPECT_TRUE(handler_.IsNextWordPending(5));
  Type("a");
  EXPECT_FALSE(handler_.IsNextWordPending(5));
  handler_.SetNextWordPending(6, true, 0);
  handler_.Clear();
  EXPECT_FALSE(handler_.IsNextWordPending(6));
}


// A clock with its own time zone; ClockMock is always UTC.
class FixedClock final : public ClockInterface {
 public:
  FixedClock(absl::Time time, absl::TimeZone zone) : time_(time), zone_(zone) {
    Clock::SetClockForUnitTest(this);
  }
  ~FixedClock() override { Clock::SetClockForUnitTest(nullptr); }
  absl::Time GetAbslTime() override { return time_; }
  absl::TimeZone GetTimeZone() override { return zone_; }

 private:
  absl::Time time_;
  absl::TimeZone zone_;
};

// Smart rows and the calculator's list, on Friday 4 December 2026, 16:45 in
// UTC+9.
class EnglishHandlerSmartTest : public EnglishHandlerTest {
 protected:
  EnglishHandlerSmartTest()
      : clock_(absl::FromCivil(absl::CivilSecond(2026, 12, 4, 16, 45, 30),
                               absl::FixedTimeZone(9 * 60 * 60)),
               absl::FixedTimeZone(9 * 60 * 60)),
        words_(std::make_shared<const WordIndex>(ParseFrequencyList(
                   "date 100\ndates 90\ndated 80\ndatabase 70\n"
                   "datum 60\ndata 55\ndateline 52\ndatebook 51\n"
                   "time 50\ntimes 45\n"
                   "timer 40\narrow 35\narrows 30\nupdate 25\n")),
               nullptr) {
    environment_.engine = &words_;
  }

  std::vector<bool> AiLabels() const {
    std::vector<bool> labels;
    for (const auto& candidate : output_.candidate_window().candidate()) {
      labels.push_back(candidate.ai_chosen());
    }
    return labels;
  }

  FixedClock clock_;
  EnglishEngine words_;
};

TEST_F(EnglishHandlerSmartTest, DateRowsComeFirstAfterTheTypedWord) {
  Type("date");
  EXPECT_EQ(Preedit(), "date");
  // At most 9 rows: the typed word, five dates, then completions.
  EXPECT_THAT(Rows(), ElementsAre("date", "December 4, 2026",
                                  "4 December 2026", "2026-12-04", "12/4/2026",
                                  "2026/12/04", "dates", "dated", "dateline"));
  // Never highlighted, no numbers, no AI label.
  const commands::CandidateWindow& window = output_.candidate_window();
  EXPECT_EQ(window.category(), commands::SUGGESTION);
  EXPECT_FALSE(window.has_focused_index());
  EXPECT_EQ(Focus(), -1);
  for (const auto& candidate : window.candidate()) {
    EXPECT_FALSE(candidate.annotation().has_shortcut());
    EXPECT_FALSE(candidate.has_ai_chosen());
  }
}

TEST_F(EnglishHandlerSmartTest, EveryTrigger) {
  // The typed word and the rows that follow it; spelling fixes after them
  // depend on the word list and are left out.
  const auto rows_after_typed = [&](absl::string_view word, size_t smart) {
    handler_.Clear();
    Type(word);
    std::vector<std::string> rows = Rows();
    rows.resize(std::min(rows.size(), smart + 1));
    return rows;
  };
  EXPECT_THAT(rows_after_typed("today", 5),
              ElementsAre("today", "December 4, 2026", "4 December 2026",
                          "2026-12-04", "12/4/2026", "2026/12/04"));
  EXPECT_THAT(rows_after_typed("tomorrow", 5),
              ElementsAre("tomorrow", "December 5, 2026", "5 December 2026",
                          "2026-12-05", "12/5/2026", "2026/12/05"));
  EXPECT_THAT(rows_after_typed("yesterday", 5),
              ElementsAre("yesterday", "December 3, 2026", "3 December 2026",
                          "2026-12-03", "12/3/2026", "2026/12/03"));
  EXPECT_THAT(rows_after_typed("time", 4),
              ElementsAre("time", "4:45 PM", "16:45", "times", "timer"));
  EXPECT_THAT(rows_after_typed("now", 2), ElementsAre("now", "4:45 PM", "16:45"));
  EXPECT_THAT(rows_after_typed("day", 1), ElementsAre("day", "Friday"));
  EXPECT_THAT(rows_after_typed("weekday", 1), ElementsAre("weekday", "Friday"));
  EXPECT_THAT(rows_after_typed("month", 1), ElementsAre("month", "December"));
  EXPECT_THAT(rows_after_typed("year", 1), ElementsAre("year", "2026"));
  EXPECT_THAT(rows_after_typed("arrow", 5),
              ElementsAre("arrow", "→", "←", "↑", "↓", "arrows"));
  EXPECT_THAT(rows_after_typed("degree", 1), ElementsAre("degree", "°"));
  EXPECT_THAT(rows_after_typed("copyright", 1), ElementsAre("copyright", "©"));
  EXPECT_THAT(rows_after_typed("trademark", 1), ElementsAre("trademark", "™"));
  EXPECT_THAT(rows_after_typed("tm", 1), ElementsAre("tm", "™"));
  EXPECT_THAT(rows_after_typed("registered", 1), ElementsAre("registered", "®"));
  EXPECT_THAT(rows_after_typed("euro", 1), ElementsAre("euro", "€"));
  EXPECT_THAT(rows_after_typed("yen", 1), ElementsAre("yen", "¥"));
  EXPECT_THAT(rows_after_typed("pound", 1), ElementsAre("pound", "£"));
  EXPECT_THAT(rows_after_typed("plusminus", 1), ElementsAre("plusminus", "±"));
  EXPECT_THAT(rows_after_typed("times", 1), ElementsAre("times", "×"));
  EXPECT_THAT(rows_after_typed("divide", 1), ElementsAre("divide", "÷"));
  EXPECT_THAT(rows_after_typed("check", 1), ElementsAre("check", "✓"));
  EXPECT_THAT(rows_after_typed("dash", 2), ElementsAre("dash", "—", "–"));
  EXPECT_THAT(rows_after_typed("ellipsis", 1), ElementsAre("ellipsis", "…"));
  EXPECT_THAT(rows_after_typed("section", 1), ElementsAre("section", "§"));
  EXPECT_THAT(rows_after_typed("bullet", 1), ElementsAre("bullet", "•"));
  // Capitals: the trigger still counts, the typed word stays as typed.
  EXPECT_THAT(rows_after_typed("Now", 2), ElementsAre("Now", "4:45 PM", "16:45"));
  EXPECT_THAT(rows_after_typed("TM", 1), ElementsAre("TM", "™"));
  EXPECT_EQ(rows_after_typed("DATE", 5)[1], "December 4, 2026");
}

TEST_F(EnglishHandlerSmartTest, OnlyTheWholeTypedWord) {
  // While typing "date" the rows appear only at the last letter, and go again
  // with one more.
  Type("dat");
  EXPECT_THAT(Rows(), ElementsAre("dat", "date", "dates", "dated", "database",
                                  "datum", "data", "dateline", "datebook"));
  Type("e");
  EXPECT_EQ(Rows()[1], "December 4, 2026");
  Type("d");
  EXPECT_THAT(Rows(), IsEmpty());
  Special(Key::BACKSPACE);
  EXPECT_EQ(Rows()[1], "December 4, 2026");
  handler_.Clear();
  Type("update");
  EXPECT_THAT(Rows(), IsEmpty());
  handler_.Clear();
  Type("arrows");
  EXPECT_THAT(Rows(), IsEmpty());
  // Not inside addresses, paths and code.
  for (const char* text : {"a.date", "x@date", "f/date", "my_date", "3date"}) {
    Special(Key::ENTER);
    handler_.Clear();
    Type(text);
    EXPECT_THAT(Rows(), IsEmpty()) << text;
  }
}

TEST_F(EnglishHandlerSmartTest, KeysAsForWordCompletions) {
  // Space commits exactly what was typed.
  Type("date ");
  EXPECT_EQ(Effect(), "date ");
  EXPECT_EQ(handler_.TakeCommittedWord(), "date");
  // Enter with nothing highlighted: the typed word and the key.
  Type("date");
  Special(Key::ENTER);
  EXPECT_EQ(Effect(), "date+");
  // Tab or Down enters the list at the typed word; the next press reaches the
  // first smart row and Enter takes it.
  Type("date");
  Special(Key::TAB);
  EXPECT_EQ(Focus(), 0);
  Special(Key::TAB);
  EXPECT_EQ(Focus(), 1);
  EXPECT_EQ(Preedit(), "date");
  Special(Key::ENTER);
  EXPECT_EQ(Effect(), "December 4, 2026");
  // Smart rows are never learned.
  EXPECT_EQ(handler_.TakeCommittedWord(), "");
  Type("date");
  Special(Key::DOWN);
  Special(Key::DOWN);
  Special(Key::DOWN);
  EXPECT_EQ(Focus(), 2);
  // Space still commits the typed word, whatever is highlighted.
  Type(" ");
  EXPECT_EQ(Effect(), "date ");
  // A number after Tab.
  Type("date");
  Special(Key::TAB);
  Type("4");
  EXPECT_EQ(Effect(), "2026-12-04");
  EXPECT_EQ(handler_.TakeCommittedWord(), "");
  // A completion after the smart rows is a word and learned.
  Type("date");
  Special(Key::TAB);
  Type("7");
  EXPECT_EQ(Effect(), "dates");
  EXPECT_EQ(handler_.TakeCommittedWord(), "dates");
  // A click.
  Type("arrow");
  output_.Clear();
  EXPECT_TRUE(handler_.HighlightRow(2, &output_));
  EXPECT_EQ(Focus(), 2);
  output_.Clear();
  EXPECT_TRUE(handler_.CommitRow(2, &output_));
  EXPECT_EQ(output_.result().value(), "←");
  EXPECT_EQ(handler_.TakeCommittedWord(), "");
  // Esc leaves the list, then closes the window.
  Type("now");
  Special(Key::TAB);
  Special(Key::ESCAPE);
  EXPECT_EQ(Focus(), -1);
  EXPECT_THAT(Rows(), ElementsAre("now", "4:45 PM", "16:45"));
  Special(Key::ESCAPE);
  EXPECT_THAT(Rows(), IsEmpty());
  EXPECT_EQ(Preedit(), "now");
}

TEST_F(EnglishHandlerSmartTest, RowsWhileTheWordListLoads) {
  environment_.engine = nullptr;
  Type("time");
  EXPECT_THAT(Rows(), ElementsAre("time", "4:45 PM", "16:45"));
}

TEST_F(EnglishHandlerSmartTest, ClockIsReadWhenTheListIsBuilt) {
  Type("tim");
  Type("e");
  EXPECT_THAT(Rows(), ElementsAre("time", "4:45 PM", "16:45", "times",
                                  "timer"));
  // The next minute: the next list has the new time.
  FixedClock later(absl::FromCivil(absl::CivilSecond(2026, 12, 4, 16, 46, 0),
                                   absl::FixedTimeZone(9 * 60 * 60)),
                   absl::FixedTimeZone(9 * 60 * 60));
  Special(Key::BACKSPACE);
  Type("e");
  EXPECT_THAT(Rows(), ElementsAre("time", "4:46 PM", "16:46", "times",
                                  "timer"));
}

TEST_F(EnglishHandlerSmartTest, NoRowsInPasswordFields) {
  environment_.password_field = true;
  Type("date");
  EXPECT_EQ(Effect(), "pass");
  EXPECT_FALSE(output_.has_preedit());
  EXPECT_FALSE(output_.has_candidate_window());
  Type("12*3=");
  EXPECT_EQ(Effect(), "pass");
  EXPECT_FALSE(output_.has_candidate_window());
}

TEST_F(EnglishHandlerSmartTest, Calculation) {
  Type("12*3");
  EXPECT_EQ(Effect(), "pass");
  EXPECT_FALSE(handler_.TakeCalculationOpened());
  Type("=");
  // "=" goes to the application, and the result is offered after it.
  EXPECT_TRUE(output_.consumed());
  EXPECT_TRUE(output_.pass_key_to_application());
  EXPECT_FALSE(output_.has_result());
  EXPECT_FALSE(output_.has_preedit());
  EXPECT_THAT(Rows(), ElementsAre("36"));
  EXPECT_THAT(AiLabels(), ElementsAre(false));
  EXPECT_FALSE(output_.candidate_window().candidate(0).has_ai_chosen());
  EXPECT_EQ(Focus(), -1);
  EXPECT_EQ(output_.candidate_window().category(), commands::SUGGESTION);
  EXPECT_TRUE(handler_.TakeCalculationOpened());
  EXPECT_FALSE(handler_.TakeCalculationOpened());
  EXPECT_TRUE(handler_.ShowsIdleNextWords(
      EnglishHandler::kCalculationGeneration));
  // Tab enters the list, Enter takes the result. Not a word to learn.
  Special(Key::TAB);
  EXPECT_EQ(Focus(), 0);
  Special(Key::ENTER);
  EXPECT_EQ(Effect(), "36");
  EXPECT_EQ(handler_.TakeCommittedWord(), "");
  EXPECT_FALSE(handler_.shows_next_words());

  // A number after Down; a click.
  Type(" (2+3)/4=");
  EXPECT_THAT(Rows(), ElementsAre("1.25"));
  Special(Key::DOWN);
  Type("1");
  EXPECT_EQ(Effect(), "1.25");
  Type(" 2^10=");
  output_.Clear();
  EXPECT_TRUE(handler_.CommitRow(0, &output_));
  EXPECT_EQ(output_.result().value(), "1024");

  // Before the list is entered, every other key closes it and goes to the
  // application: Space, Enter, a digit, Esc.
  for (const Key::SpecialKey special :
       {Key::SPACE, Key::ENTER, Key::ESCAPE, Key::BACKSPACE}) {
    Type(" 1+1=");
    ASSERT_THAT(Rows(), ElementsAre("2"));
    Special(special);
    EXPECT_EQ(Effect(), "+") << special;
    EXPECT_FALSE(handler_.shows_next_words());
  }
  Type(" 1+1=");
  Type("5");
  EXPECT_EQ(Effect(), "+");
  EXPECT_FALSE(handler_.shows_next_words());
  // A letter starts a word.
  Type(" 1+1=");
  Type("a");
  EXPECT_EQ(Preedit(), "a");
  EXPECT_FALSE(handler_.shows_next_words());
}

TEST_F(EnglishHandlerSmartTest, CalculationOnlyForCompleteExpressions) {
  for (const char* text :
       {"12=", "12*=", "*3=", "(2+3=", "2+3)=", "-3=", "+3=", "1/0=", "(5)=",
        "=", "1+2+=", "1++=", "x12*3="}) {
    handler_.Clear();
    Special(Key::ENTER);  // A clean start, as after a new line.
    Type(text);
    EXPECT_FALSE(handler_.shows_next_words()) << text;
    EXPECT_FALSE(output_.has_candidate_window()) << text;
  }
  // "x=1+2=": the word "x=" ends at "=", then "1+2" is a new expression.
  handler_.Clear();
  Type("x=1+2=");
  EXPECT_THAT(Rows(), ElementsAre("3"));
}

TEST_F(EnglishHandlerSmartTest, ExpressionRun) {
  // The run starts after a word.
  Type("it 12*3=");
  EXPECT_THAT(Rows(), ElementsAre("36"));
  // A word typed into the expression ends it.
  handler_.Clear();
  Type("x12*3=");
  EXPECT_THAT(Rows(), IsEmpty());
  // Spaces belong to it.
  handler_.Clear();
  Type("12 * 3 =");
  EXPECT_THAT(Rows(), ElementsAre("36"));
  // Backspace takes back the last character.
  handler_.Clear();
  Type("12*4");
  Special(Key::BACKSPACE);
  Type("3=");
  EXPECT_THAT(Rows(), ElementsAre("36"));
  // Any other key ends the run.
  for (const Key::SpecialKey special :
       {Key::LEFT, Key::ENTER, Key::TAB, Key::UP, Key::ESCAPE}) {
    handler_.Clear();
    Type("12*");
    Special(special);
    Type("3=");
    EXPECT_THAT(Rows(), IsEmpty()) << special;
  }
  handler_.Clear();
  Type("12*3,4=");
  EXPECT_THAT(Rows(), IsEmpty());
  // Numpad keys.
  handler_.Clear();
  Special(Key::NUMPAD1);
  Special(Key::NUMPAD2);
  Special(Key::MULTIPLY);
  Special(Key::NUMPAD3);
  Special(Key::EQUALS);
  EXPECT_THAT(Rows(), ElementsAre("36"));
  // A shortcut ends it too.
  handler_.Clear();
  Type("12*3");
  Special(Key::SPACE, {Key::CTRL});
  Type("=");
  EXPECT_THAT(Rows(), IsEmpty());
  // Far too long: no result, also after Backspace.
  handler_.Clear();
  std::string long_run = "1";
  for (int i = 0; i < 40; ++i) {
    long_run += "+1";
  }
  Type(long_run);
  Special(Key::BACKSPACE);
  Type("=");
  EXPECT_THAT(Rows(), IsEmpty());
  // Clear() forgets it.
  handler_.Clear();
  Type("12*3");
  handler_.Clear();
  Type("=");
  EXPECT_THAT(Rows(), IsEmpty());
}

TEST_F(EnglishHandlerSmartTest, CalculationAndNextWords) {
  // The model's rows keep the AI label; the result never has it.
  Type("hello ");
  handler_.ShowNextWords(7, {{.text = "world", .insert = "world"}});
  output_.Clear();
  handler_.FillOutput(&output_);
  EXPECT_THAT(AiLabels(), ElementsAre(true));
  // A digit closes the next-word list and starts an expression.
  Type("2*4");
  EXPECT_FALSE(handler_.shows_next_words());
  Type("=");
  EXPECT_THAT(Rows(), ElementsAre("8"));
  EXPECT_THAT(AiLabels(), ElementsAre(false));
  // The next-word poll of request 7 does not touch it.
  EXPECT_FALSE(handler_.ShowsIdleNextWords(7));
  EXPECT_TRUE(handler_.ShowsIdleNextWords(
      EnglishHandler::kCalculationGeneration));
}

}  // namespace
}  // namespace english
}  // namespace mozc

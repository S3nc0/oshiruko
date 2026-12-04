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
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "base/util.h"
#include "english/english_engine.h"
#include "english/learned_words.h"
#include "english/next_word.h"
#include "english/smart_suggestions.h"
#include "protocol/candidate_window.pb.h"
#include "protocol/commands.pb.h"

namespace mozc {
namespace english {
namespace {

using commands::KeyEvent;

// Shift is part of the character already ("A", "?"). With a special key it is
// a command, such as Shift+Enter.
bool IsShortcut(const KeyEvent& key) {
  return absl::c_any_of(key.modifier_keys(), [&key](int modifier) {
    switch (modifier) {
      case KeyEvent::KEY_DOWN:
      case KeyEvent::KEY_UP:
      case KeyEvent::CAPS:
        return false;
      case KeyEvent::SHIFT:
      case KeyEvent::LEFT_SHIFT:
      case KeyEvent::RIGHT_SHIFT:
        return key.has_special_key();
      default:
        return true;
    }
  });
}

bool HasShift(const KeyEvent& key) {
  return absl::c_any_of(key.modifier_keys(), [](int modifier) {
    return modifier == KeyEvent::SHIFT || modifier == KeyEvent::LEFT_SHIFT ||
           modifier == KeyEvent::RIGHT_SHIFT;
  });
}

bool IsOnlyShifted(const KeyEvent& key) {
  return HasShift(key) && absl::c_all_of(key.modifier_keys(), [](int modifier) {
           return modifier == KeyEvent::SHIFT ||
                  modifier == KeyEvent::LEFT_SHIFT ||
                  modifier == KeyEvent::RIGHT_SHIFT ||
                  modifier == KeyEvent::CAPS;
         });
}

bool IsModifierOnly(const KeyEvent& key) {
  return !key.has_key_code() && !key.has_special_key() &&
         key.modifier_keys_size() > 0;
}

// The ASCII character the key types, or 0. Kana of `key_string` is ignored:
// this is English mode.
char TypedCharacter(const KeyEvent& key) {
  if (IsShortcut(key)) {
    return 0;
  }
  if (key.has_special_key()) {
    const int digit = key.special_key() - KeyEvent::NUMPAD0;
    return digit >= 0 && digit <= 9 ? static_cast<char>('0' + digit) : 0;
  }
  return key.has_key_code() && key.key_code() < 0x80 &&
                 absl::ascii_isgraph(static_cast<uint8_t>(key.key_code()))
             ? static_cast<char>(key.key_code())
             : 0;
}

// Rows after the typed word: the engine's completions and fixes, with smart
// rows taking the first places.
constexpr size_t kMaxSuggestions =
    EnglishEngine::kMaxCompletions + EnglishEngine::kMaxFixes;

// The character `key` adds to an arithmetic expression, numpad keys and the
// space included, or 0.
char ExpressionCharacter(const KeyEvent& key) {
  if (key.has_special_key() && !IsShortcut(key)) {
    switch (key.special_key()) {
      case KeyEvent::SPACE:
        return ' ';
      case KeyEvent::MULTIPLY:
        return '*';
      case KeyEvent::ADD:
        return '+';
      case KeyEvent::SUBTRACT:
        return '-';
      case KeyEvent::DECIMAL:
        return '.';
      case KeyEvent::DIVIDE:
        return '/';
      case KeyEvent::EQUALS:
        return '=';
      default:
        break;
    }
  }
  if (key.special_key() == KeyEvent::SPACE && IsOnlyShifted(key)) {
    return ' ';
  }
  return TypedCharacter(key);
}

bool IsJoiner(char c) {
  return absl::ascii_isdigit(c) || c == '.' || c == '@' || c == '/' ||
         c == '_' || c == '\\';
}

bool IsWordCharacter(char c) {
  return absl::ascii_isalnum(c) || c == '\'' || c == '-';
}

bool IsEnter(const KeyEvent& key) {
  return key.special_key() == KeyEvent::ENTER ||
         key.special_key() == KeyEvent::VIRTUAL_ENTER ||
         key.special_key() == KeyEvent::SEPARATOR;
}

// Punctuation after which a next word may follow.
bool IsSentenceMark(char c) {
  return c == ',' || c == '.' || c == '!' || c == '?' || c == ';' || c == ':';
}

// Space (also with Shift) or one of the marks above: the text such a key puts
// before the cursor. Empty for other keys.
std::string NextWordTriggerText(const KeyEvent& key) {
  if (key.special_key() == KeyEvent::SPACE &&
      (!IsShortcut(key) || IsOnlyShifted(key))) {
    return " ";
  }
  const char c = TypedCharacter(key);
  return IsSentenceMark(c) ? std::string(1, c) : std::string();
}

}  // namespace

bool EnglishHandler::WouldConsume(const KeyEvent& key,
                                  const Environment& environment) const {
  if (IsModifierOnly(key)) {
    return false;
  }
  // With the next-word list open every key closes it, which needs an output.
  return is_composing() || !next_words_.empty() ||
         (absl::ascii_isalpha(TypedCharacter(key)) &&
          !environment.password_field && !environment.behind_letter) ||
         Calculation(key, environment).has_value();
}

void EnglishHandler::SendKey(const KeyEvent& key,
                             const Environment& environment,
                             commands::Output* output) {
  const bool consumed = WouldConsume(key, environment);
  output->set_consumed(consumed);
  if (IsModifierOnly(key)) {
    return;
  }
  // Every other key changes the text: an answer still on its way is stale.
  next_word_trigger_.reset();
  next_word_pending_ = false;
  if (is_composing()) {
    SendKeyWhileComposing(key, environment, output);
    return;
  }
  if (!next_words_.empty() && SendKeyToNextWords(key, environment, output)) {
    return;
  }
  const char c = TypedCharacter(key);
  if (std::optional<std::string> value = Calculation(key, environment);
      value.has_value()) {
    ShowCalculation(*std::move(value), output);
  } else if (WouldConsume(key, environment)) {
    word_is_joined_ = after_joiner_;
    expression_.clear();
    typed_ = std::string(1, c);
    UpdateRows(environment);
    FillOutput(output);
  } else {
    // The key goes to the application.
    if (std::string trigger = NextWordTriggerText(key); !trigger.empty()) {
      next_word_trigger_ = std::move(trigger);
    }
    TrackExpression(key, environment);
  }
  after_joiner_ = IsJoiner(c);
}

std::optional<std::string> EnglishHandler::Calculation(
    const KeyEvent& key, const Environment& environment) const {
  if (is_composing() || !next_words_.empty() || environment.password_field ||
      expression_.empty() || ExpressionCharacter(key) != '=') {
    return std::nullopt;
  }
  return Calculate(expression_);
}

void EnglishHandler::ShowCalculation(std::string value,
                                     commands::Output* output) {
  expression_.clear();
  next_words_.clear();
  std::string insert = value;
  next_words_.push_back(
      {.text = std::move(value), .insert = std::move(insert), .ai = false});
  next_word_generation_ = kCalculationGeneration;
  focused_row_.reset();
  calculation_opened_ = true;
  // "=" itself goes to the application; the list stays.
  output->set_consumed(true);
  output->set_pass_key_to_application(true);
  FillNextWords(output);
}

void EnglishHandler::TrackExpression(const KeyEvent& key,
                                     const Environment& environment) {
  if (environment.password_field) {
    expression_.clear();
    return;
  }
  if (key.special_key() == KeyEvent::BACKSPACE && !IsShortcut(key)) {
    // A run that grew too long stays too long.
    if (!expression_.empty() && expression_.size() <= kMaxExpressionLength) {
      expression_.pop_back();
    }
    return;
  }
  const char c = ExpressionCharacter(key);
  if (c == 0 || c == '=' || !IsExpressionCharacter(c)) {
    expression_.clear();
    return;
  }
  // One character past the limit marks the run as too long to calculate.
  if (expression_.size() <= kMaxExpressionLength) {
    expression_.push_back(c);
  }
}

bool EnglishHandler::SendKeyToNextWords(const KeyEvent& key,
                                        const Environment& environment,
                                        commands::Output* output) {
  const char c = TypedCharacter(key);
  const bool shortcut = IsShortcut(key);
  const int rows = static_cast<int>(next_words_.size());
  const auto move = [&](int step) {
    focused_row_ = focused_row_.has_value()
                       ? (*focused_row_ + step + rows) % rows
                       : 0;
    FillNextWords(output);
  };
  if (focused_row_.has_value()) {
    if (absl::ascii_isdigit(c)) {
      if (const int row = c - '1'; row >= 0 && row < rows) {
        CommitNextWord(row, output);
      } else {
        // No such row. Ignore the key instead of guessing.
        FillNextWords(output);
      }
      return true;
    }
    if (IsEnter(key) && !shortcut) {
      CommitNextWord(*focused_row_, output);
      return true;
    }
    switch (key.special_key()) {
      case KeyEvent::TAB:
        if (!shortcut || IsOnlyShifted(key)) {
          move(shortcut ? -1 : 1);
          return true;
        }
        break;
      case KeyEvent::DOWN:
      case KeyEvent::UP:
        if (!shortcut) {
          move(key.special_key() == KeyEvent::DOWN ? 1 : -1);
          return true;
        }
        break;
      case KeyEvent::ESCAPE:
        // Leaves the list; the application does not get this Esc.
        CloseNextWords();
        return true;
      default:
        break;
    }
  } else if ((key.special_key() == KeyEvent::TAB ||
              key.special_key() == KeyEvent::DOWN) &&
             !shortcut) {
    move(1);
    return true;
  }

  // Every other key closes the list and does what it does without one.
  CloseNextWords();
  if (WouldConsume(key, environment)) {
    // A letter starts a word; "=" behind an expression opens the calculator's
    // list.
    return false;
  }
  output->set_consumed(true);
  output->set_pass_key_to_application(true);
  if (std::string trigger = NextWordTriggerText(key); !trigger.empty()) {
    next_word_trigger_ = std::move(trigger);
  }
  TrackExpression(key, environment);
  after_joiner_ = IsJoiner(c);
  return true;
}

void EnglishHandler::SendKeyWhileComposing(const KeyEvent& key,
                                           const Environment& environment,
                                           commands::Output* output) {
  const auto commit_and_pass = [&] {
    word_is_joined_ = word_is_joined_ || TypedCharacter(key) == '\\';
    CommitTyped(output);
    output->set_pass_key_to_application(true);
    after_joiner_ = IsJoiner(TypedCharacter(key));
  };

  // The field became a password field: keep nothing.
  if (environment.password_field) {
    commit_and_pass();
    return;
  }

  if (const char c = TypedCharacter(key); c != 0) {
    if (focused_row_.has_value() && absl::ascii_isdigit(c)) {
      const int row = c - '1';
      if (row >= 0 && row <= static_cast<int>(suggestions_.size())) {
        CommitRow(row, output);
      } else {
        // No such row. Ignore the key instead of guessing.
        FillOutput(output);
      }
      return;
    }
    if (IsWordCharacter(c)) {
      typed_.push_back(c);
      UpdateRows(environment);
      FillOutput(output);
      return;
    }
    if (c == '\\') {
      // The yen key may have to become a yen sign, which only the client knows.
      commit_and_pass();
      return;
    }
    // "name@" and "folder/" begin an address or a path. "word." ends a sentence.
    word_is_joined_ = word_is_joined_ || (IsJoiner(c) && c != '.');
    const bool trigger = IsSentenceMark(c) && MayAskNextWordAfterTyped();
    std::string text = absl::StrCat(typed_, std::string(1, c));
    Commit(typed_, std::string(1, c), output);
    if (trigger) {
      next_word_trigger_ = std::move(text);
    }
    after_joiner_ = IsJoiner(c);
    return;
  }

  // Shift moves backwards with Tab. With Space it is still a space.
  const bool shortcut = IsShortcut(key);
  const bool only_shifted = IsOnlyShifted(key);
  if (key.special_key() == KeyEvent::SPACE && (!shortcut || only_shifted)) {
    const bool trigger = MayAskNextWordAfterTyped();
    std::string text = absl::StrCat(typed_, " ");
    Commit(typed_, " ", output);
    if (trigger) {
      next_word_trigger_ = std::move(text);
    }
    return;
  }
  if (key.special_key() == KeyEvent::TAB && !suggestions_.empty() &&
      (!shortcut || (only_shifted && focused_row_.has_value()))) {
    MoveFocus(shortcut ? -1 : 1);
    FillOutput(output);
    return;
  }
  if (shortcut) {
    commit_and_pass();
    return;
  }

  if (IsEnter(key)) {
    if (focused_row_.has_value()) {
      CommitRow(*focused_row_, output);
    } else {
      commit_and_pass();
    }
    return;
  }

  switch (key.special_key()) {
    case KeyEvent::DOWN:
      if (!suggestions_.empty()) {
        MoveFocus(1);
        FillOutput(output);
        return;
      }
      break;
    case KeyEvent::UP:
      if (focused_row_.has_value()) {
        MoveFocus(-1);
        FillOutput(output);
        return;
      }
      break;
    case KeyEvent::BACKSPACE:
      typed_.pop_back();
      if (typed_.empty()) {
        Clear();
      } else {
        UpdateRows(environment);
      }
      FillOutput(output);
      return;
    case KeyEvent::ESCAPE:
      if (focused_row_.has_value()) {
        focused_row_.reset();
        FillOutput(output);
        return;
      }
      if (!suggestions_.empty()) {
        // Closes the window until the next letter.
        suggestions_.clear();
        FillOutput(output);
        return;
      }
      break;
    default:
      break;
  }
  commit_and_pass();
}

void EnglishHandler::MoveFocus(int step) {
  const int rows = static_cast<int>(suggestions_.size()) + 1;
  // Tab and ↓ enter the list at the top row the window shows, the typed word.
  focused_row_ =
      focused_row_.has_value() ? (*focused_row_ + step + rows) % rows : 0;
}

bool EnglishHandler::MayAskNextWordAfterTyped() const {
  // The same words that get no rows: joined to an address, a path or code, or
  // with a digit ("3rd", "abc1", parts of ids and keys).
  return !word_is_joined_ &&
         !absl::c_any_of(typed_, [](char c) { return absl::ascii_isdigit(c); });
}

void EnglishHandler::UpdateRows(const Environment& environment) {
  focused_row_.reset();
  suggestions_.clear();
  if (word_is_joined_ ||
      absl::c_any_of(typed_, [](char c) { return absl::ascii_isdigit(c); })) {
    return;
  }
  // Smart rows first. The clock is read only for a trigger word.
  for (std::string& row : SmartRows(typed_)) {
    suggestions_.push_back(
        {.text = std::move(row), .kind = EnglishEngine::Suggestion::kSmart});
  }
  if (environment.engine == nullptr) {
    return;
  }
  const size_t smart = suggestions_.size();
  for (EnglishEngine::Suggestion& suggestion : environment.engine->Suggest(
           typed_, environment.learned_words != nullptr
                       ? environment.learned_words->Complete(typed_)
                       : std::vector<std::string>())) {
    if (suggestions_.size() >= kMaxSuggestions) {
      break;
    }
    if (std::any_of(suggestions_.begin(), suggestions_.begin() + smart,
                    [&](const EnglishEngine::Suggestion& row) {
                      return row.text == suggestion.text;
                    })) {
      continue;
    }
    suggestions_.push_back(std::move(suggestion));
  }
}

void EnglishHandler::Clear() {
  typed_.clear();
  suggestions_.clear();
  focused_row_.reset();
  word_is_joined_ = false;
  after_joiner_ = false;
  next_words_.clear();
  next_word_pending_ = false;
  next_word_trigger_.reset();
  expression_.clear();
  calculation_opened_ = false;
}

std::optional<std::string> EnglishHandler::TakeNextWordTrigger() {
  return std::exchange(next_word_trigger_, std::nullopt);
}

void EnglishHandler::SetNextWordPending(uint32_t generation, bool after_space,
                                        int64_t issued_at_msec) {
  next_word_pending_ = true;
  next_word_generation_ = generation;
  next_word_after_space_ = after_space;
  next_word_issued_at_msec_ = issued_at_msec;
}

void EnglishHandler::ShowNextWords(uint32_t generation,
                                   std::vector<NextWord> words) {
  next_word_pending_ = false;
  if (is_composing() || words.empty()) {
    return;
  }
  next_words_ = std::move(words);
  next_word_generation_ = generation;
  focused_row_.reset();
}

void EnglishHandler::CloseNextWords() {
  next_words_.clear();
  focused_row_.reset();
}

bool EnglishHandler::CommitNextWord(int32_t row, commands::Output* output) {
  if (is_composing() || row < 0 ||
      row >= static_cast<int32_t>(next_words_.size())) {
    return false;
  }
  commands::Result* result = output->mutable_result();
  result->set_type(commands::Result::STRING);
  const NextWord& chosen = next_words_[row];
  result->set_value(chosen.insert);
  // The model's word is chosen like a completion: counted if learning is on.
  // The calculator's result is not a word.
  committed_word_ = chosen.ai ? chosen.text : std::string();
  after_joiner_ = !chosen.insert.empty() && IsJoiner(chosen.insert.back());
  expression_.clear();
  CloseNextWords();
  output->set_consumed(true);
  output->clear_preedit();
  output->clear_candidate_window();
  return true;
}

std::string EnglishHandler::TakeCommittedWord() {
  return std::exchange(committed_word_, std::string());
}

void EnglishHandler::Commit(std::string word, absl::string_view suffix,
                            commands::Output* output) {
  commands::Result* result = output->mutable_result();
  result->set_type(commands::Result::STRING);
  result->set_value(absl::StrCat(word, suffix));
  committed_word_ = word_is_joined_ ? std::string() : std::move(word);
  Clear();
  output->clear_preedit();
  output->clear_candidate_window();
}

void EnglishHandler::CommitTyped(commands::Output* output) {
  if (is_composing()) {
    Commit(typed_, "", output);
  }
}

bool EnglishHandler::CommitRow(int32_t id, commands::Output* output) {
  if (!is_composing()) {
    return CommitNextWord(id, output);
  }
  if (id < 0 ||
      id > static_cast<int32_t>(suggestions_.size())) {
    return false;
  }
  const bool smart =
      id > 0 && suggestions_[id - 1].kind == EnglishEngine::Suggestion::kSmart;
  Commit(id == 0 ? typed_ : suggestions_[id - 1].text, "", output);
  if (smart) {
    // A date or a symbol is not a word to learn.
    committed_word_.clear();
  }
  return true;
}

bool EnglishHandler::HighlightRow(int32_t id, commands::Output* output) {
  if (!is_composing() && !next_words_.empty()) {
    if (id < 0 || id >= static_cast<int32_t>(next_words_.size())) {
      return false;
    }
    focused_row_ = id;
    FillNextWords(output);
    return true;
  }
  if (suggestions_.empty() || id < 0 ||
      id > static_cast<int32_t>(suggestions_.size())) {
    return false;
  }
  focused_row_ = id;
  FillOutput(output);
  return true;
}

void EnglishHandler::FillOutput(commands::Output* output) const {
  if (!is_composing()) {
    FillNextWords(output);
    return;
  }
  const uint32_t length = static_cast<uint32_t>(Util::CharsLen(typed_));
  commands::Preedit* preedit = output->mutable_preedit();
  preedit->set_cursor(length);
  commands::Preedit::Segment* segment = preedit->add_segment();
  segment->set_annotation(commands::Preedit::Segment::UNDERLINE);
  segment->set_value(typed_);
  segment->set_value_length(length);

  // The typed word alone is not worth a window.
  if (suggestions_.empty()) {
    return;
  }
  const size_t rows = suggestions_.size() + 1;
  commands::CandidateWindow* window = output->mutable_candidate_window();
  window->set_size(static_cast<uint32_t>(rows));
  window->set_position(0);
  window->set_display_type(commands::MAIN);
  for (size_t i = 0; i < rows; ++i) {
    commands::CandidateWindow::Candidate* candidate = window->add_candidate();
    candidate->set_index(static_cast<uint32_t>(i));
    candidate->set_id(static_cast<int32_t>(i));
    candidate->set_value(i == 0 ? typed_ : suggestions_[i - 1].text);
    // Numbers are shown only while the number keys choose a row.
    if (focused_row_.has_value()) {
      candidate->mutable_annotation()->set_shortcut(absl::StrCat(i + 1));
    }
  }
  if (focused_row_.has_value()) {
    window->set_category(commands::PREDICTION);
    window->set_focused_index(static_cast<uint32_t>(*focused_row_));
    window->mutable_footer()->set_index_visible(true);
  } else {
    window->set_category(commands::SUGGESTION);
    window->mutable_footer()->set_label("Tabキーで選択");
  }
}

void EnglishHandler::FillNextWords(commands::Output* output) const {
  if (next_words_.empty()) {
    return;
  }
  commands::CandidateWindow* window = output->mutable_candidate_window();
  window->set_size(static_cast<uint32_t>(next_words_.size()));
  window->set_position(0);
  window->set_display_type(commands::MAIN);
  for (size_t i = 0; i < next_words_.size(); ++i) {
    commands::CandidateWindow::Candidate* candidate = window->add_candidate();
    candidate->set_index(static_cast<uint32_t>(i));
    candidate->set_id(static_cast<int32_t>(i));
    candidate->set_value(next_words_[i].text);
    if (next_words_[i].ai) {
      candidate->set_ai_chosen(true);
    }
    if (focused_row_.has_value()) {
      candidate->mutable_annotation()->set_shortcut(absl::StrCat(i + 1));
    }
  }
  if (focused_row_.has_value()) {
    window->set_category(commands::PREDICTION);
    window->set_focused_index(static_cast<uint32_t>(*focused_row_));
    window->mutable_footer()->set_index_visible(true);
  } else {
    window->set_category(commands::SUGGESTION);
    window->mutable_footer()->set_label("Tabキーで選択");
  }
}

}  // namespace english
}  // namespace mozc

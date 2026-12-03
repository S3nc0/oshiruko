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

#include <cstddef>
#include <cstdint>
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

}  // namespace

bool EnglishHandler::WouldConsume(const KeyEvent& key,
                                  const Environment& environment) const {
  if (IsModifierOnly(key)) {
    return false;
  }
  return is_composing() ||
         (absl::ascii_isalpha(TypedCharacter(key)) &&
          !environment.password_field && !environment.behind_letter);
}

void EnglishHandler::SendKey(const KeyEvent& key,
                             const Environment& environment,
                             commands::Output* output) {
  const bool consumed = WouldConsume(key, environment);
  output->set_consumed(consumed);
  if (IsModifierOnly(key)) {
    return;
  }
  if (is_composing()) {
    SendKeyWhileComposing(key, environment, output);
    return;
  }
  const char c = TypedCharacter(key);
  if (consumed) {
    word_is_joined_ = after_joiner_;
    typed_ = std::string(1, c);
    UpdateRows(environment);
    FillOutput(output);
  }
  after_joiner_ = IsJoiner(c);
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
    Commit(typed_, std::string(1, c), output);
    after_joiner_ = IsJoiner(c);
    return;
  }

  // Shift moves backwards with Tab. With Space it is still a space.
  const bool shortcut = IsShortcut(key);
  const bool only_shifted = IsOnlyShifted(key);
  if (key.special_key() == KeyEvent::SPACE && (!shortcut || only_shifted)) {
    Commit(typed_, " ", output);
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
  // The list is entered at the first suggestion, row 1.
  focused_row_ =
      focused_row_.has_value() ? (*focused_row_ + step + rows) % rows : 1;
}

void EnglishHandler::UpdateRows(const Environment& environment) {
  focused_row_.reset();
  suggestions_.clear();
  if (environment.engine == nullptr || word_is_joined_ ||
      absl::c_any_of(typed_, [](char c) { return absl::ascii_isdigit(c); })) {
    return;
  }
  suggestions_ = environment.engine->Suggest(
      typed_, environment.learned_words != nullptr
                  ? environment.learned_words->Complete(typed_)
                  : std::vector<std::string>());
}

void EnglishHandler::Clear() {
  typed_.clear();
  suggestions_.clear();
  focused_row_.reset();
  word_is_joined_ = false;
  after_joiner_ = false;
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
  if (!is_composing() || id < 0 ||
      id > static_cast<int32_t>(suggestions_.size())) {
    return false;
  }
  Commit(id == 0 ? typed_ : suggestions_[id - 1].text, "", output);
  return true;
}

bool EnglishHandler::HighlightRow(int32_t id, commands::Output* output) {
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

}  // namespace english
}  // namespace mozc

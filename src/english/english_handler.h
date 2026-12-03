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

// Key handling of English mode: the typed letters, the candidate rows and the
// highlight of one session. The rules are the key table of
// docs/design/english-mode.md. Nothing is ever committed that was not typed or
// chosen.

#ifndef MOZC_ENGLISH_ENGLISH_HANDLER_H_
#define MOZC_ENGLISH_ENGLISH_HANDLER_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "absl/strings/string_view.h"
#include "english/english_engine.h"
#include "english/learned_words.h"
#include "protocol/commands.pb.h"

namespace mozc {
namespace english {

class EnglishHandler {
 public:
  struct Environment {
    // nullptr while the word list is loading; typing works without it.
    const EnglishEngine* engine = nullptr;
    // The user's own words, or nullptr if they must not be read now.
    LearnedWords* learned_words = nullptr;
    // The cursor is directly behind a letter, so a new word must not start.
    bool behind_letter = false;
    bool password_field = false;
  };

  EnglishHandler() = default;
  EnglishHandler(const EnglishHandler&) = delete;
  EnglishHandler& operator=(const EnglishHandler&) = delete;

  // Sets consumed, and as needed result, preedit, candidate_window and
  // pass_key_to_application.
  void SendKey(const commands::KeyEvent& key, const Environment& environment,
               commands::Output* output);

  // Whether SendKey would set consumed. Changes nothing.
  bool WouldConsume(const commands::KeyEvent& key,
                    const Environment& environment) const;

  // Commits the typed word, whatever is highlighted. Does nothing without one.
  void CommitTyped(commands::Output* output);

  // Mouse: highlights or commits the row with this candidate id. Returns false
  // if there is no such row.
  bool HighlightRow(int32_t id, commands::Output* output);
  bool CommitRow(int32_t id, commands::Output* output);

  // Drops the typed word without committing it.
  void Clear();

  // Fills the preedit and the candidate window of the current state.
  void FillOutput(commands::Output* output) const;

  bool is_composing() const { return !typed_.empty(); }

  // The word of the last commit, once. Empty if there was none or if it was
  // part of an address, a path or code.
  std::string TakeCommittedWord();

 private:
  void SendKeyWhileComposing(const commands::KeyEvent& key,
                             const Environment& environment,
                             commands::Output* output);
  void UpdateRows(const Environment& environment);
  // Commits `word` and the characters typed behind it.
  void Commit(std::string word, absl::string_view suffix,
              commands::Output* output);
  void MoveFocus(int step);

  std::string typed_;
  // Suggestions. Row 0 of the window is always the typed word, row i is
  // suggestions_[i - 1].
  std::vector<EnglishEngine::Suggestion> suggestions_;
  // Highlighted row. Set only after Tab, down or the mouse entered the list.
  std::optional<int> focused_row_;
  // The last key that went to the application was one after which no word
  // begins: a digit, '.', '@', '/', '_' or '\'.
  bool after_joiner_ = false;
  // The current word began after such a key (address, path, code).
  bool word_is_joined_ = false;
  std::string committed_word_;
};

}  // namespace english
}  // namespace mozc

#endif  // MOZC_ENGLISH_ENGLISH_HANDLER_H_

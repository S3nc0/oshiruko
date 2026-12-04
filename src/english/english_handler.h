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
#include <utility>
#include <vector>

#include "absl/strings/string_view.h"
#include "english/english_engine.h"
#include "english/learned_words.h"
#include "english/next_word.h"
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

  // Mouse: highlights or commits the row with this candidate id, of the typed
  // word's list or of the next-word list. Returns false if there is no such
  // row.
  bool HighlightRow(int32_t id, commands::Output* output);
  bool CommitRow(int32_t id, commands::Output* output);

  // Drops the typed word without committing it.
  void Clear();

  // Fills the preedit and the candidate window of the current state.
  void FillOutput(commands::Output* output) const;

  bool is_composing() const { return !typed_.empty(); }

  // Next-word suggestions (docs/design/english-mode.md). The session asks the
  // model after a key that put a space or punctuation behind a word, and shows
  // the answer here while nothing is typed. Any key closes the list; only
  // Enter or a number after Tab or Down, or a click, commits a row.

  // The text the last SendKey put before the cursor if it may be followed by
  // a next word ("word " or "word," when a typed word was committed, " " or
  // "," when the key went to the application), once. nullopt otherwise.
  std::optional<std::string> TakeNextWordTrigger();

  // A request is waiting for the model. Cleared by every key, by Clear() and
  // by ShowNextWords().
  void SetNextWordPending(uint32_t generation, bool after_space,
                          int64_t issued_at_msec);
  bool IsNextWordPending(uint32_t generation) const {
    return next_word_pending_ && next_word_generation_ == generation;
  }
  // The pending request, or 0.
  uint32_t pending_next_word_generation() const {
    return next_word_pending_ ? next_word_generation_ : 0;
  }
  bool next_word_after_space() const { return next_word_after_space_; }
  int64_t next_word_issued_at_msec() const { return next_word_issued_at_msec_; }
  void ClearNextWordPending() { next_word_pending_ = false; }

  // Shows `words` (with the generation of their request) as the next-word
  // list. Does nothing while a word is typed or if `words` is empty.
  void ShowNextWords(uint32_t generation, std::vector<NextWord> words);
  // The list of `generation` is open and the user has not entered it.
  bool ShowsIdleNextWords(uint32_t generation) const {
    return !next_words_.empty() && next_word_generation_ == generation &&
           !focused_row_.has_value();
  }
  bool shows_next_words() const { return !next_words_.empty(); }
  void CloseNextWords();

  // The word of the last commit, once. Empty if there was none, if it was
  // part of an address, a path or code, or if it was a smart row or the
  // calculator's result, which are never learned.
  std::string TakeCommittedWord();

  // The calculator's list (docs/design/english-mode.md): "=" after an
  // arithmetic expression that went to the application ("12*3=") opens a list
  // without a typed word, like the next-word list but without the AI label.
  // It has this generation; the next-word service never hands out 0.
  static constexpr uint32_t kCalculationGeneration = 0;
  // The last SendKey opened the calculator's list, once.
  bool TakeCalculationOpened() {
    return std::exchange(calculation_opened_, false);
  }

 private:
  void SendKeyWhileComposing(const commands::KeyEvent& key,
                             const Environment& environment,
                             commands::Output* output);
  // Whether the typed word may be followed by next-word suggestions.
  bool MayAskNextWordAfterTyped() const;
  void UpdateRows(const Environment& environment);
  // Commits `word` and the characters typed behind it.
  void Commit(std::string word, absl::string_view suffix,
              commands::Output* output);
  void MoveFocus(int step);
  // Keys while the next-word list is open and nothing is typed. Returns false
  // if the key starts a word, which SendKey then handles as usual.
  bool SendKeyToNextWords(const commands::KeyEvent& key,
                          const Environment& environment,
                          commands::Output* output);
  bool CommitNextWord(int32_t row, commands::Output* output);
  void FillNextWords(commands::Output* output) const;
  // The calculator's result if `key` is "=" behind a complete expression.
  std::optional<std::string> Calculation(const commands::KeyEvent& key,
                                         const Environment& environment) const;
  void ShowCalculation(std::string value, commands::Output* output);
  // Keeps expression_ up to date for a key that went to the application.
  void TrackExpression(const commands::KeyEvent& key,
                       const Environment& environment);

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
  // The expression characters that went to the application since the last
  // other key or commit. Typed text: in memory only, never logged.
  std::string expression_;
  bool calculation_opened_ = false;

  std::optional<std::string> next_word_trigger_;
  // The open next-word list; focused_row_ is its highlight.
  std::vector<NextWord> next_words_;
  uint32_t next_word_generation_ = 0;
  bool next_word_pending_ = false;
  bool next_word_after_space_ = false;
  int64_t next_word_issued_at_msec_ = 0;
};

}  // namespace english
}  // namespace mozc

#endif  // MOZC_ENGLISH_ENGLISH_HANDLER_H_

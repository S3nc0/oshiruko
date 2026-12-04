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

// Completions and spelling fixes for English mode. Read-only and without
// session or protobuf types. See docs/design/english-mode.md.

#ifndef MOZC_ENGLISH_ENGLISH_ENGINE_H_
#define MOZC_ENGLISH_ENGLISH_ENGINE_H_

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "absl/strings/string_view.h"
#include "english/word_index.h"

namespace mozc {
namespace english {

// Parses SymSpell's frequency list ("word count" per line, UTF-8 BOM allowed).
// Also repairs its known faults: "you'v", the flat count of contractions, and
// the lower-case "i" ("i'm" becomes "I'm").
std::vector<Word> ParseFrequencyList(absl::string_view data);

// Parses the personal list: one word per line, earlier words rank higher.
// Blank lines and lines starting with # are skipped, so are lines with spaces
// or control characters inside.
std::vector<Word> ParsePersonalList(absl::string_view data);

class EnglishEngine {
 public:
  struct Suggestion {
    // kSmart rows are not from the engine: the date, the time and symbols
    // (smart_suggestions.h), added by the handler.
    enum Kind { kCompletion, kSpellingFix, kSmart };
    std::string text;
    Kind kind = kCompletion;
  };

  static constexpr size_t kMaxCompletions = 5;
  static constexpr size_t kMaxFixes = 3;

  // Either list may be nullptr.
  EnglishEngine(std::shared_ptr<const WordIndex> dictionary,
                std::shared_ptr<const WordIndex> personal);
  EnglishEngine(const EnglishEngine&) = delete;
  EnglishEngine& operator=(const EnglishEngine&) = delete;

  // The word as a list spells it, without a final 's if only that form is in a
  // list. Empty if the word is unknown. Valid as long as the engine.
  absl::string_view ListedForm(absl::string_view word) const;
  bool IsKnown(absl::string_view word) const {
    return !ListedForm(word).empty();
  }

  // Completions first, then fixes, without `typed` itself and without
  // duplicates. At most kMaxCompletions + kMaxFixes; places that one kind does
  // not use go to the other. Fixes are offered only for unknown words.
  // `learned` holds the user's own words, best first; they count as known.
  std::vector<Suggestion> Suggest(
      absl::string_view typed,
      const std::vector<std::string>& learned = {}) const;

 private:
  std::shared_ptr<const WordIndex> dictionary_;
  std::shared_ptr<const WordIndex> personal_;
  // Dictionary words with an apostrophe, to offer "don't" for "dont".
  std::vector<absl::string_view> contractions_;
};

// Gives `word` the capitals of `typed`: "Th" makes "The" and "TH" makes "THE".
// A word that has capitals of its own ("iPhone") stays as it is.
std::string ApplyCase(absl::string_view typed, absl::string_view word);

}  // namespace english
}  // namespace mozc

#endif  // MOZC_ENGLISH_ENGLISH_ENGINE_H_

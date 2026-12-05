// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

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

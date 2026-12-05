// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

// Read-only word list with prefix completion and spelling correction.
//
// Spelling correction uses the Symmetric Delete algorithm of SymSpell
// (https://github.com/wolfgarbe/SymSpell, MIT) by Wolf Garbe. The code is our
// own; it keeps the delete table in two flat arrays because the list is fixed.

#ifndef MOZC_ENGLISH_WORD_INDEX_H_
#define MOZC_ENGLISH_WORD_INDEX_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "absl/strings/string_view.h"

namespace mozc {
namespace english {

struct Word {
  std::string text;
  uint64_t count = 0;
};

// Optimal string alignment distance of two byte strings (insert, delete,
// replace, swap of neighbours), or `max_distance` + 1 if it is larger than
// `max_distance`.
int BoundedEditDistance(absl::string_view a, absl::string_view b,
                        int max_distance);

// Lookups ignore ASCII case. Returned text is spelled as it was given to the
// constructor and lives as long as the index.
class WordIndex {
 public:
  // Longer words are left out, longer queries find nothing.
  static constexpr size_t kMaxWordBytes = 64;
  // Words after this many are left out (word numbers use 17 bits).
  static constexpr size_t kMaxWords = size_t{1} << 17;
  static constexpr int kMaxEditDistance = 2;

  struct Match {
    absl::string_view text;
    uint64_t count = 0;
    int distance = 0;
  };

  explicit WordIndex(std::vector<Word> words);
  WordIndex(const WordIndex&) = delete;
  WordIndex& operator=(const WordIndex&) = delete;

  bool Contains(absl::string_view word) const { return !Find(word).empty(); }
  // The word as it is spelled in the list, or an empty text.
  absl::string_view Find(absl::string_view word) const;

  // Words that start with `prefix`, highest count first. An empty prefix finds
  // nothing. The word equal to `prefix` is included.
  std::vector<Match> Complete(absl::string_view prefix, size_t limit) const;

  // Words within `max_distance` (at most kMaxEditDistance) of `word`, nearest
  // first, then highest count first.
  std::vector<Match> Correct(absl::string_view word, int max_distance,
                             size_t limit) const;

  size_t size() const { return counts_.size(); }
  // Word number `i` in lower-case alphabetical order.
  absl::string_view text(size_t i) const {
    return absl::string_view(text_).substr(offsets_[i],
                                           offsets_[i + 1] - offsets_[i]);
  }
  // Memory used by the arrays, for the benchmark.
  size_t MemoryBytes() const;

 private:
  // First word that is not before `lower` (lower-case).
  size_t LowerBound(absl::string_view lower) const;
  void BuildDeletes();

  // Words sorted by lower-case text, in one string.
  std::string text_;
  std::vector<uint32_t> offsets_;
  std::vector<uint64_t> counts_;

  // Delete table: bucket_start_[b] .. bucket_start_[b + 1] are the entries of
  // bucket b. An entry holds the word number and 15 more bits of the hash.
  int bucket_bits_ = 0;
  std::vector<uint32_t> bucket_start_;
  std::vector<uint32_t> entries_;
};

}  // namespace english
}  // namespace mozc

#endif  // MOZC_ENGLISH_WORD_INDEX_H_

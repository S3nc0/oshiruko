// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

// The user's own words of English mode: single words and how often each was
// committed, never sentences, times or applications. Only used when the user
// turned learning on.

#ifndef MOZC_ENGLISH_LEARNED_WORDS_H_
#define MOZC_ENGLISH_LEARNED_WORDS_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/strings/string_view.h"
#include "base/thread.h"

namespace mozc {
namespace english {

// Use it from one thread only, the one that handles the converter's requests.
// The file is encrypted the same way as the Japanese input history and is
// written on a background thread.
class LearnedWords {
 public:
  static constexpr size_t kMaxWords = 5000;
  // A word outside the dictionary is kept only from this use on. Before that it
  // is counted in memory and never written.
  static constexpr uint32_t kUsesOfUnknownWord = 3;

  // The words of this process, in the profile.
  static LearnedWords& Get();
  // Replaces it in tests. nullptr restores the real one.
  static void SetForTesting(LearnedWords* words);

  explicit LearnedWords(std::string path);
  LearnedWords(const LearnedWords&) = delete;
  LearnedWords& operator=(const LearnedWords&) = delete;

  // Counts one use of `word`. `known` tells whether a dictionary has it.
  // Ignores anything but a word of 2 letters or more.
  void Learn(absl::string_view word, bool known);

  // Kept words that start with `prefix` in any case, most used first.
  std::vector<std::string> Complete(absl::string_view prefix);

  // Writes changes in the background. Does nothing without changes or while
  // the last write is still running; the next call then writes them.
  void Save();
  // Writes changes and waits until they are in the file.
  void SaveAndWait();

  // Forgets everything and deletes the file before it returns.
  void Clear();

 private:
  void LoadOnce();
  void MakeRoom();

  const std::string path_;
  bool loaded_ = false;
  bool changed_ = false;
  absl::flat_hash_map<std::string, uint32_t> words_;
  // Words outside the dictionary with too few uses. Never written.
  absl::flat_hash_map<std::string, uint32_t> candidates_;
  std::optional<BackgroundFuture<void>> saving_;
};

}  // namespace english
}  // namespace mozc

#endif  // MOZC_ENGLISH_LEARNED_WORDS_H_

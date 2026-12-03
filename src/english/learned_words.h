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

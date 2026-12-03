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

#include "english/learned_words.h"

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif  // _WIN32

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "base/file_util.h"
#include "base/system_util.h"
#include "english/word_index.h"
#include "storage/encrypted_string_storage.h"

namespace mozc {
namespace english {
namespace {

LearnedWords* g_words_for_testing = nullptr;

bool IsLearnable(absl::string_view word) {
  return word.size() >= 2 && word.size() <= WordIndex::kMaxWordBytes &&
         absl::ascii_isalpha(word.front()) && absl::ascii_isalpha(word.back()) &&
         absl::c_all_of(word, [](char c) {
           return absl::ascii_isalpha(c) || c == '\'' || c == '-';
         });
}

// EncryptedStringStorage writes `path`.tmp and renames it to `path`. Creating
// that file first, owner-only, gives the renamed file mode 0600 whatever the
// umask, and also replaces an older file of another mode.
bool MakeOwnerOnlyTempFile(const std::string& path) {
#ifdef _WIN32
  return true;
#else   // _WIN32
  const std::string tmp = path + ".tmp";
  const int fd = ::open(tmp.c_str(),
                        O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC,
                        S_IRUSR | S_IWUSR);
  if (fd < 0) {
    return false;
  }
  const bool ok = ::fchmod(fd, S_IRUSR | S_IWUSR) == 0;
  ::close(fd);
  return ok;
#endif  // _WIN32
}

}  // namespace

LearnedWords& LearnedWords::Get() {
  if (g_words_for_testing != nullptr) {
    return *g_words_for_testing;
  }
  // Never destroyed, like EnglishEngineLoader.
  static LearnedWords* words = new LearnedWords(FileUtil::JoinPath(
      SystemUtil::GetUserProfileDirectory(), ".english_words.db"));
  return *words;
}

void LearnedWords::SetForTesting(LearnedWords* words) {
  g_words_for_testing = words;
}

LearnedWords::LearnedWords(std::string path) : path_(std::move(path)) {}

void LearnedWords::LoadOnce() {
  if (loaded_) {
    return;
  }
  loaded_ = true;
  if (!FileUtil::FileExists(path_).ok()) {
    return;
  }
  std::string data;
  if (!storage::EncryptedStringStorage(path_).Load(&data)) {
    LOG(ERROR) << "Cannot read the learned English words";
    return;
  }
  for (const absl::string_view line : absl::StrSplit(data, '\n')) {
    const std::pair<absl::string_view, absl::string_view> fields =
        absl::StrSplit(line, absl::MaxSplits('\t', 1));
    uint32_t count;
    if (words_.size() < kMaxWords && IsLearnable(fields.first) &&
        absl::SimpleAtoi(fields.second, &count) && count > 0) {
      words_[fields.first] = count;
    }
  }
}

void LearnedWords::MakeRoom() {
  // Halving keeps the ranking, and words from long ago go first.
  while (words_.size() >= kMaxWords) {
    absl::erase_if(words_, [](auto& item) { return (item.second /= 2) == 0; });
  }
}

void LearnedWords::Learn(absl::string_view word, bool known) {
  if (!IsLearnable(word)) {
    return;
  }
  LoadOnce();
  uint32_t count = 1;
  if (const auto it = words_.find(word); it != words_.end()) {
    if (it->second < UINT32_MAX) {
      ++it->second;
    }
    changed_ = true;
    return;
  }
  if (!known) {
    if (candidates_.size() >= kMaxWords) {
      candidates_.clear();
    }
    count = ++candidates_[word];
    if (count < kUsesOfUnknownWord) {
      return;
    }
    candidates_.erase(word);
  }
  MakeRoom();
  words_[word] = count;
  changed_ = true;
}

std::vector<std::string> LearnedWords::Complete(absl::string_view prefix) {
  LoadOnce();
  std::vector<std::pair<uint32_t, absl::string_view>> found;
  for (const auto& [word, count] : words_) {
    if (absl::StartsWithIgnoreCase(word, prefix)) {
      found.emplace_back(count, word);
    }
  }
  absl::c_sort(found, [](const auto& a, const auto& b) {
    return a.first != b.first ? a.first > b.first : a.second < b.second;
  });
  std::vector<std::string> result;
  result.reserve(found.size());
  for (const auto& [count, word] : found) {
    result.emplace_back(word);
  }
  return result;
}

void LearnedWords::Save() {
  if (!changed_ || (saving_.has_value() && !saving_->Ready())) {
    return;
  }
  changed_ = false;
  std::string data;
  for (const auto& [word, count] : words_) {
    absl::StrAppend(&data, word, "\t", count, "\n");
  }
  saving_.emplace([path = path_, data = std::move(data)] {
    if (!MakeOwnerOnlyTempFile(path) ||
        !storage::EncryptedStringStorage(path).Save(data)) {
      LOG(ERROR) << "Cannot write the learned English words";
    }
  });
}

void LearnedWords::SaveAndWait() {
  if (saving_.has_value()) {
    saving_->Wait();
  }
  Save();
  if (saving_.has_value()) {
    saving_->Wait();
  }
}

void LearnedWords::Clear() {
  if (saving_.has_value()) {
    saving_->Wait();
  }
  loaded_ = true;
  changed_ = false;
  words_.clear();
  candidates_.clear();
  for (const std::string& path : {path_, path_ + ".tmp"}) {
    if (const absl::Status status = FileUtil::UnlinkIfExists(path);
        !status.ok()) {
      LOG(ERROR) << "Cannot delete the learned English words: " << status;
    }
  }
}

}  // namespace english
}  // namespace mozc

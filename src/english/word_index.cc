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

#include "english/word_index.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "absl/numeric/bits.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/string_view.h"

namespace mozc {
namespace english {
namespace {

// Deletes are made from the first 7 bytes only, as in SymSpell. Two words
// within distance d still share a delete of their prefixes, so nothing is
// missed; word_index_test compares with a full scan.
constexpr size_t kPrefixLength = 7;

constexpr int kWordNumberBits = 17;
constexpr uint32_t kWordNumberMask = (uint32_t{1} << kWordNumberBits) - 1;
static_assert(WordIndex::kMaxWords == size_t{1} << kWordNumberBits);

uint64_t Hash(absl::string_view text) {
  // FNV-1a, then a finalizer, because the buckets use the top bits.
  uint64_t hash = 0xcbf29ce484222325;
  for (const char c : text) {
    hash = (hash ^ static_cast<uint8_t>(c)) * 0x100000001b3;
  }
  hash ^= hash >> 32;
  hash *= 0x9e3779b97f4a7c15;
  return hash;
}

void AddDeletes(const std::string& text, int distance,
                std::vector<uint64_t>* hashes) {
  hashes->push_back(Hash(text));
  if (distance == 0) {
    return;
  }
  for (size_t i = 0; i < text.size(); ++i) {
    std::string shorter = text;
    shorter.erase(i, 1);
    AddDeletes(shorter, distance - 1, hashes);
  }
}

// Hashes of every string made by deleting up to `distance` bytes from the
// prefix of `lower`, without duplicates.
void GetDeletes(absl::string_view lower, int distance,
                std::vector<uint64_t>* hashes) {
  hashes->clear();
  AddDeletes(std::string(lower.substr(0, kPrefixLength)), distance, hashes);
  std::sort(hashes->begin(), hashes->end());
  hashes->erase(std::unique(hashes->begin(), hashes->end()), hashes->end());
}

// Compares `word` with the lower-case `lower`, ignoring the case of `word`.
int CompareLower(absl::string_view word, absl::string_view lower) {
  const size_t size = std::min(word.size(), lower.size());
  for (size_t i = 0; i < size; ++i) {
    const uint8_t a = absl::ascii_tolower(static_cast<uint8_t>(word[i]));
    const uint8_t b = static_cast<uint8_t>(lower[i]);
    if (a != b) {
      return a < b ? -1 : 1;
    }
  }
  return word.size() == lower.size() ? 0 : (word.size() < lower.size() ? -1 : 1);
}

bool BetterMatch(const WordIndex::Match& a, const WordIndex::Match& b) {
  if (a.distance != b.distance) {
    return a.distance < b.distance;
  }
  if (a.count != b.count) {
    return a.count > b.count;
  }
  return a.text < b.text;
}

void KeepBest(size_t limit, std::vector<WordIndex::Match>* matches) {
  const size_t size = std::min(limit, matches->size());
  std::partial_sort(matches->begin(), matches->begin() + size, matches->end(),
                    BetterMatch);
  matches->resize(size);
}

}  // namespace

int BoundedEditDistance(absl::string_view a, absl::string_view b,
                        int max_distance) {
  const int too_far = max_distance + 1;
  const int size_difference =
      static_cast<int>(a.size()) - static_cast<int>(b.size());
  if (std::abs(size_difference) > max_distance ||
      b.size() > WordIndex::kMaxWordBytes) {
    return too_far;
  }
  using Row = std::array<int, WordIndex::kMaxWordBytes + 1>;
  Row rows[3];
  Row* before_previous = &rows[0];
  Row* previous = &rows[1];
  Row* current = &rows[2];
  for (size_t j = 0; j <= b.size(); ++j) {
    (*previous)[j] = static_cast<int>(j);
  }
  for (size_t i = 1; i <= a.size(); ++i) {
    (*current)[0] = static_cast<int>(i);
    int row_minimum = (*current)[0];
    for (size_t j = 1; j <= b.size(); ++j) {
      const int replace = (*previous)[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1);
      int best =
          std::min({(*previous)[j] + 1, (*current)[j - 1] + 1, replace});
      if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
        best = std::min(best, (*before_previous)[j - 2] + 1);
      }
      (*current)[j] = best;
      row_minimum = std::min(row_minimum, best);
    }
    // Stopping here is safe for swaps too: if every value of this row is above
    // the limit, the row before it is at least at the limit, and a swap adds 1.
    if (row_minimum > max_distance) {
      return too_far;
    }
    std::swap(before_previous, previous);
    std::swap(previous, current);
  }
  return std::min((*previous)[b.size()], too_far);
}

WordIndex::WordIndex(std::vector<Word> words) {
  std::erase_if(words, [](const Word& word) {
    return word.text.empty() || word.text.size() > kMaxWordBytes;
  });
  if (words.size() > kMaxWords) {
    words.resize(kMaxWords);
  }
  std::vector<std::pair<std::string, size_t>> order;
  order.reserve(words.size());
  size_t total = 0;
  for (size_t i = 0; i < words.size(); ++i) {
    order.emplace_back(absl::AsciiStrToLower(words[i].text), i);
    total += words[i].text.size();
  }
  std::sort(order.begin(), order.end());

  text_.reserve(total);
  offsets_.reserve(words.size() + 1);
  counts_.reserve(words.size());
  offsets_.push_back(0);
  for (const auto& [lower, i] : order) {
    text_.append(words[i].text);
    offsets_.push_back(static_cast<uint32_t>(text_.size()));
    counts_.push_back(words[i].count);
  }
  BuildDeletes();
}

void WordIndex::BuildDeletes() {
  // About two entries per bucket with the 82,834 words of the real list.
  bucket_bits_ = std::min(20, static_cast<int>(absl::bit_width(size())) + 4);
  bucket_start_.assign((size_t{1} << bucket_bits_) + 1, 0);

  // Two passes, count and fill, so that no temporary table is needed.
  std::vector<uint64_t> hashes;
  for (size_t i = 0; i < size(); ++i) {
    GetDeletes(absl::AsciiStrToLower(text(i)), kMaxEditDistance, &hashes);
    for (const uint64_t hash : hashes) {
      ++bucket_start_[(hash >> (64 - bucket_bits_)) + 1];
    }
  }
  for (size_t i = 1; i < bucket_start_.size(); ++i) {
    bucket_start_[i] += bucket_start_[i - 1];
  }
  entries_.resize(bucket_start_.back());
  std::vector<uint32_t> next(bucket_start_.begin(), bucket_start_.end() - 1);
  for (size_t i = 0; i < size(); ++i) {
    GetDeletes(absl::AsciiStrToLower(text(i)), kMaxEditDistance, &hashes);
    for (const uint64_t hash : hashes) {
      entries_[next[hash >> (64 - bucket_bits_)]++] =
          (static_cast<uint32_t>(hash) & ~kWordNumberMask) |
          static_cast<uint32_t>(i);
    }
  }
}

size_t WordIndex::LowerBound(absl::string_view lower) const {
  size_t begin = 0;
  size_t end = size();
  while (begin < end) {
    const size_t middle = begin + (end - begin) / 2;
    if (CompareLower(text(middle), lower) < 0) {
      begin = middle + 1;
    } else {
      end = middle;
    }
  }
  return begin;
}

absl::string_view WordIndex::Find(absl::string_view word) const {
  const std::string lower = absl::AsciiStrToLower(word);
  const size_t i = LowerBound(lower);
  return i < size() && CompareLower(text(i), lower) == 0 ? text(i)
                                                         : absl::string_view();
}

std::vector<WordIndex::Match> WordIndex::Complete(absl::string_view prefix,
                                                  size_t limit) const {
  std::vector<Match> matches;
  if (prefix.empty() || prefix.size() > kMaxWordBytes) {
    return matches;
  }
  const std::string lower = absl::AsciiStrToLower(prefix);
  for (size_t i = LowerBound(lower);
       i < size() && absl::StartsWithIgnoreCase(text(i), lower); ++i) {
    matches.push_back({text(i), counts_[i], 0});
  }
  KeepBest(limit, &matches);
  return matches;
}

std::vector<WordIndex::Match> WordIndex::Correct(absl::string_view word,
                                                 int max_distance,
                                                 size_t limit) const {
  std::vector<Match> matches;
  if (word.empty() || word.size() > kMaxWordBytes || size() == 0) {
    return matches;
  }
  max_distance = std::min(max_distance, kMaxEditDistance);
  const std::string lower = absl::AsciiStrToLower(word);

  std::vector<uint64_t> hashes;
  GetDeletes(lower, max_distance, &hashes);
  std::vector<uint32_t> numbers;
  for (const uint64_t hash : hashes) {
    const uint64_t bucket = hash >> (64 - bucket_bits_);
    const uint32_t check = static_cast<uint32_t>(hash) & ~kWordNumberMask;
    for (uint32_t i = bucket_start_[bucket]; i < bucket_start_[bucket + 1];
         ++i) {
      if ((entries_[i] & ~kWordNumberMask) == check) {
        numbers.push_back(entries_[i] & kWordNumberMask);
      }
    }
  }
  std::sort(numbers.begin(), numbers.end());
  numbers.erase(std::unique(numbers.begin(), numbers.end()), numbers.end());

  for (const uint32_t i : numbers) {
    const int distance = BoundedEditDistance(
        lower, absl::AsciiStrToLower(text(i)), max_distance);
    if (distance <= max_distance) {
      matches.push_back({text(i), counts_[i], distance});
    }
  }
  KeepBest(limit, &matches);
  return matches;
}

size_t WordIndex::MemoryBytes() const {
  return text_.capacity() + offsets_.capacity() * sizeof(offsets_[0]) +
         counts_.capacity() * sizeof(counts_[0]) +
         bucket_start_.capacity() * sizeof(bucket_start_[0]) +
         entries_.capacity() * sizeof(entries_[0]);
}

}  // namespace english
}  // namespace mozc

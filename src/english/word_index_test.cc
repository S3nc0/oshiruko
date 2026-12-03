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
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "absl/strings/ascii.h"
#include "absl/strings/string_view.h"
#include "testing/gmock.h"
#include "testing/gunit.h"

namespace mozc {
namespace english {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

std::vector<std::string> Texts(const std::vector<WordIndex::Match>& matches) {
  std::vector<std::string> texts;
  for (const WordIndex::Match& match : matches) {
    texts.emplace_back(match.text);
  }
  return texts;
}

// Plain dynamic programming without the early exits of the real function.
int SlowDistance(absl::string_view a, absl::string_view b) {
  std::vector<std::vector<int>> d(a.size() + 1,
                                  std::vector<int>(b.size() + 1, 0));
  for (size_t i = 0; i <= a.size(); ++i) {
    for (size_t j = 0; j <= b.size(); ++j) {
      if (i == 0 || j == 0) {
        d[i][j] = static_cast<int>(i + j);
        continue;
      }
      d[i][j] = std::min({d[i - 1][j] + 1, d[i][j - 1] + 1,
                          d[i - 1][j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
      if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
        d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + 1);
      }
    }
  }
  return d[a.size()][b.size()];
}

std::string RandomWord(std::mt19937* random, size_t min_size, size_t max_size) {
  // Few letters, so that many words are close to each other.
  constexpr absl::string_view kLetters = "abcde'";
  std::string word(min_size + (*random)() % (max_size - min_size + 1), 'a');
  for (char& c : word) {
    c = kLetters[(*random)() % kLetters.size()];
  }
  return word;
}

TEST(BoundedEditDistanceTest, KnownValues) {
  EXPECT_EQ(BoundedEditDistance("", "", 2), 0);
  EXPECT_EQ(BoundedEditDistance("word", "word", 2), 0);
  EXPECT_EQ(BoundedEditDistance("teh", "the", 2), 1);
  EXPECT_EQ(BoundedEditDistance("recieve", "receive", 2), 1);
  EXPECT_EQ(BoundedEditDistance("kitten", "sitten", 2), 1);
  EXPECT_EQ(BoundedEditDistance("ab", "", 2), 2);
  EXPECT_EQ(BoundedEditDistance("abc", "", 2), 3);
  EXPECT_EQ(BoundedEditDistance("ca", "abc", 2), 3);
  EXPECT_EQ(BoundedEditDistance("completely", "different", 2), 3);
}

TEST(BoundedEditDistanceTest, AgreesWithPlainComputation) {
  std::mt19937 random(1);
  for (int i = 0; i < 50000; ++i) {
    const std::string a = RandomWord(&random, 0, 9);
    const std::string b = RandomWord(&random, 0, 9);
    for (int max_distance = 0; max_distance <= 2; ++max_distance) {
      EXPECT_EQ(BoundedEditDistance(a, b, max_distance),
                std::min(SlowDistance(a, b), max_distance + 1))
          << a << " " << b;
    }
  }
}

TEST(WordIndexTest, Empty) {
  const WordIndex index({});
  EXPECT_EQ(index.size(), 0);
  EXPECT_FALSE(index.Contains("a"));
  EXPECT_THAT(index.Complete("a", 5), IsEmpty());
  EXPECT_THAT(index.Correct("a", 2, 5), IsEmpty());
}

TEST(WordIndexTest, Contains) {
  const WordIndex index({{"the", 3}, {"iPhone", 2}, {"then", 1}});
  EXPECT_TRUE(index.Contains("the"));
  EXPECT_TRUE(index.Contains("THE"));
  EXPECT_TRUE(index.Contains("iphone"));
  EXPECT_TRUE(index.Contains("then"));
  EXPECT_FALSE(index.Contains("th"));
  EXPECT_FALSE(index.Contains("thens"));
  EXPECT_FALSE(index.Contains(""));
}

TEST(WordIndexTest, CompleteRanksByCount) {
  const WordIndex index(
      {{"there", 5}, {"the", 100}, {"then", 7}, {"iPhone", 1}, {"to", 50}});
  EXPECT_THAT(Texts(index.Complete("th", 5)),
              ElementsAre("the", "then", "there"));
  EXPECT_THAT(Texts(index.Complete("TH", 2)), ElementsAre("the", "then"));
  EXPECT_THAT(Texts(index.Complete("iph", 5)), ElementsAre("iPhone"));
  EXPECT_THAT(Texts(index.Complete("t", 9)),
              ElementsAre("the", "to", "then", "there"));
  EXPECT_THAT(index.Complete("", 5), IsEmpty());
  EXPECT_THAT(index.Complete("z", 5), IsEmpty());
}

TEST(WordIndexTest, CorrectRanksByDistanceThenCount) {
  const WordIndex index({{"there", 5}, {"three", 9}, {"the", 100}, {"tree", 1}});
  EXPECT_THAT(Texts(index.Correct("thre", 2, 5)),
              ElementsAre("the", "three", "there", "tree"));
  EXPECT_THAT(Texts(index.Correct("THRE", 1, 2)), ElementsAre("the", "three"));
  EXPECT_THAT(index.Correct("xyzzy", 2, 5), IsEmpty());
}

TEST(WordIndexTest, LongWords) {
  const std::string longest(WordIndex::kMaxWordBytes, 'a');
  const std::string too_long(WordIndex::kMaxWordBytes + 1, 'a');
  const WordIndex index({{longest, 1}, {too_long, 1}});
  EXPECT_EQ(index.size(), 1);
  EXPECT_TRUE(index.Contains(longest));
  EXPECT_THAT(Texts(index.Correct(longest.substr(1), 2, 5)),
              ElementsAre(longest));
  EXPECT_THAT(index.Complete(too_long, 5), IsEmpty());
  EXPECT_THAT(index.Correct(too_long, 2, 5), IsEmpty());
}

// The delete table must find exactly what a scan of all words finds.
TEST(WordIndexTest, CorrectAgreesWithFullScan) {
  std::mt19937 random(2);
  std::vector<Word> words;
  for (uint64_t i = 0; i < 3000; ++i) {
    words.push_back({RandomWord(&random, 1, 14), i});
  }
  const WordIndex index(words);
  for (int i = 0; i < 1000; ++i) {
    const std::string typed = RandomWord(&random, 1, 14);
    for (int max_distance = 0; max_distance <= 2; ++max_distance) {
      std::vector<std::tuple<int, uint64_t, std::string>> expected;
      for (const Word& word : words) {
        const int distance = SlowDistance(typed, word.text);
        if (distance <= max_distance) {
          expected.emplace_back(distance, word.count, word.text);
        }
      }
      std::vector<std::tuple<int, uint64_t, std::string>> actual;
      for (const WordIndex::Match& match :
           index.Correct(typed, max_distance, words.size())) {
        actual.emplace_back(match.distance, match.count, match.text);
      }
      std::sort(expected.begin(), expected.end());
      std::sort(actual.begin(), actual.end());
      ASSERT_EQ(actual, expected) << typed << " " << max_distance;
    }
  }
}

}  // namespace
}  // namespace english
}  // namespace mozc

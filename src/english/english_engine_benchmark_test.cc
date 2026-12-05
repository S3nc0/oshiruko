// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

// Speed and memory of English mode lookups with the real word list. It prints
// percentiles instead of a mean, because the slowest key is what the user
// feels. Not part of the regression run: a busy Mac would make it fail.
//
//   bazelisk test --config=oss_macos --macos_cpus=arm64 -c opt \
//     --test_output=all //english:english_engine_benchmark_test

#include <algorithm>
#include <cstddef>
#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_set.h"
#include "absl/status/statusor.h"
#include "absl/strings/string_view.h"
#include "absl/time/clock.h"
#include "absl/time/time.h"
#include "base/file_util.h"
#include "english/english_engine.h"
#include "english/word_index.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc {
namespace english {
namespace {

void Report(absl::string_view name, std::vector<absl::Duration> times) {
  ASSERT_FALSE(times.empty());
  std::sort(times.begin(), times.end());
  const absl::Duration percentile_99 = times[times.size() * 99 / 100];
  std::cout << name << ": " << times.size() << " lookups, typical "
            << times[times.size() / 2] << ", 99% under " << percentile_99
            << ", slowest " << times.back() << std::endl;
  EXPECT_LT(percentile_99, absl::Milliseconds(10));
}

TEST(EnglishEngineBenchmark, RealList) {
  const absl::StatusOr<std::string> path = testing::GetSourceFile(
      {"data", "english", "generated", "frequency_dictionary_en_82_765.txt"});
  if (!path.ok()) {
    GTEST_SKIP() << "Run tools/english/prepare_word_list.sh first.";
  }
  const absl::StatusOr<std::string> data = FileUtil::GetContents(*path);
  ASSERT_TRUE(data.ok());

  const absl::Time start = absl::Now();
  std::vector<Word> words = ParseFrequencyList(*data);
  const absl::Time parsed = absl::Now();
  const auto index = std::make_shared<const WordIndex>(words);
  const EnglishEngine engine(index, nullptr);
  const absl::Time built = absl::Now();
  std::cout << "load: " << index->size() << " words, parse " << parsed - start
            << ", build " << built - parsed << ", " << index->MemoryBytes()
            << " bytes" << std::endl;

  std::sort(words.begin(), words.end(),
            [](const Word& a, const Word& b) { return a.count > b.count; });
  words.resize(std::min<size_t>(words.size(), 20000));

  size_t sink = 0;
  const auto measure = [&](absl::string_view typed) {
    const absl::Time begin = absl::Now();
    sink += engine.Suggest(typed).size();
    return absl::Now() - begin;
  };

  std::vector<absl::Duration> times;
  absl::flat_hash_set<std::string> seen;
  for (const Word& word : words) {
    for (size_t size = 1; size <= word.text.size(); ++size) {
      if (std::string prefix = word.text.substr(0, size);
          seen.insert(prefix).second) {
        times.push_back(measure(prefix));
      }
    }
  }
  Report("every prefix of 20,000 words", std::move(times));

  std::mt19937 random(1);
  times.clear();
  int in_top_3 = 0;
  while (times.size() < 5000) {
    const std::string& word = words[random() % words.size()].text;
    if (word.size() < 4) {
      continue;
    }
    std::string typed = word;
    for (int edits = 1 + random() % 2; edits > 0; --edits) {
      const size_t i = random() % typed.size();
      const char letter = 'a' + random() % 26;
      switch (random() % 4) {
        case 0:
          typed.erase(i, 1);
          break;
        case 1:
          typed.insert(i, 1, letter);
          break;
        case 2:
          typed[i] = letter;
          break;
        default:
          if (i + 1 < typed.size()) {
            std::swap(typed[i], typed[i + 1]);
          }
      }
    }
    if (engine.IsKnown(typed)) {
      continue;
    }
    times.push_back(measure(typed));
    const auto matches = index->Correct(typed, 2, 3);
    in_top_3 += std::any_of(matches.begin(), matches.end(),
                            [&](const auto& m) { return m.text == word; });
  }
  Report("5,000 made-up typos", std::move(times));
  std::cout << "right word in the first 3 fixes: " << in_top_3 / 50.0 << " %"
            << std::endl;
  EXPECT_GT(sink, 0);
}

}  // namespace
}  // namespace english
}  // namespace mozc

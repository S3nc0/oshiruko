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

#include "english/english_engine.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "absl/strings/strip.h"
#include "base/util.h"
#include "english/word_index.h"

namespace mozc {
namespace english {
namespace {

constexpr absl::string_view kUtf8Bom = "\xEF\xBB\xBF";

// The list gives every contraction the same count, 300,000, which would put
// "don't" behind hundreds of rare words. This count is that of a word near
// rank 750.
constexpr uint64_t kContractionCount = 100'000'000;

// At most this many of the five completion places go to own words, so that one
// typed letter still shows common words.
constexpr size_t kMaxOwnCompletions = 3;

bool HasUpper(absl::string_view text) {
  return absl::c_any_of(text, [](char c) { return absl::ascii_isupper(c); });
}

// Short words have too many neighbours for two edits to mean anything.
int MaxDistanceFor(absl::string_view typed) {
  if (typed.size() < 2) {
    return 0;
  }
  return typed.size() < 4 ? 1 : WordIndex::kMaxEditDistance;
}

}  // namespace

std::vector<Word> ParseFrequencyList(absl::string_view data) {
  absl::ConsumePrefix(&data, kUtf8Bom);
  std::vector<Word> words;
  for (const absl::string_view line : absl::StrSplit(data, '\n')) {
    const std::vector<absl::string_view> fields =
        absl::StrSplit(absl::StripAsciiWhitespace(line), ' ');
    uint64_t count = 0;
    if (fields.size() != 2 || fields[0].empty() ||
        !absl::SimpleAtoi(fields[1], &count)) {
      continue;
    }
    Word word = {std::string(fields[0]), count};
    if (word.text == "you'v") {
      word.text = "you've";
    }
    if (word.text == "i" || absl::StartsWith(word.text, "i'")) {
      word.text[0] = 'I';
    }
    if (absl::StrContains(word.text, '\'')) {
      word.count = std::max(word.count, kContractionCount);
    }
    words.push_back(std::move(word));
  }
  return words;
}

std::vector<Word> ParsePersonalList(absl::string_view data) {
  absl::ConsumePrefix(&data, kUtf8Bom);
  std::vector<Word> words;
  for (absl::string_view line : absl::StrSplit(data, '\n')) {
    line = absl::StripAsciiWhitespace(line);
    if (line.empty() || line.front() == '#' || !Util::IsValidUtf8(line) ||
        absl::c_any_of(line, [](char c) {
          return absl::ascii_isspace(c) || absl::ascii_iscntrl(c);
        })) {
      continue;
    }
    words.push_back({std::string(line), 0});
  }
  for (size_t i = 0; i < words.size(); ++i) {
    words[i].count = words.size() - i;
  }
  return words;
}

std::string ApplyCase(absl::string_view typed, absl::string_view word) {
  if (HasUpper(word) || typed.empty() || !absl::ascii_isupper(typed.front())) {
    return std::string(word);
  }
  size_t letters = 0;
  bool all_upper = true;
  for (const char c : typed) {
    if (absl::ascii_isalpha(c)) {
      ++letters;
      all_upper = all_upper && absl::ascii_isupper(c);
    }
  }
  if (letters >= 2 && all_upper) {
    return absl::AsciiStrToUpper(word);
  }
  std::string result(word);
  result[0] = absl::ascii_toupper(result[0]);
  return result;
}

EnglishEngine::EnglishEngine(std::shared_ptr<const WordIndex> dictionary,
                             std::shared_ptr<const WordIndex> personal)
    : dictionary_(dictionary != nullptr
                      ? std::move(dictionary)
                      : std::make_shared<const WordIndex>(std::vector<Word>())),
      personal_(personal != nullptr
                    ? std::move(personal)
                    : std::make_shared<const WordIndex>(std::vector<Word>())) {
  for (size_t i = 0; i < dictionary_->size(); ++i) {
    if (absl::StrContains(dictionary_->text(i), '\'')) {
      contractions_.push_back(dictionary_->text(i));
    }
  }
}

absl::string_view EnglishEngine::ListedForm(absl::string_view word) const {
  for (const WordIndex* list : {personal_.get(), dictionary_.get()}) {
    if (const absl::string_view form = list->Find(word); !form.empty()) {
      return form;
    }
  }
  return absl::EndsWithIgnoreCase(word, "'s")
             ? ListedForm(word.substr(0, word.size() - 2))
             : absl::string_view();
}

std::vector<EnglishEngine::Suggestion> EnglishEngine::Suggest(
    absl::string_view typed, const std::vector<std::string>& learned) const {
  constexpr size_t kMaxRows = kMaxCompletions + kMaxFixes;
  // One more than needed: `typed` itself may be among the matches.
  constexpr size_t kLimit = kMaxRows + 1;

  std::vector<Suggestion> completions;
  std::vector<Suggestion> fixes;
  if (typed.empty() || typed.size() > WordIndex::kMaxWordBytes) {
    return completions;
  }

  const auto add = [&](absl::string_view word, Suggestion::Kind kind) {
    std::string text = ApplyCase(typed, word);
    const auto same = [&](const Suggestion& s) { return s.text == text; };
    if (text == typed || absl::c_any_of(completions, same) ||
        absl::c_any_of(fixes, same)) {
      return;
    }
    (kind == Suggestion::kCompletion ? completions : fixes)
        .push_back({std::move(text), kind});
  };

  for (const absl::string_view contraction : contractions_) {
    if (contraction.size() == typed.size() + 1 &&
        absl::EqualsIgnoreCase(absl::StrReplaceAll(contraction, {{"'", ""}}),
                               typed)) {
      add(contraction, Suggestion::kCompletion);
    }
  }
  for (const WordIndex::Match& match : personal_->Complete(typed, kLimit)) {
    if (completions.size() < kMaxOwnCompletions) {
      add(match.text, Suggestion::kCompletion);
    }
  }
  bool is_learned = false;
  for (const std::string& word : learned) {
    is_learned = is_learned || absl::EqualsIgnoreCase(word, typed);
    if (completions.size() < kMaxOwnCompletions &&
        absl::StartsWithIgnoreCase(word, typed)) {
      add(word, Suggestion::kCompletion);
    }
  }
  for (const WordIndex::Match& match : dictionary_->Complete(typed, kLimit)) {
    add(match.text, Suggestion::kCompletion);
  }

  const int max_distance = MaxDistanceFor(typed);
  if (max_distance > 0 && !is_learned && !IsKnown(typed)) {
    // Completions are often the nearest words too and are then left out here,
    // so ask for that many more.
    const size_t limit = kMaxRows + completions.size();
    std::vector<WordIndex::Match> matches =
        personal_->Correct(typed, max_distance, limit);
    for (WordIndex::Match& match : matches) {
      // Own words come first among words of the same distance.
      match.count = UINT64_MAX;
    }
    for (const WordIndex::Match& match :
         dictionary_->Correct(typed, max_distance, limit)) {
      matches.push_back(match);
    }
    absl::c_stable_sort(matches, [](const auto& a, const auto& b) {
      return a.distance != b.distance ? a.distance < b.distance
                                      : a.count > b.count;
    });
    for (const WordIndex::Match& match : matches) {
      add(match.text, Suggestion::kSpellingFix);
    }
  }

  const size_t fix_places =
      std::max(std::min(kMaxFixes, fixes.size()),
               kMaxRows - std::min(kMaxRows, completions.size()));
  fixes.resize(std::min(fixes.size(), fix_places));
  completions.resize(std::min(completions.size(), kMaxRows - fixes.size()));
  completions.insert(completions.end(), fixes.begin(), fixes.end());
  return completions;
}

}  // namespace english
}  // namespace mozc

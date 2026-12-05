// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause


#include "english/next_word.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "base/util.h"
#include "english/english_engine.h"

namespace mozc {
namespace english {
namespace {

bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\n'; }

bool IsSentenceMark(char c) {
  return c == ',' || c == '.' || c == '!' || c == '?' || c == ';' || c == ':';
}

bool IsWord(absl::string_view text) {
  return !text.empty() && absl::ascii_isalpha(text.front()) &&
         text.back() != '\'' && absl::c_all_of(text, [](char c) {
           return absl::ascii_isalpha(c) || c == '\'';
         });
}

}  // namespace

std::optional<NextWordPrompt> BuildNextWordPrompt(absl::string_view text) {
  const size_t length = Util::CharsLen(text);
  std::string context(
      length > kNextWordContextChars
          ? Util::Utf8SubString(text, length - kNextWordContextChars)
          : text);
  for (char& c : context) {
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) {
      c = c == '\n' ? '\n' : ' ';
    }
  }
  for (size_t i = context.find("<|"); i != std::string::npos;
       i = context.find("<|", i)) {
    context.replace(i, 2, "< ");
  }

  if (context.empty() || !absl::c_any_of(context, absl::ascii_isalpha)) {
    return std::nullopt;
  }
  NextWordPrompt prompt;
  const char last = context.back();
  if (IsSpace(last)) {
    context.pop_back();
    // Two spaces, or a space alone: nothing to continue.
    if (context.empty() || IsSpace(context.back())) {
      return std::nullopt;
    }
    prompt.after_space = true;
  } else if (!IsSentenceMark(last) || context.size() < 2 ||
             !absl::ascii_isalnum(context[context.size() - 2])) {
    // "word," continues; ",," or " ," or "3/" do not.
    return std::nullopt;
  }
  prompt.text = std::move(context);
  return prompt;
}

std::vector<NextWord> PickNextWords(absl::string_view tokens, bool after_space,
                                    const EnglishEngine* engine) {
  std::vector<NextWord> rows;
  if (engine == nullptr) {
    return rows;
  }
  for (const absl::string_view token : absl::StrSplit(tokens, '\n')) {
    const bool spaced = absl::StartsWith(token, " ");
    // After a space only a token with its own space starts a new word;
    // without one it would continue the previous word.
    if (after_space && !spaced) {
      continue;
    }
    const absl::string_view word = spaced ? token.substr(1) : token;
    if (!IsWord(word) || !engine->IsKnown(word) ||
        absl::c_any_of(rows, [&](const NextWord& row) {
          return absl::EqualsIgnoreCase(row.text, word);
        })) {
      continue;
    }
    rows.push_back({std::string(word),
                    std::string(after_space ? word : token)});
    if (rows.size() == kMaxNextWords) {
      break;
    }
  }
  return rows;
}

}  // namespace english
}  // namespace mozc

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

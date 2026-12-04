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


// AI next-word suggestions of English mode, the parts without threads or
// processes: what the model is given, and which of its answers become rows.
// The model runs in the English scorer (zenz_scorer/main_posix.cc), which
// answers with its most likely next tokens. See docs/design/english-mode.md.

#ifndef MOZC_ENGLISH_NEXT_WORD_H_
#define MOZC_ENGLISH_NEXT_WORD_H_

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "absl/strings/string_view.h"
#include "english/english_engine.h"

namespace mozc {
namespace english {

// At most this many characters before the cursor are read from the app.
inline constexpr size_t kNextWordContextChars = 128;
// Rows of the next-word list.
inline constexpr size_t kMaxNextWords = 3;

struct NextWordPrompt {
  // The text for the model, without the space before the cursor.
  std::string text;
  // The text ended in a space, so the next word follows without one.
  bool after_space = false;
};

// Builds the model input from the text before the cursor. nullopt when no
// next word makes sense there: the text does not end in a space or in one of
// , . ! ? ; : behind a word, it ends in two spaces, or it holds no letter.
// Keeps the last kNextWordContextChars characters, turns control characters
// into spaces and breaks up "<|", which the model would read as a command.
std::optional<NextWordPrompt> BuildNextWordPrompt(absl::string_view text);

struct NextWord {
  // Shown in the window.
  std::string text;
  // Inserted when chosen: `text`, after punctuation with the model's space
  // before it ("Hello," + " how").
  std::string insert;
  // The model's row, drawn with the AI label. False for the calculator's
  // result, which shares the list without a typed word.
  bool ai = true;
};

// Picks up to kMaxNextWords rows from the scorer's answer (`tokens`: one token
// per line, most likely first). A row is a whole word of `engine`'s lists:
// letters with an apostrophe inside at most. Tokens that are only the start
// of a longer word are not in the lists and drop out. Without an engine there
// are no rows.
std::vector<NextWord> PickNextWords(absl::string_view tokens, bool after_space,
                                    const EnglishEngine* engine);

}  // namespace english
}  // namespace mozc

#endif  // MOZC_ENGLISH_NEXT_WORD_H_

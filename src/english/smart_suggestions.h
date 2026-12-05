// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

// Smart rows of English mode: the date, the time and symbols for a few whole
// typed words, and the result of an arithmetic expression typed before "=".
// They are not the model's and not from a word list. Read-only and without
// session or protobuf types. See docs/design/english-mode.md.

#ifndef MOZC_ENGLISH_SMART_SUGGESTIONS_H_
#define MOZC_ENGLISH_SMART_SUGGESTIONS_H_

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "absl/strings/string_view.h"
#include "absl/time/time.h"

namespace mozc {
namespace english {

// No trigger has more rows.
inline constexpr size_t kMaxSmartRows = 5;

// The rows for `typed` if it is one of the trigger words, ignoring case
// ("date", "Today", "ARROW"), else none. Only the whole word counts: "dated"
// and "update" have none. Dates and times are those of `now` in `zone`:
//   date, today:          "December 4, 2026", "4 December 2026", "2026-12-04",
//                         "12/4/2026", "2026/12/04"
//   tomorrow, yesterday:  the same for that day
//   time, now:            "4:45 PM", "16:45"
//   day, weekday:         "Friday"
//   month:                "December"
//   year:                 "2026"
// and symbols: arrow, degree, copyright, trademark, tm, registered, euro, yen,
// pound, plusminus, times, divide, check, dash, ellipsis, section, bullet.
std::vector<std::string> SmartRows(absl::string_view typed, absl::Time now,
                                   absl::TimeZone zone);
// The same with the time and time zone of base/clock.h, read only when
// `typed` is a trigger word of the date or the time.
std::vector<std::string> SmartRows(absl::string_view typed);

// Longest expression that is calculated; a longer run of keys is not one.
inline constexpr size_t kMaxExpressionLength = 64;

// Characters of an expression: digits, ".", "+", "-", "*", "/", "%", "^",
// "(", ")" and the space.
bool IsExpressionCharacter(char c);

// The value of `expression` (the text before "=", such as "12*3" or
// "(2+3)/4"), as the Japanese mode's calculator writes it ("36", "1.25").
// nullopt unless the expression is complete and valid and has an operator
// between two operands ("-3" alone is not calculated).
std::optional<std::string> Calculate(absl::string_view expression);

}  // namespace english
}  // namespace mozc

#endif  // MOZC_ENGLISH_SMART_SUGGESTIONS_H_

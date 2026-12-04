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

#include "english/smart_suggestions.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/ascii.h"
#include "absl/strings/str_format.h"
#include "absl/strings/string_view.h"
#include "absl/time/civil_time.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "rewriter/calculator/calculator.h"

namespace mozc {
namespace english {
namespace {

// English names, independent of the process locale.
constexpr std::array<absl::string_view, 12> kMonths = {
    "January", "February", "March",     "April",   "May",      "June",
    "July",    "August",   "September", "October", "November", "December"};

absl::string_view WeekdayName(absl::Weekday weekday) {
  switch (weekday) {
    case absl::Weekday::monday:
      return "Monday";
    case absl::Weekday::tuesday:
      return "Tuesday";
    case absl::Weekday::wednesday:
      return "Wednesday";
    case absl::Weekday::thursday:
      return "Thursday";
    case absl::Weekday::friday:
      return "Friday";
    case absl::Weekday::saturday:
      return "Saturday";
    case absl::Weekday::sunday:
      return "Sunday";
  }
  return "";
}

absl::string_view MonthName(const absl::CivilDay day) {
  return kMonths[static_cast<size_t>(day.month() - 1)];
}

std::vector<std::string> DateRows(const absl::CivilDay day) {
  const int year = static_cast<int>(day.year());
  const int month = day.month();
  const int dom = day.day();
  const absl::string_view name = MonthName(day);
  return {
      absl::StrFormat("%s %d, %d", name, dom, year),
      absl::StrFormat("%d %s %d", dom, name, year),
      absl::StrFormat("%04d-%02d-%02d", year, month, dom),
      absl::StrFormat("%d/%d/%d", month, dom, year),
      absl::StrFormat("%04d/%02d/%02d", year, month, dom),
  };
}

std::vector<std::string> TimeRows(const absl::CivilMinute minute) {
  const int hour = minute.hour();
  const int hour12 = hour % 12 == 0 ? 12 : hour % 12;
  return {
      absl::StrFormat("%d:%02d %s", hour12, minute.minute(),
                      hour < 12 ? "AM" : "PM"),
      absl::StrFormat("%02d:%02d", hour, minute.minute()),
  };
}

struct SymbolRows {
  absl::string_view word;
  std::array<absl::string_view, 4> rows;
};

constexpr SymbolRows kSymbols[] = {
    {"arrow", {"→", "←", "↑", "↓"}},
    {"degree", {"°"}},
    {"copyright", {"©"}},
    {"trademark", {"™"}},
    {"tm", {"™"}},
    {"registered", {"®"}},
    {"euro", {"€"}},
    {"yen", {"¥"}},
    {"pound", {"£"}},
    {"plusminus", {"±"}},
    {"times", {"×"}},
    {"divide", {"÷"}},
    {"check", {"✓"}},
    {"dash", {"—", "–"}},
    {"ellipsis", {"…"}},
    {"section", {"§"}},
    {"bullet", {"•"}},
};

// No trigger word is longer; longer words are not even lowered.
constexpr size_t kMaxTriggerLength = 10;

const Calculator& GetCalculator() {
  static const Calculator* calculator = new Calculator();
  return *calculator;
}

bool IsOperator(char c) {
  return c == '+' || c == '-' || c == '*' || c == '/' || c == '%' || c == '^';
}

// Whether an operator stands between two operands ("2*-3" has one, "-3" and
// "(+3)" have none).
bool HasBinaryOperator(absl::string_view expression) {
  char previous = 0;
  for (const char c : expression) {
    if (c == ' ') {
      continue;
    }
    if (IsOperator(c) &&
        (absl::ascii_isdigit(previous) || previous == '.' || previous == ')')) {
      return true;
    }
    previous = c;
  }
  return false;
}

// `clock` returns the time and the time zone; it is called only for the date
// and the time.
template <typename GetClock>
std::vector<std::string> MakeRows(absl::string_view typed, GetClock clock) {
  if (typed.empty() || typed.size() > kMaxTriggerLength) {
    return {};
  }
  const std::string word = absl::AsciiStrToLower(typed);
  const auto today = [&] {
    const auto [now, zone] = clock();
    return absl::ToCivilDay(now, zone);
  };
  if (word == "date" || word == "today") {
    return DateRows(today());
  }
  if (word == "tomorrow") {
    return DateRows(today() + 1);
  }
  if (word == "yesterday") {
    return DateRows(today() - 1);
  }
  if (word == "time" || word == "now") {
    const auto [now, zone] = clock();
    return TimeRows(absl::ToCivilMinute(now, zone));
  }
  if (word == "day" || word == "weekday") {
    return {std::string(WeekdayName(absl::GetWeekday(today())))};
  }
  if (word == "month") {
    return {std::string(MonthName(today()))};
  }
  if (word == "year") {
    return {absl::StrFormat("%d", static_cast<int>(today().year()))};
  }
  for (const SymbolRows& symbol : kSymbols) {
    if (word != symbol.word) {
      continue;
    }
    std::vector<std::string> rows;
    for (const absl::string_view row : symbol.rows) {
      if (!row.empty()) {
        rows.emplace_back(row);
      }
    }
    return rows;
  }
  return {};
}

}  // namespace

std::vector<std::string> SmartRows(absl::string_view typed, absl::Time now,
                                   absl::TimeZone zone) {
  return MakeRows(typed, [&] { return std::make_pair(now, zone); });
}

std::vector<std::string> SmartRows(absl::string_view typed) {
  return MakeRows(typed, [] {
    return std::make_pair(Clock::GetAbslTime(), Clock::GetTimeZone());
  });
}

bool IsExpressionCharacter(char c) {
  return absl::ascii_isdigit(c) || IsOperator(c) || c == '.' || c == '(' ||
         c == ')' || c == ' ';
}

std::optional<std::string> Calculate(absl::string_view expression) {
  if (expression.empty() || expression.size() > kMaxExpressionLength ||
      !HasBinaryOperator(expression)) {
    return std::nullopt;
  }
  for (const char c : expression) {
    if (!IsExpressionCharacter(c)) {
      return std::nullopt;
    }
  }
  std::string key(expression);
  key.push_back('=');
  return GetCalculator().CalculateString(key);
}

}  // namespace english
}  // namespace mozc

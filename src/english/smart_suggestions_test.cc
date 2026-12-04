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

#include <optional>
#include <string>

#include "absl/strings/string_view.h"
#include "absl/time/civil_time.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "testing/gmock.h"
#include "testing/gunit.h"

namespace mozc {
namespace english {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

// 16:45:30 on Friday 4 December 2026 in UTC+9.
const absl::TimeZone kZone = absl::FixedTimeZone(9 * 60 * 60);

absl::Time At(int year, int month, int day, int hour = 16, int minute = 45,
              absl::TimeZone zone = kZone) {
  return absl::FromCivil(absl::CivilSecond(year, month, day, hour, minute, 30),
                         zone);
}

TEST(SmartSuggestionsTest, DateFormsInOrder) {
  const absl::Time now = At(2026, 12, 4);
  for (const absl::string_view word : {"date", "today"}) {
    SCOPED_TRACE(word);
    EXPECT_THAT(SmartRows(word, now, kZone),
                ElementsAre("December 4, 2026", "4 December 2026",
                            "2026-12-04", "12/4/2026", "2026/12/04"));
  }
  EXPECT_THAT(SmartRows("tomorrow", now, kZone),
              ElementsAre("December 5, 2026", "5 December 2026", "2026-12-05",
                          "12/5/2026", "2026/12/05"));
  EXPECT_THAT(SmartRows("yesterday", now, kZone),
              ElementsAre("December 3, 2026", "3 December 2026", "2026-12-03",
                          "12/3/2026", "2026/12/03"));
}

TEST(SmartSuggestionsTest, EdgeDays) {
  // 1 January: yesterday is in the year before; leading zeros only in the
  // year-first forms.
  EXPECT_THAT(SmartRows("today", At(2027, 1, 1), kZone),
              ElementsAre("January 1, 2027", "1 January 2027", "2027-01-01",
                          "1/1/2027", "2027/01/01"));
  EXPECT_THAT(SmartRows("yesterday", At(2027, 1, 1), kZone),
              ElementsAre("December 31, 2026", "31 December 2026",
                          "2026-12-31", "12/31/2026", "2026/12/31"));
  // 31 December: tomorrow is in the next year.
  EXPECT_THAT(SmartRows("date", At(2026, 12, 31), kZone),
              ElementsAre("December 31, 2026", "31 December 2026",
                          "2026-12-31", "12/31/2026", "2026/12/31"));
  EXPECT_THAT(SmartRows("tomorrow", At(2026, 12, 31), kZone),
              ElementsAre("January 1, 2027", "1 January 2027", "2027-01-01",
                          "1/1/2027", "2027/01/01"));
  // Leap day, and the days around it.
  EXPECT_THAT(SmartRows("today", At(2028, 2, 29), kZone),
              ElementsAre("February 29, 2028", "29 February 2028",
                          "2028-02-29", "2/29/2028", "2028/02/29"));
  EXPECT_THAT(SmartRows("tomorrow", At(2028, 2, 28), kZone)[2], "2028-02-29");
  EXPECT_THAT(SmartRows("tomorrow", At(2028, 2, 29), kZone)[2], "2028-03-01");
  EXPECT_THAT(SmartRows("yesterday", At(2028, 3, 1), kZone)[2], "2028-02-29");
  EXPECT_THAT(SmartRows("yesterday", At(2027, 3, 1), kZone)[2], "2027-02-28");
  // Month rollover.
  EXPECT_THAT(SmartRows("tomorrow", At(2026, 4, 30), kZone),
              ElementsAre("May 1, 2026", "1 May 2026", "2026-05-01",
                          "5/1/2026", "2026/05/01"));
  EXPECT_THAT(SmartRows("yesterday", At(2026, 5, 1), kZone),
              ElementsAre("April 30, 2026", "30 April 2026", "2026-04-30",
                          "4/30/2026", "2026/04/30"));
}

TEST(SmartSuggestionsTest, TheTimeZoneDecidesTheDay) {
  // 23:30 on 31 December in UTC is already 1 January in UTC+9.
  const absl::Time now = At(2026, 12, 31, 23, 30, absl::UTCTimeZone());
  EXPECT_EQ(SmartRows("date", now, absl::UTCTimeZone())[2], "2026-12-31");
  EXPECT_EQ(SmartRows("date", now, kZone)[2], "2027-01-01");
  EXPECT_THAT(SmartRows("time", now, absl::UTCTimeZone()),
              ElementsAre("11:30 PM", "23:30"));
  EXPECT_THAT(SmartRows("time", now, kZone), ElementsAre("8:30 AM", "08:30"));
  EXPECT_THAT(SmartRows("year", now, absl::UTCTimeZone()), ElementsAre("2026"));
  EXPECT_THAT(SmartRows("year", now, kZone), ElementsAre("2027"));
}

TEST(SmartSuggestionsTest, Time) {
  for (const absl::string_view word : {"time", "now"}) {
    SCOPED_TRACE(word);
    EXPECT_THAT(SmartRows(word, At(2026, 12, 4), kZone),
                ElementsAre("4:45 PM", "16:45"));
  }
  EXPECT_THAT(SmartRows("now", At(2026, 12, 4, 0, 5), kZone),
              ElementsAre("12:05 AM", "00:05"));
  EXPECT_THAT(SmartRows("now", At(2026, 12, 4, 9, 7), kZone),
              ElementsAre("9:07 AM", "09:07"));
  EXPECT_THAT(SmartRows("now", At(2026, 12, 4, 12, 0), kZone),
              ElementsAre("12:00 PM", "12:00"));
  EXPECT_THAT(SmartRows("now", At(2026, 12, 4, 23, 59), kZone),
              ElementsAre("11:59 PM", "23:59"));
}

TEST(SmartSuggestionsTest, DayMonthYear) {
  const absl::Time now = At(2026, 12, 4);
  EXPECT_THAT(SmartRows("day", now, kZone), ElementsAre("Friday"));
  EXPECT_THAT(SmartRows("weekday", now, kZone), ElementsAre("Friday"));
  EXPECT_THAT(SmartRows("day", At(2026, 12, 6), kZone), ElementsAre("Sunday"));
  EXPECT_THAT(SmartRows("day", At(2026, 12, 7), kZone), ElementsAre("Monday"));
  EXPECT_THAT(SmartRows("month", now, kZone), ElementsAre("December"));
  EXPECT_THAT(SmartRows("month", At(2027, 1, 1), kZone), ElementsAre("January"));
  EXPECT_THAT(SmartRows("year", now, kZone), ElementsAre("2026"));
}

TEST(SmartSuggestionsTest, Symbols) {
  const absl::Time now = At(2026, 12, 4);
  const auto rows = [&](absl::string_view word) {
    return SmartRows(word, now, kZone);
  };
  EXPECT_THAT(rows("arrow"), ElementsAre("→", "←", "↑", "↓"));
  EXPECT_THAT(rows("degree"), ElementsAre("°"));
  EXPECT_THAT(rows("copyright"), ElementsAre("©"));
  EXPECT_THAT(rows("trademark"), ElementsAre("™"));
  EXPECT_THAT(rows("tm"), ElementsAre("™"));
  EXPECT_THAT(rows("registered"), ElementsAre("®"));
  EXPECT_THAT(rows("euro"), ElementsAre("€"));
  EXPECT_THAT(rows("yen"), ElementsAre("¥"));
  EXPECT_THAT(rows("pound"), ElementsAre("£"));
  EXPECT_THAT(rows("plusminus"), ElementsAre("±"));
  EXPECT_THAT(rows("times"), ElementsAre("×"));
  EXPECT_THAT(rows("divide"), ElementsAre("÷"));
  EXPECT_THAT(rows("check"), ElementsAre("✓"));
  EXPECT_THAT(rows("dash"), ElementsAre("—", "–"));
  EXPECT_THAT(rows("ellipsis"), ElementsAre("…"));
  EXPECT_THAT(rows("section"), ElementsAre("§"));
  EXPECT_THAT(rows("bullet"), ElementsAre("•"));
}

TEST(SmartSuggestionsTest, CaseIsIgnored) {
  const absl::Time now = At(2026, 12, 4);
  EXPECT_EQ(SmartRows("Date", now, kZone), SmartRows("date", now, kZone));
  EXPECT_EQ(SmartRows("TODAY", now, kZone), SmartRows("today", now, kZone));
  EXPECT_THAT(SmartRows("Now", now, kZone), ElementsAre("4:45 PM", "16:45"));
  EXPECT_THAT(SmartRows("ARROW", now, kZone), ElementsAre("→", "←", "↑", "↓"));
  EXPECT_THAT(SmartRows("TM", now, kZone), ElementsAre("™"));
  EXPECT_THAT(SmartRows("Day", now, kZone), ElementsAre("Friday"));
}

TEST(SmartSuggestionsTest, OnlyTheWholeWord) {
  const absl::Time now = At(2026, 12, 4);
  for (const absl::string_view word :
       {"", "d", "dat", "dated", "dates", "update", "todays", "nowhere",
        "know", "timer", "days", "monday", "months", "years", "arrows",
        "tmp", "atm", "checked", "pounds", "yens", "eurodollar", "datetime",
        "date ", " date", "date.", "registered1", "registeredx"}) {
    SCOPED_TRACE(word);
    EXPECT_THAT(SmartRows(word, now, kZone), IsEmpty());
  }
}

TEST(SmartSuggestionsTest, NoTriggerHasMoreThanTheMaximum) {
  const absl::Time now = At(2026, 12, 4);
  for (const absl::string_view word :
       {"date", "today", "tomorrow", "yesterday", "time", "now", "day",
        "weekday", "month", "year", "arrow", "dash"}) {
    EXPECT_LE(SmartRows(word, now, kZone).size(), kMaxSmartRows);
  }
}

// Counts how often the time and the time zone are asked for.
class CountingClock final : public ClockInterface {
 public:
  CountingClock() { Clock::SetClockForUnitTest(this); }
  ~CountingClock() override { Clock::SetClockForUnitTest(nullptr); }
  absl::Time GetAbslTime() override {
    ++calls;
    return At(2026, 12, 4);
  }
  absl::TimeZone GetTimeZone() override {
    ++calls;
    return kZone;
  }
  int calls = 0;
};

TEST(SmartSuggestionsTest, TheClockIsReadOnlyForTheDateAndTime) {
  CountingClock clock;
  for (const absl::string_view word :
       {"the", "dated", "a", "arrow", "TM", "averyveryverylongword"}) {
    SmartRows(word);
  }
  EXPECT_EQ(clock.calls, 0);
  EXPECT_THAT(SmartRows("Today"),
              ElementsAre("December 4, 2026", "4 December 2026", "2026-12-04",
                          "12/4/2026", "2026/12/04"));
  EXPECT_THAT(SmartRows("now"), ElementsAre("4:45 PM", "16:45"));
  EXPECT_GT(clock.calls, 0);
}

TEST(SmartSuggestionsTest, Calculate) {
  EXPECT_EQ(Calculate("12*3"), "36");
  EXPECT_EQ(Calculate("(2+3)/4"), "1.25");
  EXPECT_EQ(Calculate("12 * 3"), "36");
  EXPECT_EQ(Calculate(" 1+2 "), "3");
  EXPECT_EQ(Calculate("2^10"), "1024");
  EXPECT_EQ(Calculate("10-12"), "-2");
  EXPECT_EQ(Calculate("2*-3"), "-6");
  EXPECT_EQ(Calculate("-2*3"), "-6");
  EXPECT_EQ(Calculate("7%4"), "3");
  EXPECT_EQ(Calculate("1.5+1.5"), "3");
  EXPECT_EQ(Calculate("1/3"), "0.333333333333333");
  // Exact integers up to 2^53, sensible decimals (not %.8g any more).
  EXPECT_EQ(Calculate("123456789*10"), "1234567890");
  EXPECT_EQ(Calculate("99999*99999"), "9999800001");
  EXPECT_EQ(Calculate("10^15+1"), "1000000000000001");
  EXPECT_EQ(Calculate("2^64"), "1.84467440737096e+19");
  EXPECT_EQ(Calculate("0.1+0.2"), "0.3");
  EXPECT_EQ(Calculate("1234567890.5+1"), "1234567891.5");
}

TEST(SmartSuggestionsTest, OnlyCompleteValidExpressions) {
  for (const absl::string_view expression :
       {"", " ", "12", "12*", "*3", "(2+3", "2+3)", "()", "(5)", "-3", "+3",
        "(-3)", "1/0", "5%0", "2..3+1", "1+2=", "=1+2", "2x3", "pi*2",
        "sqrt(4)+1", "1e3+1", "１+２"}) {
    SCOPED_TRACE(expression);
    EXPECT_EQ(Calculate(expression), std::nullopt);
  }
  std::string longest = "1";
  while (longest.size() + 2 <= kMaxExpressionLength) {
    longest += "+1";
  }
  EXPECT_TRUE(Calculate(longest).has_value());
  EXPECT_EQ(Calculate(longest + "+1"), std::nullopt);
}

TEST(SmartSuggestionsTest, ExpressionCharacters) {
  for (const char c : absl::string_view("0123456789.+-*/%^() ")) {
    EXPECT_TRUE(IsExpressionCharacter(c)) << c;
  }
  for (const char c : absl::string_view("=xX,;:!?_@\\$#&\t")) {
    EXPECT_FALSE(IsExpressionCharacter(c)) << c;
  }
}

}  // namespace
}  // namespace english
}  // namespace mozc

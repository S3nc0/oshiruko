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

#include "session/zenz_ai_label.h"

#include <string>
#include <utility>
#include <vector>

#include "protocol/candidate_window.pb.h"
#include "protocol/commands.pb.h"
#include "session/zenz_segment_projection.h"
#include "testing/gunit.h"

namespace mozc::session {
namespace {

using Segments = std::vector<std::pair<std::string, std::string>>;

// Made-up readings and words only.
std::vector<ZenzBaselineSegment> Baseline(const Segments& segments) {
  std::vector<ZenzBaselineSegment> result;
  for (const auto& [key, value] : segments) {
    result.push_back({key, value});
  }
  return result;
}

ZenzAiLabelPick Pick(const Segments& baseline, absl::string_view key,
                     absl::string_view value) {
  return MakeZenzAiLabelPick(Baseline(baseline), key, value);
}

commands::Preedit MakePreedit(const Segments& segments, int focused) {
  commands::Preedit preedit;
  preedit.set_cursor(0);
  for (int i = 0; i < static_cast<int>(segments.size()); ++i) {
    commands::Preedit::Segment* segment = preedit.add_segment();
    segment->set_key(segments[i].first);
    segment->set_value(segments[i].second);
    segment->set_value_length(0);
    segment->set_annotation(i == focused
                                ? commands::Preedit::Segment::HIGHLIGHT
                                : commands::Preedit::Segment::UNDERLINE);
  }
  return preedit;
}

commands::CandidateWindow MakeWindow(const std::vector<std::string>& values,
                                     commands::Category category) {
  commands::CandidateWindow window;
  window.set_size(values.size());
  window.set_position(0);
  window.set_category(category);
  for (int i = 0; i < static_cast<int>(values.size()); ++i) {
    commands::CandidateWindow::Candidate* candidate = window.add_candidate();
    candidate->set_index(i);
    candidate->set_value(values[i]);
    candidate->set_id(i);
  }
  return window;
}

std::vector<std::string> Marked(const commands::CandidateWindow& window) {
  std::vector<std::string> result;
  for (const auto& candidate : window.candidate()) {
    if (candidate.ai_chosen()) result.push_back(candidate.value());
  }
  return result;
}

// The label for a conversion window whose preedit shows `shown` with the
// segment `focused` highlighted.
std::string ConversionLabel(const ZenzAiLabelPick& pick, const Segments& shown,
                            int focused) {
  return GetZenzPickForCandidateWindow(
      pick, MakePreedit(shown, focused),
      MakeWindow({shown[focused].second}, commands::CONVERSION));
}

TEST(ZenzAiLabelTest, MarksOneSegmentConversion) {
  const ZenzAiLabelPick pick = Pick({{"あい", "愛"}}, "あい", "亜衣");
  const commands::Preedit preedit = MakePreedit({{"あい", "愛"}}, 0);
  commands::CandidateWindow window =
      MakeWindow({"愛", "亜衣", "藍"}, commands::CONVERSION);
  EXPECT_EQ(MarkZenzPickInCandidateWindow(pick, preedit, &window), 1);
  EXPECT_EQ(Marked(window), std::vector<std::string>({"亜衣"}));
}

TEST(ZenzAiLabelTest, MarksSuggestionsWithTheWholePick) {
  const ZenzAiLabelPick pick =
      Pick({{"あい", "愛"}, {"です", "です"}}, "あいです", "亜衣です");
  const commands::Preedit preedit =
      MakePreedit({{"あい", "愛"}, {"です", "です"}}, -1);
  commands::CandidateWindow window =
      MakeWindow({"愛です", "亜衣です"}, commands::SUGGESTION);
  EXPECT_EQ(MarkZenzPickInCandidateWindow(pick, preedit, &window), 1);
  EXPECT_EQ(Marked(window), std::vector<std::string>({"亜衣です"}));
}

TEST(ZenzAiLabelTest, MarksSuggestionsWithAPendingRomanTail) {
  // The Zenz preedit with an unresolved "k": the tail is split off as a
  // second highlighted segment. Suggestion rows do not use the focus.
  const ZenzAiLabelPick pick = Pick({{"あいk", "愛ｋ"}}, "あいk", "亜衣ｋ");
  const commands::Preedit preedit =
      MakePreedit({{"あい", "亜衣"}, {"k", "ｋ"}}, -1);
  commands::Preedit tail = preedit;
  for (auto& segment : *tail.mutable_segment()) {
    segment.set_annotation(commands::Preedit::Segment::HIGHLIGHT);
  }
  commands::CandidateWindow window =
      MakeWindow({"愛ｋ", "亜衣ｋ"}, commands::SUGGESTION);
  EXPECT_EQ(MarkZenzPickInCandidateWindow(pick, tail, &window), 1);
  EXPECT_EQ(Marked(window), std::vector<std::string>({"亜衣ｋ"}));
}

TEST(ZenzAiLabelTest, MarksTheFocusedSegment) {
  const Segments baseline = {{"あい", "愛"}, {"です", "です"}};
  const ZenzAiLabelPick pick = Pick(baseline, "あいです", "亜衣です");
  EXPECT_EQ(ConversionLabel(pick, baseline, 0), "亜衣");
  EXPECT_EQ(ConversionLabel(pick, baseline, 1), "です");
}

TEST(ZenzAiLabelTest, AcceptsFullWidthPunctuationInPreeditKeys) {
  // The preedit shows ！ while the pick's reading keeps the typed !.
  const Segments shown = {{"あい", "愛"}, {"！", "！"}};
  const ZenzAiLabelPick pick = Pick(shown, "あい!", "亜衣！");
  EXPECT_EQ(ConversionLabel(pick, shown, 0), "亜衣");
}

TEST(ZenzAiLabelTest, MarksNothingWhenTheProjectionFails) {
  const Segments baseline = {{"あい", "愛"}, {"です", "です"}};
  const ZenzAiLabelPick pick = Pick(baseline, "あいです", "です亜衣");
  EXPECT_TRUE(pick.parts.empty());
  EXPECT_EQ(ConversionLabel(pick, baseline, 0), "");
  EXPECT_EQ(ConversionLabel(pick, baseline, 1), "");
}

TEST(ZenzAiLabelTest, MarksNothingInsideAnUnknownBoundary) {
  // The middle two segments both change, so the projection keeps them as one
  // part whose inner boundary is unknown.
  const Segments baseline = {
      {"きょう", "今日"}, {"かい", "貝"}, {"き", "木"}, {"です", "です"}};
  const ZenzAiLabelPick pick =
      Pick(baseline, "きょうかいきです", "今日皆既です");
  EXPECT_EQ(ConversionLabel(pick, baseline, 1), "");
  EXPECT_EQ(ConversionLabel(pick, baseline, 2), "");
  // The anchored segments outside it still get their part.
  EXPECT_EQ(ConversionLabel(pick, baseline, 0), "今日");
  EXPECT_EQ(ConversionLabel(pick, baseline, 3), "です");
}

// Probe 1A: shrinking a segment must not label a prefix of the pick.
TEST(ZenzAiLabelTest, ResizedSegmentGetsNoLabel) {
  const ZenzAiLabelPick pick =
      Pick({{"あい", "愛"}, {"です", "です"}}, "あいです", "亜衣デス");
  const Segments shrunk = {{"あ", "亜"}, {"いです", "いです"}};
  EXPECT_EQ(ConversionLabel(pick, shrunk, 0), "");
  EXPECT_EQ(ConversionLabel(pick, shrunk, 1), "");
  // Shrinking a segment whose part is anchored still splits that part.
  const ZenzAiLabelPick anchored =
      Pick({{"あい", "愛"}, {"です", "です"}}, "あいです", "亜衣です");
  EXPECT_EQ(ConversionLabel(anchored, shrunk, 0), "");
  // Two segments joined again cover two whole parts.
  EXPECT_EQ(ConversionLabel(anchored, {{"あいです", "愛です"}}, 0), "亜衣です");
}

// Probe 1B: a highlighted prefix candidate must not anchor itself.
TEST(ZenzAiLabelTest, HighlightedPrefixCandidateGetsNoLabel) {
  const Segments baseline = {{"とうきょう", "東経"}, {"えき", "液"}};
  const ZenzAiLabelPick pick = Pick(baseline, "とうきょうえき", "東京駅");
  EXPECT_EQ(ConversionLabel(pick, {{"とうきょう", "東"}, {"えき", "液"}}, 0),
            "");
  EXPECT_EQ(
      ConversionLabel(pick, {{"とうきょう", "東京"}, {"えき", "液"}}, 0), "");
}

// Probe 1C: when the pick changed every segment, the label does not appear
// and vanish as the rows are highlighted.
TEST(ZenzAiLabelTest, NoFlickerWhenEverySegmentChanged) {
  const ZenzAiLabelPick pick =
      Pick({{"あい", "愛"}, {"です", "です"}}, "あいです", "亜衣デス");
  for (const char* shown : {"愛", "亜衣", "藍"}) {
    SCOPED_TRACE(shown);
    EXPECT_EQ(ConversionLabel(pick, {{"あい", shown}, {"です", "です"}}, 0),
              "");
  }
}

// Probe 1D: the label stays on お金 while 金 is highlighted.
TEST(ZenzAiLabelTest, LabelStaysWhileASubstringIsHighlighted) {
  const ZenzAiLabelPick pick =
      Pick({{"おかね", "おカネ"}, {"です", "です"}}, "おかねです", "お金です");
  for (const char* shown : {"おカネ", "お金", "金"}) {
    SCOPED_TRACE(shown);
    EXPECT_EQ(ConversionLabel(pick, {{"おかね", shown}, {"です", "です"}}, 0),
              "お金");
  }
}

// Probe 1E: the label stays on 木 while a later segment's text is highlighted.
TEST(ZenzAiLabelTest, LabelStaysWhileAnotherSegmentsTextIsHighlighted) {
  const ZenzAiLabelPick pick = Pick({{"き", "木"}, {"の", "の"}, {"き", "気"}},
                                    "きのき", "木の機");
  for (const char* shown : {"木", "気", "機"}) {
    SCOPED_TRACE(shown);
    EXPECT_EQ(
        ConversionLabel(pick, {{"き", shown}, {"の", "の"}, {"き", "気"}}, 0),
        "木");
  }
  EXPECT_EQ(
      ConversionLabel(pick, {{"き", "木"}, {"の", "の"}, {"き", "木"}}, 2),
      "機");
}

TEST(ZenzAiLabelTest, MarksNothingForAnotherReading) {
  const ZenzAiLabelPick pick = Pick({{"あいう", "愛う"}}, "あいう", "亜衣う");
  const commands::Preedit preedit = MakePreedit({{"あい", "愛"}}, 0);
  commands::CandidateWindow window =
      MakeWindow({"愛", "亜衣"}, commands::CONVERSION);
  EXPECT_EQ(MarkZenzPickInCandidateWindow(pick, preedit, &window), 0);
  EXPECT_EQ(MarkZenzPickInCandidateWindow(ZenzAiLabelPick(), preedit, &window),
            0);
  EXPECT_TRUE(Marked(window).empty());
}

TEST(ZenzAiLabelTest, MarksNothingWithoutOneFocusedSegmentOrForOtherKinds) {
  const ZenzAiLabelPick pick = Pick({{"あい", "愛"}}, "あい", "亜衣");
  EXPECT_EQ(GetZenzPickForCandidateWindow(
                pick, MakePreedit({{"あい", "愛"}}, -1),
                MakeWindow({"亜衣"}, commands::CONVERSION)),
            "");
  EXPECT_EQ(GetZenzPickForCandidateWindow(
                pick, MakePreedit({{"あい", "愛"}}, 0),
                MakeWindow({"亜衣"}, commands::TRANSLITERATION)),
            "");
}

TEST(ZenzAiLabelTest, ChangesOnlyTheLabel) {
  const ZenzAiLabelPick pick = Pick({{"あい", "愛"}}, "あい", "亜衣");
  const commands::Preedit preedit = MakePreedit({{"あい", "愛"}}, 0);
  const commands::CandidateWindow before =
      MakeWindow({"愛", "亜衣", "藍"}, commands::CONVERSION);
  commands::CandidateWindow after = before;
  ASSERT_EQ(MarkZenzPickInCandidateWindow(pick, preedit, &after), 1);
  for (auto& candidate : *after.mutable_candidate()) {
    candidate.clear_ai_chosen();
  }
  EXPECT_EQ(after.SerializeAsString(), before.SerializeAsString());
}

}  // namespace
}  // namespace mozc::session

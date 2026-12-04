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

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/string_view.h"
#include "protocol/candidate_window.pb.h"
#include "protocol/commands.pb.h"
#include "session/zenz_segment_projection.h"

namespace mozc::session {
namespace {

// The pick's text for bytes [begin, end) of its reading, or an empty string
// when the projected parts do not cover exactly that range.
std::string GetZenzPickForRange(const ZenzAiLabelPick& pick, size_t begin,
                                size_t end) {
  std::string result;
  size_t covered = begin;
  for (const ZenzAiLabelPick::Part& part : pick.parts) {
    if (part.end <= begin || part.begin >= end) {
      continue;  // Outside the range.
    }
    if (part.begin < begin || part.end > end || !part.boundary_known ||
        part.begin != covered) {
      // The part crosses the range's edge, or its inner boundaries are not
      // known: which text belongs to the range would be a guess.
      return std::string();
    }
    result.append(part.value);
    covered = part.end;
  }
  if (covered != end) {
    return std::string();
  }
  return result;
}

}  // namespace

ZenzAiLabelPick MakeZenzAiLabelPick(
    const std::vector<ZenzBaselineSegment>& baseline_segments,
    absl::string_view key, absl::string_view value) {
  ZenzAiLabelPick pick;
  if (key.empty() || value.empty()) {
    return pick;
  }
  pick.key = std::string(key);
  pick.value = std::string(value);

  const ZenzSegmentProjection projection =
      ProjectZenzValueToMozcSegments(baseline_segments, key, value);
  if (!projection.success) {
    return pick;
  }
  std::vector<ZenzAiLabelPick::Part> parts;
  parts.reserve(projection.segments.size());
  size_t offset = 0;
  for (const ZenzProjectedSegment& segment : projection.segments) {
    parts.push_back({offset, offset + segment.key.size(), segment.zenz_value,
                     segment.boundary_known});
    offset += segment.key.size();
  }
  if (offset == key.size()) {
    pick.parts = std::move(parts);
  }
  return pick;
}

std::string GetZenzPickForCandidateWindow(
    const ZenzAiLabelPick& pick, const commands::Preedit& preedit,
    const commands::CandidateWindow& candidate_window) {
  if (pick.empty() || candidate_window.candidate_size() == 0 ||
      preedit.segment_size() == 0) {
    return std::string();
  }

  // Only the keys of the preedit are used. Its values show the row that is
  // highlighted now, which must not change which row gets the label.
  std::vector<ZenzBaselineSegment> segments;
  segments.reserve(preedit.segment_size());
  for (const commands::Preedit::Segment& segment : preedit.segment()) {
    segments.push_back({segment.key(), segment.value()});
  }

  // The same reading: the preedit's segment keys make up the pick's reading.
  std::vector<ZenzBaselineSegment> reconciled;
  if (!ReconcileZenzBaselineKeysForRequest(segments, pick.key, &reconciled)) {
    return std::string();
  }

  switch (candidate_window.category()) {
    case commands::SUGGESTION:
    case commands::PREDICTION:
      // These rows stand for the whole reading.
      return pick.value;
    case commands::CONVERSION: {
      int focused_index = -1;
      for (int i = 0; i < preedit.segment_size(); ++i) {
        if (preedit.segment(i).annotation() ==
            commands::Preedit::Segment::HIGHLIGHT) {
          if (focused_index >= 0) {
            return std::string();  // More than one focused segment.
          }
          focused_index = i;
        }
      }
      if (focused_index < 0) {
        return std::string();
      }
      size_t begin = 0;
      for (int i = 0; i < focused_index; ++i) {
        begin += reconciled[i].key.size();
      }
      const size_t end = begin + reconciled[focused_index].key.size();
      return GetZenzPickForRange(pick, begin, end);
    }
    default:
      return std::string();
  }
}

int MarkZenzPickInCandidateWindow(const ZenzAiLabelPick& pick,
                                  const commands::Preedit& preedit,
                                  commands::CandidateWindow* candidate_window) {
  if (candidate_window == nullptr) {
    return 0;
  }
  const std::string text =
      GetZenzPickForCandidateWindow(pick, preedit, *candidate_window);
  if (text.empty()) {
    return 0;
  }
  int marked = 0;
  for (commands::CandidateWindow::Candidate& candidate :
       *candidate_window->mutable_candidate()) {
    if (candidate.value() == text) {
      candidate.set_ai_chosen(true);
      ++marked;
    }
  }
  return marked;
}

}  // namespace mozc::session

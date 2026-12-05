// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

// The "AI" label on Japanese candidate rows that Zenz picked.
//
// A Zenz pick is drawn as preedit text, not as a row. When the pick is drawn,
// MakeZenzAiLabelPick lays it over the normal Mozc segments that Zenz was
// given (the baseline), once. When the candidate window is later filled for
// the same reading, the rows whose text equals the pick (or, for conversion
// rows, the part of the pick under the focused segment's reading) get
// CandidateWindow.Candidate.ai_chosen. The preedit is used only for its
// segment keys, never for the candidate it currently shows, so moving through
// the rows or resizing a segment cannot move the label to another candidate.
// Nothing else in the window changes: no row is added, removed or moved.

#ifndef MOZC_SESSION_ZENZ_AI_LABEL_H_
#define MOZC_SESSION_ZENZ_AI_LABEL_H_

#include <cstddef>
#include <string>
#include <vector>

#include "absl/strings/string_view.h"
#include "protocol/candidate_window.pb.h"
#include "protocol/commands.pb.h"
#include "session/zenz_segment_projection.h"

namespace mozc::session {

struct ZenzAiLabelPick {
  // One projected part: bytes [begin, end) of `key` and the pick's text for
  // them. `boundary_known` is false for a part that spans several baseline
  // segments whose inner boundaries are unknown.
  struct Part {
    size_t begin = 0;
    size_t end = 0;
    std::string value;
    bool boundary_known = true;
  };

  std::string key;    // The reading Zenz was given.
  std::string value;  // The pick.
  // The pick laid over the baseline segments; they cover all of `key`. Empty
  // when the projection failed: conversion rows then get no label.
  std::vector<Part> parts;

  bool empty() const { return key.empty() || value.empty(); }
};

// Projects `value` onto `baseline_segments` (the Mozc segments from when Zenz
// ran) with ProjectZenzValueToMozcSegments.
ZenzAiLabelPick MakeZenzAiLabelPick(
    const std::vector<ZenzBaselineSegment>& baseline_segments,
    absl::string_view key, absl::string_view value);

// Returns the text the rows of `candidate_window` must equal to carry the
// label, or an empty string when no row may carry it.
//
// `preedit` is the preedit sent with the window; its segment keys must make up
// `pick.key` (the same reading). Suggestion and prediction rows replace the
// whole reading, so they are compared with the whole pick. Conversion rows
// replace the one focused (highlighted) segment: they are compared with the
// projected parts that exactly cover that segment's reading. When a part
// crosses the segment's edge, has unknown inner boundaries, or the projection
// failed, the result is empty. Other windows never get the label.
std::string GetZenzPickForCandidateWindow(
    const ZenzAiLabelPick& pick, const commands::Preedit& preedit,
    const commands::CandidateWindow& candidate_window);

// Sets ai_chosen on the rows of `candidate_window` whose value equals
// GetZenzPickForCandidateWindow(). Returns the number of rows marked.
int MarkZenzPickInCandidateWindow(const ZenzAiLabelPick& pick,
                                  const commands::Preedit& preedit,
                                  commands::CandidateWindow* candidate_window);

}  // namespace mozc::session

#endif  // MOZC_SESSION_ZENZ_AI_LABEL_H_

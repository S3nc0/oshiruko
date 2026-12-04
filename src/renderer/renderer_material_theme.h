// Copyright 2026, Mozkey authors.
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
//     * Neither the name of Mozkey authors nor the names of its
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


#ifndef MOZC_RENDERER_RENDERER_MATERIAL_THEME_H_
#define MOZC_RENDERER_RENDERER_MATERIAL_THEME_H_

#include <array>
#include <cstdint>

#include "protocol/renderer_style.pb.h"

namespace mozc {
namespace renderer {

// The Material 3 look of the candidate window, usage panel and mode indicator.
// Every colour and every size lives in renderer_material_theme.cc, so a new
// seed colour or a new size is a data change. Colours are 0xRRGGBB.
//
// Source of the colours: the Oshiruko UI spec, which uses precomputed Material 3
// Tonal Spot schemes for each seed colour.

enum class MaterialSeed {
  kGreen = 0,   // #4CAF50
  kTeal = 1,    // #009688
  kBlue = 2,    // #1E88E5
  kPurple = 3,  // #8E24AA
  kOrange = 4,  // #FB8C00
};
inline constexpr int kMaterialSeedCount = 5;

// One light or dark member of a seed's scheme. Names follow Material 3 roles.
struct MaterialScheme {
  uint32_t primary;
  uint32_t on_surface;
  uint32_t on_surface_variant;
  uint32_t secondary_container;
  uint32_t on_secondary_container;
  uint32_t tertiary_container;
  uint32_t on_tertiary_container;
  uint32_t outline;
  uint32_t outline_variant;
  uint32_t surface;
  // Background of the text being converted. Not a Material role: the green
  // values come from the UI spec, the others are derived (a blend of
  // secondaryContainer and surface) until the designer supplies them.
  uint32_t preedit_tint;
};

// Surface containers do not depend on the seed in the UI spec.
struct MaterialSurfaces {
  uint32_t container;      // candidate window
  uint32_t container_low;  // usage panel
};

// Sizes in logical pixels at 100%. Scale with ScaleMaterialMetric().
struct MaterialMetrics {
  // Candidate window.
  int window_width = 272;          // minimum outer width
  int window_padding = 8;          // above the first row and below the last
  int row_height = 44;
  int row_inset = 8;               // gap between the window edge and a row
  int row_text_padding = 12;       // gap between a row's edge and its text
  int row_radius_delta = 4;        // row radius = window radius - 4, see
                                   // MaterialRowRadius()
  int number_min_width = 18;
  int number_gap = 12;             // number to candidate
  int ai_pill_height = 18;
  int ai_pill_horizontal_padding = 7;
  int ai_pill_gap = 8;             // candidate or description to the pill
  int footer_gap = 4;              // last row to divider
  int footer_height = 28;          // below the divider
  int key_cap_padding = 6;
  int key_cap_height = 18;
  int key_cap_radius = 5;
  int window_max_width = 480;      // longer text is cut with an ellipsis
  // Vertical writing: the longest column of candidate text; longer text is
  // cut with an ellipsis. About 18 characters at the candidate size.
  int vertical_max_text_length = 360;
  int window_gap = 8;              // between the window and the usage panel
  // Usage panel.
  int usage_width = 248;
  int usage_max_height = 480;      // a longer panel is cut at the bottom
  int usage_padding_vertical = 16;
  int usage_padding_horizontal = 20;
  int usage_row_gap = 12;
  int usage_note_padding = 10;
  int usage_note_radius = 12;
  // Mode indicator.
  int mode_indicator_size = 22;
  int mode_indicator_radius = 6;
};

// Font sizes in points/pixels at 100% (the spec's "px").
struct MaterialTypeScale {
  double number = 13;        // medium
  double candidate = 20;
  double description = 12;
  double ai_label = 11;      // medium
  double footer = 12;
  double key_hint = 12;
  double usage_word = 22;
  double usage_meaning = 14;
  double usage_example = 13;
  double usage_note = 12;
  double mode_indicator = 12;
};

// Font weights (Windows scale used by RendererStyle).
inline constexpr int kMaterialRegularWeight = 400;
inline constexpr int kMaterialMediumWeight = 500;

// The same 13 colours the CUSTOM palette holds, in config order:
// background, text, selected background, selected border, border, shortcut
// text, shortcut background, description text, footer text, footer background,
// footer border, scrollbar background, scrollbar indicator.
struct MaterialCandidatePalette {
  std::array<uint32_t, 13> colors;
};
struct MaterialRubyPalette {
  uint32_t background_color;
  uint32_t text_color;
  uint32_t border_color;
};

const MaterialScheme& GetMaterialScheme(MaterialSeed seed, bool dark);
// The seed colour itself (#4CAF50 for green, ...), 0xRRGGBB. The settings page
// shows it as the swatch of the base colour.
uint32_t GetMaterialSeedKeyColor(MaterialSeed seed);
const MaterialSurfaces& GetMaterialSurfaces(bool dark);
const MaterialMetrics& GetMaterialMetrics();
const MaterialTypeScale& GetMaterialTypeScale();

MaterialCandidatePalette GetMaterialCandidatePalette(MaterialSeed seed,
                                                     bool dark);
MaterialRubyPalette GetMaterialRubyPalette(MaterialSeed seed, bool dark);

// Rounds value * percent / 100, never below 1 for a positive value.
int ScaleMaterialMetric(int value, uint32_t percent);

// The smallest text a scaled window draws, in points. Smaller sizes are not
// easy to read on a screen without Retina.
inline constexpr double kMinMaterialFontSize = 9;

// A font size scaled by |percent|: rounded to whole points, so the glyphs sit
// on the pixel grid of every screen, and never below kMinMaterialFontSize
// (a size already below it is not made larger).
double ScaleMaterialFont(double size, uint32_t percent);

// Radius of the focused row (and of the focused usage card) inside a window
// with |window_radius|, at |percent|: the window radius minus the scaled
// row_radius_delta, but at least half the window radius and at least 4
// (scaled, and never more than the window radius), so a small window radius
// still gives a rounded row and not a square one.
double MaterialRowRadius(double window_radius, uint32_t percent);

// Fills every colour and size of |style| from the scheme. Does not touch the
// font family, the font weight set by the user or the scaling by size percent.
void ApplyMaterialTheme(MaterialSeed seed, bool dark, RendererStyle* style);

// After a CUSTOM palette was applied: derives the Material extras (focused
// text, AI label, divider, primary, preedit tint, usage surface) from the
// palette, so they do not keep the colours of a built-in scheme.
void ApplyMaterialExtrasFromCustomPalette(RendererStyle* style);

// Channel helper for drawing code: 0xRRGGBB from a style colour.
uint32_t MaterialRgb(const RendererStyle::RGBAColor& color);

}  // namespace renderer
}  // namespace mozc

#endif  // MOZC_RENDERER_RENDERER_MATERIAL_THEME_H_

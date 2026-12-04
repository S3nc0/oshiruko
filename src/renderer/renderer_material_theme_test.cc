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


#include "renderer/renderer_material_theme.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "protocol/renderer_style.pb.h"
#include "testing/gunit.h"

namespace mozc {
namespace renderer {
namespace {

double Linear(uint32_t channel) {
  const double c = channel / 255.0;
  return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double Luminance(uint32_t rgb) {
  return 0.2126 * Linear((rgb >> 16) & 0xff) + 0.7152 * Linear((rgb >> 8) & 0xff) +
         0.0722 * Linear(rgb & 0xff);
}

double Contrast(uint32_t a, uint32_t b) {
  const double la = Luminance(a);
  const double lb = Luminance(b);
  return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

constexpr MaterialSeed kSeeds[] = {MaterialSeed::kGreen, MaterialSeed::kTeal,
                                   MaterialSeed::kBlue, MaterialSeed::kPurple,
                                   MaterialSeed::kOrange};

TEST(RendererMaterialThemeTest, GreenMatchesTheSpecTable) {
  // Notes section 5, "Colours (light / dark)".
  const MaterialScheme& light = GetMaterialScheme(MaterialSeed::kGreen, false);
  const MaterialScheme& dark = GetMaterialScheme(MaterialSeed::kGreen, true);
  EXPECT_EQ(0xeeeee8u, GetMaterialSurfaces(false).container);
  EXPECT_EQ(0x1e201du, GetMaterialSurfaces(true).container);
  EXPECT_EQ(0xf3f4eeu, GetMaterialSurfaces(false).container_low);
  EXPECT_EQ(0x1a1c19u, GetMaterialSurfaces(true).container_low);
  EXPECT_EQ(0x1a1c19u, light.on_surface);
  EXPECT_EQ(0xe2e3ddu, dark.on_surface);
  EXPECT_EQ(0x424940u, light.on_surface_variant);
  EXPECT_EQ(0xc2c9bdu, dark.on_surface_variant);
  EXPECT_EQ(0xd5e8cfu, light.secondary_container);
  EXPECT_EQ(0x3b4b38u, dark.secondary_container);
  EXPECT_EQ(0x111f0fu, light.on_secondary_container);
  EXPECT_EQ(0xd5e8cfu, dark.on_secondary_container);
  EXPECT_EQ(0x006e1cu, light.primary);
  EXPECT_EQ(0x78dc77u, dark.primary);
  EXPECT_EQ(0xdeecdcu, light.preedit_tint);
  EXPECT_EQ(0x223421u, dark.preedit_tint);
  EXPECT_EQ(0xbcebf0u, light.tertiary_container);
  EXPECT_EQ(0x1f4d52u, dark.tertiary_container);
  EXPECT_EQ(0x002023u, light.on_tertiary_container);
  EXPECT_EQ(0xbcebf0u, dark.on_tertiary_container);
  EXPECT_EQ(0xc2c9bdu, light.outline_variant);
  EXPECT_EQ(0x424940u, dark.outline_variant);
}

TEST(RendererMaterialThemeTest, SmallTextHasAtLeast4Point5Contrast) {
  for (const bool dark : {false, true}) {
    const MaterialSurfaces& surfaces = GetMaterialSurfaces(dark);
    for (const MaterialSeed seed : kSeeds) {
      const MaterialScheme& c = GetMaterialScheme(seed, dark);
      const int id = static_cast<int>(seed);
      EXPECT_GE(Contrast(c.on_surface, surfaces.container), 4.5)
          << id << " dark=" << dark;
      EXPECT_GE(Contrast(c.on_surface_variant, surfaces.container), 4.5)
          << id << " dark=" << dark;
      EXPECT_GE(Contrast(c.on_surface, surfaces.container_low), 4.5)
          << id << " dark=" << dark;
      EXPECT_GE(Contrast(c.on_surface_variant, surfaces.container_low), 4.5)
          << id << " dark=" << dark;
      EXPECT_GE(Contrast(c.on_secondary_container, c.secondary_container), 4.5)
          << id << " dark=" << dark;
      EXPECT_GE(Contrast(c.on_tertiary_container, c.tertiary_container), 4.5)
          << id << " dark=" << dark;
      EXPECT_GE(Contrast(c.on_surface, c.preedit_tint), 4.5)
          << id << " dark=" << dark;
    }
  }
}

TEST(RendererMaterialThemeTest, ApplyFillsEveryRoleAndSize) {
  RendererStyle style;
  ApplyMaterialTheme(MaterialSeed::kGreen, /*dark=*/false, &style);
  const MaterialScheme& c = GetMaterialScheme(MaterialSeed::kGreen, false);
  const MaterialSurfaces& s = GetMaterialSurfaces(false);

  EXPECT_EQ(s.container, MaterialRgb(style.candidate_style().background_color()));
  EXPECT_EQ(c.on_surface, MaterialRgb(style.candidate_style().foreground_color()));
  EXPECT_EQ(c.on_surface_variant,
            MaterialRgb(style.shortcut_style().foreground_color()));
  EXPECT_EQ(c.secondary_container,
            MaterialRgb(style.focused_background_color()));
  EXPECT_EQ(c.on_secondary_container,
            MaterialRgb(style.focused_text_color()));
  EXPECT_EQ(c.primary, MaterialRgb(style.primary_color()));
  EXPECT_EQ(c.tertiary_container,
            MaterialRgb(style.ai_label_background_color()));
  EXPECT_EQ(c.on_tertiary_container,
            MaterialRgb(style.ai_label_text_color()));
  EXPECT_EQ(c.preedit_tint, MaterialRgb(style.preedit_tint_color()));
  EXPECT_EQ(c.outline_variant, MaterialRgb(style.divider_color()));
  ASSERT_EQ(1, style.footer_border_colors_size());
  EXPECT_EQ(c.outline_variant, MaterialRgb(style.footer_border_colors(0)));
  EXPECT_EQ(s.container_low, MaterialRgb(style.surface_low_color()));
  EXPECT_EQ(s.container_low,
            MaterialRgb(style.infolist_style().title_style().background_color()));

  // Type scale: number 13 medium, candidate 20, footer 12, usage word 22,
  // meaning 14.
  EXPECT_EQ(13, style.shortcut_style().font_size());
  EXPECT_EQ(500, style.shortcut_style().font_weight());
  EXPECT_EQ(20, style.candidate_style().font_size());
  EXPECT_EQ(12, style.footer_style().font_size());
  EXPECT_EQ(22, style.infolist_style().title_style().font_size());
  EXPECT_EQ(14, style.infolist_style().description_style().font_size());
  EXPECT_EQ(248, style.infolist_style().window_width());
  EXPECT_EQ(100u, style.size_percent());
}

TEST(RendererMaterialThemeTest, DarkSchemeIsDifferentFromLight) {
  for (const MaterialSeed seed : kSeeds) {
    const MaterialScheme& light = GetMaterialScheme(seed, false);
    const MaterialScheme& dark = GetMaterialScheme(seed, true);
    EXPECT_NE(light.primary, dark.primary);
    EXPECT_NE(light.secondary_container, dark.secondary_container);
    EXPECT_NE(light.preedit_tint, dark.preedit_tint);
  }
}

TEST(RendererMaterialThemeTest, SeedKeyColorsAreTheSpecSeeds) {
  EXPECT_EQ(0x4caf50u, GetMaterialSeedKeyColor(MaterialSeed::kGreen));
  EXPECT_EQ(0x009688u, GetMaterialSeedKeyColor(MaterialSeed::kTeal));
  EXPECT_EQ(0x1e88e5u, GetMaterialSeedKeyColor(MaterialSeed::kBlue));
  EXPECT_EQ(0x8e24aau, GetMaterialSeedKeyColor(MaterialSeed::kPurple));
  EXPECT_EQ(0xfb8c00u, GetMaterialSeedKeyColor(MaterialSeed::kOrange));
  EXPECT_EQ(0x4caf50u,
            GetMaterialSeedKeyColor(static_cast<MaterialSeed>(99)));
}

TEST(RendererMaterialThemeTest, OutOfRangeSeedFallsBackToGreen) {
  EXPECT_EQ(GetMaterialScheme(MaterialSeed::kGreen, false).primary,
            GetMaterialScheme(static_cast<MaterialSeed>(99), false).primary);
}

TEST(RendererMaterialThemeTest, CandidatePaletteFollowsTheScheme) {
  const MaterialCandidatePalette palette =
      GetMaterialCandidatePalette(MaterialSeed::kBlue, true);
  const MaterialScheme& c = GetMaterialScheme(MaterialSeed::kBlue, true);
  EXPECT_EQ(GetMaterialSurfaces(true).container, palette.colors[0]);
  EXPECT_EQ(c.on_surface, palette.colors[1]);
  EXPECT_EQ(c.secondary_container, palette.colors[2]);
  EXPECT_EQ(c.outline_variant, palette.colors[4]);
  const MaterialRubyPalette ruby = GetMaterialRubyPalette(MaterialSeed::kBlue, true);
  EXPECT_EQ(GetMaterialSurfaces(true).container, ruby.background_color);
  EXPECT_EQ(c.on_surface, ruby.text_color);
}

TEST(RendererMaterialThemeTest, ScaleKeepsPositiveValuesVisible) {
  EXPECT_EQ(44, ScaleMaterialMetric(44, 100));
  EXPECT_EQ(35, ScaleMaterialMetric(44, 80));
  EXPECT_EQ(132, ScaleMaterialMetric(44, 300));
  EXPECT_EQ(1, ScaleMaterialMetric(1, 10));
  EXPECT_EQ(0, ScaleMaterialMetric(0, 300));
}

// Text sizes are whole points (sharp on every screen) and do not go below 9
// points, unless they were smaller at 100 %.
TEST(RendererMaterialThemeTest, FontsScaleToWholePointsAndStayReadable) {
  EXPECT_DOUBLE_EQ(20, ScaleMaterialFont(20, 100));
  EXPECT_DOUBLE_EQ(16, ScaleMaterialFont(20, 80));
  EXPECT_DOUBLE_EQ(13, ScaleMaterialFont(20, 64));
  EXPECT_DOUBLE_EQ(14, ScaleMaterialFont(12, 120));
  EXPECT_DOUBLE_EQ(10, ScaleMaterialFont(12, 80));
  EXPECT_DOUBLE_EQ(9, ScaleMaterialFont(12, 64));
  EXPECT_DOUBLE_EQ(9, ScaleMaterialFont(11, 64));
  EXPECT_DOUBLE_EQ(8, ScaleMaterialFont(8, 64));
  EXPECT_DOUBLE_EQ(0, ScaleMaterialFont(0, 80));
}

// The focused row is the window radius minus 4 (scaled), but keeps at least
// half the window radius and 4 (scaled, at most the window radius), so a
// window with a small radius never gets a square highlight.
TEST(RendererMaterialThemeTest, RowRadiusFollowsTheWindowRadius) {
  EXPECT_DOUBLE_EQ(12, MaterialRowRadius(16, 100));
  EXPECT_DOUBLE_EQ(10, MaterialRowRadius(13, 80));
  EXPECT_DOUBLE_EQ(7, MaterialRowRadius(10, 64));
  EXPECT_DOUBLE_EQ(4, MaterialRowRadius(4, 100));
  EXPECT_DOUBLE_EQ(3, MaterialRowRadius(3, 80));
  EXPECT_DOUBLE_EQ(4, MaterialRowRadius(6, 100));
  EXPECT_DOUBLE_EQ(0, MaterialRowRadius(0, 100));
}

TEST(RendererMaterialThemeTest, MetricsMatchTheSpec) {
  const MaterialMetrics& m = GetMaterialMetrics();
  EXPECT_EQ(272, m.window_width);
  EXPECT_EQ(8, m.window_padding);
  EXPECT_EQ(44, m.row_height);
  EXPECT_EQ(8, m.row_inset);
  EXPECT_EQ(4, m.row_radius_delta);
  EXPECT_EQ(248, m.usage_width);
  EXPECT_EQ(16, m.usage_padding_vertical);
  EXPECT_EQ(20, m.usage_padding_horizontal);
  EXPECT_EQ(22, m.mode_indicator_size);
}

TEST(RendererMaterialThemeTest, CustomPaletteExtrasFollowThePalette) {
  RendererStyle style;
  ApplyMaterialTheme(MaterialSeed::kGreen, false, &style);
  auto set = [](RendererStyle::RGBAColor* color, double r, double g, double b) {
    color->set_r(r);
    color->set_g(g);
    color->set_b(b);
  };
  set(style.mutable_candidate_style()->mutable_foreground_color(), 1, 2, 3);
  set(style.mutable_focused_border_color(), 4, 5, 6);
  set(style.mutable_shortcut_style()->mutable_background_color(), 7, 8, 9);
  set(style.mutable_shortcut_style()->mutable_foreground_color(), 10, 11, 12);
  set(style.mutable_focused_background_color(), 13, 14, 15);
  set(style.mutable_footer_border_colors(0), 16, 17, 18);
  set(style.mutable_candidate_style()->mutable_background_color(), 19, 20, 21);

  ApplyMaterialExtrasFromCustomPalette(&style);

  EXPECT_EQ(0x010203u, MaterialRgb(style.focused_text_color()));
  EXPECT_EQ(0x040506u, MaterialRgb(style.primary_color()));
  EXPECT_EQ(0x070809u, MaterialRgb(style.ai_label_background_color()));
  EXPECT_EQ(0x0a0b0cu, MaterialRgb(style.ai_label_text_color()));
  EXPECT_EQ(0x0d0e0fu, MaterialRgb(style.preedit_tint_color()));
  EXPECT_EQ(0x101112u, MaterialRgb(style.divider_color()));
  EXPECT_EQ(0x131415u, MaterialRgb(style.surface_low_color()));
}

}  // namespace
}  // namespace renderer
}  // namespace mozc

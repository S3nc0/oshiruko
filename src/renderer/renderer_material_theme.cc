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
#include <array>
#include <cmath>
#include <cstdint>

#include "protocol/renderer_style.pb.h"

namespace mozc {
namespace renderer {
namespace {

// Seed colours: the Oshiruko UI spec (Material 3 Tonal Spot schemes).
// Order per row: primary, onSurface, onSurfaceVariant, secondaryContainer,
// onSecondaryContainer, tertiaryContainer, onTertiaryContainer, outline,
// outlineVariant, surface, preedit tint.
// Index: seed * 2 + (dark ? 1 : 0).
constexpr std::array<MaterialScheme, kMaterialSeedCount * 2> kSchemes = {{
    // green light
    {0x006e1c, 0x1a1c19, 0x424940, 0xd5e8cf, 0x111f0f,
     0xbcebf0, 0x002023, 0x72796f, 0xc2c9bd, 0xfcfdf6,
     0xdeecdc},
    // green dark
    {0x78dc77, 0xe2e3dd, 0xc2c9bd, 0x3b4b38, 0xd5e8cf,
     0x1f4d52, 0xbcebf0, 0x8c9388, 0x424940, 0x1a1c19,
     0x223421},
    // teal light
    {0x006a60, 0x191c1b, 0x3f4947, 0xcce8e2, 0x05201c,
     0xcce5ff, 0x001e31, 0x6f7977, 0xbec9c6, 0xfafdfb,
     0xdaeeea},
    // teal dark
    {0x53dbc9, 0xe0e3e1, 0xbec9c6, 0x334b47, 0xcce8e2,
     0x2d4961, 0xcce5ff, 0x899390, 0x3f4947, 0x191c1b,
     0x222c2a},
    // blue light
    {0x0060a8, 0x1a1c1e, 0x43474e, 0xd7e3f8, 0x101c2b,
     0xf4d9ff, 0x261431, 0x73777f, 0xc3c6cf, 0xfdfcff,
     0xe2eafa},
    // blue dark
    {0xa2c9ff, 0xe3e2e6, 0xc3c6cf, 0x3c4858, 0xd7e3f8,
     0x533f5e, 0xf4d9ff, 0x8d9199, 0x43474e, 0x1a1c1e,
     0x262b32},
    // purple light
    {0x942cb0, 0x1e1a1e, 0x4c444c, 0xf3dbf2, 0x241727,
     0xffdad6, 0x33110e, 0x7e747d, 0xcfc3cd, 0xfffbff,
     0xf7e5f6},
    // purple dark
    {0xf3aeff, 0xe8e0e5, 0xcfc3cd, 0x524153, 0xf3dbf2,
     0x673b36, 0xffdad6, 0x988e97, 0x4c444c, 0x1e1a1e,
     0x302831},
    // orange light
    {0x8f4e00, 0x201b17, 0x51443b, 0xffdcc2, 0x2a1707,
     0xe0e7b1, 0x191e00, 0x847469, 0xd6c3b6, 0xfffbff,
     0xffe5d4},
    // orange dark
    {0xffb77b, 0xece0da, 0xd6c3b6, 0x5a422e, 0xffdcc2,
     0x444a22, 0xe0e7b1, 0x9e8e82, 0x51443b, 0x201b17,
     0x34291f},
}};

// Surface containers from the UI spec (the same for every seed).
constexpr MaterialSurfaces kLightSurfaces = {0xeeeee8, 0xf3f4ee};
constexpr MaterialSurfaces kDarkSurfaces = {0x1e201d, 0x1a1c19};

void SetRgb(RendererStyle::RGBAColor* color, uint32_t rgb, double alpha = 1.0) {
  color->set_r(static_cast<double>((rgb >> 16) & 0xff));
  color->set_g(static_cast<double>((rgb >> 8) & 0xff));
  color->set_b(static_cast<double>(rgb & 0xff));
  color->set_a(alpha);
}

void SetText(RendererStyle::TextStyle* text, double size, int weight,
             uint32_t foreground, uint32_t background, int left_padding,
             int right_padding) {
  text->set_font_size(size);
  text->set_font_weight(weight);
  SetRgb(text->mutable_foreground_color(), foreground);
  SetRgb(text->mutable_background_color(), background);
  text->set_left_padding(left_padding);
  text->set_right_padding(right_padding);
}

}  // namespace

const MaterialScheme& GetMaterialScheme(MaterialSeed seed, bool dark) {
  int index = static_cast<int>(seed);
  if (index < 0 || index >= kMaterialSeedCount) {
    index = 0;
  }
  return kSchemes[static_cast<size_t>(index) * 2 + (dark ? 1 : 0)];
}

uint32_t GetMaterialSeedKeyColor(MaterialSeed seed) {
  // Index: MaterialSeed. The values of the UI spec.
  static constexpr std::array<uint32_t, kMaterialSeedCount> kKeyColors = {
      0x4caf50,  // green
      0x009688,  // teal
      0x1e88e5,  // blue
      0x8e24aa,  // purple
      0xfb8c00,  // orange
  };
  const int index = static_cast<int>(seed);
  return kKeyColors[(index < 0 || index >= kMaterialSeedCount) ? 0 : index];
}

const MaterialSurfaces& GetMaterialSurfaces(bool dark) {
  return dark ? kDarkSurfaces : kLightSurfaces;
}

const MaterialMetrics& GetMaterialMetrics() {
  static const MaterialMetrics metrics;
  return metrics;
}

const MaterialTypeScale& GetMaterialTypeScale() {
  static const MaterialTypeScale scale;
  return scale;
}

int ScaleMaterialMetric(int value, uint32_t percent) {
  if (value <= 0) {
    return 0;
  }
  return std::max(
      1, static_cast<int>(std::lround(static_cast<double>(value) * percent /
                                      100.0)));
}

double ScaleMaterialFont(double size, uint32_t percent) {
  if (size <= 0) {
    return size;
  }
  const double scaled = std::round(size * percent / 100.0);
  return std::max(scaled, std::min(size, kMinMaterialFontSize));
}

double MaterialRowRadius(double window_radius, uint32_t percent) {
  const double radius = std::max(0.0, window_radius);
  const double delta =
      ScaleMaterialMetric(GetMaterialMetrics().row_radius_delta, percent);
  const double floor = std::min<double>(radius, ScaleMaterialMetric(4, percent));
  return std::max({radius - delta, radius / 2.0, floor});
}

MaterialCandidatePalette GetMaterialCandidatePalette(MaterialSeed seed,
                                                     bool dark) {
  const MaterialScheme& scheme = GetMaterialScheme(seed, dark);
  const MaterialSurfaces& surfaces = GetMaterialSurfaces(dark);
  return MaterialCandidatePalette{{
      surfaces.container,           // background
      scheme.on_surface,            // text
      scheme.secondary_container,   // selected background
      scheme.primary,               // selected border (accent)
      scheme.outline_variant,       // border
      scheme.on_surface_variant,    // shortcut text
      surfaces.container,           // shortcut background
      scheme.on_surface_variant,    // description text
      scheme.on_surface_variant,    // footer text
      surfaces.container,           // footer background
      scheme.outline_variant,       // footer border
      surfaces.container,           // scrollbar background
      scheme.outline,               // scrollbar indicator
  }};
}

MaterialRubyPalette GetMaterialRubyPalette(MaterialSeed seed, bool dark) {
  const MaterialScheme& scheme = GetMaterialScheme(seed, dark);
  return MaterialRubyPalette{GetMaterialSurfaces(dark).container,
                             scheme.on_surface, scheme.outline_variant};
}

uint32_t MaterialRgb(const RendererStyle::RGBAColor& color) {
  const auto channel = [](double value) {
    return static_cast<uint32_t>(std::clamp(std::lround(value), 0L, 255L));
  };
  return (channel(color.r()) << 16) | (channel(color.g()) << 8) |
         channel(color.b());
}

void ApplyMaterialTheme(MaterialSeed seed, bool dark, RendererStyle* style) {
  if (style == nullptr) {
    return;
  }
  const MaterialScheme& c = GetMaterialScheme(seed, dark);
  const MaterialSurfaces& surface = GetMaterialSurfaces(dark);
  const MaterialMetrics& m = GetMaterialMetrics();
  const MaterialTypeScale& t = GetMaterialTypeScale();

  // Window.
  style->set_window_border(1);
  style->set_scrollbar_width(4);
  style->set_row_rect_padding(m.row_inset);
  SetRgb(style->mutable_border_color(), c.outline_variant);

  // Candidate table.
  SetText(style->mutable_shortcut_style(), t.number, kMaterialMediumWeight,
          c.on_surface_variant, surface.container, m.row_text_padding, 0);
  SetText(style->mutable_gap1_style(), t.candidate, kMaterialRegularWeight,
          c.on_surface, surface.container, 0, 0);
  SetText(style->mutable_candidate_style(), t.candidate, kMaterialRegularWeight,
          c.on_surface, surface.container, 0, 0);
  SetText(style->mutable_description_style(), t.description,
          kMaterialRegularWeight, c.on_surface_variant, surface.container, 0,
          m.row_text_padding);

  // Footer: the divider is footer_border_colors(0).
  SetText(style->mutable_footer_style(), t.footer, kMaterialRegularWeight,
          c.on_surface_variant, surface.container,
          m.row_inset + m.row_text_padding, m.row_inset + m.row_text_padding);
  SetText(style->mutable_footer_sub_label_style(), t.key_hint,
          kMaterialRegularWeight, c.on_surface_variant, surface.container, 4,
          4);
  style->clear_footer_border_colors();
  SetRgb(style->add_footer_border_colors(), c.outline_variant);
  SetRgb(style->mutable_footer_top_color(), surface.container);
  SetRgb(style->mutable_footer_bottom_color(), surface.container);

  // Focused row. There is no focus border in Material 3; the border colour
  // only matches the fill so older drawing code shows no outline.
  SetRgb(style->mutable_focused_background_color(), c.secondary_container);
  SetRgb(style->mutable_focused_border_color(), c.secondary_container);

  SetRgb(style->mutable_scrollbar_background_color(), surface.container);
  SetRgb(style->mutable_scrollbar_indicator_color(), c.outline, 0.6);

  // Usage panel.
  RendererStyle::InfolistStyle* info = style->mutable_infolist_style();
  info->set_window_border(1);
  info->set_window_width(m.usage_width);
  info->set_row_rect_padding(0);
  info->set_caption_height(0);
  info->clear_caption_string();
  info->set_caption_padding(0);
  SetText(info->mutable_caption_style(), t.description, kMaterialRegularWeight,
          c.on_surface_variant, surface.container_low, 0, 0);
  SetText(info->mutable_title_style(), t.usage_word, kMaterialMediumWeight,
          c.on_surface, surface.container_low, 0, 0);
  SetText(info->mutable_description_style(), t.usage_meaning,
          kMaterialRegularWeight, c.on_surface_variant, surface.container_low,
          0, 0);
  SetRgb(info->mutable_border_color(), c.outline_variant);
  SetRgb(info->mutable_caption_background_color(), surface.container_low);
  SetRgb(info->mutable_focused_background_color(), c.secondary_container);
  SetRgb(info->mutable_focused_border_color(), c.secondary_container);

  // Extras read by the macOS views.
  SetRgb(style->mutable_focused_text_color(), c.on_secondary_container);
  SetRgb(style->mutable_primary_color(), c.primary);
  SetRgb(style->mutable_ai_label_background_color(), c.tertiary_container);
  SetRgb(style->mutable_ai_label_text_color(), c.on_tertiary_container);
  SetRgb(style->mutable_preedit_tint_color(), c.preedit_tint);
  SetRgb(style->mutable_divider_color(), c.outline_variant);
  SetRgb(style->mutable_surface_low_color(), surface.container_low);
  style->set_size_percent(100);
}

void ApplyMaterialExtrasFromCustomPalette(RendererStyle* style) {
  if (style == nullptr) {
    return;
  }
  const RendererStyle::RGBAColor background =
      style->candidate_style().background_color();
  // Focused text: the text colour of the palette. The AI label and the usage
  // marker reuse the shortcut colours and the selected border.
  *style->mutable_focused_text_color() =
      style->candidate_style().foreground_color();
  *style->mutable_primary_color() = style->focused_border_color();
  *style->mutable_ai_label_background_color() =
      style->shortcut_style().background_color();
  *style->mutable_ai_label_text_color() =
      style->shortcut_style().foreground_color();
  *style->mutable_preedit_tint_color() = style->focused_background_color();
  if (style->footer_border_colors_size() > 0) {
    *style->mutable_divider_color() = style->footer_border_colors(0);
  } else {
    *style->mutable_divider_color() = style->border_color();
  }
  *style->mutable_surface_low_color() = background;
}

}  // namespace renderer
}  // namespace mozc

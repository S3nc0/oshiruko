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


#include "renderer/renderer_style_config.h"

#include <cstdint>

#include "config/config_handler.h"
#include "protocol/config.pb.h"
#include "protocol/renderer_style.pb.h"
#include "renderer/renderer_color_theme.h"
#include "renderer/renderer_style_handler.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc {
namespace renderer {
namespace {

using Type = RendererStyleHandler::RendererStyleType;

uint32_t Rgb(const RendererStyle::RGBAColor& color) {
  return MaterialRgb(color);
}

class RendererStyleConfigTest : public testing::TestWithTempUserProfile {
 protected:
  void Apply(const config::Config& config,
             SystemColorTheme system = SystemColorTheme::kLight) {
    ASSERT_TRUE(config::ConfigHandler::SetConfig(config));
    UpdateRendererStyleFromConfig(system);
  }

  static RendererStyle CandidateStyle() {
    RendererStyle style;
    EXPECT_TRUE(
        RendererStyleHandler::GetRendererStyleForWindowType(Type::kCandidate,
                                                            &style));
    return style;
  }

  static uint32_t CandidateRadius() {
    return RendererStyleHandler::GetCandidateWindowCornerRadius(Type::kCandidate);
  }
};

TEST_F(RendererStyleConfigTest, DefaultsAreTheGreenLightScheme) {
  Apply(config::Config());
  const RendererStyle style = CandidateStyle();
  EXPECT_EQ(0xeeeee8u, Rgb(style.candidate_style().background_color()));
  EXPECT_EQ(0xd5e8cfu, Rgb(style.focused_background_color()));
  EXPECT_EQ(16u, CandidateRadius());
  EXPECT_EQ(100u, RendererStyleHandler::GetCandidateWindowEffectStyle(
                      Type::kCandidate)
                      .opacity_percent);
  EXPECT_TRUE(style.show_ai_label());
  EXPECT_TRUE(style.show_usage_panel());
}

TEST_F(RendererStyleConfigTest, AutoFollowsTheSystemAppearanceWithoutRestart) {
  Apply(config::Config(), SystemColorTheme::kLight);
  EXPECT_EQ(0xd5e8cfu, Rgb(CandidateStyle().focused_background_color()));

  // The next renderer update sees the new appearance.
  Apply(config::Config(), SystemColorTheme::kDark);
  const RendererStyle dark = CandidateStyle();
  EXPECT_EQ(0x3b4b38u, Rgb(dark.focused_background_color()));
  EXPECT_EQ(0x1e201du, Rgb(dark.candidate_style().background_color()));
}

TEST_F(RendererStyleConfigTest, ExplicitLightAndDarkIgnoreTheSystem) {
  config::Config config;
  config.set_candidate_window_color_theme(
      config::Config::RENDERER_WINDOW_COLOR_DARK);
  Apply(config, SystemColorTheme::kLight);
  EXPECT_EQ(0x3b4b38u, Rgb(CandidateStyle().focused_background_color()));

  config.set_candidate_window_color_theme(
      config::Config::RENDERER_WINDOW_COLOR_LIGHT);
  Apply(config, SystemColorTheme::kDark);
  EXPECT_EQ(0xd5e8cfu, Rgb(CandidateStyle().focused_background_color()));
}

TEST_F(RendererStyleConfigTest, SeedSelectsTheSchemeInBothAppearances) {
  config::Config config;
  config.set_oshiruko_theme_seed(config::Config::OSHIRUKO_SEED_ORANGE);
  Apply(config, SystemColorTheme::kLight);
  EXPECT_EQ(0x8f4e00u, Rgb(CandidateStyle().primary_color()));
  Apply(config, SystemColorTheme::kDark);
  EXPECT_EQ(0xffb77bu, Rgb(CandidateStyle().primary_color()));

  config.set_oshiruko_theme_seed(config::Config::OSHIRUKO_SEED_TEAL);
  Apply(config, SystemColorTheme::kLight);
  EXPECT_EQ(0x006a60u, Rgb(CandidateStyle().primary_color()));
}

TEST_F(RendererStyleConfigTest, CornerRadiusIsClampedTo4Through28) {
  config::Config config;
  config.set_candidate_window_custom_corner_radius(0);
  config.set_suggest_window_custom_corner_radius(100);
  Apply(config);
  EXPECT_EQ(4u, CandidateRadius());
  EXPECT_EQ(28u, RendererStyleHandler::GetCandidateWindowCornerRadius(
                     Type::kSuggestion));

  config.set_candidate_window_custom_corner_radius(4);
  Apply(config);
  EXPECT_EQ(4u, CandidateRadius());
  config.set_candidate_window_custom_corner_radius(28);
  Apply(config);
  EXPECT_EQ(28u, CandidateRadius());
  config.set_candidate_window_custom_corner_radius(12);
  Apply(config);
  EXPECT_EQ(12u, CandidateRadius());
}

TEST_F(RendererStyleConfigTest, RubyWindowKeepsItsOwnLimits) {
  config::Config config;
  config.set_ruby_window_custom_corner_radius(0);
  config.set_ruby_window_opacity_percent(30);
  Apply(config);
  EXPECT_EQ(0u, RendererStyleHandler::GetRubyWindowStyle().corner_radius);
  EXPECT_EQ(30u, RendererStyleHandler::GetRubyWindowStyle().opacity_percent);

  config.set_ruby_window_custom_corner_radius(60);
  Apply(config);
  EXPECT_EQ(24u, RendererStyleHandler::GetRubyWindowStyle().corner_radius);
}

TEST_F(RendererStyleConfigTest, OpacityIsClampedTo70Through100) {
  config::Config config;
  config.set_candidate_window_opacity_percent(20);
  config.set_suggest_window_opacity_percent(150);
  Apply(config);
  EXPECT_EQ(70u, RendererStyleHandler::GetCandidateWindowEffectStyle(
                     Type::kCandidate)
                     .opacity_percent);
  EXPECT_EQ(100u, RendererStyleHandler::GetCandidateWindowEffectStyle(
                      Type::kSuggestion)
                      .opacity_percent);

  config.set_candidate_window_opacity_percent(85);
  Apply(config);
  EXPECT_EQ(85u, RendererStyleHandler::GetCandidateWindowEffectStyle(
                     Type::kCandidate)
                     .opacity_percent);
}

TEST_F(RendererStyleConfigTest, SwitchesReachTheStyle) {
  config::Config config;
  config.set_oshiruko_show_ai_label(false);
  config.set_oshiruko_show_usage_panel(false);
  Apply(config);
  EXPECT_FALSE(CandidateStyle().show_ai_label());
  EXPECT_FALSE(CandidateStyle().show_usage_panel());

  config.set_oshiruko_show_ai_label(true);
  Apply(config);
  EXPECT_TRUE(CandidateStyle().show_ai_label());
}

TEST_F(RendererStyleConfigTest, CustomThemeKeepsThePaletteAndDerivesExtras) {
  config::Config config;
  config.set_candidate_window_color_theme(
      config::Config::RENDERER_WINDOW_COLOR_CUSTOM);
  auto* palette = config.mutable_candidate_window_custom_color_palette();
  palette->set_background_color(0x102030);
  palette->set_text_color(0xf0e0d0);
  palette->set_selected_background_color(0x405060);
  palette->set_selected_border_color(0x708090);
  Apply(config);
  const RendererStyle style = CandidateStyle();
  EXPECT_EQ(0x102030u, Rgb(style.candidate_style().background_color()));
  EXPECT_EQ(0x405060u, Rgb(style.focused_background_color()));
  EXPECT_EQ(0xf0e0d0u, Rgb(style.focused_text_color()));
  EXPECT_EQ(0x708090u, Rgb(style.primary_color()));
}

TEST_F(RendererStyleConfigTest, SizePercentIsRecordedForPixelMetrics) {
  config::Config config;
  config.set_candidate_window_size_percent(150);
  Apply(config);
  const RendererStyle style = CandidateStyle();
  EXPECT_EQ(150u, style.size_percent());
  EXPECT_DOUBLE_EQ(30, style.candidate_style().font_size());
}


// The settings page previews the window with BuildCandidateWindowLook(). It
// must give what the renderer then draws, for every appearance.
TEST_F(RendererStyleConfigTest, SettingsPreviewMatchesTheRenderedStyle) {
  struct Case {
    config::Config::RendererWindowColorTheme theme;
    config::Config::OshirukoThemeSeed seed;
    SystemColorTheme system;
  };
  const Case cases[] = {
      {config::Config::RENDERER_WINDOW_COLOR_AUTO,
       config::Config::OSHIRUKO_SEED_GREEN, SystemColorTheme::kLight},
      {config::Config::RENDERER_WINDOW_COLOR_AUTO,
       config::Config::OSHIRUKO_SEED_PURPLE, SystemColorTheme::kDark},
      {config::Config::RENDERER_WINDOW_COLOR_DARK,
       config::Config::OSHIRUKO_SEED_ORANGE, SystemColorTheme::kLight},
      {config::Config::RENDERER_WINDOW_COLOR_LIGHT,
       config::Config::OSHIRUKO_SEED_TEAL, SystemColorTheme::kDark},
      {config::Config::RENDERER_WINDOW_COLOR_CUSTOM,
       config::Config::OSHIRUKO_SEED_BLUE, SystemColorTheme::kLight},
  };
  for (const Case& c : cases) {
    config::Config config;
    config.set_candidate_window_color_theme(c.theme);
    config.set_oshiruko_theme_seed(c.seed);
    config.set_candidate_window_custom_corner_radius(24);
    config.set_candidate_window_opacity_percent(80);
    config.set_oshiruko_show_ai_label(false);
    config.mutable_candidate_window_custom_color_palette()
        ->set_background_color(0x204060);
    Apply(config, c.system);
    const RendererStyle drawn = CandidateStyle();
    const CandidateWindowLook look =
        BuildCandidateWindowLook(config, c.system, /*suggestion=*/false);
    EXPECT_EQ(drawn.SerializeAsString(), look.style.SerializeAsString());
    EXPECT_EQ(CandidateRadius(), look.corner_radius);
    EXPECT_EQ(RendererStyleHandler::GetCandidateWindowEffectStyle(
                  Type::kCandidate)
                  .opacity_percent,
              look.opacity_percent);
    EXPECT_FALSE(look.style.show_ai_label());
  }
}

TEST_F(RendererStyleConfigTest, SettingsPreviewOfTheSuggestionWindow) {
  config::Config config;
  config.set_candidate_window_color_theme(
      config::Config::RENDERER_WINDOW_COLOR_DARK);
  config.set_suggest_window_color_theme(
      config::Config::RENDERER_WINDOW_COLOR_FOLLOW_CANDIDATE);
  config.set_suggest_window_custom_corner_radius(100);
  config.set_suggest_window_opacity_percent(10);
  const CandidateWindowLook look =
      BuildCandidateWindowLook(config, SystemColorTheme::kLight, true);
  EXPECT_TRUE(look.dark);
  EXPECT_EQ(28u, look.corner_radius);
  EXPECT_EQ(70u, look.opacity_percent);
  Apply(config);
  RendererStyle suggestion;
  EXPECT_TRUE(RendererStyleHandler::GetRendererStyleForWindowType(
      Type::kSuggestion, &suggestion));
  EXPECT_EQ(suggestion.SerializeAsString(), look.style.SerializeAsString());
}

TEST_F(RendererStyleConfigTest, SettingsPreviewDoesNotNeedTheStoredConfig) {
  // It reads only its argument, not the profile.
  config::Config stored;
  stored.set_oshiruko_theme_seed(config::Config::OSHIRUKO_SEED_TEAL);
  ASSERT_TRUE(config::ConfigHandler::SetConfig(stored));
  config::Config pending;
  pending.set_oshiruko_theme_seed(config::Config::OSHIRUKO_SEED_ORANGE);
  const CandidateWindowLook look =
      BuildCandidateWindowLook(pending, SystemColorTheme::kLight, false);
  EXPECT_EQ(0x8f4e00u, Rgb(look.style.primary_color()));
}

}  // namespace
}  // namespace renderer
}  // namespace mozc

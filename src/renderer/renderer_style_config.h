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

#ifndef MOZC_RENDERER_RENDERER_STYLE_CONFIG_H_
#define MOZC_RENDERER_RENDERER_STYLE_CONFIG_H_

#include <cstdint>

#include "protocol/config.pb.h"
#include "protocol/renderer_style.pb.h"
#include "renderer/renderer_color_theme.h"

namespace mozc {
namespace renderer {

// Limits of the candidate and suggestion windows (the Oshiruko spec). The
// renderer clamps to them, and the settings page uses the same numbers for its
// controls. The ruby window keeps its own, wider limits.
inline constexpr uint32_t kMinCandidateCornerRadius = 4;
inline constexpr uint32_t kMaxCandidateCornerRadius = 28;
inline constexpr uint32_t kDefaultCandidateCornerRadius = 16;
inline constexpr uint32_t kMinCandidateOpacityPercent = 70;
inline constexpr uint32_t kMaxCandidateOpacityPercent = 100;

// The size step of the Size setting (小 / 中 / 大) in percent of the size
// before the setting existed: 64, 80 and 100.
uint32_t OshirukoWindowSizeStepPercent(
    config::Config::OshirukoWindowSize size);

// The scale of the candidate window, the suggestion window and the usage
// panel: candidate_window_size_percent (clamped) times the size step, in
// percent. An untouched profile gets 80 (中).
uint32_t CandidateWindowScalePercent(const config::Config& config);

// How the candidate window is drawn for |config|: the style the renderer
// would use, the corner radius and the opacity, all clamped to the same limits
// as the renderer. The suggestion window (suggestions and predictions, shown
// while typing) is drawn with the same look; the older suggest_window_* fields
// are not read. The settings page draws its preview from this, so the preview
// cannot differ from the real window. |system| is what AUTO resolves to. Reads
// nothing but |config|. The style's size_percent is
// CandidateWindowScalePercent(), and the corner radius is the configured one
// scaled by the size step.
struct CandidateWindowLook {
  RendererStyle style;
  uint32_t corner_radius = 16;
  uint32_t opacity_percent = 100;
  bool dark = false;
};
CandidateWindowLook BuildCandidateWindowLook(const config::Config& config,
                                             SystemColorTheme system);

// Use the platform-supplied appearance when AUTO is selected. The Qt renderer
// obtains this from QStyleHints instead of the non-Qt platform API.
void UpdateRendererStyleFromConfig(SystemColorTheme system_color_theme);
void UpdateRendererStyleFromConfig();

}  // namespace renderer
}  // namespace mozc

#endif  // MOZC_RENDERER_RENDERER_STYLE_CONFIG_H_

#ifndef MOZC_RENDERER_MAC_CONVERSION_STATUS_WINDOW_H_
#define MOZC_RENDERER_MAC_CONVERSION_STATUS_WINDOW_H_

#include <cstdint>
#include <string>

#include "protocol/renderer_command.pb.h"
#include "renderer/conversion_status_indicator.h"
#include "renderer/mac/RendererBaseWindow.h"

namespace mozc::renderer::mac {
class ConversionStatusWindow : public RendererBaseWindow {
 public:
  ConversionStatusWindow() = default;
  ~ConversionStatusWindow() override = default;
  bool Update(const commands::RendererCommand& command, bool vertical);
  // The text of the indicator for |status| and |label| (UTF-8), in the macOS
  // language.
  static std::string LabelText(
      ConversionDisplayStatus status,
      config::Config::ConversionStatusIndicatorLabel label);

 private:
  void ResetView() override;
  ConversionDisplayStatus last_status_ = ConversionDisplayStatus::kHidden;
  config::Config::ConversionStatusIndicatorStyle last_style_;
  bool last_vertical_ = false;
  uint32_t last_background_ = 0;
  uint32_t last_foreground_ = 0;
};
}  // namespace mozc::renderer::mac
#endif

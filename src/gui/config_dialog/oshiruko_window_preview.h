// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause
#ifndef MOZC_GUI_CONFIG_DIALOG_OSHIRUKO_WINDOW_PREVIEW_H_
#define MOZC_GUI_CONFIG_DIALOG_OSHIRUKO_WINDOW_PREVIEW_H_

#include <QSize>
#include <QWidget>

#include "renderer/renderer_style_config.h"

namespace mozc {
namespace gui {

// The preview on the Appearance page: a candidate window with three rows, the
// focused row, an AI label, the footer and (when the setting is on) the usage
// panel, drawn at the sizes of renderer_material_theme.cc in the colours of a
// CandidateWindowLook. The look comes from the renderer's own style builder,
// so the preview uses the same colour tables as the real window, in light,
// dark and custom palettes, with the font family and weight of the style (an
// empty family keeps the dialog's font). The shadow settings are not drawn: the
// preview has a fixed soft shadow. The widget reads no settings and writes none.
class OshirukoWindowPreview : public QWidget {
 public:
  explicit OshirukoWindowPreview(QWidget* parent = nullptr);

  void SetLook(const renderer::CandidateWindowLook& look);
  const renderer::CandidateWindowLook& look() const { return look_; }

  QSize minimumSizeHint() const override;
  QSize sizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  renderer::CandidateWindowLook look_;
};

}  // namespace gui
}  // namespace mozc

#endif  // MOZC_GUI_CONFIG_DIALOG_OSHIRUKO_WINDOW_PREVIEW_H_

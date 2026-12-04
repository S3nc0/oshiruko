// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

#include "gui/config_dialog/oshiruko_window_preview.h"

#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QRectF>
#include <QString>
#include <algorithm>
#include <cmath>
#include <string>

#include "gui/base/ui_text.h"
#include "protocol/renderer_style.pb.h"
#include "renderer/renderer_material_theme.h"

namespace mozc {
namespace gui {
namespace {

using renderer::GetMaterialMetrics;
using renderer::GetMaterialTypeScale;
using renderer::kMaterialMediumWeight;
using renderer::RendererStyle;
using renderer::ScaleMaterialMetric;

// Space around the window for its shadow.
constexpr double kShadowMargin = 14;
constexpr int kSampleRows = 3;

QColor ToColor(const RendererStyle::RGBAColor& color) {
  const auto channel = [](double value) {
    return static_cast<int>(std::clamp(std::lround(value), 0L, 255L));
  };
  QColor result(channel(color.r()), channel(color.g()), channel(color.b()));
  result.setAlphaF(std::clamp(color.a(), 0.0, 1.0));
  return result;
}

// |family| empty keeps the widget's font. Qt 6 weights are CSS weights.
QFont MakeFont(const QFont& base, double pixel_size, int weight,
               const std::string& family = std::string()) {
  QFont font = base;
  if (!family.empty()) {
    font.setFamily(QString::fromStdString(family));
  }
  font.setPixelSize(std::max(1, static_cast<int>(std::lround(pixel_size))));
  font.setWeight(static_cast<QFont::Weight>(std::clamp(weight, 1, 1000)));
  return font;
}

double TextWidth(const QFont& font, const QString& text) {
  return QFontMetricsF(font).horizontalAdvance(text);
}

// Draws |text| left-aligned and centred vertically in a box of |height| that
// starts at |top|. Returns the width of the text.
double DrawText(QPainter* painter, const QFont& font, const QColor& color,
                double left, double top, double height, const QString& text) {
  painter->setFont(font);
  painter->setPen(color);
  const double width = TextWidth(font, text);
  painter->drawText(QRectF(left, top, width + 2, height),
                    Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                    text);
  return width;
}

struct Layout {
  double scale = 1.0;
  double window_width = 0;
  double window_height = 0;
  double panel_width = 0;
  double panel_gap = 0;     // between the window and the usage panel
  double total_width = 0;   // with shadow margins
  double total_height = 0;
};

Layout ComputeLayout(const RendererStyle& style) {
  const auto& m = GetMaterialMetrics();
  const uint32_t sp = style.size_percent();
  Layout layout;
  layout.window_width = ScaleMaterialMetric(m.window_width, sp);
  layout.window_height = ScaleMaterialMetric(m.window_padding, sp) +
                         kSampleRows * ScaleMaterialMetric(m.row_height, sp) +
                         ScaleMaterialMetric(m.footer_gap, sp) + 1 +
                         ScaleMaterialMetric(m.footer_height, sp);
  layout.panel_width =
      style.show_usage_panel() ? ScaleMaterialMetric(m.usage_width, sp) : 0;
  layout.panel_gap = ScaleMaterialMetric(m.window_gap, sp);
  layout.total_width =
      layout.window_width +
      (layout.panel_width > 0 ? layout.panel_gap + layout.panel_width : 0) +
      2 * kShadowMargin;
  layout.total_height = layout.window_height + 2 * kShadowMargin;
  return layout;
}

// A soft shadow for the elevation level 2 look of the real window.
void DrawShadow(QPainter* painter, const QRectF& rect, double radius) {
  constexpr int kLayers = 8;
  painter->setPen(Qt::NoPen);
  for (int i = kLayers; i >= 1; --i) {
    // The layers overlap near the window, so the sum is about 20 %.
    QColor shade(0, 0, 0);
    shade.setAlphaF(0.20 / kLayers);
    painter->setBrush(shade);
    painter->drawRoundedRect(rect.adjusted(-i, -i, i, i).translated(0, 2),
                             radius + i, radius + i);
  }
}

void DrawKeyHint(QPainter* painter, const QFont& base,
                 const RendererStyle& style, double* right,
                 double top, double height, const QString& key,
                 const QString& label) {
  const auto& m = GetMaterialMetrics();
  const uint32_t sp = style.size_percent();
  const double size = style.footer_style().font_size();
  const QFont font = MakeFont(base, size, 400);
  const QColor text = ToColor(style.footer_style().foreground_color());
  const double label_width = TextWidth(font, label);
  const double cap_padding = ScaleMaterialMetric(m.key_cap_padding, sp);
  const double cap_width = TextWidth(font, key) + 2 * cap_padding;
  const double cap_height = ScaleMaterialMetric(m.key_cap_height, sp);
  const double gap = 4;

  *right -= label_width;
  DrawText(painter, font, text, *right, top, height, label);
  *right -= gap + cap_width;
  const QRectF cap(*right, top + (height - cap_height) / 2, cap_width,
                   cap_height);
  painter->setBrush(Qt::NoBrush);
  painter->setPen(ToColor(style.divider_color()));
  painter->drawRoundedRect(cap.adjusted(0.5, 0.5, -0.5, -0.5),
                           ScaleMaterialMetric(m.key_cap_radius, sp),
                           ScaleMaterialMetric(m.key_cap_radius, sp));
  DrawText(painter, font, text, cap.left() + cap_padding, cap.top(),
           cap.height(), key);
}

void DrawCandidateWindow(QPainter* painter, const QFont& base,
                         const renderer::CandidateWindowLook& look,
                         const QRectF& window) {
  const RendererStyle& style = look.style;
  const auto& m = GetMaterialMetrics();
  const auto& type = GetMaterialTypeScale();
  const uint32_t sp = style.size_percent();
  const double radius = look.corner_radius;

  DrawShadow(painter, window, radius);

  // Body and outline.
  painter->setBrush(ToColor(style.candidate_style().background_color()));
  painter->setPen(QPen(ToColor(style.border_color()), 1));
  painter->drawRoundedRect(window.adjusted(0.5, 0.5, -0.5, -0.5), radius,
                           radius);

  struct Sample {
    QString text;
    bool focused;
    bool ai;
  };
  const Sample samples[kSampleRows] = {
      {QStringLiteral("今日は"), false, false},
      {QStringLiteral("京は"), true, true},
      {QStringLiteral("教派"), false, false},
  };

  const double inset = ScaleMaterialMetric(m.row_inset, sp);
  const double row_height = ScaleMaterialMetric(m.row_height, sp);
  double y = window.top() + ScaleMaterialMetric(m.window_padding, sp);
  const QFont number_font = MakeFont(base, renderer::ScaleMaterialFont(type.number, sp),
                                     kMaterialMediumWeight);
  // The font and weight of the style, as the real window uses them: the
  // focused row is at least medium, and the AI label follows the family.
  const std::string& family = style.candidate_style().font_name();
  const int weight = style.candidate_style().font_weight();
  const QFont candidate_font =
      MakeFont(base, style.candidate_style().font_size(), weight, family);
  const QFont focused_font =
      MakeFont(base, style.candidate_style().font_size(),
               std::max(weight, kMaterialMediumWeight), family);
  const QFont ai_font = MakeFont(base, renderer::ScaleMaterialFont(type.ai_label, sp),
                                 kMaterialMediumWeight, family);
  for (int i = 0; i < kSampleRows; ++i) {
    const Sample& sample = samples[i];
    const QRectF row(window.left() + inset, y, window.width() - 2 * inset,
                     row_height);
    if (sample.focused) {
      painter->setPen(Qt::NoPen);
      painter->setBrush(ToColor(style.focused_background_color()));
      // The row radius of the window (MaterialRowRadius).
      const double row_radius = renderer::MaterialRowRadius(radius, sp);
      painter->drawRoundedRect(row, row_radius, row_radius);
    }
    const QColor number_color =
        sample.focused && style.has_focused_text_color()
            ? ToColor(style.focused_text_color())
            : ToColor(style.shortcut_style().foreground_color());
    const QColor text_color =
        sample.focused && style.has_focused_text_color()
            ? ToColor(style.focused_text_color())
            : ToColor(style.candidate_style().foreground_color());
    const double text_left =
        row.left() + ScaleMaterialMetric(m.row_text_padding, sp);
    DrawText(painter, number_font, number_color, text_left, row.top(),
             row.height(), QString::number(i + 1));
    const double candidate_left =
        text_left + ScaleMaterialMetric(m.number_min_width, sp) +
        ScaleMaterialMetric(m.number_gap, sp);
    DrawText(painter, sample.focused ? focused_font : candidate_font,
             text_color, candidate_left, row.top(), row.height(), sample.text);

    if (sample.ai && style.show_ai_label()) {
      const QString label = QStringLiteral("AI");
      const double pill_height = ScaleMaterialMetric(m.ai_pill_height, sp);
      const double pill_width =
          TextWidth(ai_font, label) +
          2 * ScaleMaterialMetric(m.ai_pill_horizontal_padding, sp);
      const QRectF pill(row.right() -
                            ScaleMaterialMetric(m.row_text_padding, sp) / 2.0 -
                            pill_width,
                        row.top() + (row.height() - pill_height) / 2,
                        pill_width, pill_height);
      painter->setPen(Qt::NoPen);
      painter->setBrush(ToColor(style.ai_label_background_color()));
      painter->drawRoundedRect(pill, pill_height / 2, pill_height / 2);
      DrawText(painter, ai_font, ToColor(style.ai_label_text_color()),
               pill.left() +
                   ScaleMaterialMetric(m.ai_pill_horizontal_padding, sp),
               pill.top(), pill.height(), label);
    }
    y += row_height;
  }

  // Divider and footer: the page on the left, the key hints on the right.
  y += ScaleMaterialMetric(m.footer_gap, sp);
  painter->setPen(ToColor(style.divider_color()));
  painter->drawLine(QPointF(window.left() + inset, y + 0.5),
                    QPointF(window.right() - inset, y + 0.5));
  const double footer_top = y + 1;
  const double footer_height = ScaleMaterialMetric(m.footer_height, sp);
  const QFont footer_font = MakeFont(base, style.footer_style().font_size(),
                                     400);
  DrawText(painter, footer_font,
           ToColor(style.footer_style().foreground_color()),
           window.left() + inset + ScaleMaterialMetric(m.row_text_padding, sp) / 2.0,
           footer_top, footer_height, QStringLiteral("1 / 2"));
  double right = window.right() - inset -
                 ScaleMaterialMetric(m.row_text_padding, sp) / 2.0;
  DrawKeyHint(painter, base, style, &right, footer_top, footer_height,
              QStringLiteral("Enter"), UiText("Commit", "確定"));
  right -= 12;
  DrawKeyHint(painter, base, style, &right, footer_top, footer_height,
              QStringLiteral("Space"), UiText("Next", "次へ"));
}

void DrawUsagePanel(QPainter* painter, const QFont& base,
                    const renderer::CandidateWindowLook& look,
                    const QRectF& panel) {
  const RendererStyle& style = look.style;
  const auto& m = GetMaterialMetrics();
  const auto& type = GetMaterialTypeScale();
  const uint32_t sp = style.size_percent();
  const double radius = look.corner_radius;

  DrawShadow(painter, panel, radius);
  painter->setBrush(ToColor(style.surface_low_color()));
  painter->setPen(QPen(ToColor(style.border_color()), 1));
  painter->drawRoundedRect(panel.adjusted(0.5, 0.5, -0.5, -0.5), radius,
                           radius);

  const QColor text = ToColor(style.candidate_style().foreground_color());
  const QColor variant = ToColor(style.shortcut_style().foreground_color());
  const double left =
      panel.left() + ScaleMaterialMetric(m.usage_padding_horizontal, sp);
  const double width = panel.width() -
                       2 * ScaleMaterialMetric(m.usage_padding_horizontal, sp);
  double y = panel.top() + ScaleMaterialMetric(m.usage_padding_vertical, sp);

  const QFont word_font = MakeFont(base, renderer::ScaleMaterialFont(type.usage_word, sp),
                                   kMaterialMediumWeight);
  const double word_height = QFontMetricsF(word_font).height();
  DrawText(painter, word_font, text, left, y, word_height,
           QStringLiteral("京は"));
  y += word_height + ScaleMaterialMetric(m.usage_row_gap, sp) / 2.0;

  const QFont meaning_font = MakeFont(base, renderer::ScaleMaterialFont(type.usage_meaning, sp), 400);
  const QFont example_font = MakeFont(base, renderer::ScaleMaterialFont(type.usage_example, sp), 400);
  const QString lines[] = {QStringLiteral("「今日は」の誤変換の例"),
                           QStringLiteral("例: 京は晴れです。")};
  const QFont* fonts[] = {&meaning_font, &example_font};
  const QColor colors[] = {text, variant};
  for (int i = 0; i < 2; ++i) {
    const double line_height = QFontMetricsF(*fonts[i]).height() + 2;
    DrawText(painter, *fonts[i], colors[i], left, y, line_height, lines[i]);
    y += line_height;
  }

  if (style.show_ai_label()) {
    y += ScaleMaterialMetric(m.usage_row_gap, sp) / 2.0;
    const QFont note_font = MakeFont(base, renderer::ScaleMaterialFont(type.usage_note, sp), 400);
    const double note_padding = ScaleMaterialMetric(m.usage_note_padding, sp);
    const double note_height = QFontMetricsF(note_font).height() +
                               2 * note_padding;
    const QRectF note(left, y, width, note_height);
    painter->setPen(Qt::NoPen);
    painter->setBrush(ToColor(style.ai_label_background_color()));
    painter->drawRoundedRect(note,
                             std::min<double>(ScaleMaterialMetric(
                                                  m.usage_note_radius, sp),
                                              note_height / 2),
                             std::min<double>(ScaleMaterialMetric(
                                                  m.usage_note_radius, sp),
                                              note_height / 2));
    DrawText(painter, note_font, ToColor(style.ai_label_text_color()),
             note.left() + note_padding, note.top(), note.height(),
             UiText("Chosen by AI from the context",
                    "AI が文脈から選んだ候補です"));
  }
}

}  // namespace

OshirukoWindowPreview::OshirukoWindowPreview(QWidget* parent)
    : QWidget(parent) {
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  setMinimumHeight(minimumSizeHint().height());
}

void OshirukoWindowPreview::SetLook(const renderer::CandidateWindowLook& look) {
  look_ = look;
  update();
}

QSize OshirukoWindowPreview::minimumSizeHint() const {
  return QSize(280, 214);
}

QSize OshirukoWindowPreview::sizeHint() const { return QSize(560, 214); }

void OshirukoWindowPreview::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::TextAntialiasing);

  // The desktop behind the window: the page colour with a few lines of text,
  // so the opacity setting can be seen.
  const QRectF area = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
  painter.setPen(Qt::NoPen);
  painter.setBrush(palette().color(QPalette::Base));
  painter.drawRoundedRect(area, 8, 8);
  QColor line = palette().color(QPalette::Text);
  line.setAlpha(46);
  painter.setBrush(line);
  for (double y = area.top() + 16; y < area.bottom() - 8; y += 14) {
    const double width = (static_cast<int>(y) % 3 == 0) ? 0.82 : 0.64;
    painter.drawRoundedRect(
        QRectF(area.left() + 14, y, (area.width() - 28) * width, 5), 2.5, 2.5);
  }
  QColor outline = palette().color(QPalette::Mid);
  outline.setAlpha(95);
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(outline, 1));
  painter.drawRoundedRect(area, 8, 8);

  const renderer::RendererStyle& style = look_.style;
  if (!style.has_candidate_style()) {
    return;  // no look set yet
  }
  const Layout layout = ComputeLayout(style);
  const double scale =
      std::min({1.0, width() / layout.total_width,
                height() / layout.total_height});
  painter.translate((width() - layout.total_width * scale) / 2,
                    (height() - layout.total_height * scale) / 2);
  painter.scale(scale, scale);
  painter.translate(kShadowMargin, kShadowMargin);

  // The whole window is translucent, as the real window is.
  painter.setOpacity(look_.opacity_percent / 100.0);
  const QRectF window(0, 0, layout.window_width, layout.window_height);
  DrawCandidateWindow(&painter, font(), look_, window);
  if (layout.panel_width > 0) {
    DrawUsagePanel(&painter, font(), look_,
                   QRectF(layout.window_width + layout.panel_gap, 0,
                          layout.panel_width, layout.window_height));
  }
}

}  // namespace gui
}  // namespace mozc

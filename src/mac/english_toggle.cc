// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

#include "mac/english_toggle.h"

#include <algorithm>
#include <string>
#include <vector>

namespace mozc {
namespace mac {

int PickScreenForCursor(const ScreenRect& cursor,
                        const std::vector<ScreenRect>& screens,
                        double fallback_x, double fallback_y) {
  const double width = std::max(cursor.width, 1.0);
  const double height = std::max(cursor.height, 1.0);
  int best = -1;
  double best_area = 0;
  for (int i = 0; i < static_cast<int>(screens.size()); ++i) {
    const ScreenRect& screen = screens[i];
    const double w = std::min(cursor.x + width, screen.x + screen.width) -
                     std::max(cursor.x, screen.x);
    const double h = std::min(cursor.y + height, screen.y + screen.height) -
                     std::max(cursor.y, screen.y);
    if (w > 0 && h > 0 && w * h > best_area) {
      best = i;
      best_area = w * h;
    }
  }
  if (best >= 0) {
    return best;
  }
  for (int i = 0; i < static_cast<int>(screens.size()); ++i) {
    const ScreenRect& screen = screens[i];
    if (fallback_x >= screen.x && fallback_x < screen.x + screen.width &&
        fallback_y >= screen.y && fallback_y < screen.y + screen.height) {
      return i;
    }
  }
  return -1;
}

std::string EnglishToggleMessage(bool suggestions_on, bool japanese) {
  if (japanese) {
    return suggestions_on ? "英語の候補: オン" : "英語の候補: オフ";
  }
  return suggestions_on ? "Suggestions on" : "Suggestions off";
}

std::string LiveConversionToggleMessage(bool live_conversion_on, bool japanese) {
  if (japanese) {
    return live_conversion_on ? "ライブ変換: オン" : "ライブ変換: オフ";
  }
  return live_conversion_on ? "Live conversion: On" : "Live conversion: Off";
}

std::string LiveConversionBlockedMessage(bool japanese) {
  if (japanese) {
    return "ライブ変換: オフ（句読点変換がオン）";
  }
  return "Live conversion: Off (convert at punctuations is on)";
}

bool IsJapaneseUiLanguage(const std::string& language) {
  return language == "ja" || language.rfind("ja-", 0) == 0 ||
         language.rfind("ja_", 0) == 0;
}

}  // namespace mac
}  // namespace mozc

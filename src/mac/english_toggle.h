// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

#ifndef MOZC_MAC_ENGLISH_TOGGLE_H_
#define MOZC_MAC_ENGLISH_TOGGLE_H_

#include <string>
#include <vector>

namespace mozc {
namespace mac {

// Pressing 英数 twice within this time turns English suggestions on or off,
// and pressing かな twice turns live conversion on or off.
// A relaxed double press of one key is about 150-300 ms apart. 0.4 s is a
// little shorter than the 0.5 s Mozc uses for its other double taps, so that
// two separate presses ("A", then once more to be sure) are less likely to
// change a setting that is kept after a restart.
inline constexpr double kEnglishToggleDoublePressSeconds = 0.4;

// How long the "Suggestions on/off" or "Live conversion: On/Off" message stays
// near the cursor.
inline constexpr double kEnglishToggleMessageSeconds = 1.0;

// Tracks the first of two 英数 (or two かな) presses. The controller arms it
// after a plain press (no modifiers, not a key repeat) that left "A" (for かな:
// Japanese mode) selected, and cancels it on every other key, modifier change,
// key repeat or password input.
class EnglishToggleDoublePress {
 public:
  // True if a press at |timestamp| (seconds, as NSEvent's timestamp) is the
  // second press of a double press.
  bool IsSecondPress(double timestamp) const {
    return armed_ && timestamp >= armed_at_ &&
           timestamp - armed_at_ <= kEnglishToggleDoublePressSeconds;
  }
  void Arm(double timestamp) {
    armed_ = true;
    armed_at_ = timestamp;
  }
  void Cancel() { armed_ = false; }
  bool armed() const { return armed_; }

 private:
  bool armed_ = false;
  double armed_at_ = 0;
};

// The time of a press for the double press: the event's timestamp, or |now|
// (the same clock: seconds since startup) for an event without one, so two
// such presses far apart are not taken for a double press.
inline double EnglishTogglePressTime(double event_timestamp, double now) {
  return event_timestamp > 0 ? event_timestamp : now;
}

// A rectangle in screen coordinates (origin at the bottom left).
struct ScreenRect {
  double x = 0;
  double y = 0;
  double width = 0;
  double height = 0;
};

// The screen to show the message on: the one holding most of the cursor
// rectangle (a caret without width or height counts as 1 x 1), else the one
// holding |fallback_x|, |fallback_y| (the mouse). -1 if none: use the main
// screen.
int PickScreenForCursor(const ScreenRect& cursor,
                        const std::vector<ScreenRect>& screens,
                        double fallback_x, double fallback_y);

// The message shown after the toggle, in the UI language.
std::string EnglishToggleMessage(bool suggestions_on, bool japanese);

// The message after かな twice turned live conversion on or off.
std::string LiveConversionToggleMessage(bool live_conversion_on, bool japanese);

// The message after かな twice while conversion at punctuation
// (use_auto_conversion) is on: it keeps live conversion off, so nothing is
// changed.
std::string LiveConversionBlockedMessage(bool japanese);

// True if the first preferred UI language is Japanese ("ja", "ja-JP").
bool IsJapaneseUiLanguage(const std::string& language);

}  // namespace mac
}  // namespace mozc

#endif  // MOZC_MAC_ENGLISH_TOGGLE_H_

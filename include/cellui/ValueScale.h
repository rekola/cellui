#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cellui {

// How a control's value lies between its ends, what a step of it is, and how it reads: "1.8 s", "2.4 kHz", "-6 dB". Plain
// numbers in and out; what the value means is the owner's. A value outside the ends is shown at the end it is past and kept
// as it is until it is turned.
struct ValueScale {
  // SQUARE gives more room near the low end, where a range starts at 0 and LOG cannot.
  enum class Taper { LINEAR, LOG, SQUARE };

  float min = 0.0f, max = 1.0f;
  Taper taper = Taper::LINEAR;
  // Only multiples of this from `min`; 0 for any value.
  float step = 0.0f;
  // Places a step stops at, ascending ("1/8", "3/16", "1/4"); a drag or typing can still set what lies between them.
  std::vector<float> stops;
  // What the value is read from: a control draws from here to the value. Below or at `min` it is the low end.
  std::optional<float> origin;
  // The value as text. Unset: a plain number.
  std::function<std::string(float)> format;
  // Typed text as a value, none where it is not one. Unset: a number (a comma is a decimal point), with a "k" for thousands,
  // whatever unit follows it.
  std::function<std::optional<float>(const std::string &)> parse;

  static ValueScale number(float min, float max, int decimals = 2, std::string unit = {}, Taper taper = Taper::LINEAR);
  static ValueScale whole(int min, int max);
  static ValueScale percent(float min = 0.0f, float max = 1.0f);  // of 1
  static ValueScale seconds(float min, float max, Taper taper = Taper::LOG);
  static ValueScale hertz(float min, float max);
  static ValueScale decibels(float min, float max);  // a value in dB, drawn from 0 dB where that is inside
  // A level from silence to `max_db`, the value a gain factor (1 is 0 dB) and the text in dB.
  static ValueScale gain(float max_db = 0.0f, float min_db = -60.0f);

  // Where the value lies, 0 to 1, and the value at such a place.
  float fraction(float value) const;
  float value(float fraction) const;
  // Where the drawing starts from.
  float originFraction() const { return origin ? fraction(*origin) : 0.0f; }
  bool bipolar() const { return originFraction() > 0.0f && originFraction() < 1.0f; }
  // The nearest value the scale rests on, within its ends.
  float snap(float value) const;
  // One step up (direction 1) or down (-1); `fine` is a small one where the scale has no steps of its own.
  float stepped(float value, int direction, bool fine) const;
  std::string text(float value) const;
  // Typed text, kept within the ends.
  std::optional<float> read(const std::string & text) const;

  bool gain_db = false;  // gain()'s: the fraction is linear in dB, with silence at 0
};

}  // namespace cellui

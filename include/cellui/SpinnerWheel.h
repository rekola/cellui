#pragma once

#include <cellui/Color.h>
#include <cellui/Plane.h>

#include <chrono>
#include <functional>
#include <string>

namespace cellui {

// What a wheel shows: `count` items, `text(i)` the name of item i. A wheel that wraps goes from the last to the first; one that
// does not shows nothing beyond its ends. `widest` is the widest name in cells (worked out from the names when negative).
struct SpinnerItems {
  int count = 0;
  std::function<std::string(int)> text;
  bool wrap = true;
  int widest = -1;
};

// The one spinner: a wheel of ivory seen from its rim (ebony on a light theme), with the chosen item in the middle, the ones either
// side dimmed and darker as the surface turns away, and an arrow at each end. FormModal's spinner fields and SpinBox both draw
// and hit-test through it, so they cannot differ. It owns no value: the owner says which item is chosen and when it changes.
//   WIDE     double-width arrows, up to two neighbours each side, the chosen item larger where the display zooms text, and a
//            short slide when the value changes (`animating()`).
//   COMPACT  a one-cell arrow at each end and only the chosen item between them: one chip that fits a line of a bar. Its owner
//            has no frame tick, so it does not slide.
class SpinnerWheel {
 public:
  enum class Form { WIDE, COMPACT };
  explicit SpinnerWheel(Form form = Form::WIDE) : form_(form) {}

  struct Slots {
    int arrow = 2, slot = 3, sides = 0, first = 2;
  };
  Slots slots(const SpinnerItems & items, int width) const;
  // The width that shows the chosen item with room round it (what a COMPACT wheel needs; a WIDE one may have more).
  int preferredWidth(const SpinnerItems & items) const;

  enum class Hit { NONE, PREVIOUS, NEXT, ITEM };
  struct Where {
    Hit hit = Hit::NONE;
    int offset = 0;  // for ITEM: places from the chosen item (0 is the middle)
  };
  // What lies at column `col` of a wheel `width` cells wide.
  Where hitAt(const SpinnerItems & items, int width, int col) const;

  // Starts the slide from item `from` to item `to` (the shorter way round where it wraps). Nothing for a COMPACT wheel or
  // after setAnimated(false).
  void turn(const SpinnerItems & items, int from, int to);
  bool animating() const { return active_; }
  void setAnimated(bool animated) {
    animated_ = animated;
    if (!animated) active_ = false;
  }

  // A value being typed instead of the chosen item's name (SpinBox).
  struct Typed {
    std::string text;
    Color fg, bg;
  };
  // Draws the wheel on `width` cells of row `y` from column `x` of `plane`. `focused` lights the chosen item, `bad` marks it wrong.
  void draw(Plane & plane, int y, int x, int width, const SpinnerItems & items, int chosen, bool focused, bool bad, const Typed * typed = nullptr);

 private:
  Form form_;
  bool animated_ = true, active_ = false;
  float from_ = 0;  // the slide's start, in slots: the wheel is drawn this far to the right of where it rests
  std::chrono::steady_clock::time_point start_;
};

}  // namespace cellui

#pragma once

#include <cellui/Color.h>

namespace cellui {

// Diagonal lines over the cells of a plane nothing was written to (Plane::setHatch()). Lengths are
// pixels at 96 dpi; the display's scale multiplies them.
struct Hatch {
  Color color;       // the lines
  Color background;  // what they are drawn on, and all a display with no pictures shows
  double spacing_px = 6;  // from one line to the next, along a row
  double width_px = 1;
  bool operator==(const Hatch &) const = default;
};

}  // namespace cellui

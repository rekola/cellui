#pragma once

#include "StyleProvider.h"

namespace cellui {

// How a border looks, for a widget that lets its holder choose (Plane::setBorder() draws it). Each part is set on its own; by default
// it is a panel's thin line, square.
struct BorderStyle {
  double px = 1.0;      // the line's width in pixels at 96 dpi; 0 is no line
  double radius = 0.0;  // the corners', in the same pixels; 0 is square
  Color StyleProvider::*color = &StyleProvider::window_fg_color;
  float alpha = 0.3f;

  bool operator==(const BorderStyle &) const = default;
};

}  // namespace cellui

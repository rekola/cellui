#pragma once

// Room between proportional text and the edge of its box it is set against: a font of cells has padding around each
// glyph, a proportional one starts at the edge. Centred text has no such edge.

#include <cellui/TextStyle.h>

#include <algorithm>
#include <cmath>

namespace cellui {

// The margin in the backend's pixels, at `scale` of them to a logical one.
inline int textMargin(double scale) { return static_cast<int>(std::lround(2.0 * scale)); }

// Where a text `text` wide is set in a box `box` wide: in the `width` from `left` on. A text that fits the box but not
// beside the whole margin gives up some of the margin rather than being cut; one that is cut keeps all of it.
struct TextRoom {
  double left, width;
};

inline TextRoom textRoom(double box, double text, TextAlign align, double margin) {
  if (align == TextAlign::CENTER) return {0.0, box};
  const double kept = text <= box ? std::min(margin, box - text) : std::min(margin, box);
  return {align == TextAlign::LEFT ? kept : 0.0, box - kept};
}

}  // namespace cellui

#pragma once

#include <algorithm>
#include <cmath>

namespace cellui {

// A rectangle of whole cells.
struct CellRect {
  int row = 0, col = 0, rows = 0, cols = 0;
  bool empty() const { return rows <= 0 || cols <= 0; }
  bool operator==(const CellRect &) const = default;
};

// Where a box is at a moment of its growth out of a smaller rectangle (or its shrinking back into it), in cells.
struct GrowFrame {
  // How far the box is moved from its final place.
  int shift_row = 0, shift_col = 0;
  // The part of the screen that shows the box.
  CellRect window;
};

// The edges are mixed from `origin` (progress 0) to `box` (1), and the box is moved so that the point of it at
// (`anchor_col`, `anchor_row`), each 0 to 1 across the box, stays at the same point of the window: 0.5 grows it out of
// the middle, 0 and 1 hold an edge still. The window is rounded to whole cells; a display that can draw a part of a
// cell does the same from the unrounded edges (edgesAt()).
struct GrowEdges {
  double top, left, bottom, right;
};

inline GrowEdges growEdgesAt(const CellRect & origin, const CellRect & box, double progress) {
  const double t = std::clamp(progress, 0.0, 1.0);
  auto mix = [t](double from, double to) { return from + (to - from) * t; };
  return {mix(origin.row, box.row), mix(origin.col, box.col), mix(origin.row + origin.rows, box.row + box.rows),
          mix(origin.col + origin.cols, box.col + box.cols)};
}

inline GrowFrame growFrame(const CellRect & origin, const CellRect & box, double progress, double anchor_row = 0.5, double anchor_col = 0.5) {
  GrowFrame frame;
  if (box.empty()) return frame;
  if (progress >= 1.0 || origin.empty()) {
    frame.window = box;
    return frame;
  }
  const GrowEdges e = growEdgesAt(origin, box, progress);
  auto edge = [](double v) { return static_cast<int>(std::lround(v)); };
  frame.window = {edge(e.top), edge(e.left), std::max(1, edge(e.bottom) - edge(e.top)), std::max(1, edge(e.right) - edge(e.left))};
  frame.shift_row = static_cast<int>(std::lround(frame.window.row + anchor_row * frame.window.rows - (box.row + anchor_row * box.rows)));
  frame.shift_col = static_cast<int>(std::lround(frame.window.col + anchor_col * frame.window.cols - (box.col + anchor_col * box.cols)));
  return frame;
}

}  // namespace cellui

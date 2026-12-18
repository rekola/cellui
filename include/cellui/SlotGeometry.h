#pragma once

namespace cellui {

// What a writer should draw: the size of the slot's rectangle in pixels, the display scale to draw text and line
// widths at, and whether the display takes float pictures (Picture::hdr). Set by the UI thread.
struct SlotGeometry {
  int width = 0, height = 0;
  int cell_width = 0, cell_height = 0;  // one cell, in pixels (a painter that lays out by cells)
  double scale = 1.0;
  bool hdr = false;
  bool empty() const { return width <= 0 || height <= 0; }
  bool operator==(const SlotGeometry &) const = default;
};

}  // namespace cellui

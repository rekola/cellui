#pragma once

#include <cellui/scene/VisualTypes.h>

#include <cmath>
#include <memory>

namespace cellui {

// What a plane is, as a test or an inspector sees it: its place inside its
// parent, its size, whether it shows, and the planes on it, bottom to top.
struct PlaneInfo {
  std::string name;  // set by the application (Plane::setDebugLabel()), may be empty
  int y = 0, x = 0;  // relative to the parent
  int rows = 0, cols = 0;
  bool visible = true;
  float elevation = 0;  // above the parent (Plane::setElevation())
  MouseCursor mouse_cursor = MouseCursor::INHERIT;  // Plane::setMouseCursor()
  bool reader = false;  // a text field is open on this plane
  std::vector<PlaneInfo> children;
};

// What an application tells a backend about a frame besides its cells.
struct FrameInfo {
  PlaneInfo planes;
  // Which widget takes the keys, in the application's own words.
  std::string focus;
  // The layers below each backdrop, bottom first. The display applies the
  // backdrops (blurs and dims the layer below); the frame's cells are what
  // is above the last one. Always given, empty without a backdrop.
  std::vector<BackdropLayer> backdrops;
  // Every shown plane above the base, in the order they are drawn (lowest
  // first). Always given.
  std::vector<ElevatedArea> elevations;
  // The text runs the cells' marks refer to, by index. Always given.
  std::vector<TextRun> text_runs;
  // The areas planes asked a pointer shape for, in the order they are drawn
  // (lowest first): the last one over a cell sets its shape, and a cell none
  // covers has the arrow. Always given.
  std::vector<CursorArea> mouse_cursors;
  // The borders to draw over cells, in screen cells, for a display that draws bands by whole cells
  // and has pictures. Always given.
  std::vector<CellBorder> borders;
};

// The planes of a frame that are drawn shifted by part of a cell, by whole pixels of it: between two pixels the edges of what
// is drawn side by side (cells, pictures) are soft, and what is under them shows through. Cells of `cell_w` x `cell_h` pixels.
inline void shiftByPixels(std::vector<BackdropLayer> & layers, std::vector<ElevatedArea> & areas, int cell_w, int cell_h) {
  auto whole = [](double & cells, int cell) {
    if (cell > 0) cells = std::round(cells * cell) / cell;
  };
  for (BackdropLayer & layer : layers) {
    if (layer.scroll) whole(layer.scroll->shift_rows, cell_h), whole(layer.scroll->shift_cols, cell_w);
  }
  for (ElevatedArea & area : areas) whole(area.shift_row, cell_h), whole(area.shift_col, cell_w);
}

}  // namespace cellui

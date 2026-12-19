#pragma once

#include <cellui/BackdropLayer.h>
#include <cellui/CellBorder.h>
#include <cellui/MouseCursor.h>
#include <cellui/TextStyle.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cellui {

class Widget;

// What a plane is, as a test or an inspector sees it: its place inside its
// parent, its size, whether it shows, and the planes on it, bottom to top.
struct PlaneInfo {
  std::string name;  // set by the application (Plane::setName()), may be empty
  int y = 0, x = 0;  // relative to the parent
  int rows = 0, cols = 0;
  bool visible = true;
  float elevation = 0;  // above the parent (Plane::setElevation())
  MouseCursor mouse_cursor = MouseCursor::INHERIT;  // Plane::setMouseCursor()
  bool reader = false;  // a text field is open on this plane
  std::vector<PlaneInfo> children;
};

// Text a display lays out itself (Plane::putText()): in cells marked with the
// run's index + 1 (CellBuffer::Cell::text_run), the display draws it over the
// cells it marks, in the font and cut as the style says.
struct TextRun {
  std::string text;
  std::optional<Color> fg;  // unset = the display's own
  int weight = 400;  // 100..900
  bool italic = false, underline = false;
  TextFont font = TextFont::PROPORTIONAL;
  TextOverflow overflow = TextOverflow::CLIP;
  TextAlign align = TextAlign::LEFT;
  // Bold parts in a colour of their own (TextEmphasis); unset colour = the run's.
  std::vector<std::pair<int, int>> emphasis;
  std::optional<Color> emphasis_fg;
  // One colour for each range, when they differ (then `emphasis_fg` is the first), and whether they are bold.
  std::vector<Color> emphasis_colors;
  bool emphasis_bold = true;
  bool operator==(const TextRun &) const = default;
};

// The part of the screen a plane above the base covers, at its height above
// it (its own and its ancestors' elevations together).
struct ElevatedArea {
  int row = 0, col = 0, rows = 0, cols = 0;
  float elevation = 0;
  std::string name;
  // The layer its cells were composed into (the frame's own cells are one
  // past the last layer): a backdrop at or above that layer covers it.
  size_t layer = 0;
  // False for lifted cells that only stand above lower shadows and cast none.
  bool shadow = true;
  // The cells of a plane drawn shifted by part of a cell sit this far up and
  // to the left of the rows and columns above.
  double shift_row = 0, shift_col = 0;
  // The outer corners' radius in pixels at 96 dpi (Plane::setCornerRadius()),
  // and what lay under each corner cell before the area was composed over it
  // (top left, top right, bottom left, bottom right; unset = the display's
  // own colour): what shows in the corners the radius cuts away.
  double radius = 0;
  std::array<std::optional<Color>, 4> corner_bg{};
  // A scrim: blank cells with a backdrop, never drawn again over a shadow.
  bool scrim = false;
  // The plane has cells with no background of their own (text over glass, Plane::setSeeThrough()): they cannot be
  // drawn again over what is already there without drawing their text twice.
  bool see_through = false;
  // The plane's border (Plane::setBorder()), inside the rectangle and rounded by `radius`. A plane that is
  // not elevated has an area for its border only: `shadow` is false and it casts nothing.
  double border_px = 0;
  Color border_color = Color(255, 255, 255);
  float border_alpha = 1.0f;
  // Where a plane painted after this one shows content over it (screen cells {row, col, rows, cols}, inside the
  // area): the border is not drawn over what lies there, as it would be over the cells of any other plane.
  std::vector<std::array<int, 4>> covers;
};

// Whether a backdrop at or above the area's layer lies over some of its cells: what the display draws over the
// composed frame for the area (its border, its edges, a redraw of its cells) is then left out, being under that
// backdrop's blur or dim. A backdrop covers only the cells of its own rectangle (a popup's glass touches the
// planes behind it and no others), and a plane scrolling by part of a cell is a layer too, and covers nothing.
inline bool areaCovered(const std::vector<BackdropLayer> & layers, const ElevatedArea & a) {
  for (size_t j = std::min(a.layer, layers.size()); j < layers.size(); j++) {
    const BackdropLayer & l = layers[j];
    if (!l.backdrop.active()) continue;
    if (l.row < a.row + a.rows && a.row < l.row + l.rows && l.col < a.col + a.cols && a.col < l.col + l.cols) return true;
  }
  return false;
}

// Whether a backdrop at or above the area's layer lies over what the area draws outside its cells: its shadow, its border and
// its edges, which are at and beyond its rectangle's rim. A backdrop wholly inside the rectangle's interior (a menu opened over a
// dialog's fields) leaves them showing; areaCovered() still says the cells under it are covered.
inline bool areaEdgeCovered(const std::vector<BackdropLayer> & layers, const ElevatedArea & a) {
  for (size_t j = std::min(a.layer, layers.size()); j < layers.size(); j++) {
    const BackdropLayer & l = layers[j];
    if (!l.backdrop.active()) continue;
    if (!(l.row < a.row + a.rows && a.row < l.row + l.rows && l.col < a.col + a.cols && a.col < l.col + l.cols)) continue;
    const bool inside = l.row > a.row && l.col > a.col && l.row + l.rows < a.row + a.rows && l.col + l.cols < a.col + a.cols;
    if (!inside) return true;
  }
  return false;
}

// Whether a backdrop at or above the area's layer lies over any cell within `margin_rows` and `margin_cols` of its
// rectangle: where its shadow falls. A neighbour's shadow reaches under glass that does not overlap the neighbour
// itself (a menu opened over a grid of cards), and glass is not drawn again over a shadow.
inline bool areaReachCovered(const std::vector<BackdropLayer> & layers, const ElevatedArea & a, int margin_rows, int margin_cols) {
  for (size_t j = std::min(a.layer, layers.size()); j < layers.size(); j++) {
    const BackdropLayer & l = layers[j];
    if (!l.backdrop.active()) continue;
    if (l.row < a.row + a.rows + margin_rows && a.row - margin_rows < l.row + l.rows && l.col < a.col + a.cols + margin_cols &&
        a.col - margin_cols < l.col + l.cols) return true;
  }
  return false;
}

// The cells {row, col, rows, cols} of the area's rectangle that no backdrop at or above its layer lies over: the pieces
// where its border and edges can be drawn over the composed frame without lying on a blur. A menu that crosses the
// rim leaves the rest of the rim showing, and a rectangle with nothing over it comes back whole.
inline std::vector<std::array<int, 4>> areaUncoveredPieces(const std::vector<BackdropLayer> & layers, const ElevatedArea & a,
                                                           std::array<int, 4> within) {
  std::vector<std::array<int, 4>> pieces{ within };
  for (size_t j = std::min(a.layer, layers.size()); j < layers.size(); j++) {
    const BackdropLayer & l = layers[j];
    if (!l.backdrop.active()) continue;
    std::vector<std::array<int, 4>> next;
    for (const auto & p : pieces) {
      const int r0 = p[0], c0 = p[1], r1 = p[0] + p[2], c1 = p[1] + p[3];
      const int lr0 = std::max(r0, l.row), lc0 = std::max(c0, l.col);
      const int lr1 = std::min(r1, l.row + l.rows), lc1 = std::min(c1, l.col + l.cols);
      if (lr0 >= lr1 || lc0 >= lc1) {
        next.push_back(p);
        continue;
      }
      if (lr0 > r0) next.push_back({ r0, c0, lr0 - r0, c1 - c0 });
      if (lr1 < r1) next.push_back({ lr1, c0, r1 - lr1, c1 - c0 });
      if (lc0 > c0) next.push_back({ lr0, c0, lr1 - lr0, lc0 - c0 });
      if (lc1 < c1) next.push_back({ lr0, lc1, lr1 - lr0, c1 - lc1 });
    }
    pieces = std::move(next);
  }
  return pieces;
}

inline std::vector<std::array<int, 4>> areaUncoveredPieces(const std::vector<BackdropLayer> & layers, const ElevatedArea & a) {
  return areaUncoveredPieces(layers, a, { a.row, a.col, a.rows, a.cols });
}

// The part of the screen a plane asked a pointer shape for.
struct CursorArea {
  int row = 0, col = 0, rows = 0, cols = 0;
  MouseCursor cursor = MouseCursor::DEFAULT;
};

// The part of the screen a plane covers, with the widget that owns the plane:
// what the input dispatcher tests a pointer position against. `life` expires
// with the widget, so an area from an older frame never names a dead one.
struct HitArea {
  int row = 0, col = 0, rows = 0, cols = 0;
  Widget * widget = nullptr;
  std::weak_ptr<void> life;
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

// The pointer's shape over a cell.
inline MouseCursor mouseCursorAt(const std::vector<CursorArea> & areas, int row, int col) {
  for (auto a = areas.rbegin(); a != areas.rend(); ++a) {
    if (row >= a->row && row < a->row + a->rows && col >= a->col && col < a->col + a->cols) return a->cursor;
  }
  return MouseCursor::DEFAULT;
}

}  // namespace cellui

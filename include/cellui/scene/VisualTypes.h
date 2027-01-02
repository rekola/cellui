#pragma once

#include <cellui/BackdropLayer.h>
#include <cellui/CellBorder.h>
#include <cellui/MouseCursor.h>
#include <cellui/TextStyle.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cellui {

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
  // Parts in italics, whatever their weight and colour (TextEmphasis::italic).
  std::vector<std::pair<int, int>> italic_ranges;
  // Original layout box in the coordinate space of the cells carrying this run.
  // Zero width denotes a legacy run whose box is inferred from its marks.
  int box_row = 0, box_col = 0, box_cols = 0;
  int box_rows = 1;         // the height of the box, 1 or more, with no limit
  double font_scale = 1.0;  // a factor of the normal text size, 1 or more and at most box_rows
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
  // A shadow just inside the rim (Plane::setInsetShadow()).
  bool inset_shadow = false;
  // Lifted cells of a scrolled plane: the part of the screen the plane shows (cells {row, col, rows, cols}), which
  // does not move with the shift. The outline above is whole, also where it is scrolled out of view: the display
  // cuts the area's cells and edges to this, and what is in view (visibleOutline()) casts the shadow.
  std::optional<std::array<int, 4>> scroll_clip = std::nullopt;
  uint64_t node_id = 0;  // Stable across frames, distinct for a replacement at the same bounds.
};

// The part of an area's outline that is in view, {row, col, rows, cols} in fractions of a cell: where it is drawn,
// shifted, and cut to its scroll_clip. No rows or no columns when it is scrolled out of view. A shadow is cast from
// this and may itself fall outside the clip, as it does when nothing is scrolled.
inline std::array<double, 4> visibleOutline(const ElevatedArea & a) {
  double r0 = a.row - a.shift_row, c0 = a.col - a.shift_col, r1 = r0 + a.rows, c1 = c0 + a.cols;
  if (a.scroll_clip) {
    const auto & s = *a.scroll_clip;
    r0 = std::max(r0, static_cast<double>(s[0])), c0 = std::max(c0, static_cast<double>(s[1]));
    r1 = std::min(r1, static_cast<double>(s[0] + s[2])), c1 = std::min(c1, static_cast<double>(s[1] + s[3]));
  }
  return { r0, c0, std::max(0.0, r1 - r0), std::max(0.0, c1 - c0) };
}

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
  friend bool operator==(const CursorArea &, const CursorArea &) = default;
};

// A hit target in frame coordinates. Zero means unowned; resolving a tag
// into a widget is the input router's business, never the compositor's.
struct HitArea {
  int row = 0, col = 0, rows = 0, cols = 0;
  uint64_t tag = 0;
  friend bool operator==(const HitArea & a, const HitArea & b) {
    return a.row == b.row && a.col == b.col && a.rows == b.rows && a.cols == b.cols && a.tag == b.tag;
  }
};

// The pointer's shape over a cell.
inline MouseCursor mouseCursorAt(const std::vector<CursorArea> & areas, int row, int col) {
  for (auto a = areas.rbegin(); a != areas.rend(); ++a) {
    if (row >= a->row && row < a->row + a->rows && col >= a->col && col < a->col + a->cols) return a->cursor;
  }
  return MouseCursor::DEFAULT;
}

}  // namespace cellui

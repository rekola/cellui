#pragma once

#include <cellui/Color.h>
#include <cellui/Graphics.h>
#include <cellui/Plane.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace cellui {

// Where the thumb of a vertical scrollbar is: `size` cells from `top` in a track of `track` cells, both with fractions,
// for `content` rows of which `view` show, the first of them at `shown` (fractional while the rows ease or are dragged).
// Never less than a cell. Unset when everything fits, so no bar is drawn.
struct ScrollbarThumb {
  double top = 0;
  double size = 0;
};

inline std::optional<ScrollbarThumb> scrollbarThumb(int track, int content, int view, double shown) {
  if (track <= 0 || view <= 0 || content <= view) return std::nullopt;
  const double size = std::clamp(static_cast<double>(track) * view / content, 1.0, static_cast<double>(track));
  const double top = (track - size) * shown / (content - view);
  return ScrollbarThumb{std::clamp(top, 0.0, track - size), size};
}

// Dragging the thumb: begin() on a press at `pos` cells down the track (a press on the thumb keeps where it was
// grabbed; one on the bare track grabs the thumb by its middle, so it jumps there), then position() for each pointer
// position gives the first row to show, with its fraction (offset(): the nearest whole one). A pointer that is only
// known by the cell gives whole numbers, and then reaches both ends from the track's end cells. The widgets own the
// hit test (the scrollbar's column) and the scrolling.
class ScrollbarDrag {
 public:
  bool active() const { return active_; }
  // The row to scroll to at once, if the press was on the bare track.
  std::optional<double> begin(int track, int content, int view, double shown, double pos) {
    auto thumb = scrollbarThumb(track, content, view, shown);
    if (!thumb) return std::nullopt;
    active_ = true;
    press_ = -1.0;
    const bool whole = pos == std::floor(pos);
    // A cell the thumb only partly covers is the thumb too.
    if ((whole ? pos + 1 : pos) > thumb->top && pos < thumb->top + thumb->size) {
      grab_ = pos - thumb->top;
      press_ = pos;
      return std::nullopt;
    }
    grab_ = whole ? std::floor(thumb->size / 2) : thumb->size / 2;
    const double to = position(track, content, view, pos);
    press_ = pos;
    return to;
  }
  // The first row for a pointer `pos` cells down the track (it may be outside it: the thumb stops at the ends).
  double position(int track, int content, int view, double pos) const {
    const auto thumb = scrollbarThumb(track, content, view, 0);
    if (!thumb) return 0;
    const double room = track - thumb->size, span = content - view;
    if (room <= 0) return 0;
    if (pos == std::floor(pos) && pos != press_) {
      if (pos <= 0) return 0;
      if (pos >= track - 1) return span;
    }
    return std::clamp(pos - grab_, 0.0, room) * span / room;
  }
  int offset(int track, int content, int view, double pos) const { return static_cast<int>(std::lround(position(track, content, view, pos))); }
  void end() { active_ = false; }

 private:
  bool active_ = false;
  double grab_ = 0;
  double press_ = -1.0;  // where the button went down: no move from there changes nothing
};

// Draws it in column `col` of `plane`, the track from row `row` down: a thin line with a wider thumb on it, the
// look every scrolling list shares. Nothing when the content fits. The thumb stands between cells: a picture where the
// display shows them, else block characters, to an eighth of a cell. `glass`: over glass, the track and thumb
// have no background, and blocks go by halves.
inline void drawScrollbar(Plane & plane, int row, int col, int track, int content, int view, double shown, const Color & background,
                          const Color & track_color, const Color & thumb_color, bool glass = false) {
  auto thumb = scrollbarThumb(track, content, view, shown);
  if (!thumb) return;
  // On glass the glyphs have no background of their own (the plane's ink is set for it).
  auto plain = [&] {
    if (glass) plane.setBgDefault();
    else plane.setBgColor(background);
  };
  int cell_h = 0, cell_w = 0;
  if (plane.cellPixelSize(cell_h, cell_w) && cell_h > 0 && cell_w > 0) {
    plain();
    for (int y = 0; y < track; y++) plane.putstr(row + y, col, " ");
    const int height = track * cell_h;
    const int line = std::max(1, cell_w / 8), wide = std::max(2, cell_w / 2);
    const int size = std::max(1, static_cast<int>(std::lround(thumb->size * cell_h)));
    const int top = std::clamp(static_cast<int>(std::lround(thumb->top * cell_h)), 0, std::max(0, height - size));
    graphics::Context ctx(static_cast<unsigned>(cell_w), static_cast<unsigned>(height));
    ctx.fillStyle = graphics::Ink{track_color};
    ctx.fillRect((cell_w - line) / 2, 0, line, height);
    ctx.fillStyle = graphics::Ink{thumb_color};
    ctx.fillRect((cell_w - wide) / 2, top, wide, size);
    plane.drawGraphicsAt(row, col, std::move(ctx).finish(graphics::ColorRange::SDR));
    return;
  }
  static constexpr const char * kLower[] = {" ", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
  const int unit = glass ? 4 : 1;  // an upper block can be had only as a half without a background to paint it with
  auto eighths = [unit](double cells) { return static_cast<int>(std::lround(cells * 8 / unit)) * unit; };
  const int size = std::clamp(eighths(thumb->size), 8, track * 8);
  const int top = std::clamp(eighths(thumb->top), 0, track * 8 - size);
  for (int y = 0; y < track; y++) {
    const int from = std::clamp(top - y * 8, 0, 8), to = std::clamp(top + size - y * 8, 0, 8);
    plain();
    if (to <= from) {
      plane.setFgColor(track_color);
      plane.putstr(row + y, col, "│");
    } else if (to == 8) {  // all of the cell, or its lower part
      plane.setFgColor(thumb_color);
      plane.putstr(row + y, col, kLower[8 - from]);
    } else if (glass) {
      plane.setFgColor(thumb_color);
      plane.putstr(row + y, col, "▀");
    } else {  // the upper part: a lower block of the background on the thumb's colour
      plane.setBgColor(thumb_color);
      plane.setFgColor(background);
      plane.putstr(row + y, col, kLower[8 - to]);
    }
  }
}

}  // namespace cellui

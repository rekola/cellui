#include "Compositor.h"

#include <cellui/ImageSlot.h>
#include <cellui/Widget.h>

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <map>

namespace cellui {

namespace {

// Half and half, in linear light.
Color average(const Color & a, const Color & b) { return a.mix(b, 0.5f); }

// Three parts white or black (whichever stands out against `bg`) to one
// part `fg`, in linear light.
Color contrasting(const Color & fg, const Color & bg) {
  constexpr float kDarkBackground = 0.15f;
  Color extreme = bg.luminance() < kDarkBackground ? Color(255, 255, 255) : Color(0, 0, 0);
  return extreme.mix(fg, 0.25f);
}

}  // namespace

int Compositor::frameRun(const BufferPlane & plane, std::vector<int> & map, int mark) {
  if (mark <= 0 || static_cast<size_t>(mark) > plane.texts_.size()) return 0;
  map.resize(plane.texts_.size(), 0);
  int & mapped = map[static_cast<size_t>(mark - 1)];
  if (mapped == 0) {
    text_runs_.push_back(plane.texts_[static_cast<size_t>(mark - 1)]);
    mapped = static_cast<int>(text_runs_.size());
  }
  return mapped;
}

void Compositor::run(BufferPlane & top) {
  if (!top.target_) return;
  top.target_->clear(0, 0, top.target_->rows(), top.target_->cols());
  placements_.clear();
  layers_.clear();
  elevations_.clear();
  text_runs_.clear();
  mouse_cursors_.clear();
  borders_.clear();
  hit_areas_.clear();
  loaded_slots_.clear();
  covered_.clear();
  // Lower planes first, whatever their place in the tree; planes of one
  // height in tree order (a parent before its children).
  std::vector<Paint> paints;
  // The areas made so far that have a border, which a plane painted after them may cover.
  std::vector<size_t> bordered_areas;
  collect(top, paints, 0, 0, 0, 0, top.target_->rows(), top.target_->cols(), 0.0f);
  std::stable_sort(paints.begin(), paints.end(), [](const Paint & a, const Paint & b) { return a.elevation < b.elevation; });
  for (const Paint & p : paints) {
    bool elevated = p.elevation > 0.0f;
    Widget * owner = p.plane->owner();
    auto [rows, cols] = p.plane->getDim();
    int r0 = std::max(p.clip_row, p.row), r1 = std::min(p.clip_row + p.clip_rows, p.row + rows);
    int c0 = std::max(p.clip_col, p.col), c1 = std::min(p.clip_col + p.clip_cols, p.col + cols);
    bool inside = r0 < r1 && c0 < c1;
    // What lies under the corners, before this plane covers it.
    std::array<std::optional<Color>, 4> corner_bg{};
    if (elevated && inside && p.plane->corner_radius_ > 0) {
      const int rs[2] = { r0, r1 - 1 }, cs[2] = { c0, c1 - 1 };
      for (int k = 0; k < 4; k++) corner_bg[static_cast<size_t>(k)] = top.target_->at(rs[k / 2], cs[k % 2]).bg;
    }
    compose(*p.plane, *top.target_, p.row, p.col, p.clip_row, p.clip_col, p.clip_rows, p.clip_cols, p.elevation);
    // A bordered plane painted before this one is covered where this one shows content: all of the overlap if it is
    // raised, else the cells that are not blank.
    if (inside && p.plane->covers_borders_) {
      for (size_t index : bordered_areas) {
        ElevatedArea & under = elevations_[index];
        int or0 = std::max(r0, under.row), or1 = std::min(r1, under.row + under.rows);
        int oc0 = std::max(c0, under.col), oc1 = std::min(c1, under.col + under.cols);
        if (or0 >= or1 || oc0 >= oc1) continue;
        int lo_r = or1, hi_r = or0, lo_c = oc1, hi_c = oc0;
        for (int r = or0; r < or1; r++) {
          for (int c = oc0; c < oc1; c++) {
            int lr = r - p.row, lc = c - p.col;
            if (!elevated && (lr < 0 || lc < 0 || lr >= p.plane->local_.rows() || lc >= p.plane->local_.cols() || CellBuffer::isBlank(p.plane->local_.at(lr, lc)))) continue;
            lo_r = std::min(lo_r, r);
            hi_r = std::max(hi_r, r + 1);
            lo_c = std::min(lo_c, c);
            hi_c = std::max(hi_c, c + 1);
          }
        }
        if (lo_r < hi_r && lo_c < hi_c) under.covers.push_back({ lo_r, lo_c, hi_r - lo_r, hi_c - lo_c });
      }
    }
    const bool bordered = p.plane->border_px_ > 0 && p.plane->border_alpha_ > 0.0f;
    if (!owner && !elevated && !bordered && p.plane->mouse_cursor_ == MouseCursor::INHERIT) continue;
    if (!inside) continue;
    if (owner) hit_areas_.push_back(HitArea{ r0, c0, r1 - r0, c1 - c0, owner, owner->life() });
    if (p.plane->mouse_cursor_ != MouseCursor::INHERIT) {
      mouse_cursors_.push_back(CursorArea{ r0, c0, r1 - r0, c1 - c0, p.plane->mouse_cursor_ });
    }
    const bool has_area = elevated && p.plane->elevation_area_;
    if (has_area) {
      elevations_.push_back(ElevatedArea{ r0, c0, r1 - r0, c1 - c0, p.elevation, p.plane->name_, layers_.size(), p.plane->casts_shadow_, 0.0, 0.0, p.plane->corner_radius_, corner_bg, p.plane->scrim_, p.plane->see_through_ });
    }
    if (bordered) {
      // The border goes with the plane's area, or is an area of its own that casts nothing.
      if (!has_area) elevations_.push_back(ElevatedArea{ r0, c0, r1 - r0, c1 - c0, p.elevation, p.plane->name_, layers_.size(), false, 0.0, 0.0, p.plane->corner_radius_, corner_bg, false, p.plane->see_through_ });
      ElevatedArea & area = elevations_.back();
      area.border_px = p.plane->border_px_;
      area.border_color = p.plane->border_color_;
      area.border_alpha = p.plane->border_alpha_;
      bordered_areas.push_back(elevations_.size() - 1);
    }
  }
  collectLifts(*top.target_, layers_.size());

  // A slot whose picture lies under an active backdrop is paused for as long as it does (ImageSlot::
  // setPauseUnderBackdrop()): the picture is in the cells set aside under it.
  std::vector<uint64_t> covered;
  for (const BackdropLayer & layer : layers_) {
    if (!layer.backdrop.active()) continue;
    for (int r = 0; r < layer.cells.rows(); r++) {
      for (int c = 0; c < layer.cells.cols(); c++) {
        const int image = layer.cells.at(r, c).image;
        if (image > 0 && static_cast<size_t>(image) <= placements_.size()) covered.push_back(placements_[static_cast<size_t>(image - 1)].key);
      }
    }
  }
  std::sort(covered.begin(), covered.end());
  covered_ = covered;
  for (const Paint & p : paints) {
    for (const BufferPlane::SlotAttachment & slot : p.plane->slots_) {
      if (slot.state->pause_under_backdrop.load(std::memory_order_acquire)) slot.state->setPaused(std::binary_search(covered.begin(), covered.end(), slot.key));
    }
  }
}


// The lifted cells of `out` still showing, as rectangles: a run of one height
// in a row, with the same run right below it while that one joins it. `layer`
// is the layer `out` is (or will be) set aside as: the cells of a layer stand
// above the base just as the frame's do.
void Compositor::collectLifts(const CellBuffer & out, size_t layer, int row0, int col0, float base, double shift_row, double shift_col,
                               int max_rows, int max_cols) {
  int rows = max_rows >= 0 ? std::min(max_rows, out.rows()) : out.rows();
  int cols = max_cols >= 0 ? std::min(max_cols, out.cols()) : out.cols();
  std::vector<ElevatedArea> open;
  for (int r = 0; r < rows; r++) {
    std::vector<ElevatedArea> next;
    for (int c = 0; c < cols;) {
      const CellBuffer::Cell & first = out.at(r, c);
      int end = c + 1;
      while (end < cols && out.at(r, end).lift == first.lift && out.at(r, end).lift_joined == first.lift_joined &&
             out.at(r, end).lift_shadow == first.lift_shadow) end++;
      if (first.lift > 0.0f) {
        auto above = std::find_if(open.begin(), open.end(), [&](const ElevatedArea & a) {
          return first.lift_joined && a.col == col0 + c && a.cols == end - c && a.elevation == base + first.lift && a.shadow == first.lift_shadow;
        });
        if (above != open.end()) {
          above->rows++;
          next.push_back(*above);
          open.erase(above);
        } else {
          next.push_back(ElevatedArea{ row0 + r, col0 + c, 1, end - c, base + first.lift, "", layer, first.lift_shadow, shift_row, shift_col });
        }
      }
      c = end;
    }
    elevations_.insert(elevations_.end(), open.begin(), open.end());
    open = std::move(next);
  }
  elevations_.insert(elevations_.end(), open.begin(), open.end());
  std::stable_sort(elevations_.begin(), elevations_.end(), [](const ElevatedArea & a, const ElevatedArea & b) { return a.elevation < b.elevation; });
}


void Compositor::collect(const BufferPlane & plane, std::vector<Paint> & paints, int row, int col, int clip_row, int clip_col, int clip_rows, int clip_cols,
                        float base) const {
  if (!plane.visible_) return;
  float height = base + plane.elevation_;
  paints.push_back(Paint{ &plane, row, col, clip_row, clip_col, clip_rows, clip_cols, height });
  // Children are clipped to the plane's own rectangle.
  int plane_rows = std::min(plane.local_.rows(), plane.getDim().first), plane_cols = std::min(plane.local_.cols(), plane.getDim().second);
  int row_lo = std::max(clip_row, row), row_hi = std::min(clip_row + clip_rows, row + plane_rows);
  int col_lo = std::max(clip_col, col), col_hi = std::min(clip_col + clip_cols, col + plane_cols);
  if (row_lo >= row_hi || col_lo >= col_hi) return;
  for (const BufferPlane * child : plane.children_) {
    collect(*child, paints, row + child->getPosition().first, col + child->getPosition().second, row_lo, col_lo, row_hi - row_lo,
                   col_hi - col_lo, height);
  }
}


// What is composed so far, taken out of `out` as a layer of its own, leaving
// `out` blank: moved, not copied, since a screen of scrolled planes sets aside
// one layer for each.
static CellBuffer setAside(CellBuffer & out) {
  CellBuffer below(out.rows(), out.cols());
  std::swap(below, out);
  return below;
}


void Compositor::compose(const BufferPlane & plane, CellBuffer & out, int row, int col, int clip_row, int clip_col, int clip_rows, int clip_cols, float height) {
  if (!plane.visible_) return;
  const BufferPlane & top = plane.root();
  // What this plane shows as pictures: its own, and the latest of each slot (loaded once here, for both of the
  // ways below to place).
  std::vector<BufferPlane::PlacedImage> combined;
  const std::vector<BufferPlane::PlacedImage> & shown_images = [&]() -> const std::vector<BufferPlane::PlacedImage> & {
    if (plane.slots_.empty()) return plane.images_;
    combined = plane.images_;
    for (BufferPlane::PlacedImage & slot_image : plane.loadSlots()) {
      loaded_slots_.push_back(LoadedSlot{ &plane, slot_image });
      combined.push_back(std::move(slot_image));
    }
    return combined;
  }();
  // The plane's own rectangle, inside the clip.
  int plane_rows = std::min(plane.local_.rows(), plane.getDim().first), plane_cols = std::min(plane.local_.cols(), plane.getDim().second);
  int row_lo = std::max(clip_row, row), row_hi = std::min(clip_row + clip_rows, row + plane_rows);
  int col_lo = std::max(clip_col, col), col_hi = std::min(clip_col + clip_cols, col + plane_cols);
  // A plane shifted by a fraction of a cell is the display's to draw: what is
  // composed below it is set aside, with the plane's cells, as a layer.
  if ((plane.scroll_rows_ > 0 || plane.scroll_cols_ > 0 || ((plane.band_ || plane.blended()) && top.smooth_scroll_)) && row_lo < row_hi && col_lo < col_hi && row_lo == row && col_lo == col) {
    // A parent's edge may cut off the row or column a smoothly scrolled plane keeps beyond its area: the layer is what shows.
    const int shown_rows = row_hi - row, shown_cols = col_hi - col;
    ScrollContent content;
    content.cells = plane.local_;
    {
      std::vector<int> map;
      for (int r = 0; r < content.cells.rows(); r++) {
        for (int c = 0; c < content.cells.cols(); c++) {
          int mark = content.cells.at(r, c).text_run;
          if (mark <= 0) continue;
          CellBuffer::Cell cell = content.cells.at(r, c);
          cell.text_run = frameRun(plane, map, mark);
          content.cells.put(r, c, cell);
        }
      }
    }
    if (plane.base_bg_) {
      for (int r = 0; r < content.cells.rows(); r++) {
        for (int c = 0; c < content.cells.cols(); c++) {
          if (!CellBuffer::isBlank(content.cells.at(r, c))) continue;
          CellBuffer::Cell filled;
          filled.bg = plane.base_bg_;
          content.cells.put(r, c, filled);
        }
      }
    }
    // The pictures the plane shows, marked over their cells (positions are the plane's own).
    {
      int cell_h = top.cell_px_h_, cell_w = top.cell_px_w_;
      for (const BufferPlane::PlacedImage & placed : shown_images) {
        if (cell_h <= 0 || cell_w <= 0) break;
        int r_hi = std::min(content.cells.rows(), placed.row + std::min(placed.image->coveredRows(cell_h), placed.max_rows));
        int c_hi = std::min(content.cells.cols(), placed.col + std::min(placed.image->coveredCols(cell_w), placed.max_cols));
        int r_lo = std::max(0, placed.row), c_lo = std::max(0, placed.col);
        if (placed.clip_top != INT_MIN) r_lo = std::max(r_lo, placed.clip_top);
        if (placed.clip_bottom != INT_MAX) r_hi = std::min(r_hi, placed.clip_bottom);
        if (r_lo >= r_hi || c_lo >= c_hi) continue;
        ImagePlacement placement;
        placement.image = placed.image;
        placement.key = placed.key;
        placement.shared = placed.shared;
        placement.row = placed.row;
        placement.col = placed.col;
        placement.index = static_cast<int>(placements_.size());
        placements_.push_back(placement);
        for (int r = r_lo; r < r_hi; r++) {
          for (int c = c_lo; c < c_hi; c++) {
            CellBuffer::Cell marked;
            marked.image = placement.index + 1;
            marked.bg = content.cells.at(r, c).bg;
            marked.lift = content.cells.at(r, c).lift;
            marked.lift_joined = content.cells.at(r, c).lift_joined;
            marked.lift_shadow = content.cells.at(r, c).lift_shadow;
            content.cells.put(r, c, marked);
          }
        }
      }
    }
    // Its raised cells cast shadows, shifted with it.
    collectLifts(content.cells, layers_.size(), row, col, height, plane.scroll_rows_, plane.scroll_cols_, shown_rows, shown_cols);
    content.row = row;
    content.col = col;
    content.rows = shown_rows;
    content.cols = shown_cols;
    content.shift_rows = plane.scroll_rows_;
    content.shift_cols = plane.scroll_cols_;
    content.band = plane.band_;
    content.elevation = height;
    content.blend = plane.blend_;
    content.blend_alpha = plane.blend_alpha_;
    collectLifts(out, layers_.size());
    layers_.push_back(BackdropLayer{ setAside(out), Backdrop{}, row, col, shown_rows, shown_cols, std::move(content) });
    return;
  }
  // A backdrop is the display's to apply: what is composed below it is set
  // aside as a layer, over the rectangle its cells span, and the cells above
  // it start blank.
  {
    int r_min = row_hi, r_max = row_lo, c_min = col_hi, c_max = col_lo;
    const Backdrop * found = nullptr;
    for (int r = row_lo; r < row_hi; r++) {
      for (int c = col_lo; c < col_hi; c++) {
        const Backdrop & b = plane.local_.at(r - row, c - col).backdrop;
        if (!b.active()) continue;
        if (!found) found = &b;
        r_min = std::min(r_min, r), r_max = std::max(r_max, r + 1);
        c_min = std::min(c_min, c), c_max = std::max(c_max, c + 1);
      }
    }
    if (found) {
      collectLifts(out, layers_.size());
      layers_.push_back(BackdropLayer{ setAside(out), *found, r_min, c_min, r_max - r_min, c_max - c_min, std::nullopt });
      // The borders of what lies under the backdrop are placed over the whole frame, so they would show
      // sharp through the blur: they go where it covers them.
      for (int r = r_min; r < r_max; r++) {
        for (int c = c_min; c < c_max; c++) {
          if (plane.local_.at(r - row, c - col).backdrop.active()) coverBorders(r, c);
        }
      }
    }
  }
  std::vector<int> run_map;
  for (int r = row_lo; r < row_hi; r++) {
    for (int c = col_lo; c < col_hi; c++) {
      const CellBuffer::Cell * shown = &plane.local_.at(r - row, c - col);
      CellBuffer::Cell without_backdrop;
      bool backdrop_cell = shown->backdrop.active();
      if (backdrop_cell) {
        without_backdrop = *shown;
        without_backdrop.backdrop = {};
        shown = &without_backdrop;
      }
      const CellBuffer::Cell & cell = *shown;
      if (CellBuffer::isBlank(cell)) {
        // A backdrop's own cells show nothing here: the display draws it.
        if (backdrop_cell) continue;
        if (plane.base_bg_) {
          CellBuffer::Cell below = out.at(r, c);
          below.bg = plane.base_bg_;
          below.lift = 0.0f;
          out.put(r, c, below);
          coverBorders(r, c);
        }
        continue;
      }
      // A blended plane tints what is below with the colour its cell sets.
      if (plane.blended()) {
        if (!cell.bg || cell.continuation) continue;
        CellBuffer::Cell tinted = out.at(r, c);
        if (tinted.image > 0) continue;
        tinted.bg = blendColors(plane.blend_, tinted.bg.value_or(top.default_bg_), *cell.bg, plane.blend_alpha_);
        tinted.fg = blendColors(plane.blend_, tinted.fg.value_or(top.default_fg_), *cell.bg, plane.blend_alpha_);
        tinted.bg_blend = tinted.fg_contrast = false;
        out.put(r, c, tinted);
        continue;
      }
      // A double-width character is drawn whole or not at all.
      if (cell.continuation && c - 1 < col_lo) continue;
      if (c + 1 < col + plane.local_.cols() && plane.local_.at(r - row, c + 1 - col).continuation && c + 1 >= col_hi) continue;
      CellBuffer::Cell below = out.at(r, c);
      CellBuffer::Cell put = cell;
      if (cell.bg_blend) {
        put.bg = average(cell.bg.value_or(top.default_bg_), below.bg.value_or(top.default_bg_));
        put.bg_blend = false;
      }
      if (cell.fg_contrast) {
        put.fg = contrasting(cell.fg.value_or(top.default_fg_), put.bg.value_or(top.default_bg_));
        put.fg_contrast = false;
      }
      put.lift = cell.lift > 0.0f ? height + cell.lift : 0.0f;
      if (cell.text_run > 0) put.text_run = frameRun(plane, run_map, cell.text_run);
      out.put(r, c, put);
      coverBorders(r, c);
    }
  }
  // A band the display cannot draw by parts of a cell is laid over the whole
  // cells it reaches: their colours blended, text included.
  if (plane.band_ && !top.smooth_scroll_) {
    const Band & band = *plane.band_;
    int band_r0 = row + static_cast<int>(std::lround(band.row)), band_r1 = row + static_cast<int>(std::lround(band.row + band.rows));
    int band_c0 = col + static_cast<int>(std::lround(band.col)), band_c1 = col + static_cast<int>(std::lround(band.col + band.cols));
    for (int r = std::max(row_lo, band_r0); r < std::min(row_hi, band_r1) && band.alpha > 0.0f; r++) {
      for (int c = std::max(col_lo, band_c0); c < std::min(col_hi, band_c1); c++) {
        CellBuffer::Cell cell = out.at(r, c);
        if (cell.image > 0 || cell.continuation) continue;
        cell.bg = blendColors(band.blend, cell.bg.value_or(top.default_bg_), band.color, band.alpha);
        cell.fg = blendColors(band.blend, cell.fg.value_or(top.default_fg_), band.color, band.alpha);
        cell.bg_blend = cell.fg_contrast = false;
        if (band.lift > 0.0f && cell.lift < height + band.lift) {
          cell.lift = height + band.lift;
          cell.lift_joined = true;
          cell.lift_shadow = false;
        }
        out.put(r, c, cell);
      }
    }
    addBandBorders(band, row, col, row_lo, row_hi, col_lo, col_hi);
  }
  // An image shows its pixels in place of the cells it covers: they are
  // marked for the backend, which draws the image wherever they stay marked.
  int cell_h = top.cell_px_h_, cell_w = top.cell_px_w_;
  for (const BufferPlane::PlacedImage & placed : shown_images) {
    if (cell_h <= 0 || cell_w <= 0 || row_lo >= row_hi || col_lo >= col_hi) break;
    int top_row = row + placed.row, left_col = col + placed.col;
    int r_hi = std::min(row_hi, top_row + std::min(placed.image->coveredRows(cell_h), placed.max_rows));
    int c_hi = std::min(col_hi, left_col + std::min(placed.image->coveredCols(cell_w), placed.max_cols));
    int r_lo = std::max(row_lo, top_row), c_lo = std::max(col_lo, left_col);
    if (placed.clip_top != INT_MIN) r_lo = std::max(r_lo, row + placed.clip_top);
    if (placed.clip_bottom != INT_MAX) r_hi = std::min(r_hi, row + placed.clip_bottom);
    if (r_lo >= r_hi || c_lo >= c_hi) continue;
    ImagePlacement placement;
    placement.image = placed.image;
    placement.key = placed.key;
    placement.shared = placed.shared;
    placement.row = top_row;
    placement.col = left_col;
    placement.index = static_cast<int>(placements_.size());
    placements_.push_back(placement);
    CellBuffer::Cell marked;
    marked.image = placement.index + 1;
    for (int r = r_lo; r < r_hi; r++) {
      for (int c = c_lo; c < c_hi; c++) {
        // A picture on a lifted cell stands with it, and the cell keeps its background (the band's, the table's)
        // for where the picture is left out.
        marked.bg = out.at(r, c).bg;
        marked.lift = out.at(r, c).lift;
        marked.lift_joined = out.at(r, c).lift_joined;
        marked.lift_shadow = out.at(r, c).lift_shadow;
        out.put(r, c, marked);
        coverBorders(r, c);
      }
    }
  }
}


void Compositor::coverBorders(int row, int col) {
  if (borders_.empty()) return;
  for (size_t i = borders_.size(); i-- > 0;) {
    if (borders_[i].row == row && borders_[i].col == col) borders_.erase(borders_.begin() + static_cast<std::ptrdiff_t>(i));
  }
}

// The edges GTK draws for the band's border, by whole cells: the pieces bandBorder() makes in units of
// a cell, so the skipped span and the sides come out the same. Width and radius are not used.
void Compositor::addBandBorders(const Band & band, int row, int col, int row_lo, int row_hi, int col_lo, int col_hi) {
  if (band.border_px <= 0 || band.border_alpha <= 0.0f) return;
  Band whole = band;
  whole.row = std::lround(band.row);
  whole.col = std::lround(band.col);
  whole.rows = std::lround(band.row + band.rows) - whole.row;
  whole.cols = std::lround(band.col + band.cols) - whole.col;
  whole.border_skip_col = std::lround(band.border_skip_col);
  whole.border_skip_cols = std::lround(band.border_skip_col + band.border_skip_cols) - whole.border_skip_col;
  whole.border_px = 0.001;
  whole.border_radius = 0;
  if (whole.rows <= 0 || whole.cols <= 0) return;
  double x0 = col + whole.col, y0 = row + whole.row;
  BandBorderShape shape = bandBorder(whole, x0, y0, col + whole.border_skip_col, 1.0, 1.0);
  std::map<std::pair<int, int>, uint8_t> edges;
  auto add = [&](int r, int c, uint8_t edge) {
    if (r >= row_lo && r < row_hi && c >= col_lo && c < col_hi) edges[{ r, c }] |= edge;
  };
  for (const BandBorderRect & rect : shape.rects) {
    int first_col = static_cast<int>(std::lround(rect.x)), end_col = static_cast<int>(std::lround(rect.x + rect.w));
    int first_row = static_cast<int>(std::lround(rect.y)), end_row = static_cast<int>(std::lround(rect.y + rect.h));
    if (rect.h == shape.thickness) {
      uint8_t edge = rect.y < y0 + 0.5 ? EDGE_TOP : EDGE_BOTTOM;
      int r = edge == EDGE_TOP ? static_cast<int>(y0) : static_cast<int>(y0) + static_cast<int>(whole.rows) - 1;
      for (int c = first_col; c < end_col; c++) add(r, c, edge);
    } else {
      uint8_t edge = rect.x < x0 + 0.5 ? EDGE_LEFT : EDGE_RIGHT;
      int c = edge == EDGE_LEFT ? static_cast<int>(x0) : static_cast<int>(x0) + static_cast<int>(whole.cols) - 1;
      for (int r = first_row; r < end_row; r++) add(r, c, edge);
    }
  }
  for (const auto & [at, mask] : edges) borders_.push_back(CellBorder{ at.first, at.second, mask, band.border_color });
}

}  // namespace cellui

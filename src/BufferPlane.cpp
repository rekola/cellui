#include <cellui/BufferPlane.h>

#include <cellui/ImageSlot.h>
#include <cellui/Utf8.h>
#include <cellui/Widget.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>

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

// The shared pictures the plane tree keeps by key at most.
constexpr size_t kSharedPictureLimit = 1024;

// Wide enough for the longest status the reader's indicator shows.
constexpr int kIndicatorCols = 20;

uint64_t nextKey() {
  static uint64_t key = 0;
  return ++key;
}

}  // namespace

BufferPlane::BufferPlane(CellBuffer & target, const StyleProvider & styles, std::shared_ptr<void> app_context)
  : Plane(std::move(app_context), styles), local_(target.rows(), target.cols()), target_(&target) {
  setDim(std::pair(target.rows(), target.cols()));
  setPosition(std::pair(0, 0));
}

BufferPlane::BufferPlane(BufferPlane & parent)
  : Plane(parent.getAppContext(), parent.getStyles()),
    local_(parent.getDim().first, parent.getDim().second), parent_(&parent) {
  setDim(parent.getDim());
  setPosition(std::pair(0, 0));
  parent.children_.push_back(this);
}

BufferPlane::~BufferPlane() {
  // A writer that still holds a slot sees it closed; nothing of the plane is reachable from it.
  for (SlotAttachment & slot : slots_) slot.state->close();
  if (editor_ && root().active_reader_ == this) root().active_reader_ = nullptr;
  for (BufferPlane * child : children_) child->parent_ = nullptr;
  if (parent_) parent_->children_.erase(std::remove(parent_->children_.begin(), parent_->children_.end(), this), parent_->children_.end());
}

void BufferPlane::resize(int rows, int cols) {
  rows = std::max(0, rows);
  cols = std::max(0, cols);
  int extra = overscan_ ? 1 : 0;
  CellBuffer resized(rows + extra, cols + extra);
  for (int r = 0; r < std::min(rows + extra, local_.rows()); r++) {
    for (int c = 0; c < std::min(cols + extra, local_.cols()); c++) resized.put(r, c, local_.at(r, c));
  }
  local_ = std::move(resized);
  Plane::resize(rows, cols);
}

void BufferPlane::setScrollOffset(double rows, double cols) {
  if (!root().smooth_scroll_) rows = cols = 0;
  scroll_rows_ = std::clamp(rows, 0.0, 0.999);
  scroll_cols_ = std::clamp(cols, 0.0, 0.999);
  if ((scroll_rows_ > 0 || scroll_cols_ > 0) && !overscan_) {
    overscan_ = true;
    resize(getDim().first, getDim().second);
  }
}

void BufferPlane::moveToTop() {
  if (!parent_) return;
  auto & siblings = parent_->children_;
  siblings.erase(std::remove(siblings.begin(), siblings.end(), this), siblings.end());
  siblings.push_back(this);
}

void BufferPlane::putstr(int y, int x, const std::string & s, const TextFace & face) {
  CellBuffer::Style style = style_;
  style.weight = static_cast<uint16_t>(std::clamp(face.weight, 100, 900));
  style.italic = face.slant == TextSlant::ITALIC;
  style.zoom = face.zoom;
  style.zoom_joined = face.zoom_joined;
  local_.write(y, x, s, style);
}

void BufferPlane::putText(int y, int x, int cols, const std::string & text, const TextStyle & style) { putRun(y, x, cols, text, style, nullptr); }

void BufferPlane::putEmphasisedText(int y, int x, int cols, const std::string & text, const TextStyle & style, const TextEmphasis & emphasis) {
  putRun(y, x, cols, text, style, emphasis.ranges.empty() ? nullptr : &emphasis);
}

void BufferPlane::putRun(int y, int x, int cols, const std::string & text, const TextStyle & style, const TextEmphasis * emphasis) {
  if (!root().proportional_text_ || style.font != TextFont::PROPORTIONAL) {
    Plane::putText(y, x, cols, text, style);
    if (!emphasis) return;
    // As cells: the emphasised characters again, bold and in their colour, where the cut and aligned text put them.
    if (cols < 0) cols = std::max(0, getDim().second - x);
    std::string cut = cutToCells(text, cols, style.overflow);
    int gap = std::max(0, cols - utf8::displayWidth(cut));
    int column = style.align == TextAlign::RIGHT ? gap : style.align == TextAlign::CENTER ? gap / 2 : 0;
    std::optional<Color> saved = style_.fg;
    style_.fg = emphasis->fg;
    TextFace bold = style.face;
    bold.weight = kWeightBold;
    for (size_t at = 0; at < cut.size();) {
      size_t next = at + 1;
      while (next < cut.size() && (static_cast<unsigned char>(cut[next]) & 0xC0) == 0x80) next++;
      bool marked = false;
      for (auto & [from, to] : emphasis->ranges) marked = marked || (static_cast<int>(at) >= from && static_cast<int>(at) < to);
      std::string glyph = cut.substr(at, next - at);
      if (marked) putstr(y, x + column, glyph, bold);
      column += utf8::displayWidth(glyph);
      at = next;
    }
    style_.fg = saved;
    return;
  }
  if (cols < 0) cols = std::max(0, getDim().second - x);
  if (cols == 0) return;
  // The box in the plane's own style, as blank cells, each marked with the
  // run: the display draws the text over them, and writing over a cell
  // takes it back.
  putstr(y, x, std::string(static_cast<size_t>(cols), ' '), kPlainFace);
  TextRun run;
  run.text = text;
  run.fg = style_.fg;
  run.weight = std::clamp(style.face.weight, 100, 900);
  run.italic = style.face.slant == TextSlant::ITALIC;
  run.underline = style_.underline;
  run.font = style.font;
  run.overflow = style.overflow;
  run.align = style.align;
  if (emphasis) {
    run.emphasis = emphasis->ranges;
    run.emphasis_fg = emphasis->fg;
  }
  // The same run again (a widget redrawing without an erase) is the same one.
  auto same = [&](const TextRun & o) {
    return o.text == run.text && o.fg == run.fg && o.weight == run.weight && o.italic == run.italic && o.underline == run.underline &&
           o.font == run.font && o.overflow == run.overflow && o.align == run.align && o.emphasis == run.emphasis && o.emphasis_fg == run.emphasis_fg;
  };
  int mark = 0;
  for (size_t i = texts_.size(); i-- > 0 && texts_.size() - i <= 64;) {
    if (same(texts_[i])) {
      mark = static_cast<int>(i) + 1;
      break;
    }
  }
  if (mark == 0) {
    texts_.push_back(std::move(run));
    mark = static_cast<int>(texts_.size());
  }
  for (int c = x; c < x + cols; c++) {
    if (y < 0 || y >= local_.rows() || c < 0 || c >= local_.cols()) continue;
    CellBuffer::Cell cell = local_.at(y, c);
    cell.text_run = mark;
    local_.put(y, c, cell);
  }
}

int BufferPlane::frameRun(std::vector<int> & map, int mark) const {
  if (mark <= 0 || static_cast<size_t>(mark) > texts_.size()) return 0;
  map.resize(texts_.size(), 0);
  int & mapped = map[static_cast<size_t>(mark - 1)];
  if (mapped == 0) {
    const BufferPlane & top = root();
    top.text_runs_.push_back(texts_[static_cast<size_t>(mark - 1)]);
    mapped = static_cast<int>(top.text_runs_.size());
  }
  return mapped;
}

std::unique_ptr<Plane> BufferPlane::createChild() {
  auto child = makeChild();
  if (root().themed_bases_) child->base_bg_ = getStyles().plane_base_bg_color;
  return child;
}

bool BufferPlane::attachImageSlot(const std::shared_ptr<ImageSlotState> & slot, int row, int col, int rows, int cols) {
  for (SlotAttachment & existing : slots_) {
    if (existing.state != slot) continue;
    existing.row = row, existing.col = col, existing.rows = rows, existing.cols = cols;
    slot->setCells(rows, cols);
    return true;
  }
  slots_.push_back(SlotAttachment{ slot, row, col, rows, cols, nextKey() });
  BufferPlane & top = root();
  if (!top.style_snapshot_) top.style_snapshot_ = top.getStyles().snapshot();
  top.live_slots_.push_back(slot);
  slot->setCells(rows, cols);
  slot->setStyle(top.style_snapshot_);
  return true;
}

void BufferPlane::remeasureSlots() {
  BufferPlane & top = root();
  for (const std::weak_ptr<ImageSlotState> & w : top.live_slots_) {
    auto s = w.lock();
    if (!s || s->closed.load(std::memory_order_acquire)) continue;
    const auto [rows, cols] = s->cellsNow();
    s->setGeometry(slotGeometryFor(top, rows, cols));
  }
}

void BufferPlane::restyleSlots() {
  BufferPlane & top = root();
  top.style_snapshot_ = top.getStyles().snapshot();
  auto & live = top.live_slots_;
  live.erase(std::remove_if(live.begin(), live.end(),
                            [&](const std::weak_ptr<ImageSlotState> & w) {
                              auto s = w.lock();
                              if (!s || s->closed.load(std::memory_order_acquire)) return true;
                              s->setStyle(top.style_snapshot_);
                              return false;
                            }),
             live.end());
}

void BufferPlane::detachImageSlot(const ImageSlotState * slot) {
  slots_.erase(std::remove_if(slots_.begin(), slots_.end(), [&](const SlotAttachment & s) { return s.state.get() == slot; }), slots_.end());
}

// The pictures other threads have published, one load of each for the frame. Placed as a picture drawn with
// drawImageAt() is, under a key of the slot's own, but covering no more than the slot's rectangle.
std::vector<BufferPlane::PlacedImage> BufferPlane::loadSlots() const {
  std::vector<PlacedImage> out;
  for (const SlotAttachment & slot : slots_) {
    std::shared_ptr<const Image> image = slot.state->load();
    if (!image || slot.rows <= 0 || slot.cols <= 0) continue;
    PlacedImage placed;
    placed.row = slot.row;
    placed.col = slot.col;
    placed.image = std::move(image);
    placed.key = slot.key;
    placed.max_rows = slot.rows;
    placed.max_cols = slot.cols;
    out.push_back(std::move(placed));
  }
  return out;
}

void BufferPlane::drawBorder() {
  auto [rows, cols] = getDim();
  if (rows < 2 || cols < 2) return;
  std::string horizontal;
  for (int c = 0; c < cols - 2; c++) horizontal += "─";
  putstr(0, 0, "╭" + horizontal + "╮");
  putstr(rows - 1, 0, "╰" + horizontal + "╯");
  for (int r = 1; r < rows - 1; r++) {
    putstr(r, 0, "│");
    putstr(r, cols - 1, "│");
  }
}

void BufferPlane::refresh() {
  BufferPlane & top = root();
  if (!top.target_) return;
  top.target_->clear(0, 0, top.target_->rows(), top.target_->cols());
  top.placements_.clear();
  top.layers_.clear();
  top.elevations_.clear();
  top.text_runs_.clear();
  top.mouse_cursors_.clear();
  top.borders_.clear();
  top.hit_areas_.clear();
  // Lower planes first, whatever their place in the tree; planes of one
  // height in tree order (a parent before its children).
  std::vector<Paint> paints;
  // The areas made so far that have a border, which a plane painted after them may cover.
  std::vector<size_t> bordered_areas;
  top.collect(paints, 0, 0, 0, 0, top.target_->rows(), top.target_->cols(), 0.0f);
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
    p.plane->compose(*top.target_, p.row, p.col, p.clip_row, p.clip_col, p.clip_rows, p.clip_cols, p.elevation);
    // A bordered plane painted before this one is covered where this one shows content: all of the overlap if it is
    // raised, else the cells that are not blank.
    if (inside && p.plane->covers_borders_) {
      for (size_t index : bordered_areas) {
        ElevatedArea & under = top.elevations_[index];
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
    if (owner) top.hit_areas_.push_back(HitArea{ r0, c0, r1 - r0, c1 - c0, owner, owner->life() });
    if (p.plane->mouse_cursor_ != MouseCursor::INHERIT) {
      top.mouse_cursors_.push_back(CursorArea{ r0, c0, r1 - r0, c1 - c0, p.plane->mouse_cursor_ });
    }
    const bool has_area = elevated && p.plane->elevation_area_;
    if (has_area) {
      top.elevations_.push_back(ElevatedArea{ r0, c0, r1 - r0, c1 - c0, p.elevation, p.plane->name_, top.layers_.size(), p.plane->casts_shadow_, 0.0, 0.0, p.plane->corner_radius_, corner_bg, p.plane->scrim_, p.plane->see_through_ });
    }
    if (bordered) {
      // The border goes with the plane's area, or is an area of its own that casts nothing.
      if (!has_area) top.elevations_.push_back(ElevatedArea{ r0, c0, r1 - r0, c1 - c0, p.elevation, p.plane->name_, top.layers_.size(), false, 0.0, 0.0, p.plane->corner_radius_, corner_bg, false, p.plane->see_through_ });
      ElevatedArea & area = top.elevations_.back();
      area.border_px = p.plane->border_px_;
      area.border_color = p.plane->border_color_;
      area.border_alpha = p.plane->border_alpha_;
      bordered_areas.push_back(top.elevations_.size() - 1);
    }
  }
  top.collectLifts(*top.target_, top.layers_.size());

  // A slot whose picture lies under an active backdrop is paused for as long as it does (ImageSlot::
  // setPauseUnderBackdrop()): the picture is in the cells set aside under it.
  std::vector<uint64_t> covered;
  for (const BackdropLayer & layer : top.layers_) {
    if (!layer.backdrop.active()) continue;
    for (int r = 0; r < layer.cells.rows(); r++) {
      for (int c = 0; c < layer.cells.cols(); c++) {
        const int image = layer.cells.at(r, c).image;
        if (image > 0 && static_cast<size_t>(image) <= top.placements_.size()) covered.push_back(top.placements_[static_cast<size_t>(image - 1)].key);
      }
    }
  }
  std::sort(covered.begin(), covered.end());
  for (const Paint & p : paints) {
    for (const SlotAttachment & slot : p.plane->slots_) {
      if (slot.state->pause_under_backdrop.load(std::memory_order_acquire)) slot.state->setPaused(std::binary_search(covered.begin(), covered.end(), slot.key));
    }
  }
}

// The lifted cells of `out` still showing, as rectangles: a run of one height
// in a row, with the same run right below it while that one joins it. `layer`
// is the layer `out` is (or will be) set aside as: the cells of a layer stand
// above the base just as the frame's do.
void BufferPlane::collectLifts(const CellBuffer & out, size_t layer, int row0, int col0, float base, double shift_row, double shift_col,
                               int max_rows, int max_cols) const {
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

void BufferPlane::collect(std::vector<Paint> & paints, int row, int col, int clip_row, int clip_col, int clip_rows, int clip_cols,
                          float base) const {
  if (!visible_) return;
  float height = base + elevation_;
  paints.push_back(Paint{ this, row, col, clip_row, clip_col, clip_rows, clip_cols, height });
  // Children are clipped to the plane's own rectangle.
  int plane_rows = std::min(local_.rows(), getDim().first), plane_cols = std::min(local_.cols(), getDim().second);
  int row_lo = std::max(clip_row, row), row_hi = std::min(clip_row + clip_rows, row + plane_rows);
  int col_lo = std::max(clip_col, col), col_hi = std::min(clip_col + clip_cols, col + plane_cols);
  if (row_lo >= row_hi || col_lo >= col_hi) return;
  for (const BufferPlane * child : children_) {
    child->collect(paints, row + child->getPosition().first, col + child->getPosition().second, row_lo, col_lo, row_hi - row_lo,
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

void BufferPlane::compose(CellBuffer & out, int row, int col, int clip_row, int clip_col, int clip_rows, int clip_cols, float height) const {
  if (!visible_) return;
  const BufferPlane & top = root();
  // What this plane shows as pictures: its own, and the latest of each slot (loaded once here, for both of the
  // ways below to place).
  std::vector<PlacedImage> combined;
  const std::vector<PlacedImage> & shown_images = [&]() -> const std::vector<PlacedImage> & {
    if (slots_.empty()) return images_;
    combined = images_;
    for (PlacedImage & slot_image : loadSlots()) combined.push_back(std::move(slot_image));
    return combined;
  }();
  // The plane's own rectangle, inside the clip.
  int plane_rows = std::min(local_.rows(), getDim().first), plane_cols = std::min(local_.cols(), getDim().second);
  int row_lo = std::max(clip_row, row), row_hi = std::min(clip_row + clip_rows, row + plane_rows);
  int col_lo = std::max(clip_col, col), col_hi = std::min(clip_col + clip_cols, col + plane_cols);
  // A plane shifted by a fraction of a cell is the display's to draw: what is
  // composed below it is set aside, with the plane's cells, as a layer.
  if ((scroll_rows_ > 0 || scroll_cols_ > 0 || ((band_ || blended()) && top.smooth_scroll_)) && row_lo < row_hi && col_lo < col_hi && row_lo == row && col_lo == col) {
    // A parent's edge may cut off the row or column a smoothly scrolled plane keeps beyond its area: the layer is what shows.
    const int shown_rows = row_hi - row, shown_cols = col_hi - col;
    ScrollContent content;
    content.cells = local_;
    {
      std::vector<int> map;
      for (int r = 0; r < content.cells.rows(); r++) {
        for (int c = 0; c < content.cells.cols(); c++) {
          int mark = content.cells.at(r, c).text_run;
          if (mark <= 0) continue;
          CellBuffer::Cell cell = content.cells.at(r, c);
          cell.text_run = frameRun(map, mark);
          content.cells.put(r, c, cell);
        }
      }
    }
    if (base_bg_) {
      for (int r = 0; r < content.cells.rows(); r++) {
        for (int c = 0; c < content.cells.cols(); c++) {
          if (!CellBuffer::isBlank(content.cells.at(r, c))) continue;
          CellBuffer::Cell filled;
          filled.bg = base_bg_;
          content.cells.put(r, c, filled);
        }
      }
    }
    // The pictures the plane shows, marked over their cells (positions are the plane's own).
    {
      int cell_h = top.cell_px_h_, cell_w = top.cell_px_w_;
      for (const PlacedImage & placed : shown_images) {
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
        placement.index = static_cast<int>(top.placements_.size());
        top.placements_.push_back(placement);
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
    top.collectLifts(content.cells, top.layers_.size(), row, col, height, scroll_rows_, scroll_cols_, shown_rows, shown_cols);
    content.row = row;
    content.col = col;
    content.rows = shown_rows;
    content.cols = shown_cols;
    content.shift_rows = scroll_rows_;
    content.shift_cols = scroll_cols_;
    content.band = band_;
    content.elevation = height;
    content.blend = blend_;
    content.blend_alpha = blend_alpha_;
    top.collectLifts(out, top.layers_.size());
    top.layers_.push_back(BackdropLayer{ setAside(out), Backdrop{}, row, col, shown_rows, shown_cols, std::move(content) });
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
        const Backdrop & b = local_.at(r - row, c - col).backdrop;
        if (!b.active()) continue;
        if (!found) found = &b;
        r_min = std::min(r_min, r), r_max = std::max(r_max, r + 1);
        c_min = std::min(c_min, c), c_max = std::max(c_max, c + 1);
      }
    }
    if (found) {
      top.collectLifts(out, top.layers_.size());
      top.layers_.push_back(BackdropLayer{ setAside(out), *found, r_min, c_min, r_max - r_min, c_max - c_min, std::nullopt });
      // The borders of what lies under the backdrop are placed over the whole frame, so they would show
      // sharp through the blur: they go where it covers them.
      for (int r = r_min; r < r_max; r++) {
        for (int c = c_min; c < c_max; c++) {
          if (local_.at(r - row, c - col).backdrop.active()) top.coverBorders(r, c);
        }
      }
    }
  }
  std::vector<int> run_map;
  for (int r = row_lo; r < row_hi; r++) {
    for (int c = col_lo; c < col_hi; c++) {
      const CellBuffer::Cell * shown = &local_.at(r - row, c - col);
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
        if (base_bg_) {
          CellBuffer::Cell below = out.at(r, c);
          below.bg = base_bg_;
          below.lift = 0.0f;
          out.put(r, c, below);
          top.coverBorders(r, c);
        }
        continue;
      }
      // A blended plane tints what is below with the colour its cell sets.
      if (blended()) {
        if (!cell.bg || cell.continuation) continue;
        CellBuffer::Cell tinted = out.at(r, c);
        if (tinted.image > 0) continue;
        tinted.bg = blendColors(blend_, tinted.bg.value_or(top.default_bg_), *cell.bg, blend_alpha_);
        tinted.fg = blendColors(blend_, tinted.fg.value_or(top.default_fg_), *cell.bg, blend_alpha_);
        tinted.bg_blend = tinted.fg_contrast = false;
        out.put(r, c, tinted);
        continue;
      }
      // A double-width character is drawn whole or not at all.
      if (cell.continuation && c - 1 < col_lo) continue;
      if (c + 1 < col + local_.cols() && local_.at(r - row, c + 1 - col).continuation && c + 1 >= col_hi) continue;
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
      if (cell.text_run > 0) put.text_run = frameRun(run_map, cell.text_run);
      out.put(r, c, put);
      top.coverBorders(r, c);
    }
  }
  // A band the display cannot draw by parts of a cell is laid over the whole
  // cells it reaches: their colours blended, text included.
  if (band_ && !top.smooth_scroll_) {
    const Band & band = *band_;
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
  for (const PlacedImage & placed : shown_images) {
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
    placement.index = static_cast<int>(top.placements_.size());
    top.placements_.push_back(placement);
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
        top.coverBorders(r, c);
      }
    }
  }
}

void BufferPlane::coverBorders(int row, int col) const {
  if (borders_.empty()) return;
  for (size_t i = borders_.size(); i-- > 0;) {
    if (borders_[i].row == row && borders_[i].col == col) borders_.erase(borders_.begin() + static_cast<std::ptrdiff_t>(i));
  }
}

// The edges GTK draws for the band's border, by whole cells: the pieces bandBorder() makes in units of
// a cell, so the skipped span and the sides come out the same. Width and radius are not used.
void BufferPlane::addBandBorders(const Band & band, int row, int col, int row_lo, int row_hi, int col_lo, int col_hi) const {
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
  for (const auto & [at, mask] : edges) root().borders_.push_back(CellBorder{ at.first, at.second, mask, band.border_color });
}

bool BufferPlane::pixelSize(int & height, int & width) const {
  const BufferPlane & top = root();
  if (top.cell_px_h_ <= 0 || top.cell_px_w_ <= 0) return false;
  height = getDim().first * top.cell_px_h_;
  width = getDim().second * top.cell_px_w_;
  return height > 0 && width > 0;
}

bool BufferPlane::cellPixelSize(int & height, int & width) const {
  const BufferPlane & top = root();
  if (top.cell_px_h_ <= 0 || top.cell_px_w_ <= 0) return false;
  height = top.cell_px_h_;
  width = top.cell_px_w_;
  return true;
}

void BufferPlane::drawImage(const std::vector<uint32_t> & pixels, int width, int height, uint64_t id) {
  // A whole-plane image replaces any others.
  images_.erase(std::remove_if(images_.begin(), images_.end(), [](const PlacedImage & p) { return p.row != 0 || p.col != 0; }), images_.end());
  drawImageAt(0, 0, pixels, width, height, id);
}

// Puts the image `fresh` makes at (row, col): the same picture again at the same place keeps its version
// and key (`equal` says so), a picture the plane showed before its last erase() is the same image moved.
void BufferPlane::placeImage(int row, int col, uint64_t identity, bool explicit_id, int clip_top, int clip_bottom,
                             const std::function<bool(const PlacedImage &)> & equal, const std::function<std::shared_ptr<Image>()> & fresh) {
  // The same picture again at the same place keeps its version and key, so
  // it is not sent again; other pixels there are the slot's image changed.
  for (PlacedImage & placed : images_) {
    if (placed.row != row || placed.col != col) continue;
    placed.clip_top = clip_top;
    placed.clip_bottom = clip_bottom;
    placed.identity = identity;
    placed.explicit_id = explicit_id;
    if (!equal(placed)) placed.image = fresh();
    return;
  }
  // A picture the plane showed before its last erase() is the same image,
  // wherever it is drawn now.
  for (auto it = erased_images_.begin(); it != erased_images_.end(); ++it) {
    if (it->identity != identity || it->explicit_id != explicit_id) continue;
    PlacedImage placed = *it;
    erased_images_.erase(it);
    placed.row = row;
    placed.col = col;
    placed.clip_top = clip_top;
    placed.clip_bottom = clip_bottom;
    if (!equal(placed)) placed.image = fresh();
    images_.push_back(std::move(placed));
    return;
  }
  images_.push_back(PlacedImage{row, col, fresh(), nextKey(), identity, explicit_id, clip_top, clip_bottom});
}

void BufferPlane::drawImageAt(int row, int col, const std::vector<uint32_t> & pixels, int width, int height, uint64_t id, int clip_top,
                              int clip_bottom) {
  if (width <= 0 || height <= 0 || pixels.size() < static_cast<size_t>(width) * static_cast<size_t>(height)) return;
  size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
  bool explicit_id = id != 0;
  uint64_t identity = id;
  if (!explicit_id) {
    // FNV-1a over the size and the pixels.
    identity = 14695981039346656037ull;
    auto mix = [&](uint64_t v) { identity = (identity ^ v) * 1099511628211ull; };
    mix(static_cast<uint64_t>(width));
    mix(static_cast<uint64_t>(height));
    for (size_t i = 0; i < count; i++) mix(pixels[i]);
  }
  auto equal = [&](const PlacedImage & placed) {
    return placed.image->width == width && placed.image->height == height && !placed.image->isHdr() &&
           std::equal(placed.image->pixels.begin(), placed.image->pixels.end(), pixels.begin());
  };
  auto fresh = [&]() {
    auto image = std::make_shared<Image>();
    image->width = width;
    image->height = height;
    image->pixels.assign(pixels.begin(), pixels.begin() + static_cast<long>(count));
    image->version = nextImageVersion();
    return image;
  };
  placeImage(row, col, identity, explicit_id, clip_top, clip_bottom, equal, fresh);
}

void BufferPlane::drawHdrImage(const std::vector<float> & rgba, int width, int height, uint64_t id, float scale, float peak) {
  // A whole-plane image replaces any others, as drawImage() does.
  images_.erase(std::remove_if(images_.begin(), images_.end(), [](const PlacedImage & p) { return p.row != 0 || p.col != 0; }), images_.end());
  drawHdrImageAt(0, 0, rgba, width, height, id, INT_MIN, INT_MAX, scale, peak);
}

void BufferPlane::drawHdrImageAt(int row, int col, const std::vector<float> & rgba, int width, int height, uint64_t id, int clip_top,
                                 int clip_bottom, float scale, float peak) {
  if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
  if (!(peak >= 0.0f) || !std::isfinite(peak)) peak = 0.0f;
  size_t count = static_cast<size_t>(std::max(width, 0)) * static_cast<size_t>(std::max(height, 0)) * 4;
  if (width <= 0 || height <= 0 || rgba.size() < count) return;
  bool explicit_id = id != 0;
  uint64_t identity = id;
  if (!explicit_id) {
    identity = 14695981039346656037ull;
    auto mix = [&](uint64_t v) { identity = (identity ^ v) * 1099511628211ull; };
    mix(static_cast<uint64_t>(width));
    mix(static_cast<uint64_t>(height));
    for (size_t i = 0; i < count; i++) {
      uint32_t bits;
      std::memcpy(&bits, &rgba[i], sizeof bits);
      mix(bits);
    }
    uint32_t bits;
    std::memcpy(&bits, &scale, sizeof bits);
    mix(bits);
  }
  auto equal = [&](const PlacedImage & placed) {
    return placed.image->width == width && placed.image->height == height && placed.image->isHdr() && placed.image->hdr_scale == scale &&
           placed.image->hdr_peak == peak && std::memcmp(placed.image->hdr.data(), rgba.data(), count * sizeof(float)) == 0;
  };
  auto fresh = [&]() {
    auto image = std::make_shared<Image>();
    image->width = width;
    image->height = height;
    image->hdr.assign(rgba.begin(), rgba.begin() + static_cast<long>(count));
    image->hdr_scale = scale;
    image->hdr_peak = peak;
    image->version = nextImageVersion();
    return image;
  };
  placeImage(row, col, identity, explicit_id, clip_top, clip_bottom, equal, fresh);
}

void BufferPlane::drawSharedImageAt(int row, int col, ImageKey key, int width, int height, const std::function<std::vector<uint32_t>()> & render,
                                    int clip_top, int clip_bottom) {
  placeShared(row, col, 0, 0, key, width, height, render, clip_top, clip_bottom);
}

void BufferPlane::drawSharedImageFitted(int row, int col, int rows, int cols, ImageKey key, int width, int height,
                                        const std::function<std::vector<uint32_t>()> & render, int clip_top, int clip_bottom) {
  if (rows <= 0 || cols <= 0 || root().cell_px_h_ <= 0 || root().cell_px_w_ <= 0) return;  // no pictures here
  placeShared(row, col, rows, cols, key, width, height, render, clip_top, clip_bottom);
}

void BufferPlane::placeShared(int row, int col, int fit_rows, int fit_cols, ImageKey key, int width, int height,
                              const std::function<std::vector<uint32_t>()> & render, int clip_top, int clip_bottom) {
  if (!key.valid() || width <= 0 || height <= 0) return;
  const bool fitted = fit_rows > 0 && fit_cols > 0;
  // The picture of this key, made once for the whole tree.
  auto picture = [&]() {
    auto & registry = root().shared_images_;
    auto id = std::make_tuple(std::string(key.kind), key.id, width, height, fit_rows, fit_cols);
    auto it = registry.find(id);
    if (it != registry.end()) return it->second;
    // Bounded: a dial dragged through every value makes a picture for each. The places showing one keep it.
    if (registry.size() >= kSharedPictureLimit) registry.clear();
    std::vector<uint32_t> pixels = render();
    if (pixels.size() < static_cast<size_t>(width) * static_cast<size_t>(height)) return std::shared_ptr<Image>();
    auto image = std::make_shared<Image>();
    image->width = width;
    image->height = height;
    image->pixels = std::move(pixels);
    if (fitted) {
      // The display stretches a picture over its cells, so the box's proportions are given to the picture: it is
      // centred in transparent margins, and nothing is resampled here.
      const long long box_w = static_cast<long long>(fit_cols) * root().cell_px_w_, box_h = static_cast<long long>(fit_rows) * root().cell_px_h_;
      int w = width, h = height;
      if (static_cast<long long>(width) * box_h > static_cast<long long>(height) * box_w) h = static_cast<int>((static_cast<long long>(width) * box_h + box_w - 1) / box_w);
      else w = static_cast<int>((static_cast<long long>(height) * box_w + box_h - 1) / box_h);
      if (w != width || h != height) {
        std::vector<uint32_t> padded(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
        const int x0 = (w - width) / 2, y0 = (h - height) / 2;
        for (int y = 0; y < height; y++)
          std::copy_n(image->pixels.begin() + static_cast<long>(y) * width, width, padded.begin() + static_cast<long>(y0 + y) * w + x0);
        image->pixels = std::move(padded);
        image->width = w;
        image->height = h;
      }
      image->rows = fit_rows;
      image->cols = fit_cols;
    }
    image->version = nextImageVersion();
    registry.emplace(id, image);
    return image;
  };
  // Identity for the plane's own bookkeeping: the key, folded.
  uint64_t identity = 14695981039346656037ull;
  auto mix = [&](uint64_t v) { identity = (identity ^ v) * 1099511628211ull; };
  for (const char * c = key.kind; *c; c++) mix(static_cast<uint64_t>(static_cast<unsigned char>(*c)));
  mix(key.id);
  mix(static_cast<uint64_t>(width));
  mix(static_cast<uint64_t>(height));
  mix(static_cast<uint64_t>(fit_rows));
  mix(static_cast<uint64_t>(fit_cols));
  auto same = [&](const PlacedImage & placed) {
    if (!placed.shared.valid() || !(placed.shared == key) || !placed.image) return false;
    if (fitted) return placed.image->rows == fit_rows && placed.image->cols == fit_cols && placed.image->stretched();
    return placed.image->width == width && placed.image->height == height && !placed.image->stretched();
  };
  for (PlacedImage & placed : images_) {
    if (placed.row != row || placed.col != col) continue;
    placed.clip_top = clip_top;
    placed.clip_bottom = clip_bottom;
    if (same(placed)) return;
    if (auto image = picture()) {
      placed.image = image;
      placed.shared = key;
      placed.identity = identity;
      placed.explicit_id = true;
    }
    return;
  }
  for (auto it = erased_images_.begin(); it != erased_images_.end(); ++it) {
    if (!same(*it)) continue;
    PlacedImage placed = *it;
    erased_images_.erase(it);
    placed.row = row;
    placed.col = col;
    placed.clip_top = clip_top;
    placed.clip_bottom = clip_bottom;
    images_.push_back(std::move(placed));
    return;
  }
  if (auto image = picture()) {
    PlacedImage placed;
    placed.row = row;
    placed.col = col;
    placed.image = image;
    placed.key = nextKey();
    placed.identity = identity;
    placed.explicit_id = true;
    placed.clip_top = clip_top;
    placed.clip_bottom = clip_bottom;
    placed.shared = key;
    images_.push_back(std::move(placed));
  }
}

std::pair<int, int> BufferPlane::screenPosition() const {
  auto [y, x] = getPosition();
  if (!parent_) return {y, x};
  auto [py, px] = parent_->screenPosition();
  return {py + y, px + x};
}

PlaneInfo BufferPlane::describe() const {
  PlaneInfo info;
  info.name = name_;
  std::tie(info.y, info.x) = getPosition();
  std::tie(info.rows, info.cols) = getDim();
  info.visible = visible_;
  info.elevation = elevation_;
  info.mouse_cursor = mouse_cursor_;
  info.reader = editor_ != nullptr;
  for (const BufferPlane * child : children_) info.children.push_back(child->describe());
  return info;
}

bool BufferPlane::shown() const {
  return visible_ && (!parent_ || parent_->shown());
}

std::optional<std::pair<int, int>> BufferPlane::cursorPosition() const {
  const BufferPlane * reader = root().active_reader_;
  if (!reader || !reader->reader_plane_ || !reader->reader_plane_->shown()) return std::nullopt;
  auto [y, x] = reader->reader_plane_->screenPosition();
  return std::pair(y, x + reader->reader_cursor_);
}

// The reader.

void BufferPlane::showReader(const std::string & prompt, int y, int x, int rows, int cols, const std::string & initial_text,
                             std::optional<Color> text_color) {
  if (editor_) return;
  // Whatever was on the row (a longer earlier message) goes, from the
  // field's column on.
  int erase_x = x == -1 ? 0 : x;
  local_.clear(y, erase_x, 1, std::max(getDim().second - erase_x, 1));
  // The prompt is set in the display's proportional face (cells where the display has none); the field starts after it.
  int prompt_cols = 0;
  if (!prompt.empty()) {
    const TextStyle style{TextFont::PROPORTIONAL, TextOverflow::CLIP, kPlainFace, TextAlign::LEFT};
    prompt_cols = std::max(1, static_cast<int>(std::ceil(textWidth(prompt, style.face))));
    prompt_cols = std::min(prompt_cols, std::max(getDim().second - 1, 1));
    putText(y, 0, prompt_cols, prompt, style);
  }
  reader_x_ = x == -1 ? prompt_cols : x;
  auto [plane_rows, plane_cols] = getDim();
  int reader_rows = rows == -1 ? plane_rows : rows;
  int reader_cols = cols == -1 ? std::max(1, plane_cols - reader_x_) : std::max(1, cols);
  reader_color_ = text_color.value_or(getStyles().reader_text_color);
  reader_plane_ = makeChild();
  reader_plane_->mouse_cursor_ = MouseCursor::TEXT;
  reader_plane_->move(y, reader_x_);
  reader_plane_->resize(std::max(1, reader_rows), reader_cols);
  editor_ = std::make_unique<TextField>();
  editor_->setText(initial_text);
  root().active_reader_ = this;
  drawReader();
}

void BufferPlane::drawReader() {
  if (!editor_ || !reader_plane_) return;
  BufferPlane & p = *reader_plane_;
  p.erase();
  p.style_ = CellBuffer::Style{};
  p.style_.fg = reader_color_;
  if (reader_backdrop_) {
    p.style_.bg = *reader_backdrop_;
    p.putstr(0, 0, std::string(static_cast<size_t>(p.getDim().second), ' '));
  }
  reader_cursor_ = editor_->draw(p, 0, 0, p.getDim().second).cursor_column;
}

void BufferPlane::setReaderBackdrop(const Color & c) {
  reader_backdrop_ = c;
  drawReader();
}

std::string BufferPlane::closeReader() {
  std::string text = editor_ ? editor_->text() : "";
  if (root().active_reader_ == this) root().active_reader_ = nullptr;
  editor_.reset();
  reader_backdrop_.reset();
  reader_plane_.reset();
  indicator_.reset();
  return text;
}

void BufferPlane::setReaderContents(const std::string & text) {
  if (!editor_) return;
  editor_->setText(text);
  drawReader();
}

void BufferPlane::insertReaderText(const std::string & text) {
  if (!editor_) return;
  editor_->paste(text);
  drawReader();
}

bool BufferPlane::insertIntoReader(const std::string & text) {
  BufferPlane * reader = root().active_reader_;
  if (!reader) return false;
  reader->insertReaderText(text);
  return true;
}

void BufferPlane::showReaderIndicator(int x, const std::string & s) {
  if (!editor_) return;
  if (!indicator_) {
    indicator_ = makeChild();
    indicator_->setElevation(getStyles().theme.elevation.overlay);
    indicator_->resize(1, kIndicatorCols);
    indicator_->style_.fg = Color(0xff, 0xff, 0xff);
  }
  indicator_->move(0, reader_x_ + x);
  indicator_->erase();
  indicator_->putstr(0, 0, s);
  indicator_->moveToTop();
}

bool BufferPlane::offerKey(const KeyDown & e) {
  if (editor_) {
    editor_->key(e);
    drawReader();
    return true;
  }
  return false;
}

}  // namespace cellui

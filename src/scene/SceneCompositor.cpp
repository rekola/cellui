#include "SceneCompositor.h"
#include "GraphicsRasterizer.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <map>
#include <numbers>

#include "RoundedBox.h"

namespace cellui::scene {

namespace {

// Half and half, in linear light.
Color average(const Color & a, const Color & b) { return a.mix(b, 0.5f); }

// Three parts white or black (whichever stands out against `bg`) to one part `fg`, in linear light.
Color contrasting(const Color & fg, const Color & bg) {
  constexpr float kDarkBackground = 0.15f;
  Color extreme = bg.luminance() < kDarkBackground ? Color(255, 255, 255) : Color(0, 0, 0);
  return extreme.mix(fg, 0.25f);
}

// A row of a picture's clip counted from the first one shown; the ends of the range mean none.
int fromFirst(int row, int first) { return row == INT_MIN || row == INT_MAX ? row : row - first; }

}  // namespace

int SceneCompositor::frameRun(const View & view, std::vector<int> & map, int mark, int row, int col) {
  if (mark <= 0 || static_cast<size_t>(mark) > (*view.texts).size()) return 0;
  map.resize((*view.texts).size(), 0);
  int & mapped = map[static_cast<size_t>(mark - 1)];
  if (mapped == 0) {
    frame_.text_runs.push_back((*view.texts)[static_cast<size_t>(mark - 1)]);
    auto & run = frame_.text_runs.back();
    run.box_row += row - view.first;
    run.box_col += col - view.first_col;
    mapped = static_cast<int>(frame_.text_runs.size());
  }
  return mapped;
}

SceneFrame SceneCompositor::compose(const std::vector<NodeInfo> & nodes, const Display & display, Glide::TimePoint now) {
  if (display_.hdr != display.hdr || display_.style != display.style || display_.cell_height != display.cell_height ||
      display_.cell_width != display.cell_width || display_.default_bg != display.default_bg) graphics_cache_.clear();
  std::erase_if(graphics_cache_, [](const auto & entry) { return entry.first.recording.expired(); });
  for (auto & [recording, cached] : graphics_cache_) cached.used = false;
  display_ = display;
  outside_lifts_.clear();
  raised_ = false;
  hatch_images_ = std::move(hatch_used_);
  hatch_used_.clear();
  frame_ = SceneFrame{};
  frame_.cells = CellBuffer(display.size.rows, display.size.cols);
  CellBuffer & target = frame_.cells;
  // A view for each node, its children in the order they are drawn: by `order`, then creation.
  std::unordered_map<uint64_t, View> views;
  for (const NodeInfo & info : nodes) {
    View & view = views[info.id];
    view.info = &info;
    view.shift_rows = info.scroll.rows;
    view.shift_cols = info.scroll.cols;
    if (info.scroll.glide) {
      const auto & [rows, cols, revision] = *info.scroll.glide;
      const double row = rows.at(now) - rows.origin, col = cols.at(now) - cols.origin;
      view.glides = true;
      view.first = static_cast<int>(std::floor(row));
      view.first_col = static_cast<int>(std::floor(col));
      view.shift_rows = row - view.first;
      view.shift_cols = col - view.first_col;
    }
    if (!info.effects.bands.empty()) {
      view.band = info.effects.bands.front();
      if (view.band->row_glide) view.band->row = view.band->row_glide->at(now);
    }
    if (const auto * grid = std::get_if<std::shared_ptr<const CellGrid>>(&info.content); grid && *grid) {
      view.grid = grid->get();
      view.texts = &(*grid)->runs();
    } else {
      static const std::vector<TextRun> none;
      view.texts = &none;
      // A CellSlot can publish Graphics just as it publishes a cell grid.
      // The selected backend's renderer produces the cells here, before
      // the usual scene clipping and composition.
      if (info.shown && info.effects.writer && cell_renderer_) {
        if (const auto * graphics = std::get_if<GraphicsContent>(&info.content); graphics && graphics->recording) {
          if (auto rendered = graphicsCells(*graphics)) view.grid = rendered.get();
        }
      }
    }
  }
  for (auto & [id, view] : views) {
    std::vector<uint64_t> kids = view.info->children;
    std::stable_sort(kids.begin(), kids.end(), [&](uint64_t a, uint64_t b) { return views.at(a).info->order < views.at(b).info->order; });
    for (uint64_t kid : kids) (views.at(kid).info->effects.picture ? view.pictures : view.children).push_back(&views.at(kid));
  }
  auto root = std::find_if(nodes.begin(), nodes.end(), [](const NodeInfo & n) { return n.parent == 0; });
  if (root == nodes.end()) {
    pruneGraphicsCache();
    return std::move(frame_);
  }
  std::vector<Paint> paints;
  // The areas made so far that have a border, which a view painted after them may cover.
  std::vector<size_t> bordered_areas;
  collect(views.at(root->id), paints, 0, 0, 0, 0, target.rows(), target.cols(), 0.0f);
  // The slots on a view that is composed: the frame takes what they hold.
  for (const Paint & p : paints) {
    if (const auto & glide = p.view->info->scroll.glide) {
      frame_.scrolls.push_back({p.view->info->id, glide->rows.at(now), glide->cols.at(now), glide->revision});
      frame_.moving |= glide->moving(now);
    }
    if (p.view->band && p.view->band->row_glide) frame_.moving |= p.view->band->row != p.view->band->row_glide->to;
    const Effects & effects = p.view->info->effects;
    if (effects.writer && effects.writer_key != 0) frame_.slots.push_back(effects.writer_key);
    for (const View * pic : p.view->pictures) {
      if (!pic->info->effects.picture || !pic->info->effects.picture->slot) continue;
      const uint64_t key = pic->info->effects.picture->key;
      frame_.slots.push_back(key);
    }
  }
  std::stable_sort(paints.begin(), paints.end(), [](const Paint & a, const Paint & b) { return a.elevation < b.elevation; });
  for (const Paint & p : paints) {
    bool elevated = p.elevation > 0.0f;
    const bool owner = p.view->info->effects.hit && p.view->info->tag != 0;
    auto [rows, cols] = std::pair(p.view->info->size.rows, p.view->info->size.cols);
    int r0 = std::max(p.clip_row, p.row), r1 = std::min(p.clip_row + p.clip_rows, p.row + rows);
    int c0 = std::max(p.clip_col, p.col), c1 = std::min(p.clip_col + p.clip_cols, p.col + cols);
    bool inside = r0 < r1 && c0 < c1;
    if (auto caret = p.view->info->caret; caret && inside) {
      caret->row -= p.view->first;
      caret->col -= p.view->first_col;
      // Check in local coordinates before translating, including ancestor clipping.
      if (caret->row >= r0 - p.row && caret->row < r1 - p.row &&
          caret->col >= c0 - p.col && caret->col < c1 - p.col) {
        frame_.caret = Caret{p.row + caret->row, p.col + caret->col, caret->shape};
      }
    }
    // Preserve the outline outside the display, but respect actual ancestor
    // boundaries. The root is the viewport, not a physical clipping edge.
    int outline_r0 = p.row, outline_c0 = p.col;
    int outline_r1 = p.row + rows, outline_c1 = p.col + cols;
    int ancestor_row = p.row, ancestor_col = p.col;
    const NodeInfo * node = p.view->info;
    while (node->parent != 0) {
      ancestor_row -= node->position.row;
      ancestor_col -= node->position.col;
      const View & ancestor = views.at(node->parent);
      node = ancestor.info;
      if (node->parent == 0) break;
      outline_r0 = std::max(outline_r0, ancestor_row);
      outline_c0 = std::max(outline_c0, ancestor_col);
      outline_r1 = std::min(outline_r1, ancestor_row + std::min(ancestor.rows(), node->size.rows));
      outline_c1 = std::min(outline_c1, ancestor_col + std::min(ancestor.cols(), node->size.cols));
    }
    // What lies under the corners, before this view covers it.
    std::array<std::optional<Color>, 4> corner_bg{};
    if (elevated && inside && p.view->info->effects.corner_radius_px > 0) {
      const int rs[2] = { outline_r0, outline_r1 - 1 }, cs[2] = { outline_c0, outline_c1 - 1 };
      for (int k = 0; k < 4; k++) {
        const int r = rs[k / 2], col = cs[k % 2];
        if (r >= r0 && r < r1 && col >= c0 && col < c1)
          corner_bg[static_cast<size_t>(k)] = target.at(r, col).bg;
      }
    }
    outline_r0_ = outline_r0;
    outline_c0_ = outline_c0;
    outline_r1_ = outline_r1;
    outline_c1_ = outline_c1;
    composeNode(*p.view, target, p.row, p.col, p.clip_row, p.clip_col, p.clip_rows, p.clip_cols, p.elevation);
    // A bordered view painted before this one is covered where this one shows content: all of the overlap if it is
    // raised, else the cells that are not blank.
    if (inside && p.view->info->effects.covers_borders) {
      for (size_t index : bordered_areas) {
        ElevatedArea & under = frame_.elevations[index];
        int or0 = std::max(r0, under.row), or1 = std::min(r1, under.row + under.rows);
        int oc0 = std::max(c0, under.col), oc1 = std::min(c1, under.col + under.cols);
        if (or0 >= or1 || oc0 >= oc1) continue;
        int lo_r = or1, hi_r = or0, lo_c = oc1, hi_c = oc0;
        for (int r = or0; r < or1; r++) {
          for (int c = oc0; c < oc1; c++) {
            int lr = r - p.row, lc = c - p.col;
            if (!elevated && (lr < 0 || lc < 0 || lr >= p.view->rows() || lc >= p.view->cols() || CellBuffer::isBlank(p.view->at(lr, lc)))) continue;
            lo_r = std::min(lo_r, r);
            hi_r = std::max(hi_r, r + 1);
            lo_c = std::min(lo_c, c);
            hi_c = std::max(hi_c, c + 1);
          }
        }
        if (lo_r < hi_r && lo_c < hi_c) under.covers.push_back({ lo_r, lo_c, hi_r - lo_r, hi_c - lo_c });
      }
    }
    const bool bordered = p.view->info->effects.border && p.view->info->effects.border->px > 0 && p.view->info->effects.border->alpha > 0.0f;
    const bool inset = p.view->info->effects.inset_shadow;
    if (!owner && !elevated && !bordered && !inset && p.view->info->effects.mouse_cursor == MouseCursor::INHERIT) continue;
    if (!inside) continue;
    if (owner) frame_.hits.push_back(SceneFrame::Hit{ r0, c0, r1 - r0, c1 - c0, p.view->info->tag });
    if (p.view->info->effects.mouse_cursor != MouseCursor::INHERIT) {
      frame_.mouse_cursors.push_back(CursorArea{ r0, c0, r1 - r0, c1 - c0, p.view->info->effects.mouse_cursor });
    }
    const bool has_area = elevated && p.view->info->effects.elevation_area;
    if (has_area) {
      frame_.elevations.push_back(ElevatedArea{ outline_r0, outline_c0, outline_r1 - outline_r0, outline_c1 - outline_c0, p.elevation, p.view->info->effects.label, frame_.layers.size(), p.view->info->effects.casts_shadow, 0.0, 0.0, p.view->info->effects.corner_radius_px, corner_bg, p.view->info->effects.scrim, p.view->info->effects.see_through });
      frame_.elevations.back().node_id = p.view->info->id;
    }
    if (bordered || inset) {
      // The border and the inset shadow go with the view's area, or are an area of their own that casts nothing.
      if (!has_area) frame_.elevations.push_back(ElevatedArea{ outline_r0, outline_c0, outline_r1 - outline_r0, outline_c1 - outline_c0, p.elevation, p.view->info->effects.label, frame_.layers.size(), false, 0.0, 0.0, p.view->info->effects.corner_radius_px, corner_bg, false, p.view->info->effects.see_through });
      ElevatedArea & area = frame_.elevations.back();
      area.inset_shadow = inset;
      if (bordered) {
        area.border_px = p.view->info->effects.border->px;
        area.border_color = p.view->info->effects.border->color;
        area.border_alpha = p.view->info->effects.border->alpha;
        bordered_areas.push_back(frame_.elevations.size() - 1);
      }
    }
  }
  collectLifts(target, frame_.layers.size());

  // The pictures an active backdrop lies over, by key.
  for (const BackdropLayer & layer : frame_.layers) {
    if (!layer.backdrop.active()) continue;
    for (int r = 0; r < layer.cells.rows(); r++) {
      for (int c = 0; c < layer.cells.cols(); c++) {
        const int image = layer.cells.at(r, c).image;
        if (image > 0 && static_cast<size_t>(image) <= frame_.placements.size()) frame_.covered.push_back(frame_.placements[static_cast<size_t>(image - 1)].key);
      }
    }
  }
  std::sort(frame_.covered.begin(), frame_.covered.end());
  pruneGraphicsCache();
  return std::move(frame_);
}


// The lifted cells of `out` still showing, as rectangles: a run of one height
// in a row, with the same run right below it while that one joins it. `layer`
// is the layer `out` is (or will be) set aside as: the cells of a layer stand
// above the base just as the frame's do.
void SceneCompositor::collectLifts(const CellBuffer & out, size_t layer, int row0, int col0, float base, double shift_row, double shift_col,
                               const std::optional<std::array<int, 4>> & scroll_clip) {
  const bool composed = &out == &frame_.cells;
  const int rows = composed && !raised_ ? 0 : out.rows(), cols = out.cols();
  const auto first_area = static_cast<std::vector<ElevatedArea>::difference_type>(frame_.elevations.size());
  std::vector<ElevatedArea> open;
  // An area scrolled out of view (the row kept beyond a list's edge) is none.
  auto close = [&](std::vector<ElevatedArea> & done) {
    for (ElevatedArea & a : done) {
      a.scroll_clip = scroll_clip;
      const auto seen = visibleOutline(a);
      if (seen[2] > 0.0 && seen[3] > 0.0) frame_.elevations.push_back(std::move(a));
    }
  };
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
    close(open);
    open = std::move(next);
  }
  close(open);
  if (composed) {
    std::vector<ElevatedArea> added(frame_.elevations.begin() + first_area, frame_.elevations.end());
    extendLifts(added, out);
    std::copy(added.begin(), added.end(), frame_.elevations.begin() + first_area);
    outside_lifts_.clear();
  }
  std::stable_sort(frame_.elevations.begin(), frame_.elevations.end(), [](const ElevatedArea & a, const ElevatedArea & b) { return a.elevation < b.elevation; });
}

 
void SceneCompositor::extendLifts(std::vector<ElevatedArea> & areas, const CellBuffer & visible) {
  for (auto & a : areas) {
    auto matches = [&](int r, int c, bool joined) {
      auto it = outside_lifts_.find({r, c});
      return it != outside_lifts_.end() && it->second.height == a.elevation &&
             it->second.shadow == a.shadow && (!joined || it->second.joined);
    };
    auto column = [&](int c) {
      for (int r = a.row; r < a.row + a.rows; ++r)
        if (!matches(r, c, false)) return false;
      return true;
    };
    auto row = [&](int r, bool above) {
      for (int c = a.col; c < a.col + a.cols; ++c) {
        if (!matches(r, c, !above)) return false;
        if (above && c >= 0 && c < visible.cols() && !visible.at(0, c).lift_joined) return false;
      }
      return true;
    };
    if (a.col == 0) while (column(a.col - 1)) { --a.col; ++a.cols; }
    if (a.col + a.cols == visible.cols()) while (column(a.col + a.cols)) ++a.cols;
    if (a.row == 0) while (row(a.row - 1, a.row == 0)) { --a.row; ++a.rows; }
    if (a.row + a.rows == visible.rows()) while (row(a.row + a.rows, false)) ++a.rows;
  }
}

void SceneCompositor::collect(const View & view, std::vector<Paint> & paints, int row, int col, int clip_row, int clip_col, int clip_rows, int clip_cols,
                        float base) const {
  if (!view.info->shown) return;
  float height = base + view.info->effects.elevation;
  paints.push_back(Paint{ &view, row, col, clip_row, clip_col, clip_rows, clip_cols, height });
  // Children are clipped to the view's own rectangle.
  int view_rows = std::min(view.rows(), view.info->size.rows), view_cols = std::min(view.cols(), view.info->size.cols);
  int row_lo = std::max(clip_row, row), row_hi = std::min(clip_row + clip_rows, row + view_rows);
  int col_lo = std::max(clip_col, col), col_hi = std::min(clip_col + clip_cols, col + view_cols);
  if (row_lo >= row_hi || col_lo >= col_hi) return;
  for (const View * child : view.children) {
    collect(*child, paints, row + child->info->position.row, col + child->info->position.col, row_lo, col_lo, row_hi - row_lo,
                   col_hi - col_lo, height);
  }
}


// What is composed so far, taken out of `out` as a layer of its own, leaving
// `out` blank: moved, not copied, since a screen of scrolled views sets aside
// one layer for each.
static CellBuffer setAside(CellBuffer & out) {
  CellBuffer below(out.rows(), out.cols());
  std::swap(below, out);
  return below;
}


std::shared_ptr<const Image> SceneCompositor::graphicsImage(const GraphicsContent & content) {
  const GraphicsKey key{content.recording, content.optional_feature};
  if (auto it = graphics_cache_.find(key); it != graphics_cache_.end() && it->second.image) {
    it->second.used = true;
    return it->second.image;
  }
  Picture picture = rasterizeGraphics(*content.recording, display_.hdr, content.optional_feature);
  if (!picture.width) return {};
  auto image = std::make_shared<Image>();
  image->width = picture.width;
  image->height = picture.height;
  image->pixels = std::move(picture.pixels);
  image->hdr = std::move(picture.hdr);
  image->hdr_scale = picture.hdr_scale;
  image->hdr_peak = picture.hdr_peak;
  image->version = nextImageVersion();
  image->optional_feature = content.optional_feature;
  auto & cached = graphics_cache_[key];
  cached.image = image;
  cached.used = true;
  return image;
}

// A backend cell representation is cached by the same recording identity
// as its raster picture. The cache is reset when the cell metrics change.
std::shared_ptr<const CellGrid> SceneCompositor::graphicsCells(const GraphicsContent & content) {
  if (!cell_renderer_) return {};
  const GraphicsKey key{content.recording, content.optional_feature};
  if (auto it = graphics_cache_.find(key); it != graphics_cache_.end() && it->second.grid) {
    it->second.used = true;
    return it->second.grid;
  }
  const int w = display_.cell_width > 0 ? display_.cell_width : graphics::kReferenceCellWidth;
  const int h = display_.cell_height > 0 ? display_.cell_height : graphics::kReferenceCellHeight;
  auto cells = renderGraphicsCells(cell_renderer_, *content.recording, w, h, display_.default_bg, content.optional_feature);
  if (!cells) return {};
  auto & cached = graphics_cache_[key];
  cached.grid = CellGrid::make(*cells);
  cached.used = true;
  return cached.grid;
}

// Keep reusable pictures (such as the on/off states of lamps) while someone
// holds their recordings, subject to a bounded budget for INACTIVE pictures.
// Active pictures are never evicted just because the scene is large. Clearing
// the inactive subset under pressure avoids another cache ordering structure.
void SceneCompositor::pruneGraphicsCache() {
  constexpr size_t kInactiveGraphicsBytes = 16 * 1024 * 1024;
  constexpr size_t kInactiveGraphicsCount = 1024;
  size_t bytes = 0, count = 0;
  for (const auto & [recording, cached] : graphics_cache_) {
    if (cached.used) continue;
    if (cached.image) bytes += cached.image->pixels.size() * sizeof(uint32_t) + cached.image->hdr.size() * sizeof(float);
    if (cached.grid) {
      bytes += cached.grid->cells().size() * sizeof(CellBuffer::Cell);
      for (const auto & cell : cached.grid->cells()) bytes += cell.text.size();
    }
    ++count;
  }
  if (bytes > kInactiveGraphicsBytes || count > kInactiveGraphicsCount)
    std::erase_if(graphics_cache_, [](const auto & entry) { return !entry.second.used; });
}

void SceneCompositor::composeNode(const View & view, CellBuffer & out, int row, int col, int clip_row, int clip_col, int clip_rows, int clip_cols, float height) {
  if (!view.info->shown) return;
  std::vector<Shown> shown_images;
  // First, so that the view's own pictures lie over them.
  hatchPictures(view, shown_images);
  // What the cells nothing was written to show.
  const std::optional<Color> base_bg = view.info->effects.hatch ? std::optional(view.info->effects.hatch->background) : view.info->effects.base_bg;
  for (const View * pic : view.pictures) {
    if (!pic->info->effects.picture || !pic->info->shown) continue;
    const PicturePlacement & place = *pic->info->effects.picture;
    std::shared_ptr<const Image> image;
    ImageKey shared = place.shared;
    if (const auto * own = std::get_if<std::shared_ptr<const Image>>(&pic->info->content)) {
      image = *own;
    } else if (const auto * graphics = std::get_if<GraphicsContent>(&pic->info->content);
               graphics && graphics->recording && display_.cell_height > 0 && display_.cell_width > 0) {
      // Only rasterise if the placement intersects the visible rectangle.
      // Keep one extra cell at the far edge for fractional scrolling: a view
      // moved by part of a cell shows into the row and column past its size.
      const auto at = pic->info->position;
      const int64_t r = at.row - view.first, c = at.col - view.first_col;
      const int64_t bottom = std::min<int64_t>(r + std::min((graphics->recording->height() - 1) / display_.cell_height + 1, place.max_rows), fromFirst(place.clip_bottom, view.first));
      const int64_t right = c + std::min((graphics->recording->width() - 1) / display_.cell_width + 1, place.max_cols);
      const int64_t top = std::max<int64_t>(r, fromFirst(place.clip_top, view.first));
      if (std::max<int64_t>({top, 0, int64_t(clip_row) - row}) <
          std::min<int64_t>({bottom, int64_t(std::min(view.rows(), view.info->size.rows)) + 1, int64_t(clip_row) + clip_rows - row + 1}) &&
          std::max<int64_t>({c, 0, int64_t(clip_col) - col}) <
          std::min<int64_t>({right, int64_t(std::min(view.cols(), view.info->size.cols)) + 1, int64_t(clip_col) + clip_cols - col + 1}))
        image = graphicsImage(*graphics);
      if (image && shared.valid()) shared.id = image->version;
    }
    if (!image) continue;
    shown_images.push_back(Shown{ pic->info->position.row - view.first, pic->info->position.col - view.first_col, image, place.key, shared, fromFirst(place.clip_top, view.first), fromFirst(place.clip_bottom, view.first), place.max_rows, place.max_cols });
  }
  // The view's own rectangle, inside the clip.
  int view_rows = std::min(view.rows(), view.info->size.rows), view_cols = std::min(view.cols(), view.info->size.cols);
  int row_lo = std::max(clip_row, row), row_hi = std::min(clip_row + clip_rows, row + view_rows);
  int col_lo = std::max(clip_col, col), col_hi = std::min(clip_col + clip_cols, col + view_cols);
  // A view shifted by a fraction of a cell is the display's to draw: what is
  // composed below it is set aside, with the view's cells, as a layer.
  if ((view.shift_rows > 0 || view.shift_cols > 0 || ((view.band || blended(view.info->effects)) && display_.smooth_scroll)) && row_lo < row_hi && col_lo < col_hi) {
    // The layer is what the parent's edges leave of the view: from its cell (cut_rows, cut_cols), which is at (row_lo, col_lo).
    const int cut_rows = row_lo - row, cut_cols = col_lo - col, shown_rows = row_hi - row_lo, shown_cols = col_hi - col_lo;
    ScrollContent content;
    // With the row and the column kept past the edge, for the shift.
    content.cells = view.part(cut_rows, cut_cols, shown_rows + 1, shown_cols + 1);
    if (!view.texts->empty()) {
      std::vector<int> map;
      for (int r = 0; r < content.cells.rows(); r++) {
        for (int c = 0; c < content.cells.cols(); c++) {
          int mark = content.cells.at(r, c).text_run;
          if (mark <= 0) continue;
          content.cells.edit(r, c).text_run = frameRun(view, map, mark, -cut_rows, -cut_cols);
        }
      }
    }
    if (base_bg) {
      for (int r = 0; r < content.cells.rows(); r++) {
        for (int c = 0; c < content.cells.cols(); c++) {
          if (!CellBuffer::isBlank(content.cells.at(r, c))) continue;
          CellBuffer::Cell & filled = content.cells.edit(r, c);
          filled = {};
          filled.bg = base_bg;
        }
      }
    }
    // The pictures the plane shows, marked over their cells (positions are the plane's own).
    {
      int cell_h = display_.cell_height, cell_w = display_.cell_width;
      for (const Shown & placed : shown_images) {
        if (cell_h <= 0 || cell_w <= 0) break;
        int r_hi = std::min(content.cells.rows(), placed.row - cut_rows + std::min(placed.image->coveredRows(cell_h), placed.max_rows));
        int c_hi = std::min(content.cells.cols(), placed.col - cut_cols + std::min(placed.image->coveredCols(cell_w), placed.max_cols));
        int r_lo = std::max(0, placed.row - cut_rows), c_lo = std::max(0, placed.col - cut_cols);
        if (placed.clip_top != INT_MIN) r_lo = std::max(r_lo, placed.clip_top - cut_rows);
        if (placed.clip_bottom != INT_MAX) r_hi = std::min(r_hi, placed.clip_bottom - cut_rows);
        if (r_lo >= r_hi || c_lo >= c_hi) continue;
        ImagePlacement placement;
        placement.image = placed.image;
        placement.key = placed.key;
        placement.shared = placed.shared;
        placement.row = placed.row - cut_rows;
        placement.col = placed.col - cut_cols;
        placement.index = static_cast<int>(frame_.placements.size());
        frame_.placements.push_back(placement);
        for (int r = r_lo; r < r_hi; r++) {
          for (int c = c_lo; c < c_hi; c++) {
            CellBuffer::Cell marked;
            marked.image = placement.index + 1;
            marked.bg = content.cells.at(r, c).bg;
            // Over a cell nothing was written to, a transparent picture shows what lies below the view.
            marked.see_through = content.cells.at(r, c).see_through || CellBuffer::isBlank(content.cells.at(r, c));
            marked.lift = content.cells.at(r, c).lift;
            marked.lift_joined = content.cells.at(r, c).lift_joined;
            marked.lift_shadow = content.cells.at(r, c).lift_shadow;
            content.cells.put(r, c, marked);
          }
        }
      }
    }
    // Its raised cells cast shadows, shifted with it: whole outlines, and the part of the screen that shows them.
    if (view.grid->written().lift) {
      collectLifts(view.part(0, 0, view.rows(), view.cols()), frame_.layers.size(), row, col, height, view.shift_rows, view.shift_cols,
                   std::array<int, 4>{ row_lo, col_lo, shown_rows, shown_cols });
    }
    content.row = row_lo;
    content.col = col_lo;
    content.rows = shown_rows;
    content.cols = shown_cols;
    content.shift_rows = view.shift_rows;
    content.shift_cols = view.shift_cols;
    if (view.band) content.band = *view.band;
    content.elevation = height;
    content.blend = view.info->effects.blend;
    content.blend_alpha = view.info->effects.blend_alpha;
    collectLifts(out, frame_.layers.size());
    frame_.layers.push_back(BackdropLayer{ setAside(out), Backdrop{}, row_lo, col_lo, shown_rows, shown_cols, std::move(content) });
    raised_ = false;
    return;
  }
  // A backdrop is the display's to apply: what is composed below it is set
  // aside as a layer, over the rectangle its cells span, and the cells above
  // it start blank.
  if (view.grid && view.grid->written().backdrop) {
    int r_min = row_hi, r_max = row_lo, c_min = col_hi, c_max = col_lo;
    const Backdrop * found = nullptr;
    for (int r = row_lo; r < row_hi; r++) {
      for (int c = col_lo; c < col_hi; c++) {
        const Backdrop & b = view.at(r - row, c - col).backdrop;
        if (!b.active()) continue;
        if (!found) found = &b;
        r_min = std::min(r_min, r), r_max = std::max(r_max, r + 1);
        c_min = std::min(c_min, c), c_max = std::max(c_max, c + 1);
      }
    }
    if (found) {
      collectLifts(out, frame_.layers.size());
      frame_.layers.push_back(BackdropLayer{ setAside(out), *found, r_min, c_min, r_max - r_min, c_max - c_min, std::nullopt, view.info->id });
      raised_ = false;
      // The borders of what lies under the backdrop are placed over the whole frame, so they would show
      // sharp through the blur: they go where it covers them.
      for (int r = r_min; r < r_max; r++) {
        for (int c = c_min; c < c_max; c++) {
          if (view.at(r - row, c - col).backdrop.active()) coverBorders(r, c);
        }
      }
    }
  }
  // Compose lift metadata beyond the viewport in the same paint order as
  // visible cells. Actual ancestor boundaries still limit the source.
  if (!blended(view.info->effects) && view.grid && (view.grid->written().lift || !outside_lifts_.empty())) {
    const int rr = std::min(outline_r1_, row + view_rows);
    const int cc = std::min(outline_c1_, col + view_cols);
    for (int r = outline_r0_; r < rr; ++r) {
      auto span = [&](int from, int to) {
        for (int c = from; c < to; ++c) {
          const auto & cell = view.at(r - row, c - col);
          if (CellBuffer::isBlank(cell) && (!base_bg || cell.backdrop.active())) continue;
          if (cell.lift > 0.0f && !CellBuffer::isBlank(cell))
            outside_lifts_[{r, c}] = Lift{height + cell.lift, cell.lift_joined, cell.lift_shadow};
          else outside_lifts_.erase({r, c});
        }
      };
      if (r < 0 || r >= out.rows()) span(outline_c0_, cc);
      else {
        span(outline_c0_, std::min(cc, 0));
        span(std::max(outline_c0_, out.cols()), cc);
      }
    }
  }
  std::vector<int> run_map;
  CellBuffer::Cell without_backdrop;
  for (int r = row_lo; r < row_hi; r++) {
    // Blank cells matter only where the view gives them a background.
    const CellGrid::Written::Span written = base_bg ? CellGrid::Written::Span{0, view_cols} : view.written(r - row);
    const int from = std::max(col_lo, col + written.begin), to = std::min(col_hi, col + written.end);
    for (int c = from; c < to; c++) {
      const CellBuffer::Cell * shown = &view.at(r - row, c - col);
      const bool backdrop_cell = shown->backdrop.active();
      if (backdrop_cell) {
        without_backdrop = *shown;
        without_backdrop.backdrop = {};
        shown = &without_backdrop;
      }
      const CellBuffer::Cell & cell = *shown;
      if (CellBuffer::isBlank(cell)) {
        // A backdrop's own cells show nothing here: the display draws it.
        if (backdrop_cell) continue;
        if (base_bg) {
          CellBuffer::Cell & below = out.edit(r, c);
          below.bg = base_bg;
          below.lift = 0.0f;
          coverBorders(r, c);
        }
        continue;
      }
      // A blended view tints what is below with the colour its cell sets.
      if (blended(view.info->effects)) {
        if (!cell.bg || cell.continuation) continue;
        CellBuffer::Cell tinted = out.at(r, c);
        if (tinted.image > 0) continue;
        tinted.bg = blendColors(view.info->effects.blend, tinted.bg.value_or(display_.default_bg), *cell.bg, view.info->effects.blend_alpha);
        tinted.fg = blendColors(view.info->effects.blend, tinted.fg.value_or(display_.default_fg), *cell.bg, view.info->effects.blend_alpha);
        tinted.bg_blend = tinted.fg_contrast = false;
        out.put(r, c, tinted);
        continue;
      }
      // A double-width character is drawn whole or not at all.
      if (cell.continuation && c - 1 < col_lo) continue;
      if (c + 1 < col + view.cols() && view.at(r - row, c + 1 - col).continuation && c + 1 >= col_hi) continue;
      CellBuffer::Cell & put = out.edit(r, c);
      const std::optional<Color> below = put.bg;
      put = cell;
      if (cell.bg_blend) {
        put.bg = average(cell.bg.value_or(display_.default_bg), below.value_or(display_.default_bg));
        put.bg_blend = false;
      }
      if (cell.fg_contrast) {
        put.fg = contrasting(cell.fg.value_or(display_.default_fg), put.bg.value_or(display_.default_bg));
        put.fg_contrast = false;
      }
      put.lift = cell.lift > 0.0f ? height + cell.lift : 0.0f;
      raised_ |= cell.lift > 0.0f;
      if (cell.text_run > 0) put.text_run = frameRun(view, run_map, cell.text_run, row, col);
      coverBorders(r, c);
    }
  }
  // A band the display cannot draw by parts of a cell is laid over the whole
  // cells it reaches: their colours blended, text included.
  if (view.band && !display_.smooth_scroll) {
    const Band & band = *view.band;
    int band_r0 = row + static_cast<int>(std::lround(band.row)), band_r1 = row + static_cast<int>(std::lround(band.row + band.rows));
    int band_c0 = col + static_cast<int>(std::lround(band.col)), band_c1 = col + static_cast<int>(std::lround(band.col + band.cols));
    for (int r = std::max(row_lo, band_r0); r < std::min(row_hi, band_r1) && band.alpha > 0.0f; r++) {
      for (int c = std::max(col_lo, band_c0); c < std::min(col_hi, band_c1); c++) {
        CellBuffer::Cell cell = out.at(r, c);
        if (cell.image > 0 || cell.continuation) continue;
        cell.bg = blendColors(band.blend, cell.bg.value_or(display_.default_bg), band.color, band.alpha);
        cell.fg = blendColors(band.blend, cell.fg.value_or(display_.default_fg), band.color, band.alpha);
        cell.bg_blend = cell.fg_contrast = false;
        if (band.lift > 0.0f && cell.lift < height + band.lift) {
          cell.lift = height + band.lift;
          raised_ = true;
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
  int cell_h = display_.cell_height, cell_w = display_.cell_width;
  for (const Shown & placed : shown_images) {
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
    placement.index = static_cast<int>(frame_.placements.size());
    frame_.placements.push_back(placement);
    CellBuffer::Cell marked;
    marked.image = placement.index + 1;
    for (int r = r_lo; r < r_hi; r++) {
      for (int c = c_lo; c < c_hi; c++) {
        // A picture on a lifted cell stands with it, and the cell keeps its background (the band's, the table's,
        // or none over glass) for where the picture is left out or transparent.
        marked.bg = out.at(r, c).bg;
        marked.see_through = out.at(r, c).see_through;
        marked.lift = out.at(r, c).lift;
        marked.lift_joined = out.at(r, c).lift_joined;
        marked.lift_shadow = out.at(r, c).lift_shadow;
        out.put(r, c, marked);
        coverBorders(r, c);
      }
    }
  }
  // A display without picture pixels may instead replay Graphics as cells.
  // They occupy the same plane position and clip as a picture, on top of
  // its cells and underneath its children. The compositor knows nothing
  // about the block glyphs or how the backend samples the image.
  if (cell_renderer_ && (cell_h <= 0 || cell_w <= 0)) {
    for (const View * pic : view.pictures) {
      if (!pic->info->shown || !pic->info->effects.picture) continue;
      const auto * graphics = std::get_if<GraphicsContent>(&pic->info->content);
      if (!graphics || !graphics->recording) continue;
      const auto & place = *pic->info->effects.picture;
      const int top = row + pic->info->position.row - view.first, left = col + pic->info->position.col - view.first_col;
      const int r0 = std::max(row_lo, top), c0 = std::max(col_lo, left);
      const int r1 = std::min(row_hi, top + pic->info->size.rows), c1 = std::min(col_hi, left + pic->info->size.cols);
      const int from = fromFirst(place.clip_top, view.first), to = fromFirst(place.clip_bottom, view.first);
      const int clip0 = from == INT_MIN ? r0 : std::max(r0, row + from);
      const int clip1 = to == INT_MAX ? r1 : std::min(r1, row + to);
      if (clip0 >= clip1 || c0 >= c1) continue;
      const auto grid = graphicsCells(*graphics);
      if (!grid) continue;
      const int right = std::min(c1, left + grid->cols()), bottom = std::min(clip1, top + grid->rows());
      for (int r = clip0; r < bottom; ++r) {
        for (int c = c0; c < right; ++c) {
          CellBuffer::Cell cell = grid->at(r - top, c - left);
          if (CellBuffer::isBlank(cell) || (cell.continuation && c == c0) ||
              (c + 1 == right && c + 1 - left < grid->cols() && grid->at(r - top, c + 1 - left).continuation)) continue;
          cell.lift = out.at(r, c).lift;
          cell.lift_joined = out.at(r, c).lift_joined;
          cell.lift_shadow = out.at(r, c).lift_shadow;
          out.put(r, c, cell);
          coverBorders(r, c);
        }
      }
    }
  }
  addPlaneBorder(view, row, col, row_lo, row_hi, col_lo, col_hi);
}


void SceneCompositor::coverBorders(int row, int col) {
  if (frame_.borders.empty()) return;
  for (size_t i = frame_.borders.size(); i-- > 0;) {
    if (frame_.borders[i].row == row && frame_.borders[i].col == col) frame_.borders.erase(frame_.borders.begin() + static_cast<std::ptrdiff_t>(i));
  }
}

void SceneCompositor::hatchPictures(const View & view, std::vector<Shown> & out) {
  const auto & effects = view.info->effects;
  const int cw = display_.cell_width, ch = display_.cell_height;
  if (!effects.hatch || cw <= 0 || ch <= 0) return;
  const Hatch & hatch = *effects.hatch;
  const int rows = std::min(view.rows(), view.info->size.rows), cols = std::min(view.cols(), view.info->size.cols);
  const int period = std::max(3, static_cast<int>(std::lround(hatch.spacing_px * display_.scale)));
  const double radius = std::min<double>(effects.corner_radius_px * display_.scale, std::min(cw, ch));
  for (int r = 0; r < rows; r++) {
    for (int c = 0; c < cols;) {
      if (!CellBuffer::isBlank(view.at(r, c))) {
        c++;
        continue;
      }
      int end = c + 1;
      while (end < cols && CellBuffer::isBlank(view.at(r, end))) end++;
      // The lines are placed from the plane's own corner, so those of neighbouring pictures meet.
      const int phase = static_cast<int>((static_cast<int64_t>(c) * cw + static_cast<int64_t>(r) * ch) % period);
      auto image = hatchImage(hatch, end - c, phase, c == 0, end == cols, r == 0, r == rows - 1, radius);
      // Placements of the plane's hatch are told apart from those of drawn pictures by the top bit.
      const uint64_t key = (uint64_t{1} << 63) | (view.info->id << 28) | (static_cast<uint64_t>(r) << 14) | static_cast<uint64_t>(c);
      out.push_back(Shown{r, c, image, key, ImageKey{"hatch", image->version}, INT_MIN, INT_MAX, INT_MAX, INT_MAX});
      c = end;
    }
  }
}

std::shared_ptr<const Image> SceneCompositor::hatchImage(const Hatch & hatch, int cells, int phase, bool left, bool right, bool top,
                                                         bool bottom, double radius) {
  const int cw = display_.cell_width, ch = display_.cell_height;
  const int period = std::max(3, static_cast<int>(std::lround(hatch.spacing_px * display_.scale)));
  const double width = std::max(1.0, hatch.width_px * display_.scale);
  const auto line = hatch.color.toSrgb8(), back = hatch.background.toSrgb8();
  const auto rgb = [](const std::array<uint8_t, 3> & c) { return (int64_t{c[0]} << 16) | (int64_t{c[1]} << 8) | c[2]; };
  // A radius only matters to a picture at a corner.
  const bool corner = radius > 0 && (left || right) && (top || bottom);
  const HatchKey key{cells,     phase, cw, ch, period, std::llround(width * 64), rgb(line), rgb(back), corner ? std::llround(radius * 64) : 0,
                     corner && left, corner && right, corner ? (top ? 1 : 0) + (bottom ? 2 : 0) : 0};
  if (auto it = hatch_used_.find(key); it != hatch_used_.end()) return it->second;
  if (auto it = hatch_images_.find(key); it != hatch_images_.end()) return hatch_used_[key] = it->second;
  auto image = std::make_shared<Image>();
  image->width = cells * cw;
  image->height = ch;
  image->pixels.resize(static_cast<size_t>(image->width) * static_cast<size_t>(image->height));
  // Far enough that a side the picture is not at is no corner.
  const double far = 1e6;
  for (int y = 0; y < image->height; y++) {
    for (int x = 0; x < image->width; x++) {
      // Lines of constant x + y rise to the right.
      const int m = (x + y + 1 + phase) % period;
      const double distance = std::min(m, period - m) / std::numbers::sqrt2;
      double cover = std::clamp(width / 2 + 0.5 - distance, 0.0, 1.0);
      // No lines past a rounded corner: the background alone, opaque, since not every terminal shows the cell
      // under a transparent pixel.
      if (corner) {
        const double outside = roundedBoxDistance(x + 0.5, y + 0.5, left ? 0 : -far, top ? 0 : -far, right ? image->width : far,
                                                  bottom ? image->height : far, radius);
        cover *= std::clamp(0.5 - outside, 0.0, 1.0);
      }
      std::array<uint8_t, 3> c;
      for (size_t i = 0; i < 3; i++) c[i] = static_cast<uint8_t>(std::lround(back[i] + (line[i] - back[i]) * cover));
      image->pixels[static_cast<size_t>(y) * static_cast<size_t>(image->width) + static_cast<size_t>(x)] = Image::pack(c[0], c[1], c[2]);
    }
  }
  image->version = nextImageVersion();
  return hatch_used_[key] = image;
}

// A plane's border where the display draws by whole cells: the edges of the rim cells, for pictures over
// them. A later plane's writing takes a cell's border away (coverBorders()).
void SceneCompositor::addPlaneBorder(const View & view, int row, int col, int row_lo, int row_hi, int col_lo, int col_hi) {
  const auto & effects = view.info->effects;
  if (!effects.border || effects.border->px <= 0 || effects.border->alpha <= 0.0f) return;
  if (display_.smooth_scroll || display_.cell_width <= 0 || display_.cell_height <= 0) return;
  const int rows = std::min(view.rows(), view.info->size.rows), cols = std::min(view.cols(), view.info->size.cols);
  const int limit = std::min({display_.cell_width, display_.cell_height, 255});
  const auto width = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(effects.border->px * display_.scale)), 1, limit));
  const auto radius = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(effects.corner_radius_px * display_.scale)), 0, limit));
  for (int r = std::max(row_lo, row); r < std::min(row_hi, row + rows); r++) {
    const bool top = r == row, bottom = r == row + rows - 1;
    for (int c = std::max(col_lo, col); c < std::min(col_hi, col + cols); c++) {
      uint8_t edges = (top ? EDGE_TOP : 0) | (bottom ? EDGE_BOTTOM : 0) | (c == col ? EDGE_LEFT : 0) | (c == col + cols - 1 ? EDGE_RIGHT : 0);
      if (edges) frame_.borders.push_back(CellBorder{r, c, edges, effects.border->color, width, radius});
    }
  }
}

// The edges GTK draws for the band's border, by whole cells: the pieces bandBorder() makes in units of
// a cell, so the skipped span and the sides come out the same. Width and radius are not used.
void SceneCompositor::addBandBorders(const Band & band, int row, int col, int row_lo, int row_hi, int col_lo, int col_hi) {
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
  for (const auto & [at, mask] : edges) frame_.borders.push_back(CellBorder{ at.first, at.second, mask, band.border_color });
}


}  // namespace cellui::scene

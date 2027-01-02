#include <cellui/SurfacePlane.h>

#include "TextParts.h"

#include "CellGridSize.h"
#include "FrameState.h"
#include "Presenter.h"
#include "SurfaceScene.h"
#include "SurfacePublished.h"

#include <cellui/ImageSlot.h>
#include <cellui/Utf8.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>

namespace cellui {

namespace {

// The shared pictures the plane tree keeps by key at most.
constexpr size_t kSharedPictureLimit = 1024;

uint64_t nextKey() {
  static uint64_t key = 0;
  return ++key;
}

}  // namespace

SurfacePlane::SurfacePlane(int rows, int cols, const StyleProvider & styles, std::shared_ptr<UiContext> context)
  : Plane(styles, context ? std::move(context) : std::make_shared<UiContext>()), local_(rows, cols) {
  scene_ = std::make_shared<SurfaceScene>(*this);
  setDim(std::pair(rows, cols));
  setPosition(std::pair(0, 0));
  node_ = scene_->createPlane(scene::Node(), {}, {}, 0);
  effectsChanged();
  touched();
}

SurfacePlane::SurfacePlane(SurfacePlane & parent)
  : Plane(parent),
    local_(parent.getDim().first, parent.getDim().second), parent_(&parent) {
  setDim(parent.getDim());
  setPosition(std::pair(0, 0));
  parent.children_.push_back(this);
  if (SurfaceScene * scene = parent.surfaceScene(); scene && parent.node_)
    node_ = scene->createPlane(parent.node_, {}, {getDim().first, getDim().second}, ++parent.next_child_order_);
  effectsChanged();
  touched();
}

SurfacePlane::~SurfacePlane() {
  // A writer that still holds a slot of this plane, or of one that is detached with it, sees it closed at once; nothing
  // of the plane is reachable from it. The nodes go with the next frame step.
  if (scene::Transaction * tx = parent_ ? changes() : nullptr) {
    retireSlots(*surfaceScene());
    tx->destroy(node_);
  }
  // Neither this plane nor one that is detached with it stays on the root's list of written planes.
  if (parent_) {
    std::erase_if(root().dirty_planes_, [this](SurfacePlane * plane) {
      for (const SurfacePlane * at = plane; at; at = at->parent_) {
        if (at != this) continue;
        plane->dirty_ = false;
        return true;
      }
      return false;
    });
  }
  for (SurfacePlane * child : children_) child->parent_ = nullptr;
  if (parent_) parent_->children_.erase(std::remove(parent_->children_.begin(), parent_->children_.end(), this), parent_->children_.end());
}

void SurfacePlane::resize(int rows, int cols) {
  rows = std::max(0, rows);
  cols = std::max(0, cols);
  int extra = overscan_ ? 1 : 0;
  if (extra) detail::checkedCellCount(rows + extra_rows_, cols + extra_cols_);
  const int held = rows + extra + (overscan_ ? extra_rows_ : 0), held_cols = cols + extra + (overscan_ ? extra_cols_ : 0);
  CellBuffer resized(held, held_cols);
  for (int r = 0; r < std::min(held, local_.rows()); r++) {
    for (int c = 0; c < std::min(held_cols, local_.cols()); c++) resized.put(r, c, local_.at(r, c));
  }
  local_ = std::move(resized);
  touched();
  const bool same = getDim() == std::pair(rows, cols);
  Plane::resize(rows, cols);
  if (auto * tx = !same && parent_ ? changes() : nullptr) tx->resize(node_, {rows, cols});
}

scene::Effects SurfacePlane::effectsNow() const {
  scene::Effects effects;
  effects.elevation = elevation_;
  effects.corner_radius_px = corner_radius_;
  if (border_px_ > 0) effects.border = scene::Border{border_color_, border_px_, border_alpha_};
  effects.hatch = hatch_;
  effects.casts_shadow = casts_shadow_;
  effects.inset_shadow = inset_shadow_;
  effects.covers_borders = covers_borders_;
  effects.elevation_area = elevation_area_;
  effects.scrim = scrim_;
  if (band_) effects.bands.push_back(*band_);
  effects.blend = blend_;
  effects.blend_alpha = blend_alpha_;
  effects.mouse_cursor = mouse_cursor_;
  effects.hit = ownerTag() != 0;
  effects.base_bg = base_bg_;
  effects.see_through = see_through_;
  effects.label = debug_label_;
  return effects;
}

void SurfacePlane::effectsChanged() {
  if (!node_ || !surfaceScene()) return;
  scene::Effects now = effectsNow();
  if (scene::sameEffects(now, effects_sent_)) return;
  if (auto * tx = changes()) tx->effects(node_, now);
  effects_sent_ = std::move(now);
}

void SurfacePlane::setOwnerTag(uint64_t tag) {
  if (ownerTag() == tag) return;
  Plane::setOwnerTag(tag);
  if (!node_ || !surfaceScene()) return;
  auto now = effectsNow();
  scene::Transaction * tx = changes();
  tx->tag(node_, tag);
  tx->effects(node_, now);
  effects_sent_ = std::move(now);
}

const scene::Owner & SurfacePlane::sceneOwner() const { return root().scene_->owner(); }
scene::Owner & SurfacePlane::sceneOwner() { return root().scene_->owner(); }

void SurfacePlane::move(int y, int x) {
  const bool same = getPosition() == std::pair(y, x);
  Plane::move(y, x);
  if (auto * tx = !same && parent_ ? changes() : nullptr) tx->place(node_, {y, x});
}

void SurfacePlane::setVisible(bool visible) {
  const bool same = visible_ == visible;
  visible_ = visible;
  if (auto * tx = !same && parent_ ? changes() : nullptr) tx->show(node_, visible);
}

void SurfacePlane::setScrollOffset(double rows, double cols) {
  if (!root().smooth_scroll_) rows = cols = 0;
  rows = std::clamp(rows, 0.0, 0.999);
  cols = std::clamp(cols, 0.0, 0.999);
  if (((rows > 0 || cols > 0) && !overscan_) || extra_rows_ > 0 || extra_cols_ > 0) {
    overscan_ = true;
    extra_rows_ = extra_cols_ = 0;
    try {
      resize(getDim().first, getDim().second);
    } catch (...) {
      overscan_ = false;
      throw;
    }
  }
  scroll_rows_ = rows;
  scroll_cols_ = cols;
  const scene::Scroll scroll{scroll_rows_, scroll_cols_};
  if (!(scroll == scroll_sent_) && node_) {
    if (auto * tx = changes()) tx->scroll(node_, scroll);
    scroll_sent_ = scroll;
  }
}

void SurfacePlane::setScrollGlide(const ScrollGlide & glide, int rows, int cols) {
  if (!glides()) return;
  const auto [view_rows, view_cols] = getDim();
  const int extra = std::max(0, rows - view_rows - 1), extra_cols = std::max(0, cols - view_cols - 1);
  if (!overscan_ || extra != extra_rows_ || extra_cols != extra_cols_) {
    const bool overscan = std::exchange(overscan_, true);
    const int extra_before = std::exchange(extra_rows_, extra), extra_cols_before = std::exchange(extra_cols_, extra_cols);
    try {
      resize(view_rows, view_cols);
    } catch (...) {
      overscan_ = overscan;
      extra_rows_ = extra_before;
      extra_cols_ = extra_cols_before;
      throw;
    }
  }
  scroll_rows_ = scroll_cols_ = 0;
  const scene::Scroll scroll{0, 0, glide};
  if (!(scroll == scroll_sent_) && node_) {
    if (auto * tx = changes()) tx->scroll(node_, scroll);
    scroll_sent_ = scroll;
  }
}

std::optional<std::vector<ShownScroll>> SurfacePlane::shownScrolls() const {
  const auto & frames = root().shown_scrolls_;
  if (!frames || !scroll_sent_.glide || !node_) return std::nullopt;
  std::vector<ShownScroll> shown;
  for (const auto & frame : *frames) {
    const auto found = std::find_if(frame->begin(), frame->end(), [&](const ShownScroll & s) { return s.plane == node_.id(); });
    if (found == frame->end()) return std::vector<ShownScroll>{};
    shown.push_back(*found);
  }
  return shown;
}

void SurfacePlane::moveToTop() {
  if (!parent_) return;
  auto & siblings = parent_->children_;
  siblings.erase(std::remove(siblings.begin(), siblings.end(), this), siblings.end());
  siblings.push_back(this);
  if (auto * tx = changes()) tx->order(node_, ++parent_->next_child_order_);
}

void SurfacePlane::putstr(int y, int x, const std::string & s, const TextFace & face) {
  CellBuffer::Style style = style_;
  style.weight = static_cast<uint16_t>(std::clamp(face.weight, 100, 900));
  style.italic = face.slant == TextSlant::ITALIC;
  style.zoom = face.zoom;
  style.zoom_joined = face.zoom_joined;
  touched();
  local_.write(y, x, s, style);
}

void SurfacePlane::putText(int y, int x, int cols, const std::string & text, const TextStyle & style) { putRun(y, x, cols, text, style, nullptr); }

void SurfacePlane::putEmphasisedText(int y, int x, int cols, const std::string & text, const TextStyle & style, const TextEmphasis & emphasis) {
  putRun(y, x, cols, text, style, emphasis.empty() ? nullptr : &emphasis);
}

void SurfacePlane::putText(int y, int x, const TextBox & box, const std::string & text, const TextStyle & style, const TextEmphasis & emphasis) {
  touched();
  const int cols = box.cols < 0 ? std::max(0, getDim().second - x) : box.cols;
  const int rows = std::max(1, box.rows);
  // Here alone is the scale held to the height of the box.
  const double scale = std::clamp(box.font_scale, 1.0, static_cast<double>(rows));
  if (scale <= 1.0 || !scalesText(scale)) {
    Plane::putText(y, x, TextBox{rows, cols, 1.0}, text, style, emphasis);
    return;
  }
  TextRun run = textRunOf(text, style, emphasis);
  run.box_row = y;
  run.box_col = x;
  run.box_rows = rows;
  run.box_cols = cols;
  run.font_scale = scale;
  markRun(std::move(run));
}

void SurfacePlane::markRun(TextRun run) {
  // Only what lies in the plane is gone over, however large the box.
  const int top = std::max(run.box_row, 0), left = std::max(run.box_col, 0);
  const int bottom = static_cast<int>(std::min<long>(static_cast<long>(run.box_row) + run.box_rows, local_.rows()));
  const int right = static_cast<int>(std::min<long>(static_cast<long>(run.box_col) + run.box_cols, local_.cols()));
  if (top >= bottom || left >= right) return;
  // The box in the plane's own style, as blank cells, each marked with the run: the display draws the text over them, and
  // writing over a cell takes it back.
  const std::string blank(static_cast<size_t>(right - left), ' ');
  for (int r = top; r < bottom; r++) putstr(r, left, blank, kPlainFace);
  run.fg = style_.fg;
  run.underline = style_.underline;
  // The same run again (a widget redrawing without an erase) is the same one.
  int mark = 0;
  for (size_t i = texts_.size(); i-- > 0 && texts_.size() - i <= 64;) {
    if (texts_[i] == run) {
      mark = static_cast<int>(i) + 1;
      break;
    }
  }
  if (mark == 0) {
    texts_.push_back(std::move(run));
    mark = static_cast<int>(texts_.size());
  }
  for (int r = top; r < bottom; r++) {
    for (int c = left; c < right; c++) {
      CellBuffer::Cell cell = local_.at(r, c);
      cell.text_run = mark;
      local_.put(r, c, cell);
    }
  }
}

void SurfacePlane::putRun(int y, int x, int cols, const std::string & text, const TextStyle & style, const TextEmphasis * emphasis) {
  touched();
  if (!root().proportional_text_ || style.font != TextFont::PROPORTIONAL) {
    Plane::putText(y, x, cols, text, style);
    if (!emphasis) return;
    // As cells: the emphasised characters again, bold and in their colour, where the cut and aligned text put them.
    if (cols < 0) cols = std::max(0, getDim().second - x);
    std::string cut = cutToCells(text, cols, style.overflow);
    int gap = std::max(0, cols - utf8::displayWidth(cut));
    int column = style.align == TextAlign::RIGHT ? gap : style.align == TextAlign::CENTER ? gap / 2 : 0;
    std::optional<Color> saved = style_.fg;
    auto rangeAt = [](const std::vector<std::pair<int, int>> & ranges, int at) -> std::optional<size_t> {
      for (size_t r = 0; r < ranges.size(); r++) {
        if (at >= ranges[r].first && at < ranges[r].second) return r;
      }
      return std::nullopt;
    };
    int at = 0;
    for (const std::string & glyph : utf8::clusters(cut)) {
      const auto marked = rangeAt(emphasis->ranges, at);
      const bool italic = rangeAt(emphasis->italic, at).has_value();
      if (marked || italic) {
        TextFace face = style.face;
        if (marked && emphasis->bold) face.weight = kWeightBold;
        if (italic) face.slant = TextSlant::ITALIC;
        style_.fg = marked ? std::optional<Color>(emphasis->colorOf(*marked)) : saved;
        putstr(y, x + column, glyph, face);
      }
      column += utf8::displayWidth(glyph);
      at += static_cast<int>(glyph.size());
    }
    style_.fg = saved;
    return;
  }
  if (cols < 0) cols = std::max(0, getDim().second - x);
  if (cols == 0) return;
  TextRun run = textRunOf(text, style, emphasis ? *emphasis : TextEmphasis{});
  run.box_row = y;
  run.box_col = x;
  run.box_cols = cols;
  markRun(std::move(run));
}

std::unique_ptr<Plane> SurfacePlane::createChild() {
  auto child = makeChild();
  if (root().themed_bases_) {
    child->base_bg_ = getStyles().plane_base_bg_color;
    child->effectsChanged();
  }
  return child;
}

bool SurfacePlane::attachImageSlot(int row, int col, int rows, int cols, FrameRequester frame, SlotLink & link) {
  SurfacePlane & top = root();
  if (!top.scene_) return false;
  if (frame) top.scene_->setFrameRequester(std::move(frame));
  link.key = nextKey();
  link.node = top.scene_->attachSlot(*this, link.key, row, col, rows, cols);
  if (!link.node) return false;
  link.host = top.scene_;
  std::erase_if(slot_nodes_, [](const scene::Node & n) { return !n.alive(); });
  slot_nodes_.push_back(link.node);
  return true;
}

bool SurfacePlane::attachCellSlot(int row, int col, int rows, int cols, FrameRequester frame, SlotLink & link) {
  SurfacePlane & top = root();
  if (!top.scene_) return false;
  if (frame) top.scene_->setFrameRequester(std::move(frame));
  link.node = top.scene_->attachCellSlot(*this, nextKey(), row, col, rows, cols);
  if (!link.node) return false;
  link.host = top.scene_;
  std::erase_if(slot_nodes_, [](const scene::Node & n) { return !n.alive(); });
  slot_nodes_.push_back(link.node);
  return true;
}

void SurfacePlane::restyleSlots() {
  SurfacePlane & top = root();
  top.style_snapshot_ = top.getStyles().snapshot();
  if (top.scene_) top.scene_->restyle();
}

void SurfacePlane::drawBorder() {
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

void SurfacePlane::setSceneLog(std::function<void(const scene::Commit &)> log) {
  if (SurfaceScene * scene = surfaceScene()) scene->setLog(std::move(log));
}

bool SurfacePlane::flushScene(const std::function<std::shared_ptr<const FrameNotes>(bool)> & notes) {
  SurfaceScene * scene = surfaceScene();
  return scene && scene->update(notes);
}

bool SurfacePlane::slotsChanged() const { return root().scene_ && root().scene_->slotsChanged(); }

scene::Transaction * SurfacePlane::changes() {
  SurfaceScene * scene = node_ ? surfaceScene() : nullptr;
  return scene ? &scene->changes() : nullptr;
}

void SurfacePlane::retireSlots(SurfaceScene & scene) {
  for (const scene::Node & node : slot_nodes_) {
    if (!node.alive()) continue;
    scene.retire(node);
    scene.slotChanges();
  }
  for (SurfacePlane * child : children_) child->retireSlots(scene);
}

void SurfacePlane::refresh() {
  SurfacePlane & top = root();
  top.flushScene();
  if (top.presenter_) top.presenter_->present(top.scene_->owner(), *top.target_, uiNow());
}

bool SurfacePlane::pixelSize(int & height, int & width) const {
  const SurfacePlane & top = root();
  if (top.cell_px_h_ <= 0 || top.cell_px_w_ <= 0) return false;
  height = getDim().first * top.cell_px_h_;
  width = getDim().second * top.cell_px_w_;
  return height > 0 && width > 0;
}

bool SurfacePlane::cellPixelSize(int & height, int & width) const {
  const SurfacePlane & top = root();
  if (top.cell_px_h_ <= 0 || top.cell_px_w_ <= 0) return false;
  height = top.cell_px_h_;
  width = top.cell_px_w_;
  return true;
}

void SurfacePlane::drawImage(const std::vector<uint32_t> & pixels, int width, int height, uint64_t id) {
  touched();
  // A whole-plane image replaces any others.
  images_.erase(std::remove_if(images_.begin(), images_.end(), [](const PlacedImage & p) { return p.row != 0 || p.col != 0; }), images_.end());
  drawImageAt(0, 0, pixels, width, height, id);
}

// Puts the image `fresh` makes at (row, col): the same picture again at the same place keeps its version
// and key (`equal` says so), a picture the plane showed before its last erase() is the same image moved.
void SurfacePlane::placeImage(int row, int col, uint64_t identity, bool explicit_id, int clip_top, int clip_bottom,
                             const std::function<bool(const PlacedImage &)> & equal, const std::function<scene::Content()> & fresh, ImageKey shared) {
  touched();
  // The same picture again at the same place keeps its version and key, so
  // it is not sent again; other pixels there are the slot's image changed.
  for (PlacedImage & placed : images_) {
    if (placed.row != row || placed.col != col) continue;
    placed.clip_top = clip_top;
    placed.clip_bottom = clip_bottom;
    placed.identity = identity;
    placed.explicit_id = explicit_id;
    if (!equal(placed)) placed.content = fresh();
    placed.shared = shared;
    placed.max_rows = placed.max_cols = INT_MAX;
    return;
  }
  // A picture the plane showed before its last erase() is the same image,
  // wherever it is drawn now.
  for (auto it = erased_images_.begin(); it != erased_images_.end(); ++it) {
    if (it->identity != identity || it->explicit_id != explicit_id || (!explicit_id && !equal(*it))) continue;
    PlacedImage placed = *it;
    erased_images_.erase(it);
    placed.row = row;
    placed.col = col;
    placed.clip_top = clip_top;
    placed.clip_bottom = clip_bottom;
    if (!equal(placed)) placed.content = fresh();
    placed.shared = shared;
    placed.max_rows = placed.max_cols = INT_MAX;
    images_.push_back(std::move(placed));
    return;
  }
  images_.push_back(PlacedImage{row, col, fresh(), nextKey(), identity, explicit_id, clip_top, clip_bottom, shared});
}

void SurfacePlane::drawImageAt(int row, int col, const std::vector<uint32_t> & pixels, int width, int height, uint64_t id, int clip_top,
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
    return placed.image() && placed.image()->width == width && placed.image()->height == height && !placed.image()->isHdr() &&
           std::equal(placed.image()->pixels.begin(), placed.image()->pixels.end(), pixels.begin());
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

void SurfacePlane::drawGraphicsAt(int row, int col, std::shared_ptr<const Graphics> graphics, uint64_t id, int clip_top, int clip_bottom,
                                  const char * shared_kind) {
  if (!graphics) return;
  auto equal = [&](const PlacedImage & placed) {
    // Shared drawings already have a canonical identity. Keep their placements
    // on that identity even if a recording was evicted and then recreated.
    return placed.graphics() && (placed.graphics() == graphics.get() || (!shared_kind && *placed.graphics() == *graphics));
  };
  // Implicit identities are a coarse fingerprint; equality is always checked.
  // Size and command count narrow the search without hashing pixel-sized data.
  constexpr uint64_t prime = 1099511628211ull;
  const uint64_t identity = id ? id : (static_cast<uint64_t>(graphics->width()) * prime ^ static_cast<uint64_t>(graphics->height())) * prime ^
                                          static_cast<uint64_t>(graphics->commands().size());
  placeImage(row, col, identity, id != 0, clip_top, clip_bottom, equal, [&]() -> scene::Content { return graphics; }, {shared_kind, 0});
}

bool SurfacePlane::showErasedImageAt(int row, int col, uint64_t id) {
  const auto it = std::find_if(erased_images_.begin(), erased_images_.end(), [&](const PlacedImage & placed) { return placed.explicit_id && placed.identity == id; });
  if (it == erased_images_.end()) return false;
  touched();
  it->row = row;
  it->col = col;
  images_.push_back(std::move(*it));
  erased_images_.erase(it);
  return true;
}

void SurfacePlane::drawHdrImage(const std::vector<float> & rgba, int width, int height, uint64_t id, float scale, float peak) {
  touched();
  // A whole-plane image replaces any others, as drawImage() does.
  images_.erase(std::remove_if(images_.begin(), images_.end(), [](const PlacedImage & p) { return p.row != 0 || p.col != 0; }), images_.end());
  drawHdrImageAt(0, 0, rgba, width, height, id, INT_MIN, INT_MAX, scale, peak);
}

void SurfacePlane::drawHdrImageAt(int row, int col, const std::vector<float> & rgba, int width, int height, uint64_t id, int clip_top,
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
    return placed.image() && placed.image()->width == width && placed.image()->height == height && placed.image()->isHdr() && placed.image()->hdr_scale == scale &&
           placed.image()->hdr_peak == peak && std::memcmp(placed.image()->hdr.data(), rgba.data(), count * sizeof(float)) == 0;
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

void SurfacePlane::drawSharedImageAt(int row, int col, ImageKey key, int width, int height, const std::function<std::vector<uint32_t>()> & render,
                                    int clip_top, int clip_bottom) {
  placeShared(row, col, 0, 0, key, width, height, render, clip_top, clip_bottom);
}

void SurfacePlane::drawSharedImageFitted(int row, int col, int rows, int cols, ImageKey key, int width, int height,
                                        const std::function<std::vector<uint32_t>()> & render, int clip_top, int clip_bottom, std::shared_ptr<const std::string> png) {
  if (rows <= 0 || cols <= 0 || root().cell_px_h_ <= 0 || root().cell_px_w_ <= 0) return;  // no pictures here
  if (png) {
    const auto box_w = static_cast<long long>(cols) * root().cell_px_w_;
    const auto box_h = static_cast<long long>(rows) * root().cell_px_h_;
    if (!root().png_uploads_ || width * box_h != height * box_w) png.reset();
  }
  placeShared(row, col, rows, cols, key, width, height, render, clip_top, clip_bottom, std::move(png));
}

void SurfacePlane::placeShared(int row, int col, int fit_rows, int fit_cols, ImageKey key, int width, int height,
                              const std::function<std::vector<uint32_t>()> & render, int clip_top, int clip_bottom, std::shared_ptr<const std::string> png) {
  touched();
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
    std::vector<uint32_t> pixels;
    if (!png) pixels = render();
    if (!png && pixels.size() < static_cast<size_t>(width) * static_cast<size_t>(height)) return std::shared_ptr<Image>();
    auto image = std::make_shared<Image>();
    image->width = width;
    image->height = height;
    image->pixels = std::move(pixels);
    image->png = png;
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
    if (!placed.shared.valid() || !(placed.shared == key) || !placed.image()) return false;
    if (static_cast<bool>(placed.image()->png) != static_cast<bool>(png)) return false;
    if (fitted) return placed.image()->rows == fit_rows && placed.image()->cols == fit_cols && placed.image()->stretched();
    return placed.image()->width == width && placed.image()->height == height && !placed.image()->stretched();
  };
  for (PlacedImage & placed : images_) {
    if (placed.row != row || placed.col != col) continue;
    placed.clip_top = clip_top;
    placed.clip_bottom = clip_bottom;
    if (same(placed)) return;
    if (auto image = picture()) {
      placed.content = image;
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
    placed.content = image;
    placed.key = nextKey();
    placed.identity = identity;
    placed.explicit_id = true;
    placed.clip_top = clip_top;
    placed.clip_bottom = clip_bottom;
    placed.shared = key;
    images_.push_back(std::move(placed));
  }
}

std::pair<int, int> SurfacePlane::screenPosition() const {
  auto [y, x] = getPosition();
  if (!parent_) return {y, x};
  auto [py, px] = parent_->screenPosition();
  return {py + y, px + x};
}

PlaneInfo SurfacePlane::describe() const {
  PlaneInfo info;
  info.name = debug_label_;
  std::tie(info.y, info.x) = getPosition();
  std::tie(info.rows, info.cols) = getDim();
  info.visible = visible_;
  info.elevation = elevation_;
  info.mouse_cursor = mouse_cursor_;
  info.reader = readerOpen();
  for (const SurfacePlane * child : children_) info.children.push_back(child->describe());
  return info;
}

bool SurfacePlane::shown() const {
  return visible_ && (!parent_ || parent_->shown());
}

void SurfacePlane::setCaret(std::optional<scene::Caret> caret) {
  if (!node_ || caret == caret_) return;
  if (auto * tx = changes()) tx->caret(node_, caret);
  caret_ = caret;
}

void SurfacePlane::composeNextRefresh() {
  if (root().presenter_) root().presenter_->forgetFrame();
}
size_t SurfacePlane::sceneComposes() const { return root().presenter_ ? root().presenter_->composes() : 0; }
size_t SurfacePlane::sceneReuses() const { return root().presenter_ ? root().presenter_->reuses() : 0; }

std::optional<scene::Caret> SurfacePlane::composedCaret() const {
  Presenter * host = root().presenter_.get();
  return host ? host->frame().caret_ : std::nullopt;
}

std::optional<std::pair<int, int>> SurfacePlane::cursorPosition() const {
  const auto caret = composedCaret();
  if (!caret || caret->shape == scene::CaretShape::HIDDEN) return std::nullopt;
  return std::pair(caret->row, caret->col);
}

// Each part of the last frame is handed out once; a publication-only tree has none.
FrameState * SurfacePlane::frameState() const { return root().presenter_ ? &root().presenter_->frame() : nullptr; }

const std::vector<ImagePlacement> & SurfacePlane::images() const {
  static const std::vector<ImagePlacement> none;
  const FrameState * frame = frameState();
  return frame ? frame->images() : none;
}
std::vector<TextRun> SurfacePlane::takeTextRuns() { return frameState() ? frameState()->takeTextRuns() : std::vector<TextRun>{}; }
std::vector<BackdropLayer> SurfacePlane::takeBackdropLayers() { return frameState() ? frameState()->takeBackdropLayers() : std::vector<BackdropLayer>{}; }
std::vector<ElevatedArea> SurfacePlane::takeElevations() { return frameState() ? frameState()->takeElevations() : std::vector<ElevatedArea>{}; }
std::vector<CursorArea> SurfacePlane::takeMouseCursors() { return frameState() ? frameState()->takeMouseCursors() : std::vector<CursorArea>{}; }
std::vector<CellBorder> SurfacePlane::takeBorders() { return frameState() ? frameState()->takeBorders() : std::vector<CellBorder>{}; }
std::vector<HitArea> SurfacePlane::takeHitAreas() { return frameState() ? frameState()->takeHitAreas() : std::vector<HitArea>{}; }

}  // namespace cellui

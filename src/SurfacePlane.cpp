#include <cellui/SurfacePlane.h>

#include "CellGridSize.h"
#include "FrameState.h"
#include "SceneMirror.h"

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

// Wide enough for the longest status the reader's indicator shows.
constexpr int kIndicatorCols = 20;

uint64_t nextKey() {
  static uint64_t key = 0;
  return ++key;
}

}  // namespace

SurfacePlane::SurfacePlane(CellBuffer & target, const StyleProvider & styles, std::shared_ptr<void> app_context)
  : Plane(std::move(app_context), styles), local_(target.rows(), target.cols()), target_(&target) {
  frame_ = std::make_unique<FrameState>();
  mirror_ = std::make_shared<SceneMirror>();
  check_scene_ = sceneChecksDefaultOn();
  setDim(std::pair(target.rows(), target.cols()));
  setPosition(std::pair(0, 0));
  node_ = mirror_->createPlane(scene::Node(), {}, {}, 0);
  effectsChanged();
  touched();
}

SurfacePlane::SurfacePlane(SurfacePlane & parent)
  : Plane(parent.getAppContext(), parent.getStyles()),
    local_(parent.getDim().first, parent.getDim().second), parent_(&parent) {
  setDim(parent.getDim());
  setPosition(std::pair(0, 0));
  parent.children_.push_back(this);
  if (SceneMirror * scene = parent.sceneMirror(); scene && parent.node_)
    node_ = scene->createPlane(parent.node_, {}, {getDim().first, getDim().second}, ++parent.next_child_order_);
  effectsChanged();
  touched();
}

SurfacePlane::~SurfacePlane() {
  // A writer that still holds a slot sees it closed; nothing of the plane is reachable from it.
  if (!slot_nodes_.empty()) {
    if (SurfacePlane * top = parent_ ? &root() : nullptr; top && top->mirror_) top->mirror_->destroy(slot_nodes_);
  }
  if (node_ && parent_) {
    if (SceneMirror * scene = sceneMirror()) {
      scene->destroy({node_});
    }
  }
  if (editor_ && root().active_reader_ == this) root().active_reader_ = nullptr;
  if (dirty_ && parent_) {
    auto & list = root().dirty_planes_;
    list.erase(std::remove(list.begin(), list.end(), this), list.end());
  }
  for (SurfacePlane * child : children_) child->parent_ = nullptr;
  if (parent_) parent_->children_.erase(std::remove(parent_->children_.begin(), parent_->children_.end(), this), parent_->children_.end());
}

void SurfacePlane::resize(int rows, int cols) {
  rows = std::max(0, rows);
  cols = std::max(0, cols);
  int extra = overscan_ ? 1 : 0;
  if (extra) detail::checkedCellCount(rows, cols);
  CellBuffer resized(rows + extra, cols + extra);
  for (int r = 0; r < std::min(rows + extra, local_.rows()); r++) {
    for (int c = 0; c < std::min(cols + extra, local_.cols()); c++) resized.put(r, c, local_.at(r, c));
  }
  local_ = std::move(resized);
  touched();
  const bool same = getDim() == std::pair(rows, cols);
  Plane::resize(rows, cols);
  if (!same && parent_ && node_) {
    if (SceneMirror * scene = sceneMirror()) scene->resize(node_, {rows, cols});
  }
}

scene::Effects SurfacePlane::effectsNow() const {
  scene::Effects effects;
  effects.elevation = elevation_;
  effects.corner_radius_px = corner_radius_;
  if (border_px_ > 0) effects.border = scene::Border{border_color_, border_px_, border_alpha_};
  effects.casts_shadow = casts_shadow_;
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
  effects.label = name_;
  return effects;
}

void SurfacePlane::effectsChanged() {
  if (!node_) return;
  SceneMirror * scene = sceneMirror();
  if (!scene) return;
  scene::Effects now = effectsNow();
  if (scene::sameEffects(now, effects_sent_)) return;
  scene->effects(node_, now);
  effects_sent_ = std::move(now);
}

void SurfacePlane::setOwnerTag(uint64_t tag) {
  if (ownerTag() == tag) return;
  Plane::setOwnerTag(tag);
  if (!node_) return;
  if (SceneMirror * scene = sceneMirror()) {
    auto now = effectsNow();
    scene->ownerTag(node_, tag, now);
    effects_sent_ = std::move(now);
  }
}

const scene::Owner & SurfacePlane::sceneOwner() const { return root().mirror_->owner(); }

void SurfacePlane::move(int y, int x) {
  const bool same = getPosition() == std::pair(y, x);
  Plane::move(y, x);
  if (!same && parent_ && node_) {
    if (SceneMirror * scene = sceneMirror()) scene->place(node_, {y, x});
  }
}

void SurfacePlane::setVisible(bool visible) {
  const bool same = visible_ == visible;
  visible_ = visible;
  if (!same && parent_ && node_) {
    if (SceneMirror * scene = sceneMirror()) scene->show(node_, visible);
  }
}

void SurfacePlane::setScrollOffset(double rows, double cols) {
  if (!root().smooth_scroll_) rows = cols = 0;
  rows = std::clamp(rows, 0.0, 0.999);
  cols = std::clamp(cols, 0.0, 0.999);
  if ((rows > 0 || cols > 0) && !overscan_) {
    overscan_ = true;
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
    if (SceneMirror * scene = sceneMirror()) scene->scroll(node_, scroll);
    scroll_sent_ = scroll;
  }
}

bool SurfacePlane::invokeCommand(const Command & command) {
  // The command can change the host or destroy the plane.
  auto invoke = root().command_invoker_;
  return !command.empty() && invoke && invoke(command);
}

std::string SurfacePlane::bindingFor(const Command & command) const {
  auto binding = root().command_binding_;
  return !command.empty() && binding ? binding(command) : std::string{};
}

void SurfacePlane::moveToTop() {
  if (!parent_) return;
  auto & siblings = parent_->children_;
  siblings.erase(std::remove(siblings.begin(), siblings.end(), this), siblings.end());
  siblings.push_back(this);
  if (node_) {
    if (SceneMirror * scene = sceneMirror()) scene->order(node_, ++parent_->next_child_order_);
  }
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
  putRun(y, x, cols, text, style, emphasis.ranges.empty() ? nullptr : &emphasis);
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
    TextFace bold = style.face;
    if (emphasis->bold) bold.weight = kWeightBold;
    for (size_t at = 0; at < cut.size();) {
      size_t next = at + 1;
      while (next < cut.size() && (static_cast<unsigned char>(cut[next]) & 0xC0) == 0x80) next++;
      std::optional<size_t> marked;
      for (size_t r = 0; r < emphasis->ranges.size() && !marked; r++) {
        if (static_cast<int>(at) >= emphasis->ranges[r].first && static_cast<int>(at) < emphasis->ranges[r].second) marked = r;
      }
      std::string glyph = cut.substr(at, next - at);
      if (marked) {
        style_.fg = emphasis->colorOf(*marked);
        putstr(y, x + column, glyph, bold);
      }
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
    run.emphasis_fg = emphasis->colorOf(0);
    run.emphasis_bold = emphasis->bold;
    if (!emphasis->colors.empty()) run.emphasis_colors = emphasis->colors;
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
  if (!top.mirror_) return false;
  if (frame) top.mirror_->setFrameRequester(std::move(frame));
  link.key = nextKey();
  link.node = top.mirror_->attachSlot(top, *this, link.key, row, col, rows, cols);
  if (!link.node) return false;
  link.host = top.mirror_;
  std::erase_if(slot_nodes_, [](const scene::Node & n) { return !n.alive(); });
  slot_nodes_.push_back(link.node);
  return true;
}

bool SurfacePlane::attachCellSlot(int row, int col, int rows, int cols, FrameRequester frame, SlotLink & link) {
  SurfacePlane & top = root();
  if (!top.mirror_) return false;
  if (frame) top.mirror_->setFrameRequester(std::move(frame));
  link.key = nextKey();
  link.node = top.mirror_->attachCellSlot(top, *this, link.key, row, col, rows, cols);
  if (!link.node) return false;
  link.host = top.mirror_;
  std::erase_if(slot_nodes_, [](const scene::Node & n) { return !n.alive(); });
  slot_nodes_.push_back(link.node);
  return true;
}

void SurfacePlane::restyleSlots() {
  SurfacePlane & top = root();
  top.style_snapshot_ = top.getStyles().snapshot();
  if (top.mirror_) top.mirror_->restyle(top);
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

void SurfacePlane::refresh() {
  SurfacePlane & top = root();
  top.composeFromScene();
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
                             const std::function<bool(const PlacedImage &)> & equal, const std::function<std::shared_ptr<Image>()> & fresh) {
  touched();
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

void SurfacePlane::drawSharedImageAt(int row, int col, ImageKey key, int width, int height, const std::function<std::vector<uint32_t>()> & render,
                                    int clip_top, int clip_bottom) {
  placeShared(row, col, 0, 0, key, width, height, render, clip_top, clip_bottom);
}

void SurfacePlane::drawSharedImageFitted(int row, int col, int rows, int cols, ImageKey key, int width, int height,
                                        const std::function<std::vector<uint32_t>()> & render, int clip_top, int clip_bottom) {
  if (rows <= 0 || cols <= 0 || root().cell_px_h_ <= 0 || root().cell_px_w_ <= 0) return;  // no pictures here
  placeShared(row, col, rows, cols, key, width, height, render, clip_top, clip_bottom);
}

void SurfacePlane::placeShared(int row, int col, int fit_rows, int fit_cols, ImageKey key, int width, int height,
                              const std::function<std::vector<uint32_t>()> & render, int clip_top, int clip_bottom) {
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

std::pair<int, int> SurfacePlane::screenPosition() const {
  auto [y, x] = getPosition();
  if (!parent_) return {y, x};
  auto [py, px] = parent_->screenPosition();
  return {py + y, px + x};
}

PlaneInfo SurfacePlane::describe() const {
  PlaneInfo info;
  info.name = name_;
  std::tie(info.y, info.x) = getPosition();
  std::tie(info.rows, info.cols) = getDim();
  info.visible = visible_;
  info.elevation = elevation_;
  info.mouse_cursor = mouse_cursor_;
  info.reader = editor_ != nullptr;
  for (const SurfacePlane * child : children_) info.children.push_back(child->describe());
  return info;
}

bool SurfacePlane::shown() const {
  return visible_ && (!parent_ || parent_->shown());
}

std::optional<std::pair<int, int>> SurfacePlane::cursorPosition() const {
  const SurfacePlane * reader = root().active_reader_;
  if (!reader || !reader->reader_plane_ || !reader->reader_plane_->shown()) return std::nullopt;
  auto [y, x] = reader->reader_plane_->screenPosition();
  return std::pair(y, x + reader->reader_cursor_);
}

// The reader.

void SurfacePlane::showReader(const std::string & prompt, int y, int x, int rows, int cols, const std::string & initial_text,
                             std::optional<Color> text_color) {
  if (editor_) return;
  // Whatever was on the row (a longer earlier message) goes, from the
  // field's column on.
  int erase_x = x == -1 ? 0 : x;
  touched();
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
  reader_plane_->effectsChanged();
  reader_plane_->move(y, reader_x_);
  reader_plane_->resize(std::max(1, reader_rows), reader_cols);
  editor_ = std::make_unique<TextField>();
  editor_->setText(initial_text);
  root().active_reader_ = this;
  drawReader();
}

void SurfacePlane::drawReader() {
  if (!editor_ || !reader_plane_) return;
  SurfacePlane & p = *reader_plane_;
  p.erase();
  p.style_ = CellBuffer::Style{};
  p.style_.fg = reader_color_;
  if (reader_backdrop_) {
    p.style_.bg = *reader_backdrop_;
    p.putstr(0, 0, std::string(static_cast<size_t>(p.getDim().second), ' '));
  }
  reader_cursor_ = editor_->draw(p, 0, 0, p.getDim().second).cursor_column;
}

void SurfacePlane::setReaderBackdrop(const Color & c) {
  reader_backdrop_ = c;
  drawReader();
}

std::string SurfacePlane::closeReader() {
  std::string text = editor_ ? editor_->text() : "";
  if (root().active_reader_ == this) root().active_reader_ = nullptr;
  editor_.reset();
  reader_backdrop_.reset();
  reader_plane_.reset();
  indicator_.reset();
  return text;
}

void SurfacePlane::setReaderContents(const std::string & text) {
  if (!editor_) return;
  editor_->setText(text);
  drawReader();
}

void SurfacePlane::insertReaderText(const std::string & text) {
  if (!editor_) return;
  editor_->paste(text);
  drawReader();
}

bool SurfacePlane::insertIntoReader(const std::string & text) {
  SurfacePlane * reader = root().active_reader_;
  if (!reader) return false;
  reader->insertReaderText(text);
  return true;
}

void SurfacePlane::showReaderIndicator(int x, const std::string & s) {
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

bool SurfacePlane::offerKey(const KeyDown & e) {
  if (editor_) {
    editor_->key(e);
    drawReader();
    return true;
  }
  return false;
}

std::vector<TextRun> SurfacePlane::takeTextRuns() { return root().frame_->takeTextRuns(); }
const std::vector<ImagePlacement> & SurfacePlane::images() const { return root().frame_->images(); }
std::vector<BackdropLayer> SurfacePlane::takeBackdropLayers() { return root().frame_->takeBackdropLayers(); }
std::vector<ElevatedArea> SurfacePlane::takeElevations() { return root().frame_->takeElevations(); }
std::vector<CursorArea> SurfacePlane::takeMouseCursors() { return root().frame_->takeMouseCursors(); }
std::vector<CellBorder> SurfacePlane::takeBorders() { return root().frame_->takeBorders(); }
std::vector<HitArea> SurfacePlane::takeHitAreas() { return root().frame_->takeHitAreas(); }

}  // namespace cellui

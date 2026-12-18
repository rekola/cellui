#include "SceneShadow.h"

#include "Compositor.h"

#include <cellui/BufferPlane.h>
#include <cellui/Widget.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <climits>
#include <cstdlib>

namespace cellui {

namespace {

size_t g_total_compared = 0;

bool sameBorder(const std::optional<scene::Border> & a, const std::optional<scene::Border> & b) {
  if (a.has_value() != b.has_value()) return false;
  return !a || (a->color == b->color && a->px == b->px && a->alpha == b->alpha);
}

bool sameEffects(const scene::Effects & a, const scene::Effects & b) {
  return a.elevation == b.elevation && a.corner_radius_px == b.corner_radius_px && sameBorder(a.border, b.border) && a.casts_shadow == b.casts_shadow &&
         a.covers_borders == b.covers_borders && a.elevation_area == b.elevation_area && a.scrim == b.scrim && a.bands == b.bands && a.blend == b.blend &&
         a.blend_alpha == b.blend_alpha && a.mouse_cursor == b.mouse_cursor && a.hit == b.hit && a.base_bg == b.base_bg && a.see_through == b.see_through && a.label == b.label && a.picture == b.picture;
}

// Whether a grid holds exactly these cells and runs.
bool sameGrid(const scene::CellGrid & grid, const CellBuffer & cells, const std::vector<TextRun> & runs) {
  if (grid.rows() != cells.rows() || grid.cols() != cells.cols() || grid.runs() != runs) return false;
  for (int r = 0; r < cells.rows(); r++) {
    for (int c = 0; c < cells.cols(); c++) {
      if (!(grid.at(r, c) == cells.at(r, c))) return false;
    }
  }
  return true;
}

uint64_t tagOf(const BufferPlane * plane) { return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(plane)); }

}  // namespace

SceneShadow::SceneShadow() : owner_(scene::makeScene()) { }

void SceneShadow::update(BufferPlane & root) {
  // The planes reachable from the root, parents before children, siblings bottom to top.
  std::vector<Item> & items = items_;
  items.clear();
  slots_.clear();
  items.push_back({&root, nullptr, 0});
  for (size_t i = 0; i < items.size(); i++) {
    BufferPlane * plane = items[i].plane;
    int order = 0;
    for (BufferPlane * child : plane->children_) items.push_back({child, plane, ++order});
  }

  for (auto & entry : mirrors_) entry.second.seen = false;
  for (auto & entry : pictures_) entry.second.seen = false;

  auto tx = owner_.begin();
  {
    scene::Display display;
    display.size = root.target_ ? scene::Size{root.target_->rows(), root.target_->cols()} : scene::Size{root.getDim().first, root.getDim().second};
    display.cell_width = root.cell_px_w_;
    display.cell_height = root.cell_px_h_;
    display.scale = root.display_scale_;
    display.hdr = root.hdr_pictures_;
    display.default_fg = root.default_fg_;
    display.default_bg = root.default_bg_;
    display.smooth_scroll = root.smooth_scroll_;
    const bool same = display_sent_ && display.size == display_.size && display.cell_width == display_.cell_width && display.cell_height == display_.cell_height &&
                      display.scale == display_.scale && display.hdr == display_.hdr && display.default_fg == display_.default_fg &&
                      display.default_bg == display_.default_bg && display.smooth_scroll == display_.smooth_scroll;
    if (!same) {
      display_ = display;
      display_sent_ = true;
      tx.display(display);
    }
  }

  for (const Item & item : items) {
    BufferPlane & plane = *item.plane;
    auto found = mirrors_.find(&plane);
    const bool is_root = !item.parent;
    if (found == mirrors_.end()) {
      Mirror fresh;
      fresh.node = is_root ? owner_.root() : tx.create(mirrors_.at(item.parent).node);
      // A new node's state is the default one, so everything differing from it is sent below.
      fresh.shown = true;
      if (is_root) fresh.size = {root.getDim().first, root.getDim().second};
      found = mirrors_.emplace(&plane, std::move(fresh)).first;
      tx.tag(found->second.node, tagOf(&plane));
      found->second.parent = item.parent;
    }
    Mirror & mirror = found->second;
    mirror.seen = true;
    if (mirror.parent != item.parent && !is_root) {
      tx.reparent(mirror.node, mirrors_.at(item.parent).node);
      mirror.parent = item.parent;
    }

    const scene::Position position{plane.getPosition().first, plane.getPosition().second};
    if (!(position == mirror.position)) {
      tx.place(mirror.node, position);
      mirror.position = position;
    }
    const scene::Size size{plane.getDim().first, plane.getDim().second};
    if (!(size == mirror.size) && !is_root) {
      tx.resize(mirror.node, size);
      mirror.size = size;
    }
    if (plane.visible_ != mirror.shown) {
      tx.show(mirror.node, plane.visible_);
      mirror.shown = plane.visible_;
    }
    if (item.order != mirror.order) {
      tx.order(mirror.node, item.order);
      mirror.order = item.order;
    }

    scene::Effects effects;
    effects.elevation = plane.elevation_;
    effects.corner_radius_px = plane.corner_radius_;
    if (plane.border_px_ > 0) effects.border = scene::Border{plane.border_color_, plane.border_px_, plane.border_alpha_};
    effects.casts_shadow = plane.casts_shadow_;
    effects.covers_borders = plane.covers_borders_;
    effects.elevation_area = plane.elevation_area_;
    effects.scrim = plane.scrim_;
    if (plane.band_) effects.bands.push_back(*plane.band_);
    effects.blend = plane.blend_;
    effects.blend_alpha = plane.blend_alpha_;
    effects.mouse_cursor = plane.mouse_cursor_;
    effects.hit = plane.owner() != nullptr;
    effects.base_bg = plane.base_bg_;
    effects.see_through = plane.see_through_;
    effects.label = plane.name_;
    if (!sameEffects(effects, mirror.effects)) {
      tx.effects(mirror.node, effects);
      mirror.effects = effects;
    }

    const scene::Scroll scroll{plane.scroll_rows_, plane.scroll_cols_};
    if (!(scroll == mirror.scroll)) {
      tx.scroll(mirror.node, scroll);
      mirror.scroll = scroll;
    }

    // Compared only when something was written since the last look (or the runs changed).
    if (!mirror.grid || plane.local_.changed() || mirror.grid->runs().size() != plane.texts_.size()) {
      plane.local_.markUnchanged();
      if (!mirror.grid || !sameGrid(*mirror.grid, plane.local_, plane.texts_)) {
        mirror.grid = scene::CellGrid::make(plane.local_, plane.texts_);
        tx.content(mirror.node, mirror.grid);
      }
    }

    // Its pictures: its own, then its slots' (whose pictures arrive when the frame has loaded them).
    int picture_order = 0;
    auto mirrorPicture = [&](uint64_t key, int row, int col, const scene::PicturePlacement & placement, std::shared_ptr<const Image> image, bool is_slot, int rect_rows, int rect_cols) {
      PictureMirror & pic = pictures_[key];
      pic.seen = true;
      if (!pic.created) {
        pic.node = tx.create(mirror.node);
        pic.created = true;
        pic.parent = &plane;
        tx.tag(pic.node, key);
      }
      pic.is_slot = is_slot;
      const scene::Position at{row, col};
      if (!(at == pic.position)) {
        tx.place(pic.node, at);
        pic.position = at;
      }
      scene::Size box{rect_rows, rect_cols};
      if (image && root.cell_px_h_ > 0 && root.cell_px_w_ > 0)
        box = {std::min(image->coveredRows(root.cell_px_h_), placement.max_rows), std::min(image->coveredCols(root.cell_px_w_), placement.max_cols)};
      if (!(box == pic.size)) {
        tx.resize(pic.node, box);
        pic.size = box;
      }
      if (++picture_order != pic.order) {
        tx.order(pic.node, picture_order);
        pic.order = picture_order;
      }
      if (!(placement == pic.placement) || !pic.effects_sent) {
        scene::Effects picture_effects;
        picture_effects.picture = placement;
        tx.effects(pic.node, picture_effects);
        pic.placement = placement;
        pic.effects_sent = true;
      }
      if (!is_slot && image != pic.image) {
        tx.content(pic.node, scene::Content(image));
        pic.image = image;
      }
    };
    for (const BufferPlane::PlacedImage & placed : plane.images_) {
      mirrorPicture(placed.key, placed.row, placed.col, scene::PicturePlacement{placed.key, placed.shared, placed.clip_top, placed.clip_bottom, placed.max_rows, placed.max_cols},
                    placed.image, false, 0, 0);
    }
    for (const BufferPlane::SlotAttachment & slot : plane.slots_) {
      mirrorPicture(slot.key, slot.row, slot.col, scene::PicturePlacement{slot.key, {}, INT_MIN, INT_MAX, slot.rows, slot.cols, true}, nullptr, true, slot.rows, slot.cols);
      slots_[slot.key] = &slot;
    }
  }

  for (auto it = mirrors_.begin(); it != mirrors_.end();) {
    if (it->second.seen) {
      ++it;
      continue;
    }
    tx.destroy(it->second.node);
    it = mirrors_.erase(it);
  }
  for (auto it = pictures_.begin(); it != pictures_.end();) {
    if (it->second.seen) {
      ++it;
      continue;
    }
    tx.destroy(it->second.node);
    it = pictures_.erase(it);
  }
  tx.commit();
  owner_.drain();
}

std::vector<std::string> SceneShadow::verify() {
  const std::vector<Item> & items = items_;
  // The scene against the planes.
  std::vector<std::string> found_differences;
  auto differ = [&](const BufferPlane & plane, const std::string & what) {
    found_differences.push_back((plane.name_.empty() ? std::string("(unnamed)") : plane.name_) + ": " + what);
  };
  std::unordered_map<uint64_t, scene::NodeInfo> infos;
  for (scene::NodeInfo & info : owner_.describe()) infos.emplace(info.id, std::move(info));
  if (infos.size() != items.size() + pictures_.size()) found_differences.push_back("the scene has " + std::to_string(infos.size()) + " nodes, the planes and pictures " + std::to_string(items.size() + pictures_.size()));
  for (const Item & item : items) {
    const BufferPlane & plane = *item.plane;
    const Mirror & mirror = mirrors_.at(&plane);
    auto info_it = infos.find(mirror.node.id());
    if (info_it == infos.end()) {
      differ(plane, "no node");
      continue;
    }
    const scene::NodeInfo & info = info_it->second;
    if (info.tag != tagOf(&plane)) differ(plane, "tag");
    if (item.parent && info.parent != mirrors_.at(item.parent).node.id()) differ(plane, "parent");
    if (!(info.position == scene::Position{plane.getPosition().first, plane.getPosition().second})) differ(plane, "position");
    if (!(info.size == scene::Size{plane.getDim().first, plane.getDim().second})) differ(plane, "size");
    if (info.shown != plane.visible_) differ(plane, "shown");
    if (info.order != item.order) differ(plane, "order");
    if (!(info.scroll == scene::Scroll{plane.scroll_rows_, plane.scroll_cols_})) differ(plane, "scroll");
    if (info.effects.elevation != plane.elevation_ || info.effects.corner_radius_px != plane.corner_radius_ || info.effects.casts_shadow != plane.casts_shadow_ ||
        info.effects.covers_borders != plane.covers_borders_ || info.effects.elevation_area != plane.elevation_area_ || info.effects.scrim != plane.scrim_ ||
        info.effects.blend != plane.blend_ || info.effects.blend_alpha != plane.blend_alpha_ || info.effects.mouse_cursor != plane.mouse_cursor_ ||
        info.effects.bands.size() != (plane.band_ ? 1u : 0u) || (plane.band_ && !(info.effects.bands[0] == *plane.band_)) ||
        info.effects.border.has_value() != (plane.border_px_ > 0) || info.effects.hit != (plane.owner() != nullptr) || info.effects.base_bg != plane.base_bg_ ||
        info.effects.see_through != plane.see_through_ || info.effects.label != plane.name_)
      differ(plane, "effects");
    const auto * grid = std::get_if<std::shared_ptr<const scene::CellGrid>>(&info.content);
    if (!grid || !*grid) {
      differ(plane, "no cells");
    } else {
      auto expected = scene::CellGrid::make(plane.local_, plane.texts_);
      if ((*grid)->rows() != expected->rows() || (*grid)->cols() != expected->cols() || (*grid)->cells() != expected->cells() || (*grid)->runs() != expected->runs())
        differ(plane, "cells");
    }
  }
  for (const auto & [key, pic] : pictures_) {
    auto info_it = infos.find(pic.node.id());
    if (info_it == infos.end()) {
      found_differences.push_back("picture " + std::to_string(key) + ": no node");
      continue;
    }
    const scene::NodeInfo & info = info_it->second;
    const auto parent = mirrors_.find(pic.parent);
    if (parent == mirrors_.end() || info.parent != parent->second.node.id()) found_differences.push_back("picture " + std::to_string(key) + ": parent");
    if (!(info.position == pic.position) || !info.effects.picture || !(*info.effects.picture == pic.placement)) found_differences.push_back("picture " + std::to_string(key) + ": place");
    if (!pic.is_slot) {
      const auto * image = std::get_if<std::shared_ptr<const Image>>(&info.content);
      if (!image || *image != pic.image) found_differences.push_back("picture " + std::to_string(key) + ": image");
    }
  }
  checks_++;
  if (!found_differences.empty()) mismatches_++;
  return found_differences;
}

namespace {

bool sameBuffer(const CellBuffer & a, const CellBuffer & b) {
  if (a.rows() != b.rows() || a.cols() != b.cols()) return false;
  for (int r = 0; r < a.rows(); r++) {
    for (int c = 0; c < a.cols(); c++) {
      if (!(a.at(r, c) == b.at(r, c))) return false;
    }
  }
  return true;
}

bool sameScroll(const std::optional<ScrollContent> & a, const std::optional<ScrollContent> & b) {
  if (a.has_value() != b.has_value()) return false;
  if (!a) return true;
  return sameBuffer(a->cells, b->cells) && a->row == b->row && a->col == b->col && a->rows == b->rows && a->cols == b->cols && a->shift_rows == b->shift_rows &&
         a->shift_cols == b->shift_cols && a->band == b->band && a->elevation == b->elevation && a->blend == b->blend && a->blend_alpha == b->blend_alpha;
}

bool sameArea(const ElevatedArea & a, const ElevatedArea & b) {
  return a.row == b.row && a.col == b.col && a.rows == b.rows && a.cols == b.cols && a.elevation == b.elevation && a.name == b.name && a.layer == b.layer &&
         a.shadow == b.shadow && a.shift_row == b.shift_row && a.shift_col == b.shift_col && a.radius == b.radius && a.corner_bg == b.corner_bg && a.scrim == b.scrim &&
         a.see_through == b.see_through && a.border_px == b.border_px && a.border_color == b.border_color && a.border_alpha == b.border_alpha && a.covers == b.covers;
}

}  // namespace

scene::SceneFrame SceneShadow::compose(const std::function<std::shared_ptr<const Image>(uint64_t)> & load) {
  return compositor_.compose(owner_.describe(), owner_.display(), load);
}

std::vector<std::string> SceneShadow::compare(BufferPlane & root, const Compositor & compositor, const scene::SceneFrame & frame) {
  std::vector<std::string> out;
  auto say = [&](const std::string & what) { out.push_back("frame: " + what); };
  if (!sameBuffer(frame.cells, *root.target_)) say("cells");
  if (frame.text_runs != compositor.text_runs_) say("text runs");
  if (frame.covered != compositor.covered_) say("pictures under backdrops");
  if (frame.placements.size() != compositor.placements_.size()) {
    say("pictures");
  } else {
    for (size_t i = 0; i < frame.placements.size(); i++) {
      const ImagePlacement & a = frame.placements[i];
      const ImagePlacement & b = compositor.placements_[i];
      if (a.image != b.image || a.key != b.key || !(a.shared == b.shared) || a.row != b.row || a.col != b.col || a.index != b.index) say("picture " + std::to_string(i));
    }
  }
  if (frame.layers.size() != compositor.layers_.size()) {
    say("layers");
  } else {
    for (size_t i = 0; i < frame.layers.size(); i++) {
      const BackdropLayer & a = frame.layers[i];
      const BackdropLayer & b = compositor.layers_[i];
      if (!sameBuffer(a.cells, b.cells) || !(a.backdrop == b.backdrop) || a.row != b.row || a.col != b.col || a.rows != b.rows || a.cols != b.cols || !sameScroll(a.scroll, b.scroll))
        say("layer " + std::to_string(i));
    }
  }
  if (frame.elevations.size() != compositor.elevations_.size()) {
    say("elevated areas");
  } else {
    for (size_t i = 0; i < frame.elevations.size(); i++) {
      if (!sameArea(frame.elevations[i], compositor.elevations_[i])) say("elevated area " + std::to_string(i));
    }
  }
  if (frame.mouse_cursors.size() != compositor.mouse_cursors_.size()) {
    say("mouse cursors");
  } else {
    for (size_t i = 0; i < frame.mouse_cursors.size(); i++) {
      const CursorArea & a = frame.mouse_cursors[i];
      const CursorArea & b = compositor.mouse_cursors_[i];
      if (a.row != b.row || a.col != b.col || a.rows != b.rows || a.cols != b.cols || a.cursor != b.cursor) say("mouse cursor " + std::to_string(i));
    }
  }
  if (frame.borders.size() != compositor.borders_.size()) {
    say("borders");
  } else {
    for (size_t i = 0; i < frame.borders.size(); i++) {
      const CellBorder & a = frame.borders[i];
      const CellBorder & b = compositor.borders_[i];
      if (a.row != b.row || a.col != b.col || a.edges != b.edges || !(a.color == b.color)) say("border " + std::to_string(i));
    }
  }
  if (frame.hits.size() != compositor.hit_areas_.size()) {
    say("hit areas");
  } else {
    for (size_t i = 0; i < frame.hits.size(); i++) {
      const scene::SceneFrame::Hit & a = frame.hits[i];
      const HitArea & b = compositor.hit_areas_[i];
      auto plane = mirrors_.find(reinterpret_cast<const BufferPlane *>(static_cast<uintptr_t>(a.tag)));
      const bool same_owner = plane != mirrors_.end() && plane->first->owner() == b.widget;
      if (a.row != b.row || a.col != b.col || a.rows != b.rows || a.cols != b.cols || !same_owner) say("hit area " + std::to_string(i));
    }
  }
  frames_++;
  g_total_compared++;
  if (!out.empty()) mismatches_++;
  return out;
}

namespace {
bool g_default = [] {
  const char * env = std::getenv("CELLUI_SCENE_SHADOW");
  return env && *env && env[0] != '0';
}();
std::function<void(const std::string &)> g_failure;
}  // namespace

size_t BufferPlane::sceneShadowTotal() { return g_total_compared; }
void BufferPlane::setSceneShadowDefault(bool on) { g_default = on; }
void BufferPlane::setSceneShadowFailure(std::function<void(const std::string &)> handler) { g_failure = std::move(handler); }

void BufferPlane::enableSceneShadow(bool on) {
  BufferPlane & top = root();
  if (on && !top.reference_) top.reference_ = std::make_unique<Compositor>();
  if (!on) top.reference_.reset();
}
bool BufferPlane::sceneShadowEnabled() const { return static_cast<bool>(root().reference_); }
size_t BufferPlane::sceneShadowChecks() const { return root().shadow_ ? root().shadow_->checks() : 0; }
size_t BufferPlane::sceneShadowFrames() const { return root().shadow_ ? root().shadow_->frames() : 0; }
size_t BufferPlane::sceneShadowMismatches() const { return root().shadow_ ? root().shadow_->mismatches() : 0; }

namespace {
void report(const std::vector<std::string> & differences, const char * heading) {
  if (differences.empty()) return;
  std::string message = heading;
  for (const std::string & d : differences) message += "\n  " + d;
  if (g_failure) {
    g_failure(message);
    return;
  }
  std::fprintf(stderr, "%s\n", message.c_str());
  std::abort();
}
}  // namespace

void BufferPlane::composeFromScene() {
  if (!target_ || !shadow_) return;
  SceneShadow & scene = *shadow_;
  scene.update(*this);
  if (reference_) {
    report(scene.verify(), "scene shadow differs from the planes:");
    // The plane compositor loads the slots; the scene's frame is given the same pictures.
    reference_->run(*this);
  }
  const auto load = [&](uint64_t key) -> std::shared_ptr<const Image> {
    if (reference_) {
      for (const Compositor::LoadedSlot & loaded : reference_->loaded_slots_) {
        if (loaded.placed.key == key) return loaded.placed.image;
      }
      return nullptr;
    }
    const SlotAttachment * attachment = scene.slot(key);
    if (!attachment || attachment->rows <= 0 || attachment->cols <= 0) return nullptr;
    return attachment->state->load();
  };
  scene::SceneFrame frame = scene.compose(load);
  if (reference_) report(scene.compare(*this, *reference_, frame), "the frame composed from the scene differs from the planes':");
  // A slot whose picture lies under an active backdrop is paused for as long as it does (ImageSlot::setPauseUnderBackdrop()).
  for (uint64_t key : frame.slots) {
    const SlotAttachment * attachment = scene.slot(key);
    if (attachment && attachment->state->pause_under_backdrop.load(std::memory_order_acquire))
      attachment->state->setPaused(std::binary_search(frame.covered.begin(), frame.covered.end(), key));
  }
  *target_ = std::move(frame.cells);
  Compositor & out = *compositor_;
  out.placements_ = std::move(frame.placements);
  out.text_runs_ = std::move(frame.text_runs);
  out.layers_ = std::move(frame.layers);
  out.elevations_ = std::move(frame.elevations);
  out.mouse_cursors_ = std::move(frame.mouse_cursors);
  out.borders_ = std::move(frame.borders);
  out.hit_areas_.clear();
  for (const scene::SceneFrame::Hit & hit : frame.hits) {
    Widget * owner = reinterpret_cast<const BufferPlane *>(static_cast<uintptr_t>(hit.tag))->owner();
    if (!owner) continue;
    out.hit_areas_.push_back(HitArea{ hit.row, hit.col, hit.rows, hit.cols, owner, owner->life() });
  }
}

bool BufferPlane::sceneShadowDefaultOn() { return g_default; }

}  // namespace cellui

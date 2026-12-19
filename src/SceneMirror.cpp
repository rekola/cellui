#include "SceneMirror.h"

#include "FrameState.h"

#include <cellui/BufferPlane.h>
#include <cellui/Widget.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <climits>
#include <cstdlib>

namespace cellui {

namespace {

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

SceneMirror::SceneMirror() : owner_(scene::makeScene()) { }

void SceneMirror::update(BufferPlane & root) {
  // The planes reachable from the root, parents before children, siblings bottom to top.
  std::vector<Item> & items = items_;
  items.clear();
  items.push_back({&root, nullptr, 0});
  for (size_t i = 0; i < items.size(); i++) {
    BufferPlane * plane = items[i].plane;
    int order = 0;
    for (BufferPlane * child : plane->children_) items.push_back({child, plane, ++order});
  }

  for (auto & entry : mirrors_) entry.second.seen = false;
  for (auto & entry : pictures_) entry.second.seen = false;

  for (auto it = slot_nodes_.begin(); it != slot_nodes_.end();) it = it->second.alive() ? std::next(it) : slot_nodes_.erase(it);
  auto tx = owner_.begin();
  sendDisplay(root, tx);

  for (const Item & item : items) {
    BufferPlane & plane = *item.plane;
    auto found = mirrors_.find(&plane);
    const bool is_root = !item.parent;
    if (found == mirrors_.end()) {
      Mirror fresh;
      // The plane made its node with itself; a node's other state is the default one, so what differs is sent below.
      if (!plane.node_) {
        plane.node_ = is_root ? owner_.root() : tx.create(mirrors_.at(item.parent).node);
        tx.tag(plane.node_, tagOf(&plane));
      }
      fresh.node = plane.node_;
      found = mirrors_.emplace(&plane, std::move(fresh)).first;
      found->second.parent = item.parent;
    }
    Mirror & mirror = found->second;
    mirror.seen = true;
    if (mirror.parent != item.parent && !is_root) {
      tx.reparent(mirror.node, mirrors_.at(item.parent).node);
      mirror.parent = item.parent;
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

    // Its pictures.
    int picture_order = 0;
    auto mirrorPicture = [&](uint64_t key, int row, int col, const scene::PicturePlacement & placement, std::shared_ptr<const Image> image) {
      PictureMirror & pic = pictures_[key];
      pic.seen = true;
      if (!pic.created) {
        pic.node = tx.create(mirror.node);
        pic.created = true;
        pic.parent = &plane;
        tx.tag(pic.node, key);
      }
      const scene::Position at{row, col};
      if (!(at == pic.position)) {
        tx.place(pic.node, at);
        pic.position = at;
      }
      scene::Size box{0, 0};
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
      if (image != pic.image) {
        tx.content(pic.node, scene::Content(image));
        pic.image = image;
      }
    };
    for (const BufferPlane::PlacedImage & placed : plane.images_) {
      mirrorPicture(placed.key, placed.row, placed.col, scene::PicturePlacement{placed.key, placed.shared, placed.clip_top, placed.clip_bottom, placed.max_rows, placed.max_cols},
                    placed.image);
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
  tx.commit(false);
  owner_.drain();
}

std::vector<std::string> SceneMirror::verify() {
  const std::vector<Item> & items = items_;
  // The scene against the planes.
  std::vector<std::string> found_differences;
  auto differ = [&](const BufferPlane & plane, const std::string & what) {
    found_differences.push_back((plane.name_.empty() ? std::string("(unnamed)") : plane.name_) + ": " + what);
  };
  std::unordered_map<uint64_t, scene::NodeInfo> infos;
  for (scene::NodeInfo & info : owner_.describe()) infos.emplace(info.id, std::move(info));
  if (infos.size() != items.size() + pictures_.size() + slot_nodes_.size()) found_differences.push_back("the scene has " + std::to_string(infos.size()) + " nodes, the planes, pictures and slots " + std::to_string(items.size() + pictures_.size() + slot_nodes_.size()));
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
    const auto * image = std::get_if<std::shared_ptr<const Image>>(&info.content);
    if (!image || *image != pic.image) found_differences.push_back("picture " + std::to_string(key) + ": image");
  }
  checks_++;
  if (!found_differences.empty()) mismatches_++;
  return found_differences;
}

scene::SceneFrame SceneMirror::compose() { return compositor_.compose(owner_.describe(), owner_.display()); }

void SceneMirror::tookSlots(const std::vector<uint64_t> & keys, const std::vector<uint64_t> & covered) {
  for (uint64_t key : keys) {
    auto found = slot_nodes_.find(key);
    if (found == slot_nodes_.end()) continue;
    const scene::Node & node = found->second;
    owner_.consume(node);
    if (owner_.pausesUnderBackdrop(node)) owner_.setPaused(node, std::binary_search(covered.begin(), covered.end(), key));
  }
}

scene::Display SceneMirror::displayFor(BufferPlane & root) const {
  scene::Display display;
  display.size = root.target_ ? scene::Size{root.target_->rows(), root.target_->cols()} : scene::Size{root.getDim().first, root.getDim().second};
  display.cell_width = root.cell_px_w_;
  display.cell_height = root.cell_px_h_;
  display.scale = root.display_scale_;
  display.hdr = root.hdr_pictures_;
  display.default_fg = root.default_fg_;
  display.default_bg = root.default_bg_;
  display.smooth_scroll = root.smooth_scroll_;
  if (!root.style_snapshot_) root.style_snapshot_ = root.getStyles().snapshot();
  display.style = root.style_snapshot_;
  return display;
}

void SceneMirror::sendDisplay(BufferPlane & root, scene::OwnerTransaction & tx) {
  const scene::Display display = displayFor(root);
  const bool same = display_sent_ && display.size == display_.size && display.cell_width == display_.cell_width && display.cell_height == display_.cell_height &&
                    display.scale == display_.scale && display.hdr == display_.hdr && display.default_fg == display_.default_fg &&
                    display.default_bg == display_.default_bg && display.smooth_scroll == display_.smooth_scroll && display.style == display_.style;
  if (same) return;
  display_ = display;
  display_sent_ = true;
  tx.display(display);
}

void SceneMirror::restyle(BufferPlane & root) {
  auto tx = owner_.begin();
  sendDisplay(root, tx);
  tx.commit(false);
  owner_.drain();
}

scene::Node SceneMirror::attachSlot(BufferPlane & root, BufferPlane & plane, uint64_t key, int row, int col, int rows, int cols) {
  update(root);
  auto found = mirrors_.find(&plane);
  if (found == mirrors_.end()) return {};
  auto tx = owner_.begin();
  scene::Node node = tx.create(found->second.node);
  tx.tag(node, key);
  tx.place(node, scene::Position{row, col});
  tx.resize(node, scene::Size{rows, cols});
  // Pictures are drawn in their order, a slot's after the plane's own.
  tx.order(node, 1 << 20);
  scene::Effects effects;
  effects.picture = scene::PicturePlacement{key, {}, INT_MIN, INT_MAX, rows, cols, true};
  tx.effects(node, effects);
  tx.show(node, false);
  tx.commit(false);
  owner_.drain();
  slot_nodes_[key] = node;
  return node;
}

scene::Node SceneMirror::createPlane(const scene::Node & parent, uint64_t tag, scene::Position position, scene::Size size) {
  auto tx = owner_.begin();
  scene::Node node = parent ? tx.create(parent) : owner_.root();
  tx.tag(node, tag);
  if (parent) {
    if (!(position == scene::Position{})) tx.place(node, position);
    tx.resize(node, size);
  }
  tx.commit(false);
  return node;
}

void SceneMirror::place(const scene::Node & node, scene::Position position) {
  auto tx = owner_.begin();
  tx.place(node, position);
  tx.commit(false);
}

void SceneMirror::resize(const scene::Node & node, scene::Size size) {
  auto tx = owner_.begin();
  tx.resize(node, size);
  tx.commit(false);
}

void SceneMirror::show(const scene::Node & node, bool shown) {
  auto tx = owner_.begin();
  tx.show(node, shown);
  tx.commit(false);
}

void SceneMirror::destroy(const std::vector<scene::Node> & nodes) {
  auto tx = owner_.begin();
  for (const scene::Node & node : nodes) tx.destroy(node);
  tx.commit(false);
  owner_.drain();
}

namespace {
bool g_default = [] {
  const char * env = std::getenv("CELLUI_SCENE_CHECKS");
  return env && *env && env[0] != '0';
}();
std::function<void(const std::string &)> g_failure;
}  // namespace

void BufferPlane::setSceneChecksDefault(bool on) { g_default = on; }
void BufferPlane::setSceneCheckFailure(std::function<void(const std::string &)> handler) { g_failure = std::move(handler); }
bool BufferPlane::sceneChecksDefaultOn() { return g_default; }

void BufferPlane::enableSceneChecks(bool on) { root().check_scene_ = on; }
bool BufferPlane::sceneChecksEnabled() const { return root().check_scene_; }
size_t BufferPlane::sceneChecks() const { return root().mirror_ ? root().mirror_->checks() : 0; }
size_t BufferPlane::sceneCheckMismatches() const { return root().mirror_ ? root().mirror_->mismatches() : 0; }

void BufferPlane::composeFromScene() {
  if (!target_ || !mirror_) return;
  SceneMirror & scene = *mirror_;
  scene.update(*this);
  if (check_scene_) {
    // The scene against the planes it was just brought up to.
    const std::vector<std::string> differences = scene.verify();
    if (!differences.empty()) {
      std::string message = "the scene differs from the planes:";
      for (const std::string & d : differences) message += "\n  " + d;
      if (g_failure) {
        g_failure(message);
      } else {
        std::fprintf(stderr, "%s\n", message.c_str());
        std::abort();
      }
    }
  }
  scene::SceneFrame frame = scene.compose();
  scene.tookSlots(frame.slots, frame.covered);
  *target_ = std::move(frame.cells);
  FrameState & out = *frame_;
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

}  // namespace cellui


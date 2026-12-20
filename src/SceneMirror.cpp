#include "SceneMirror.h"

#include "FrameState.h"

#include <cellui/SurfacePlane.h>
#include <cellui/Widget.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <climits>
#include <cstdlib>

namespace cellui {

namespace {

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

uint64_t tagOf(const SurfacePlane * plane) { return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(plane)); }

}  // namespace

namespace scene {
static bool sameBorder(const std::optional<scene::Border> & a, const std::optional<scene::Border> & b) {
  if (a.has_value() != b.has_value()) return false;
  return !a || (a->color == b->color && a->px == b->px && a->alpha == b->alpha);
}

bool sameEffects(const scene::Effects & a, const scene::Effects & b) {
  return a.elevation == b.elevation && a.corner_radius_px == b.corner_radius_px && sameBorder(a.border, b.border) && a.casts_shadow == b.casts_shadow &&
         a.covers_borders == b.covers_borders && a.elevation_area == b.elevation_area && a.scrim == b.scrim && a.bands == b.bands && a.blend == b.blend &&
         a.blend_alpha == b.blend_alpha && a.mouse_cursor == b.mouse_cursor && a.hit == b.hit && a.base_bg == b.base_bg && a.see_through == b.see_through && a.label == b.label && a.picture == b.picture && a.writer == b.writer;
}

}  // namespace scene

SceneMirror::SceneMirror() : owner_(scene::makeScene()) { }

void SceneMirror::update(SurfacePlane & root) {
  root_ = &root;
  for (auto it = slot_nodes_.begin(); it != slot_nodes_.end();) it = it->second.alive() ? std::next(it) : slot_nodes_.erase(it);
  auto tx = owner_.begin();
  // A new cell size or scale changes how far a picture reaches, so every plane is looked at again.
  if (sendDisplay(root, tx)) {
    std::vector<SurfacePlane *> all{&root};
    for (size_t i = 0; i < all.size(); i++) all.insert(all.end(), all[i]->children_.begin(), all[i]->children_.end());
    for (SurfacePlane * plane : all) plane->touched();
  }

  std::vector<SurfacePlane *> dirty = std::move(root.dirty_planes_);
  root.dirty_planes_.clear();
  for (SurfacePlane * plane : dirty) plane->dirty_ = false;
  for (SurfacePlane * planep : dirty) {
    SurfacePlane & plane = *planep;
    if (!plane.scene_state_) plane.scene_state_ = std::make_unique<PlaneMirror>();
    PlaneMirror & mirror = *plane.scene_state_;

    // Compared only when something was written since the last look (or the runs changed).
    if (!mirror.grid || plane.local_.changed() || mirror.grid->runs().size() != plane.texts_.size()) {
      plane.local_.markUnchanged();
      if (!mirror.grid || !sameGrid(*mirror.grid, plane.local_, plane.texts_)) {
        mirror.grid = scene::CellGrid::make(plane.local_, plane.texts_);
        tx.content(plane.node_, mirror.grid);
      }
    }

    // Its pictures.
    int picture_order = 0;
    std::vector<uint64_t> keys;
    for (const SurfacePlane::PlacedImage & placed : plane.images_) {
      const uint64_t key = placed.key;
      const scene::PicturePlacement placement{placed.key, placed.shared, placed.clip_top, placed.clip_bottom, placed.max_rows, placed.max_cols};
      keys.push_back(key);
      PictureMirror & pic = mirror.pictures[key];
      if (!pic.created) {
        pic.node = tx.create(plane.node_);
        pic.created = true;
        tx.tag(pic.node, key);
      }
      const scene::Position at{placed.row, placed.col};
      if (!(at == pic.position)) {
        tx.place(pic.node, at);
        pic.position = at;
      }
      scene::Size box{0, 0};
      if (placed.image && root.cell_px_h_ > 0 && root.cell_px_w_ > 0)
        box = {std::min(placed.image->coveredRows(root.cell_px_h_), placement.max_rows), std::min(placed.image->coveredCols(root.cell_px_w_), placement.max_cols)};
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
      if (placed.image != pic.image) {
        tx.content(pic.node, scene::Content(placed.image));
        pic.image = placed.image;
      }
    }
    // Those it no longer shows.
    for (uint64_t old : mirror.picture_keys) {
      if (std::find(keys.begin(), keys.end(), old) != keys.end()) continue;
      auto gone = mirror.pictures.find(old);
      if (gone == mirror.pictures.end()) continue;
      tx.destroy(gone->second.node);
      mirror.pictures.erase(gone);
    }
    mirror.picture_keys = std::move(keys);
  }
  tx.commit(false);
  owner_.drain();
}

std::vector<std::string> SceneMirror::verify() {
  std::vector<Item> & items = items_;
  items.clear();
  items.push_back({root_, nullptr, 0});
  for (size_t i = 0; i < items.size(); i++) {
    SurfacePlane * plane = items[i].plane;
    int order = 0;
    for (SurfacePlane * child : plane->children_) items.push_back({child, plane, ++order});
  }
  // The scene against the planes.
  std::vector<std::string> found_differences;
  auto differ = [&](const SurfacePlane & plane, const std::string & what) {
    found_differences.push_back((plane.name_.empty() ? std::string("(unnamed)") : plane.name_) + ": " + what);
  };
  std::unordered_map<uint64_t, scene::NodeInfo> infos;
  for (scene::NodeInfo & info : owner_.describe()) infos.emplace(info.id, std::move(info));
  size_t picture_count = 0;
  for (const Item & item : items) picture_count += item.plane->scene_state_ ? item.plane->scene_state_->pictures.size() : 0;
  if (infos.size() != items.size() + picture_count + slot_nodes_.size()) found_differences.push_back("the scene has " + std::to_string(infos.size()) + " nodes, the planes, pictures and slots " + std::to_string(items.size() + picture_count + slot_nodes_.size()));
  for (const Item & item : items) {
    const SurfacePlane & plane = *item.plane;
    auto info_it = infos.find(plane.node_.id());
    if (info_it == infos.end()) {
      differ(plane, "no node");
      continue;
    }
    const scene::NodeInfo & info = info_it->second;
    if (info.tag != tagOf(&plane)) differ(plane, "tag");
    if (item.parent && info.parent != item.parent->node_.id()) differ(plane, "parent");
    if (!(info.position == scene::Position{plane.getPosition().first, plane.getPosition().second})) differ(plane, "position");
    if (!(info.size == scene::Size{plane.getDim().first, plane.getDim().second})) differ(plane, "size");
    if (info.shown != plane.visible_) differ(plane, "shown");
    {
      // Its children, bottom to top, are in drawing order: the scene breaks a tie by creation.
      int last = INT_MIN;
      for (const SurfacePlane * child : plane.children_) {
        const auto kid = infos.find(child->node_.id());
        if (kid == infos.end()) continue;
        if (kid->second.order < last) differ(plane, "order of children");
        last = kid->second.order;
      }
    }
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
  for (const Item & item : items) {
    if (!item.plane->scene_state_) continue;
    for (const auto & [key, pic] : item.plane->scene_state_->pictures) {
      auto info_it = infos.find(pic.node.id());
      if (info_it == infos.end()) {
        found_differences.push_back("picture " + std::to_string(key) + ": no node");
        continue;
      }
      const scene::NodeInfo & info = info_it->second;
      if (info.parent != item.plane->node_.id()) found_differences.push_back("picture " + std::to_string(key) + ": parent");
      if (!(info.position == pic.position) || !info.effects.picture || !(*info.effects.picture == pic.placement)) found_differences.push_back("picture " + std::to_string(key) + ": place");
      const auto * image = std::get_if<std::shared_ptr<const Image>>(&info.content);
      if (!image || *image != pic.image) found_differences.push_back("picture " + std::to_string(key) + ": image");
    }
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

scene::Display SceneMirror::displayFor(SurfacePlane & root) const {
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

bool SceneMirror::sendDisplay(SurfacePlane & root, scene::OwnerTransaction & tx) {
  const scene::Display display = displayFor(root);
  const bool same = display_sent_ && display.size == display_.size && display.cell_width == display_.cell_width && display.cell_height == display_.cell_height &&
                    display.scale == display_.scale && display.hdr == display_.hdr && display.default_fg == display_.default_fg &&
                    display.default_bg == display_.default_bg && display.smooth_scroll == display_.smooth_scroll && display.style == display_.style;
  if (same) return false;
  display_ = display;
  display_sent_ = true;
  tx.display(display);
  return true;
}

void SceneMirror::restyle(SurfacePlane & root) {
  auto tx = owner_.begin();
  sendDisplay(root, tx);
  tx.commit(false);
  owner_.drain();
}

scene::Node SceneMirror::attachSlot(SurfacePlane & root, SurfacePlane & plane, uint64_t key, int row, int col, int rows, int cols) {
  update(root);
  if (!plane.node_) return {};
  auto tx = owner_.begin();
  scene::Node node = tx.create(plane.node_);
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

scene::Node SceneMirror::attachCellSlot(SurfacePlane & root, SurfacePlane & plane, uint64_t key, int row, int col, int rows, int cols) {
  update(root);
  if (!plane.node_) return {};
  auto tx = owner_.begin();
  scene::Node node = tx.create(plane.node_);
  tx.tag(node, key);
  tx.place(node, scene::Position{row, col});
  tx.resize(node, scene::Size{rows, cols});
  tx.order(node, 1 << 20);
  scene::Effects effects;
  effects.writer = true;
  tx.effects(node, effects);
  tx.show(node, false);
  tx.commit(false);
  owner_.drain();
  slot_nodes_[key] = node;
  return node;
}

scene::Node SceneMirror::createPlane(const scene::Node & parent, uint64_t tag, scene::Position position, scene::Size size, int order) {
  auto tx = owner_.begin();
  scene::Node node = parent ? tx.create(parent) : owner_.root();
  tx.tag(node, tag);
  if (parent) {
    if (!(position == scene::Position{})) tx.place(node, position);
    tx.resize(node, size);
    tx.order(node, order);
  }
  tx.commit(false);
  return node;
}

void SceneMirror::effects(const scene::Node & node, const scene::Effects & effects) {
  auto tx = owner_.begin();
  tx.effects(node, effects);
  tx.commit(false);
}

void SceneMirror::order(const scene::Node & node, int order) {
  auto tx = owner_.begin();
  tx.order(node, order);
  tx.commit(false);
}

void SceneMirror::scroll(const scene::Node & node, scene::Scroll scroll) {
  auto tx = owner_.begin();
  tx.scroll(node, scroll);
  tx.commit(false);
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

void SurfacePlane::setSceneChecksDefault(bool on) { g_default = on; }
void SurfacePlane::setSceneCheckFailure(std::function<void(const std::string &)> handler) { g_failure = std::move(handler); }
bool SurfacePlane::sceneChecksDefaultOn() { return g_default; }

void SurfacePlane::enableSceneChecks(bool on) { root().check_scene_ = on; }
bool SurfacePlane::sceneChecksEnabled() const { return root().check_scene_; }
size_t SurfacePlane::sceneChecks() const { return root().mirror_ ? root().mirror_->checks() : 0; }
void SurfacePlane::composeNextRefresh() {
  if (root().mirror_) root().mirror_->forgetFrame();
}
size_t SurfacePlane::sceneComposes() const { return root().mirror_ ? root().mirror_->composes() : 0; }
size_t SurfacePlane::sceneReuses() const { return root().mirror_ ? root().mirror_->reuses() : 0; }
size_t SurfacePlane::sceneCheckMismatches() const { return root().mirror_ ? root().mirror_->mismatches() : 0; }

void SurfacePlane::composeFromScene() {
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
  // With nothing applied since the last frame there is nothing to compose: the cells are still in the target and the
  // rest is the last frame's, handed out again (what a frame of the application's does not change costs a copy).
  const bool reuse = scene.unchanged() && scene.sizedAs(target_->rows(), target_->cols());
  if (!reuse) {
    scene::SceneFrame frame = scene.compose();
    scene.tookSlots(frame.slots, frame.covered);
    *target_ = std::move(frame.cells);
    scene.last() = std::move(frame);  // the cells in it are gone: they are the target's
  }
  scene.composed(reuse, target_->rows(), target_->cols());
  const scene::SceneFrame & frame = scene.last();
  FrameState & out = *frame_;
  out.placements_ = frame.placements;
  out.text_runs_ = frame.text_runs;
  out.layers_ = frame.layers;
  out.elevations_ = frame.elevations;
  out.mouse_cursors_ = frame.mouse_cursors;
  out.borders_ = frame.borders;
  out.hit_areas_.clear();
  for (const scene::SceneFrame::Hit & hit : frame.hits) {
    Widget * owner = reinterpret_cast<const SurfacePlane *>(static_cast<uintptr_t>(hit.tag))->owner();
    if (!owner) continue;
    out.hit_areas_.push_back(HitArea{ hit.row, hit.col, hit.rows, hit.cols, owner, owner->life() });
  }
}

}  // namespace cellui


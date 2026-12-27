#include "SurfaceScene.h"

#include "FrameState.h"

#include <cellui/SurfacePlane.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <climits>
#include <cstdlib>

namespace cellui {

namespace scene {
static bool sameBorder(const std::optional<scene::Border> & a, const std::optional<scene::Border> & b) {
  if (a.has_value() != b.has_value()) return false;
  return !a || (a->color == b->color && a->px == b->px && a->alpha == b->alpha);
}

bool sameEffects(const scene::Effects & a, const scene::Effects & b) {
  return a.elevation == b.elevation && a.corner_radius_px == b.corner_radius_px && sameBorder(a.border, b.border) && a.hatch == b.hatch && a.casts_shadow == b.casts_shadow && a.inset_shadow == b.inset_shadow &&
         a.covers_borders == b.covers_borders && a.elevation_area == b.elevation_area && a.scrim == b.scrim && a.bands == b.bands && a.clip_rect == b.clip_rect && a.blend == b.blend &&
         a.blend_alpha == b.blend_alpha && a.mouse_cursor == b.mouse_cursor && a.hit == b.hit && a.base_bg == b.base_bg && a.see_through == b.see_through && a.label == b.label && a.picture == b.picture && a.writer == b.writer && a.writer_key == b.writer_key;
}

}  // namespace scene

SurfaceScene::SurfaceScene() : owner_(scene::makeScene()) { }

void SurfaceScene::update(SurfacePlane & root) {
  root_ = &root;
  for (auto it = slot_nodes_.begin(); it != slot_nodes_.end();) it = it->second.alive() ? std::next(it) : slot_nodes_.erase(it);
  auto tx = owner_.begin();
  if (root.display_dirty_ || !(targetSize(root) == sent_size_)) sendDisplay(root, tx);
  std::vector<SurfacePlane *> dirty = std::move(root.dirty_planes_);
  root.dirty_planes_.clear();
  for (SurfacePlane * plane : dirty) {
    plane->dirty_ = false;
    plane->freeze(tx, root.cell_px_h_, root.cell_px_w_);
  }
  tx.commit(false);
  owner_.drain();
}

scene::Size SurfaceScene::targetSize(const SurfacePlane & root) {
  return root.target_ ? scene::Size{root.target_->rows(), root.target_->cols()} : scene::Size{root.getDim().first, root.getDim().second};
}

void SurfaceScene::sendDisplay(SurfacePlane & root, scene::OwnerTransaction & tx) {
  scene::Display display;
  display.size = targetSize(root);
  display.cell_width = root.cell_px_w_;
  display.cell_height = root.cell_px_h_;
  display.scale = root.display_scale_;
  display.hdr = root.hdr_pictures_;
  display.default_fg = root.default_fg_;
  display.default_bg = root.default_bg_;
  display.smooth_scroll = root.smooth_scroll_;
  if (!root.style_snapshot_) root.style_snapshot_ = root.getStyles().snapshot();
  display.style = root.style_snapshot_;
  tx.display(display);
  sent_size_ = display.size;
  root.display_dirty_ = false;
}

void SurfaceScene::restyle(SurfacePlane & root) {
  auto tx = owner_.begin();
  sendDisplay(root, tx);
  tx.commit(false);
  owner_.drain();
}

scene::Node SurfaceScene::attachSlot(SurfacePlane & root, SurfacePlane & plane, uint64_t key, int row, int col, int rows, int cols) {
  update(root);
  if (!plane.node_) return {};
  auto tx = owner_.begin();
  scene::Node node = tx.create(plane.node_);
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

scene::Node SurfaceScene::attachCellSlot(SurfacePlane & root, SurfacePlane & plane, uint64_t key, int row, int col, int rows, int cols) {
  update(root);
  if (!plane.node_) return {};
  auto tx = owner_.begin();
  scene::Node node = tx.create(plane.node_);
  tx.place(node, scene::Position{row, col});
  tx.resize(node, scene::Size{rows, cols});
  tx.order(node, 1 << 20);
  scene::Effects effects;
  effects.writer = true;
  effects.writer_key = key;
  tx.effects(node, effects);
  tx.show(node, false);
  tx.commit(false);
  owner_.drain();
  slot_nodes_[key] = node;
  return node;
}

scene::Node SurfaceScene::createPlane(const scene::Node & parent, scene::Position position, scene::Size size, int order) {
  auto tx = owner_.begin();
  scene::Node node = parent ? tx.create(parent) : owner_.root();
  if (parent) {
    if (!(position == scene::Position{})) tx.place(node, position);
    tx.resize(node, size);
    tx.order(node, order);
  }
  tx.commit(false);
  owner_.drain();
  return node;
}

void SurfaceScene::destroy(const std::vector<scene::Node> & nodes) {
  auto tx = owner_.begin();
  for (const scene::Node & node : nodes) tx.destroy(node);
  tx.commit(false);
  owner_.drain();
}

}  // namespace cellui


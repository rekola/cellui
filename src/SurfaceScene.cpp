#include "SurfaceScene.h"

#include "FrameState.h"

#include <cellui/SurfacePlane.h>

#include <cstdint>
#include <utility>

namespace cellui {

namespace scene {
static bool sameBorder(const std::optional<scene::Border> & a, const std::optional<scene::Border> & b) {
  if (a.has_value() != b.has_value()) return false;
  return !a || (a->color == b->color && a->px == b->px && a->alpha == b->alpha);
}

bool sameEffects(const scene::Effects & a, const scene::Effects & b) {
  return a.elevation == b.elevation && a.corner_radius_px == b.corner_radius_px && sameBorder(a.border, b.border) && a.hatch == b.hatch && a.casts_shadow == b.casts_shadow && a.inset_shadow == b.inset_shadow &&
         a.covers_borders == b.covers_borders && a.elevation_area == b.elevation_area && a.scrim == b.scrim && a.bands == b.bands && a.blend == b.blend &&
         a.blend_alpha == b.blend_alpha && a.mouse_cursor == b.mouse_cursor && a.hit == b.hit && a.base_bg == b.base_bg && a.see_through == b.see_through && a.label == b.label && a.picture == b.picture && a.writer == b.writer && a.writer_key == b.writer_key;
}

}  // namespace scene

SurfaceScene::SurfaceScene(SurfacePlane & root) : root_(root), owner_(scene::makeScene()) { }

scene::OwnerTransaction & SurfaceScene::changes() {
  if (!open_) open_.emplace(owner_.begin());
  return *open_;
}

scene::Transaction & SurfaceScene::slotChanges() {
  if (!std::exchange(slots_changed_, true)) frame_.request();
  return changes();
}

void SurfaceScene::setFrameRequester(FrameRequester frame) {
  frame_ = frame;
  owner_.setFrameRequester(std::move(frame));
}

bool SurfaceScene::update(const Notes & notes) {
  std::erase_if(slot_nodes_, [](const auto & slot) { return !slot.second.alive(); });
  if (root_.display_dirty_ || !(targetSize() == sent_size_)) sendDisplay();
  std::vector<SurfacePlane *> dirty = std::exchange(root_.dirty_planes_, {});
  for (SurfacePlane * plane : dirty) {
    plane->dirty_ = false;
    plane->freeze(changes(), root_.cell_px_h_, root_.cell_px_w_);
  }
  step_++;
  slots_changed_ = false;
  if (notes) {
    if (auto with = notes(open_ && !open_->empty())) changes().notes(std::move(with));
  }
  auto tx = std::exchange(open_, std::nullopt);
  return tx && tx->commit(false) != 0;
}

scene::Size SurfaceScene::targetSize() const {
  return root_.target_ ? scene::Size{root_.target_->rows(), root_.target_->cols()} : scene::Size{root_.getDim().first, root_.getDim().second};
}

SlotGeometry SurfaceScene::geometry(scene::Size size) const {
  SlotGeometry geometry;
  geometry.cell_width = root_.cell_px_w_;
  geometry.cell_height = root_.cell_px_h_;
  geometry.width = size.cols * root_.cell_px_w_;
  geometry.height = size.rows * root_.cell_px_h_;
  geometry.scale = root_.display_scale_;
  geometry.hdr = root_.hdr_pictures_;
  return geometry;
}

void SurfaceScene::sendDisplay() {
  scene::Display display;
  display.size = targetSize();
  display.cell_width = root_.cell_px_w_;
  display.cell_height = root_.cell_px_h_;
  display.scale = root_.display_scale_;
  display.hdr = root_.hdr_pictures_;
  display.default_fg = root_.default_fg_;
  display.default_bg = root_.default_bg_;
  display.smooth_scroll = root_.smooth_scroll_;
  if (!root_.style_snapshot_) root_.style_snapshot_ = root_.getStyles().snapshot();
  display.style = root_.style_snapshot_;
  changes().display(display);
  sent_size_ = display.size;
  root_.display_dirty_ = false;
}

void SurfaceScene::restyle() {
  sendDisplay();
  if (!slot_nodes_.empty()) slotChanges();
}

scene::Node SurfaceScene::attach(SurfacePlane & plane, uint64_t key, scene::Position position, scene::Size size, const scene::Effects & effects) {
  if (!plane.node_) return {};
  scene::Transaction & tx = slotChanges();
  scene::Node node = tx.create(plane.node_);
  tx.place(node, position);
  tx.resize(node, size);
  // Pictures are drawn in their order, a slot's after the plane's own.
  tx.order(node, 1 << 20);
  tx.effects(node, effects);
  tx.show(node, false);
  slot_nodes_[key] = node;
  return node;
}

scene::Node SurfaceScene::attachSlot(SurfacePlane & plane, uint64_t key, int row, int col, int rows, int cols) {
  return attach(plane, key, {row, col}, {rows, cols}, pictureSlotEffects(key, {rows, cols}));
}

scene::Node SurfaceScene::attachCellSlot(SurfacePlane & plane, uint64_t key, int row, int col, int rows, int cols) {
  scene::Effects effects;
  effects.writer = true;
  effects.writer_key = key;
  return attach(plane, key, {row, col}, {rows, cols}, effects);
}

scene::Node SurfaceScene::createPlane(const scene::Node & parent, scene::Position position, scene::Size size, int order) {
  if (!parent) return owner_.root();
  scene::Transaction & tx = changes();
  scene::Node node = tx.create(parent);
  if (!(position == scene::Position{})) tx.place(node, position);
  tx.resize(node, size);
  tx.order(node, order);
  return node;
}

}  // namespace cellui

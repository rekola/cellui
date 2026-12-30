#pragma once

#include <cellui/SurfacePlane.h>
#include <cellui/Slot.h>
#include <cellui/scene/Scene.h>

#include <cstddef>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

namespace cellui {

namespace scene {
// Whether two effects are the same (the one place that says what they are made of).
bool sameEffects(const Effects & a, const Effects & b);
}  // namespace scene

// The scene a plane tree draws into, made by the root plane: the writing side, which knows nothing of frames. What the
// planes and slots change is collected in one open transaction, and update() commits it together with the cells drawn
// since the last one, so no frame can show a plane at its new place with its old cells. A PresentationHost composes
// frames from it.
class SurfaceScene : public SlotHost {
 public:
  explicit SurfaceScene(SurfacePlane & root);
  // The frame step's commit: the display if it changed, everything written since the last, and the written planes' cells.
  // `notes` is asked, once that is collected, for what goes with it: it is told whether there is anything, and gives null for
  // nothing new. Says whether something was committed.
  using Notes = std::function<std::shared_ptr<const FrameNotes>(bool changed)>;
  bool update(const Notes & notes = {});
  // The open transaction.
  scene::OwnerTransaction & changes();
  // A slot: a node under the plane's, for ImageSlot, and a plain one whose cells a writer publishes, for CellSlot. Not
  // allowed until the slot says so.
  scene::Node attachSlot(SurfacePlane & plane, uint64_t key, int row, int col, int rows, int cols);
  scene::Node attachCellSlot(SurfacePlane & plane, uint64_t key, int row, int col, int rows, int cols);
  // A plane's node, made with the plane (the root's is the scene's own): under its parent's, at its place and size.
  scene::Node createPlane(const scene::Node & parent, scene::Position position, scene::Size size, int order);
  scene::Node rootNode() { return owner_.root(); }
  void setFrameRequester(FrameRequester frame);
  // The style the writers draw with has changed (SurfacePlane::restyleSlots()).
  void restyle();
  // Whether a slot was opened, closed or changed since the last commit: its writer waits for the next.
  bool slotsChanged() const { return slots_changed_; }
  scene::Owner & owner() { return owner_; }
  const scene::Owner & owner() const { return owner_; }
  void setLog(std::function<void(const scene::Commit &)> log) { owner_.setLog(std::move(log)); }

  scene::Transaction & slotChanges() override;
  uint64_t frameStep() const override { return step_; }
  SlotGeometry geometry(scene::Size size) const override;
  void retire(const scene::Node & node) override { owner_.retire(node); }
  void setPaused(const scene::Node & node, bool paused) override { owner_.setPaused(node, paused); }
  void setPauseUnderBackdrop(const scene::Node & node, bool on) override { owner_.setPauseUnderBackdrop(node, on); }

 private:
  scene::Node attach(SurfacePlane & plane, uint64_t key, scene::Position position, scene::Size size, const scene::Effects & effects);
  // The size of what the frame is composed into.
  scene::Size targetSize() const;
  void sendDisplay();

  SurfacePlane & root_;  // outlives it: the root owns it, and the slots hold it weakly
  scene::Owner owner_;
  std::optional<scene::OwnerTransaction> open_;
  std::unordered_map<uint64_t, scene::Node> slot_nodes_;  // the slots, by the key their pictures are placed under
  FrameRequester frame_;
  uint64_t step_ = 1;
  bool slots_changed_ = false;
  scene::Size sent_size_{-1, -1};  // the screen's, as the display last sent says
};

}  // namespace cellui

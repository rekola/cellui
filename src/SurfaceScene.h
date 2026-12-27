#pragma once

#include <cellui/SurfacePlane.h>
#include <cellui/ImageSlot.h>
#include <cellui/scene/Scene.h>

#include <functional>

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

namespace cellui {

namespace scene {
// Whether two effects are the same (the one place that says what they are made of).
bool sameEffects(const Effects & a, const Effects & b);
}  // namespace scene



// The scene a plane tree draws into, made by the root plane: the writing side, which knows nothing of frames. A plane
// writes its node's place, size, order and effects as they are set, each applied at once; at every refresh() what was
// drawn since the last one is frozen into the scene. A PresentationHost composes frames from it.
class SurfaceScene : public SlotHost {
 public:
  SurfaceScene();
  // Commits the display if it changed and what the written planes under `root` drew, and applies what is queued.
  void update(SurfacePlane & root);
  // The scene against the planes it was just brought up to: what differs, empty when nothing does (SceneCheck.cpp).
  std::vector<std::string> verify();
  // A slot: a node under the plane's, for ImageSlot. Brings the scene up to the planes first, so the node is applied
  // (a writer may publish to it) when this returns. Not allowed until the slot says so.
  // A cell slot: a plain node under the plane's whose cells a writer publishes.
  scene::Node attachCellSlot(SurfacePlane & root, SurfacePlane & plane, uint64_t key, int row, int col, int rows, int cols);
  scene::Node attachSlot(SurfacePlane & root, SurfacePlane & plane, uint64_t key, int row, int col, int rows, int cols);
  void destroy(const std::vector<scene::Node> & nodes);
  // A plane's node, made with the plane (the root's is the scene's own): under its parent's, at its place and size.
  scene::Node createPlane(const scene::Node & parent, scene::Position position, scene::Size size, int order);
  scene::Node rootNode() { return owner_.root(); }
  void setFrameRequester(FrameRequester frame) { owner_.setFrameRequester(std::move(frame)); }
  // The style the writers draw with has changed (SurfacePlane::restyleSlots()).
  void restyle(SurfacePlane & root);
  // The node of the slot whose pictures are placed under `key`, or null.
  const scene::Node * slotNode(uint64_t key) const {
    const auto found = slot_nodes_.find(key);
    return found == slot_nodes_.end() ? nullptr : &found->second;
  }
  scene::Owner & owner() { return owner_; }
  void drain() override { owner_.drain(); }
  void setPaused(const scene::Node & node, bool paused) override { owner_.setPaused(node, paused); }
  void setPauseUnderBackdrop(const scene::Node & node, bool on) override { owner_.setPauseUnderBackdrop(node, on); }
  size_t checks() const { return checks_; }
  size_t mismatches() const { return mismatches_; }
  void setLog(std::function<void(const scene::Commit &)> log) { owner_.setLog(std::move(log)); }
  const scene::Owner & owner() const { return owner_; }

 private:
  struct Item {
    SurfacePlane * plane;
    SurfacePlane * parent;
    int order;
  };
  std::vector<Item> items_;
  std::unordered_map<uint64_t, scene::Node> slot_nodes_;  // the slots, by the key their pictures are placed under
  scene::Owner owner_;
  scene::Size sent_size_{-1, -1};  // the screen's, as the display last sent says
  // The size of what the frame is composed into.
  static scene::Size targetSize(const SurfacePlane & root);
  void sendDisplay(SurfacePlane & root, scene::OwnerTransaction & tx);
  SurfacePlane * root_ = nullptr;
  size_t checks_ = 0, mismatches_ = 0;
};

}  // namespace cellui

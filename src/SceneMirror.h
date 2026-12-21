#pragma once

#include "scene/SceneCompositor.h"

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



// A picture on a plane: a node of its own under the plane's.
struct PictureMirror {
  scene::Node node;
  scene::Position position;
  scene::Size size;
  int order = 0;
  scene::PicturePlacement placement;
  std::shared_ptr<const Image> image;
  bool created = false;
  bool effects_sent = false;
};

// What the mirror last sent of a plane, kept by the plane itself (SurfacePlane::scene_state_), so it lives and dies
// with the plane and is found through it: nothing of the mirror is keyed by an address.
struct PlaneMirror {
  std::shared_ptr<const scene::CellGrid> grid;
  std::vector<uint64_t> picture_keys;  // the pictures it shows, bottom to top
  std::unordered_map<uint64_t, PictureMirror> pictures;  // by the picture's key
};

// A scene that mirrors a plane tree, made by the root plane. At every refresh() what changed in the planes is committed
// as one transaction and applied; the scene compositor then makes the frame from the scene. The planes are what code
// draws on; the scene is what is composed.
class SceneMirror : public SlotHost {
 public:
  SceneMirror();
  // Brings the scene up to the tree under `root`.
  void update(SurfacePlane & root);
  // The scene against the planes it was just brought up to: what differs, empty when nothing does.
  std::vector<std::string> verify();
  // Composes a frame from the scene.
  scene::SceneFrame compose();
  // Whether anything was applied to the scene since the last frame was composed (call after update()): when not, the
  // last frame is the frame, whatever asked for another.
  bool unchanged() const { return have_last_ && owner_.counters().applied == last_applied_; }
  // The frame composed last, kept so that a refresh with nothing applied hands it out again without composing.
  scene::SceneFrame & last() { return last_; }
  bool sizedAs(int rows, int cols) const { return rows == last_rows_ && cols == last_cols_; }
  void composed(bool reused, int rows, int cols) {
    have_last_ = true;
    last_rows_ = rows;
    last_cols_ = cols;
    last_applied_ = owner_.counters().applied;
    (reused ? reuses_ : composes_)++;
  }
  void forgetFrame() { have_last_ = false; }
  size_t composes() const { return composes_; }
  size_t reuses() const { return reuses_; }
  // The frame took what the slots under these keys hold; those whose picture lies under an active backdrop (`covered`,
  // sorted) and that ask for it are paused, the others resumed.
  void tookSlots(const std::vector<uint64_t> & keys, const std::vector<uint64_t> & covered);

  // A slot: a node under the plane's, for ImageSlot. Brings the scene up to the planes first, so the node is applied
  // (a writer may publish to it) when this returns. Not allowed until the slot says so.
  // A cell slot: a plain node under the plane's whose cells a writer publishes.
  scene::Node attachCellSlot(SurfacePlane & root, SurfacePlane & plane, uint64_t key, int row, int col, int rows, int cols);
  scene::Node attachSlot(SurfacePlane & root, SurfacePlane & plane, uint64_t key, int row, int col, int rows, int cols);
  void destroy(const std::vector<scene::Node> & nodes);
  // A plane's node, made with the plane (the root's is the scene's own): under its parent's, at its place and size.
  scene::Node createPlane(const scene::Node & parent, scene::Position position, scene::Size size, int order);
  scene::Node rootNode() { return owner_.root(); }
  // What a plane's setter changed, written at once (a change shows at the next frame, which asks for none).
  void place(const scene::Node & node, scene::Position position);
  void resize(const scene::Node & node, scene::Size size);
  void show(const scene::Node & node, bool shown);
  void order(const scene::Node & node, int order);
  void scroll(const scene::Node & node, scene::Scroll scroll);
  void effects(const scene::Node & node, const scene::Effects & effects);
  void ownerTag(const scene::Node & node, uint64_t tag, const scene::Effects & effects);
  void setFrameRequester(FrameRequester frame) { owner_.setFrameRequester(std::move(frame)); }
  // The style the writers draw with has changed (SurfacePlane::restyleSlots()).
  void restyle(SurfacePlane & root);
  void drain() override { owner_.drain(); }
  void setPaused(const scene::Node & node, bool paused) override { owner_.setPaused(node, paused); }
  void setPauseUnderBackdrop(const scene::Node & node, bool on) override { owner_.setPauseUnderBackdrop(node, on); }
  size_t checks() const { return checks_; }
  size_t mismatches() const { return mismatches_; }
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
  scene::Size root_size_{-1, -1};
  scene::SceneCompositor compositor_;
  scene::Display display_;
  bool display_sent_ = false;
  scene::Display displayFor(SurfacePlane & root) const;
  // Whether it differed from the one the scene has.
  bool sendDisplay(SurfacePlane & root, scene::OwnerTransaction & tx);
  SurfacePlane * root_ = nullptr;
  size_t checks_ = 0, mismatches_ = 0;
  scene::SceneFrame last_;
  bool have_last_ = false;
  uint64_t last_applied_ = 0;
  int last_rows_ = -1, last_cols_ = -1;
  size_t composes_ = 0, reuses_ = 0;
};

}  // namespace cellui

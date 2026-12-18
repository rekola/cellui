#pragma once

#include "scene/SceneCompositor.h"

#include <cellui/BufferPlane.h>
#include <cellui/scene/Scene.h>

#include <functional>

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

namespace cellui {

class Compositor;

// Shadow mode: a scene that mirrors a plane tree, made by the root plane when asked. At every refresh() what changed
// in the planes is committed as one transaction and applied, then the scene is compared with the planes. The planes
// remain what is composed and shown; this only says whether the scene could stand in for them.
class SceneShadow {
 public:
  SceneShadow();
  // Brings the scene up to the tree under `root`.
  void update(BufferPlane & root);
  // The scene against the planes it was just brought up to: what differs, empty when nothing does.
  std::vector<std::string> verify();
  // Composes a frame from the scene; `load` gives a slot's latest picture.
  scene::SceneFrame compose(const std::function<std::shared_ptr<const Image>(uint64_t)> & load);
  // How `frame` differs from the one `compositor` made from the planes.
  std::vector<std::string> compare(BufferPlane & root, const Compositor & compositor, const scene::SceneFrame & frame);
  // The slot of a picture key, as the planes have it (valid until the next update()).
  const BufferPlane::SlotAttachment * slot(uint64_t key) const {
    auto found = slots_.find(key);
    return found == slots_.end() ? nullptr : found->second;
  }
  size_t checks() const { return checks_; }
  size_t frames() const { return frames_; }
  size_t mismatches() const { return mismatches_; }
  const scene::Owner & owner() const { return owner_; }

 private:
  struct Mirror {
    scene::Node node;
    const BufferPlane * parent = nullptr;
    scene::Position position;
    scene::Size size;
    bool shown = true;
    int order = 0;
    scene::Effects effects;
    scene::Scroll scroll;
    std::shared_ptr<const scene::CellGrid> grid;
    bool seen = false;
  };
  // A picture on a plane (one of its own, or an image slot's): a node of its own under the plane's.
  struct PictureMirror {
    scene::Node node;
    const BufferPlane * parent = nullptr;
    scene::Position position;
    scene::Size size;
    int order = 0;
    bool is_slot = false;
    scene::PicturePlacement placement;
    std::shared_ptr<const Image> image;
    bool created = false;
    bool effects_sent = false;
    bool seen = false;
  };
  struct Item {
    BufferPlane * plane;
    BufferPlane * parent;
    int order;
  };
  std::vector<Item> items_;
  std::unordered_map<uint64_t, const BufferPlane::SlotAttachment *> slots_;
  scene::Owner owner_;
  std::unordered_map<const BufferPlane *, Mirror> mirrors_;
  std::unordered_map<uint64_t, PictureMirror> pictures_;  // by the picture's key
  scene::Size root_size_{-1, -1};
  scene::SceneCompositor compositor_;
  scene::Display display_;
  bool display_sent_ = false;
  size_t checks_ = 0, mismatches_ = 0, frames_ = 0;
};

}  // namespace cellui

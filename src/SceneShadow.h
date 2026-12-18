#pragma once

#include "scene/SceneCompositor.h"

#include <cellui/scene/Scene.h>

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

namespace cellui {

class BufferPlane;
class Compositor;

// Shadow mode: a scene that mirrors a plane tree, made by the root plane when asked. At every refresh() what changed
// in the planes is committed as one transaction and applied, then the scene is compared with the planes. The planes
// remain what is composed and shown; this only says whether the scene could stand in for them.
class SceneShadow {
 public:
  SceneShadow();
  // Brings the scene up to the tree under `root` and checks it. Returns what differed, empty when nothing did.
  std::vector<std::string> sync(BufferPlane & root);
  // Composes the frame from the scene and returns how it differs from the one `compositor` just made from the planes.
  std::vector<std::string> compareFrame(BufferPlane & root, const Compositor & compositor);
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

#pragma once

#include <cellui/SurfacePlane.h>

#include <unordered_map>

namespace cellui {

// A picture on a plane: a node of its own under the plane's.
struct PublishedPicture {
  scene::Node node;
  scene::Position position;
  scene::Size size;
  int order = 0;
  scene::PicturePlacement placement;
  std::shared_ptr<const Image> image;
  bool created = false;
  bool effects_sent = false;
};

// What a plane last froze into the scene, kept by the plane (SurfacePlane::published_), so it lives and dies with the
// plane and is found through it: nothing of it is keyed by an address.
struct Published {
  std::shared_ptr<const scene::CellGrid> grid;
  std::vector<uint64_t> picture_keys;  // the pictures it shows, bottom to top
  std::unordered_map<uint64_t, PublishedPicture> pictures;  // by the picture's key
};

}  // namespace cellui

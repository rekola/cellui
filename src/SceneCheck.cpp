#include "SurfaceScene.h"

#include "SurfacePublished.h"

#include <cellui/SurfacePlane.h>

#include <climits>
#include <cstdio>
#include <cstdlib>
#include <functional>

namespace cellui {

std::vector<std::string> SurfaceScene::verify() {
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
    found_differences.push_back((plane.debug_label_.empty() ? std::string("(unnamed)") : plane.debug_label_) + ": " + what);
  };
  std::unordered_map<uint64_t, scene::NodeInfo> infos;
  for (scene::NodeInfo & info : owner_.describe()) infos.emplace(info.id, std::move(info));
  size_t picture_count = 0;
  for (const Item & item : items) picture_count += item.plane->published_ ? item.plane->published_->pictures.size() : 0;
  if (infos.size() != items.size() + picture_count + slot_nodes_.size()) found_differences.push_back("the scene has " + std::to_string(infos.size()) + " nodes, the planes, pictures and slots " + std::to_string(items.size() + picture_count + slot_nodes_.size()));
  for (const Item & item : items) {
    const SurfacePlane & plane = *item.plane;
    auto info_it = infos.find(plane.node_.id());
    if (info_it == infos.end()) {
      differ(plane, "no node");
      continue;
    }
    const scene::NodeInfo & info = info_it->second;
    if (info.tag != plane.ownerTag()) differ(plane, "tag");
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
    if (info.effects.elevation != plane.elevation_ || info.effects.corner_radius_px != plane.corner_radius_ || info.effects.casts_shadow != plane.casts_shadow_ || info.effects.inset_shadow != plane.inset_shadow_ ||
        info.effects.covers_borders != plane.covers_borders_ || info.effects.elevation_area != plane.elevation_area_ || info.effects.scrim != plane.scrim_ ||
        info.effects.blend != plane.blend_ || info.effects.blend_alpha != plane.blend_alpha_ || info.effects.mouse_cursor != plane.mouse_cursor_ ||
        info.effects.clip_rect != plane.clip_rect_ || info.effects.bands.size() != (plane.band_ ? 1u : 0u) || (plane.band_ && !(info.effects.bands[0] == *plane.band_)) ||
        info.effects.border.has_value() != (plane.border_px_ > 0) || info.effects.hit != (plane.ownerTag() != 0) || info.effects.base_bg != plane.base_bg_ ||
        info.effects.see_through != plane.see_through_ || info.effects.hatch != plane.hatch_ || info.effects.label != plane.debug_label_)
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
    if (!item.plane->published_) continue;
    for (const auto & [key, pic] : item.plane->published_->pictures) {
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
size_t SurfacePlane::sceneChecks() const { return root().scene_ ? root().scene_->checks() : 0; }
size_t SurfacePlane::sceneCheckMismatches() const { return root().scene_ ? root().scene_->mismatches() : 0; }

bool SurfacePlane::checkScene() {
  if (!check_scene_) return true;
  // The scene against the planes it was just brought up to.
  const std::vector<std::string> differences = scene_->verify();
  if (differences.empty()) return true;
  std::string message = "the scene differs from the planes:";
  for (const std::string & d : differences) message += "\n  " + d;
  if (g_failure) {
    g_failure(message);
  } else {
    std::fprintf(stderr, "%s\n", message.c_str());
    std::abort();
  }
  return false;
}

}  // namespace cellui

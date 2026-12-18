#include "SceneShadow.h"

#include <cellui/BufferPlane.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace cellui {

namespace {

bool sameBorder(const std::optional<scene::Border> & a, const std::optional<scene::Border> & b) {
  if (a.has_value() != b.has_value()) return false;
  return !a || (a->color == b->color && a->px == b->px && a->alpha == b->alpha);
}

bool sameEffects(const scene::Effects & a, const scene::Effects & b) {
  return a.elevation == b.elevation && a.corner_radius_px == b.corner_radius_px && sameBorder(a.border, b.border) && a.casts_shadow == b.casts_shadow &&
         a.covers_borders == b.covers_borders && a.elevation_area == b.elevation_area && a.scrim == b.scrim && a.bands == b.bands && a.blend == b.blend &&
         a.blend_alpha == b.blend_alpha && a.mouse_cursor == b.mouse_cursor && a.hit == b.hit;
}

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

uint64_t tagOf(const BufferPlane * plane) { return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(plane)); }

}  // namespace

SceneShadow::SceneShadow() : owner_(scene::makeScene()) { }

std::vector<std::string> SceneShadow::sync(BufferPlane & root) {
  // The planes reachable from the root, parents before children, siblings bottom to top.
  std::vector<Item> items;
  items.push_back({&root, nullptr, 0});
  for (size_t i = 0; i < items.size(); i++) {
    BufferPlane * plane = items[i].plane;
    int order = 0;
    for (BufferPlane * child : plane->children_) items.push_back({child, plane, ++order});
  }

  for (auto & entry : mirrors_) entry.second.seen = false;

  auto tx = owner_.begin();
  if (root.getDim().first != root_size_.rows || root.getDim().second != root_size_.cols) {
    root_size_ = {root.getDim().first, root.getDim().second};
    scene::Display display;
    display.size = root_size_;
    tx.display(display);
  }

  for (const Item & item : items) {
    BufferPlane & plane = *item.plane;
    auto found = mirrors_.find(&plane);
    const bool is_root = !item.parent;
    if (found == mirrors_.end()) {
      Mirror fresh;
      fresh.node = is_root ? owner_.root() : tx.create(mirrors_.at(item.parent).node);
      // A new node's state is the default one, so everything differing from it is sent below.
      fresh.shown = true;
      if (is_root) fresh.size = {root.getDim().first, root.getDim().second};
      found = mirrors_.emplace(&plane, std::move(fresh)).first;
      tx.tag(found->second.node, tagOf(&plane));
      found->second.parent = item.parent;
    }
    Mirror & mirror = found->second;
    mirror.seen = true;
    if (mirror.parent != item.parent && !is_root) {
      tx.reparent(mirror.node, mirrors_.at(item.parent).node);
      mirror.parent = item.parent;
    }

    const scene::Position position{plane.getPosition().first, plane.getPosition().second};
    if (!(position == mirror.position)) {
      tx.place(mirror.node, position);
      mirror.position = position;
    }
    const scene::Size size{plane.getDim().first, plane.getDim().second};
    if (!(size == mirror.size) && !is_root) {
      tx.resize(mirror.node, size);
      mirror.size = size;
    }
    if (plane.visible_ != mirror.shown) {
      tx.show(mirror.node, plane.visible_);
      mirror.shown = plane.visible_;
    }
    if (item.order != mirror.order) {
      tx.order(mirror.node, item.order);
      mirror.order = item.order;
    }

    scene::Effects effects;
    effects.elevation = plane.elevation_;
    effects.corner_radius_px = plane.corner_radius_;
    if (plane.border_px_ > 0) effects.border = scene::Border{plane.border_color_, plane.border_px_, plane.border_alpha_};
    effects.casts_shadow = plane.casts_shadow_;
    effects.covers_borders = plane.covers_borders_;
    effects.elevation_area = plane.elevation_area_;
    effects.scrim = plane.scrim_;
    if (plane.band_) effects.bands.push_back(*plane.band_);
    effects.blend = plane.blend_;
    effects.blend_alpha = plane.blend_alpha_;
    effects.mouse_cursor = plane.mouse_cursor_;
    if (!sameEffects(effects, mirror.effects)) {
      tx.effects(mirror.node, effects);
      mirror.effects = effects;
    }

    const scene::Scroll scroll{plane.scroll_rows_, plane.scroll_cols_};
    if (!(scroll == mirror.scroll)) {
      tx.scroll(mirror.node, scroll);
      mirror.scroll = scroll;
    }

    if (!mirror.grid || !sameGrid(*mirror.grid, plane.local_, plane.texts_)) {
      mirror.grid = scene::CellGrid::make(plane.local_, plane.texts_);
      tx.content(mirror.node, mirror.grid);
    }
  }

  for (auto it = mirrors_.begin(); it != mirrors_.end();) {
    if (it->second.seen) {
      ++it;
      continue;
    }
    tx.destroy(it->second.node);
    it = mirrors_.erase(it);
  }
  tx.commit();
  owner_.drain();

  // The scene against the planes.
  std::vector<std::string> found_differences;
  auto differ = [&](const BufferPlane & plane, const std::string & what) {
    found_differences.push_back((plane.name_.empty() ? std::string("(unnamed)") : plane.name_) + ": " + what);
  };
  std::unordered_map<uint64_t, scene::NodeInfo> infos;
  for (scene::NodeInfo & info : owner_.describe()) infos.emplace(info.id, std::move(info));
  if (infos.size() != items.size()) found_differences.push_back("the scene has " + std::to_string(infos.size()) + " nodes, the planes " + std::to_string(items.size()));
  for (const Item & item : items) {
    const BufferPlane & plane = *item.plane;
    const Mirror & mirror = mirrors_.at(&plane);
    auto info_it = infos.find(mirror.node.id());
    if (info_it == infos.end()) {
      differ(plane, "no node");
      continue;
    }
    const scene::NodeInfo & info = info_it->second;
    if (info.tag != tagOf(&plane)) differ(plane, "tag");
    if (item.parent && info.parent != mirrors_.at(item.parent).node.id()) differ(plane, "parent");
    if (!(info.position == scene::Position{plane.getPosition().first, plane.getPosition().second})) differ(plane, "position");
    if (!(info.size == scene::Size{plane.getDim().first, plane.getDim().second})) differ(plane, "size");
    if (info.shown != plane.visible_) differ(plane, "shown");
    if (info.order != item.order) differ(plane, "order");
    if (!(info.scroll == scene::Scroll{plane.scroll_rows_, plane.scroll_cols_})) differ(plane, "scroll");
    if (info.effects.elevation != plane.elevation_ || info.effects.corner_radius_px != plane.corner_radius_ || info.effects.casts_shadow != plane.casts_shadow_ ||
        info.effects.covers_borders != plane.covers_borders_ || info.effects.elevation_area != plane.elevation_area_ || info.effects.scrim != plane.scrim_ ||
        info.effects.blend != plane.blend_ || info.effects.blend_alpha != plane.blend_alpha_ || info.effects.mouse_cursor != plane.mouse_cursor_ ||
        info.effects.bands.size() != (plane.band_ ? 1u : 0u) || (plane.band_ && !(info.effects.bands[0] == *plane.band_)) ||
        info.effects.border.has_value() != (plane.border_px_ > 0))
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
  checks_++;
  if (!found_differences.empty()) mismatches_++;
  return found_differences;
}

namespace {
bool g_default = [] {
  const char * env = std::getenv("CELLUI_SCENE_SHADOW");
  return env && *env && env[0] != '0';
}();
std::function<void(const std::string &)> g_failure;
}  // namespace

void BufferPlane::setSceneShadowDefault(bool on) { g_default = on; }
void BufferPlane::setSceneShadowFailure(std::function<void(const std::string &)> handler) { g_failure = std::move(handler); }

void BufferPlane::enableSceneShadow(bool on) {
  BufferPlane & top = root();
  if (on && !top.shadow_) top.shadow_ = std::make_unique<SceneShadow>();
  if (!on) top.shadow_.reset();
}
bool BufferPlane::sceneShadowEnabled() const { return static_cast<bool>(root().shadow_); }
size_t BufferPlane::sceneShadowChecks() const { return root().shadow_ ? root().shadow_->checks() : 0; }
size_t BufferPlane::sceneShadowMismatches() const { return root().shadow_ ? root().shadow_->mismatches() : 0; }

void BufferPlane::checkSceneShadow() {
  if (!shadow_) return;
  std::vector<std::string> differences = shadow_->sync(*this);
  if (differences.empty()) return;
  std::string message = "scene shadow differs from the planes:";
  for (const std::string & d : differences) message += "\n  " + d;
  if (g_failure) {
    g_failure(message);
    return;
  }
  std::fprintf(stderr, "%s\n", message.c_str());
  std::abort();
}

bool BufferPlane::sceneShadowDefaultOn() { return g_default; }

}  // namespace cellui

#pragma once

#include <cellui/Graphics.h>

#include <array>
#include <map>

namespace cellui::graphics {

// Keys use the actual linear components, including HDR, not quantised sRGB.
inline auto colorKey(const Color & color) { return std::array{color.r(), color.g(), color.b()}; }

// Reuse immutable geometry for a discrete set of looks/values. One bounded
// cache per painter and thread; only the compositor ever keeps raster pixels.
template <typename Key, typename Make>
std::shared_ptr<const Graphics> cachedRecording(const Key & key, Make make, size_t limit = 1024) {
  thread_local std::map<Key, std::shared_ptr<const Graphics>> recordings;
  if (auto found = recordings.find(key); found != recordings.end()) return found->second;
  if (recordings.size() >= limit) recordings.clear();
  auto drawing = make();
  if (drawing) recordings.emplace(key, drawing);
  return drawing;
}

}  // namespace cellui::graphics

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace cellui::vulkan {

// Whole pixels: [x0, x1) by [y0, y1).
struct PixelRect {
  int32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  bool operator==(const PixelRect &) const = default;
  bool empty() const { return x1 <= x0 || y1 <= y0; }
  bool overlaps(const PixelRect & o) const { return x0 < o.x1 && o.x0 < x1 && y0 < o.y1 && o.y0 < y1; }
  PixelRect clippedTo(const PixelRect & o) const { return {std::max(x0, o.x0), std::max(y0, o.y0), std::min(x1, o.x1), std::min(y1, o.y1)}; }
  // Grown outwards to multiples of `n`; for a rectangle that starts at or past 0.
  PixelRect alignedTo(int32_t n) const { return {x0 / n * n, y0 / n * n, (x1 + n - 1) / n * n, (y1 + n - 1) / n * n}; }
  PixelRect grownBy(int32_t n) const { return {x0 - n, y0 - n, x1 + n, y1 + n}; }
  PixelRect joined(const PixelRect & o) const { return {std::min(x0, o.x0), std::min(y0, o.y0), std::max(x1, o.x1), std::max(y1, o.y1)}; }
};

// Rectangles no two of which overlap, covering all of `rects` (more than 128 become their bounding box).
inline std::vector<PixelRect> disjoint(const std::vector<PixelRect> & rects) {
  std::vector<PixelRect> out;
  constexpr size_t kMost = 128;
  if (rects.size() > kMost) {
    PixelRect all = rects.front();
    for (const PixelRect & r : rects) all = all.joined(r);
    return {all};
  }
  for (PixelRect r : rects) {
    if (r.empty()) continue;
    for (size_t i = 0; i < out.size();) {
      if (!out[i].overlaps(r)) {
        i++;
        continue;
      }
      r = r.joined(out[i]);
      out[i] = out.back();
      out.pop_back();
      i = 0;  // the bigger one may reach those already passed
    }
    out.push_back(r);
  }
  return out;
}

}  // namespace cellui::vulkan

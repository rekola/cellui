#pragma once

#include <cellui/Color.h>
#include <cellui/PictureData.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace cellui::graphics {

// Straight picture pixels as premultiplied linear Rec.2020 light. Both
// picture and cell renderers use the same source colour interpretation.
using Pixel = std::array<float, 4>;

inline Pixel linearPixel(const Picture & picture, size_t index) {
  if (picture.isHdr()) {
    const float * p = picture.hdr.data() + index * 4;
    const float a = std::isfinite(p[3]) ? std::clamp(p[3], 0.0f, 1.0f) : 0.0f;
    if (a == 0) return {};
    auto light = [&](float v) {
      const float value = v * picture.hdr_scale * a;
      return std::isfinite(value) ? std::max(0.0f, value) : 0.0f;
    };
    return {light(p[0]), light(p[1]), light(p[2]), a};
  }
  const uint32_t p = picture.pixels[index];
  const float a = static_cast<float>(p >> 24) / 255.0f;
  if (a == 0) return {};
  const Color c(static_cast<int>(p & 255), static_cast<int>((p >> 8) & 255), static_cast<int>((p >> 16) & 255));
  return {c.r() * a, c.g() * a, c.b() * a, a};
}

inline void over(float * out, const Pixel & src, float coverage = 1.0f) {
  const float alpha = src[3] * coverage;
  if (alpha <= 0) return;
  if (alpha >= 1.0f) {
    std::copy(src.begin(), src.end(), out);
    return;
  }
  for (size_t c = 0; c < 4; ++c) out[c] = src[c] * coverage + out[c] * (1.0f - alpha);
}

}  // namespace cellui::graphics

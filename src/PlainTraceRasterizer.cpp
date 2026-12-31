#include "scene/PlainTraceRasterizer.h"
#include <cellui/TraceImage.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace cellui {

// The existing direct trace kernel, on the rendering side of the scene.
// One height per column needs no general path renderer. The prior colour
// and coverage calculations are retained, including SDR blending.
Picture rasterizePlainTrace(const graphics::PlainTrace & trace, unsigned width, unsigned height, float scale, bool hdr) {
  using Rgb = std::array<float, 3>;
  auto rgb = [hdr](const Color & c) -> Rgb {
    if (hdr) return {c.r(), c.g(), c.b()};
    const std::array<uint8_t, 3> s = c.toSrgb8();
    return {static_cast<float>(s[0]), static_cast<float>(s[1]), static_cast<float>(s[2])};
  };
  auto over = [](float * dst, const Rgb & src, float a) {
    for (size_t k = 0; k < 3; k++) dst[k] += (src[k] - dst[k]) * a;
  };
  const size_t n = static_cast<size_t>(width) * height;
  const Rgb paper = rgb(trace.background);
  std::vector<float> px(n * 3);
  for (size_t i = 0; i < n; i++) std::copy(paper.begin(), paper.end(), &px[i * 3]);

  // Everything from here is in pixels.
  const float h = static_cast<float>(height);
  const float inset = std::min(2.0f * scale, h / 4.0f);
  std::vector<float> ys(width);
  for (size_t x = 0; x < width; x++) ys[x] = h - (trace.level[x] * (h - 2.0f * inset) + inset);
  const float half = std::max(0.5f, trace.line_width * scale * 0.5f);
  std::vector<float> coverage(n, 0.0f);

  for (size_t begin = 0; begin < width;) {
    if (!trace.present[begin]) {
      begin++;
      continue;
    }
    size_t end = begin;
    while (end < width && trace.present[end]) end++;
    if (trace.fill && end - begin > 1) {
      // Fades in from nothing at the bottom, and at its strongest is only as bright as a neutral line is. It runs from the
      // middle of the first column to the middle of the last.
      const Rgb fill = rgb(*trace.fill);
      for (size_t y = 0; y < height; y++) {
        const float up = (h - (static_cast<float>(y) + 0.5f)) / h;
        const float alpha = (0.03f + 0.27f * up) * trace_image::kNeutralLine;
        for (size_t x = begin; x < end; x++) {
          const float below = std::clamp(static_cast<float>(y + 1) - ys[x], 0.0f, 1.0f);
          if (below > 0.0f) over(&px[(y * width + x) * 3], fill, alpha * below * (x == begin || x + 1 == end ? 0.5f : 1.0f));
        }
      }
    }
    // How much of each pixel the stroke covers, from its distance to the nearest segment.
    for (size_t i = begin; i < end; i++) {
      const size_t j = std::min(i + 1, end - 1);
      const float x0 = static_cast<float>(i) + 0.5f, x1 = static_cast<float>(j) + 0.5f, y0 = ys[i], y1 = ys[j];
      const float dx = x1 - x0, dy = y1 - y0, length2 = dx * dx + dy * dy;
      const int reach = static_cast<int>(std::ceil(half + 0.5f));
      const int left = std::max(static_cast<int>(begin), static_cast<int>(i) - reach), right = std::min(static_cast<int>(end) - 1, static_cast<int>(j) + reach);
      const int top = std::max(0, static_cast<int>(std::floor(std::min(y0, y1))) - reach);
      const int bottom = std::min(static_cast<int>(height) - 1, static_cast<int>(std::ceil(std::max(y0, y1))) + reach);
      for (int y = top; y <= bottom; y++) {
        for (int x = left; x <= right; x++) {
          const float cx = static_cast<float>(x) + 0.5f - x0, cy = static_cast<float>(y) + 0.5f - y0;
          const float t = length2 > 0.0f ? std::clamp((cx * dx + cy * dy) / length2, 0.0f, 1.0f) : 0.0f;
          const float ex = cx - t * dx, ey = cy - t * dy;
          float & c = coverage[static_cast<size_t>(y) * width + static_cast<size_t>(x)];
          c = std::max(c, std::clamp(half + 0.5f - std::sqrt(ex * ex + ey * ey), 0.0f, 1.0f));
        }
      }
    }
    begin = end;
  }

  // The line's colour goes by the column (the light along the line) or by the row (its height).
  const bool by_height = trace.light_by_height;
  std::vector<Rgb> colors(by_height ? height : width);
  for (size_t i = 0; i < colors.size(); i++) {
    const float t = by_height ? (h - (static_cast<float>(i) + 0.5f)) / h : trace.light[i];
    colors[i] = i > 0 && !by_height && t == trace.light[i - 1] ? colors[i - 1] : rgb(trace_image::lineColorAt(trace.background, trace.line, trace.hdr_gain, t, true));
  }
  for (size_t y = 0; y < height; y++) {
    for (size_t x = 0; x < width; x++) {
      const float a = coverage[y * width + x];
      if (a > 0.0f) over(&px[(y * width + x) * 3], colors[by_height ? y : x], a);
    }
  }

  Picture out;
  out.width = static_cast<int>(width);
  out.height = static_cast<int>(height);
  if (hdr) {
    // As a float canvas keeps light past white: the floats stay within 1 and the scale says what they are worth.
    float peak = 0.0f;
    for (float v : px) peak = std::max(peak, v);
    out.hdr_scale = std::max(1.0f, peak);
    out.hdr_peak = peak;
    out.hdr.resize(n * 4);
    const float inverse = 1.0f / out.hdr_scale;
    for (size_t i = 0; i < n; i++) {
      for (size_t k = 0; k < 3; k++) out.hdr[i * 4 + k] = px[i * 3 + k] * inverse;
      out.hdr[i * 4 + 3] = 1.0f;
    }
  } else {
    out.pixels.resize(n);
    for (size_t i = 0; i < n; i++) {
      const auto byte = [&](size_t k) { return static_cast<uint32_t>(px[i * 3 + k] + 0.5f); };
      out.pixels[i] = byte(0) | (byte(1) << 8) | (byte(2) << 16) | 0xff000000u;
    }
  }
  return out;
}

}  // namespace cellui

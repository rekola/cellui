#include <cellui/HdrSplit.h>

#include <cellui/Color.h>
#include <cellui/HdrBloom.h>
#include <cellui/Image.h>

#include <algorithm>
#include <cmath>

namespace cellui {

uint32_t glowOf(const Color & color) {
  auto v = color.linearSrgb();
  float peak = std::max({v[0], v[1], v[2]});
  if (!(peak > 1.0f)) return Image::pack(0, 0, 0, 0);
  uint8_t amount = Color::linearToSrgb8((peak - 1.0f) / kHdrGlowRange);
  if (amount == 0) return Image::pack(0, 0, 0, 0);
  auto channel = [&](size_t i) { return Color::linearToSrgb8(std::max(v[i], 0.0f) / peak); };
  return Image::pack(channel(0), channel(1), channel(2), amount);
}

HdrLayers splitHdr(const std::vector<float> & rgba, int width, int height, float scale, float peak) {
  HdrLayers out;
  if (width <= 0 || height <= 0) return out;
  const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
  if (rgba.size() < count * 4) return out;
  out.base.resize(count);
  if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
  const bool no_glow_possible = peak > 0.0f && peak <= 1.0f;

  const uint32_t no_glow = Image::pack(0, 0, 0, 0);
  float last[4] = {-1.0f, -1.0f, -1.0f, -1.0f};
  float encoded[3] = {0.0f, 0.0f, 0.0f};
  uint32_t last_glow = no_glow;
  for (size_t i = 0; i < count; i++) {
    const float * p = &rgba[i * 4];
    if (!(p[0] == last[0] && p[1] == last[1] && p[2] == last[2] && p[3] == last[3])) {
      std::copy(p, p + 4, last);
      Color color = Color::linear(std::max(p[0] * scale, 0.0f), std::max(p[1] * scale, 0.0f), std::max(p[2] * scale, 0.0f));
      auto rgb = color.toSrgbFloat();
      std::copy(rgb.begin(), rgb.end(), encoded);
      last_glow = no_glow;
      if (!no_glow_possible) {
        uint32_t glow = glowOf(color);
        if (Image::alpha(glow) != 0) last_glow = glow;
      }
    }
    // Rounded to 8 bits with the dither of the terminal's stage B: noise from the pixel's place alone.
    const int x = static_cast<int>(i % static_cast<size_t>(width)), y = static_cast<int>(i / static_cast<size_t>(width));
    uint8_t level[3];
    for (int c = 0; c < 3; c++) level[c] = static_cast<uint8_t>(static_cast<int>(std::clamp(encoded[c] * 255.0f + ditherNoise(x, y, c), 0.0f, 255.0f) + 0.5f));
    out.base[i] = Image::pack(level[0], level[1], level[2], static_cast<uint8_t>(std::lround(std::clamp(p[3], 0.0f, 1.0f) * 255.0f)));
    if (Image::alpha(last_glow) != 0) {
      if (out.glow.empty()) out.glow.assign(count, no_glow);
      out.glow[i] = last_glow;
    }
  }
  return out;
}

}  // namespace cellui

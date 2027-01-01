#pragma once

#include <cellui/HeatmapImage.h>

// The legacy sparkline legend's translucent white over its background.
namespace cellui {

inline void labelForegroundColor(const FloatRgb & bg, uint8_t & r, uint8_t & g, uint8_t & b) {
  constexpr float a = heatmap_image::kLabelAlpha;
  r = static_cast<uint8_t>(a * 255.0f + (1.0f - a) * bg.r);
  g = static_cast<uint8_t>(a * 255.0f + (1.0f - a) * bg.g);
  b = static_cast<uint8_t>(a * 255.0f + (1.0f - a) * bg.b);
}

}  // namespace cellui

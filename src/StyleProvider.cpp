#include <cellui/StyleProvider.h>

namespace cellui {

Color StyleProvider::levelLitColor(float fraction) const {
  // The path: levelColor() from 0 to 1, then the active colour's light multiplied from 1 to 1 + gain.
  const float end = 1.0f + kLevelHdrGain;
  auto at = [&](float u) { return u <= 1.0f ? levelColor(u) : level_active_color * u; };
  const float bottom = at(0.0f).shownLightness(), top = at(end).shownLightness();
  const float target = bottom + (top - bottom) * std::clamp(fraction, 0.0f, 1.0f);
  // Shown lightness rises along the path, so the place with the target lightness is found by halving.
  float lo = 0.0f, hi = end;
  for (int i = 0; i < 24; i++) {
    float mid = 0.5f * (lo + hi);
    (at(mid).shownLightness() < target ? lo : hi) = mid;
  }
  return at(0.5f * (lo + hi));
}

} // namespace cellui

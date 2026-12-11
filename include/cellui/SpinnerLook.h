#pragma once

#include <cellui/Color.h>
#include <cellui/StyleProvider.h>

namespace cellui {

// The colours of every spinner: a wheel of ivory on a dark theme, of ebony on a light one. The rim darkens (`turned`) towards
// the sides as the surface turns away; `lit` is the chosen one under focus.
struct SpinnerLook {
  Color face, turned, lit, ink, wrong;
  bool ebony = false;
};

inline SpinnerLook spinnerLook(const StyleProvider & styles) {
  const bool light = styles.theme.surface_base.luminance() > styles.theme.text_primary.luminance();
  if (light) return {Color("#3a332c"), Color("#5f554a"), Color("#17130f"), Color("#f1ead6"), Color(0xff, 0x8a, 0x80), true};
  return {Color("#f4eed8"), Color("#b8ad8c"), Color("#fffaf0"), Color("#3b3325"), Color(0xb0, 0x20, 0x20), false};
}

}  // namespace cellui

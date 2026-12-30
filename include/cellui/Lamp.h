#pragma once

#include <cellui/Color.h>
#include <cellui/Plane.h>
#include <cellui/StyleProvider.h>

namespace cellui {

// A lamp: an indicator light, one cell wide and one row tall. Where the display has pictures it is drawn in pixels,
// seen from above: a round glass in a grey border (StyleProvider::lampRimColor()). Off, the glass is colourless, a
// grey with a glint, so there is no doubt whether it is lit; lit it is the theme's alarm colour (level_full_color)
// well past white (StyleProvider::lampColor()), in a float picture where the display takes one, which a display that
// blooms light shows as a glow in the lamp's own hue. The picture holds no glow of its own. Without pictures it is a
// dot in the lamp's colour, which a terminal makes bold. What lit means, and for how long, is the owner's to say.
constexpr int kLampCols = 1;

// The dot drawn where the display has no pictures. A bullet rather than a large circle, which some terminals draw two
// cells wide. A font without it falls back to one that has it.
inline constexpr const char * kLampGlyph = "•";

// Draws the lamp in the cell (row, col), only where `row` is within the plane rows clip_top up to clip_bottom.
// Erasing the plane takes its picture away, as it does any other.
void drawLamp(Plane & plane, int row, int col, bool lit, const Color & background, int clip_top, int clip_bottom);

}  // namespace cellui

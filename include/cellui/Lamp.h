#pragma once

#include <cellui/Color.h>
#include <cellui/Plane.h>
#include <cellui/StyleProvider.h>

namespace cellui {

// A lamp: an indicator light, one cell wide and one row tall. Where the display has pictures it is drawn in pixels,
// a round glass with a glint on a base, both bordered in grey (StyleProvider::lampRimColor()), so that one that is off
// still reads as a lamp. Off, the glass is colourless, a grey, so there is no doubt whether it is lit; lit it is the
// theme's alarm colour (level_full_color) with a glow painted round it, the same on every display. Without pictures it
// is a dot in the lamp's colour (StyleProvider::lampColor(): lit, well past white, which a terminal makes bold).
// What lit means, and for how long, is the owner's to say.
constexpr int kLampCols = 1;

// The dot drawn where the display has no pictures. A bullet rather than a large circle, which some terminals draw two
// cells wide. A font without it falls back to one that has it.
inline constexpr const char * kLampGlyph = "•";

// Draws the lamp in the cell (row, col), only where `row` is within the plane rows clip_top up to clip_bottom.
// Erasing the plane takes its picture away, as it does any other.
void drawLamp(Plane & plane, int row, int col, bool lit, const Color & background, int clip_top, int clip_bottom);

}  // namespace cellui

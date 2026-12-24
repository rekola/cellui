#pragma once

#include <cellui/Color.h>
#include <cellui/Plane.h>

#include <climits>
#include <cstdint>
#include <vector>

namespace cellui {

// A fraction (0..1) shown on one row, as a pie or as a bar. What the fraction is of is the owner's to say.
struct GaugeLook {
  Color fill;        // the part that is done
  Color track;       // the part that is left
  Color background;  // behind and around it
};

// The pie: a disc filled clockwise from the top, two cells wide, so about as wide as it is tall. A picture where the
// display has them, else the nearest of kPieGlyphs in the first of its cells (the second is for a terminal that draws
// the glyph wide).
constexpr int kPieGaugeCols = 2;
// How many different pies there are; a change of the fraction smaller than one is not seen.
constexpr int kPieGaugeSteps = 64;
inline constexpr const char * kPieGlyphs[] = {"○", "◔", "◑", "◕", "●"};

int pieGaugeStep(float fraction);
const char * pieGaugeGlyph(float fraction);

// Both are drawn only where `row` is within the plane rows clip_top up to clip_bottom.
void drawPieGauge(Plane & plane, int row, int col, float fraction, const GaugeLook & look, int clip_top = INT_MIN, int clip_bottom = INT_MAX);

// The bar: `cols` cells filled from the left. A picture where the display has them, filled to the pixel; block
// characters, in eighths of a cell, are only for a terminal that has none.
int barGaugeStep(float fraction, int cols);
void drawBarGauge(Plane & plane, int row, int col, int cols, float fraction, const GaugeLook & look, int clip_top = INT_MIN, int clip_bottom = INT_MAX);

namespace gauge_image {

// The bar as width x height R, G, B, A pixels, opaque, the first `filled` columns of them filled.
std::vector<uint32_t> renderBar(int filled, const GaugeLook & look, unsigned width, unsigned height);

// The pie as width x height R, G, B, A pixels, opaque; empty when there is nothing to draw with.
std::vector<uint32_t> renderPie(float fraction, const GaugeLook & look, unsigned width, unsigned height, float scale = 1.0f);

}  // namespace gauge_image

}  // namespace cellui

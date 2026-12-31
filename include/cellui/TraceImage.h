#pragma once

#include <cellui/Color.h>
#include <cellui/Picture.h>
#include <cellui/Graphics.h>
#include <cellui/StyleProvider.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace cellui {

// How a trace looks: what it is drawn on, the line's colour, and the colour
// the area under the line is faintly filled with (none: only the line). A
// trace is a series drawn left to right as a line - a price history, a load
// curve - scaled to fill its box from its lowest value to its highest, with
// nothing said about what the values are.
//
// The line's brightness along it is a second series, `light`: one number from 0
// to 1 for each value (a trace of prices can show the volume traded at each
// point as how bright the line is there). 0 is a medium brightness, `line`
// blended 55 % in from the background; 1 is `line` in full, and on a display
// that shows light past white (a float picture, DisplayInfo::hdr_pictures) the
// upper part of the range is lit past white, `hdr_gain` times its light at the
// top, so the line glows where the light is high, in its own colour. Elsewhere
// it is the colour washed toward white; the version drawn in cells has no light
// past white and keeps to the colour. A `light` that is not as long as the
// values (none at all) leaves the whole line at 0. `light` is read while the
// trace is drawn.
//
// Where the brightness comes from is `light_from`: the `light` series (a table's trace or a chart of prices, the
// default), or the line's own height (a spectrum or a level curve, which has no second series): a gradient up the box,
// `line` blended in from the background at the bottom and lit past white from about a third of the way up, so a high
// part of the curve glows in its own colour where the display shows light past white.
//
// This is the one line chart: a table's cell, a meter's curve and a chart of its own all draw through Charts::drawTrace().
enum class LightFrom { SERIES, HEIGHT };

// A round mark over a trace, in the picture itself: a handle of a curve. Places are fractions of the box, `y` up.
struct TraceMark {
  float x = 0.0f, y = 0.0f;
  float radius = 4.0f;  // logical pixels
  Color color;
  std::string label;  // written inside it
  Color ink;
};

struct TraceLook {
  Color background;
  Color line;
  std::optional<Color> fill;
  float hdr_gain = 4.0f;  // 0: no light past white
  std::span<const float> light;
  // What the bottom and the top of the box stand for, where that is more than the series' own lowest and highest (a level
  // meter's 0 to 1: a value outside is clamped to the edge). Unset: the lowest and highest value of the series.
  std::optional<std::pair<float, float>> range = std::nullopt;
  // A cursor across the box, 0 (the left edge: the first value) to 1 (the right: the last): a hairline through the whole height and
  // a dot on the line where the display draws pictures; in cells there is none (the line is all there is to read). Unset: none.
  std::optional<float> cursor = std::nullopt;
  // The line's width in logical pixels (scaled by the display scale): thicker for a chart of its own than for a table's cell.
  float line_width = 1.5f;
  // Whether the line's brightness is the `light` series or how high the line is in its box.
  LightFrom light_from = LightFrom::SERIES;
  // A time axis. By default the values are evenly spaced, the first at the left edge and the last at the right. `at` says where each
  // value is along x (one number for each value, in any unit, never decreasing: seconds, say), and the line is drawn at those places, so a
  // gap in the data is as wide as the time it spans. `domain` is the x at the left edge and the right edge of the box (default: the first and
  // the last of `at`); a line that starts later than the left edge, or ends before the right, leaves that part of the box blank. `at` that is
  // not one for each value, or not in order, is ignored. Where the values are not evenly spaced the line between two of them is straight in
  // x, so a point is where its time is and nothing else is read into it.
  std::span<const double> at = {};
  std::optional<std::pair<double, double>> domain = std::nullopt;
  // For each value, from the second on: not 0 where the stretch of line from the value before it is not known, so it is drawn dashed and dim
  // and without the fill under it: a gap in the data that the line only crosses to join its two sides, never a trend. Not one for each value:
  // none is. A dashed stretch that ends at the last value leaves a dot there, the lone point it is.
  std::span<const uint8_t> broken = {};
  // Marks over the line, the last on top, kept whole inside the box. Pictures only: in cells they are the caller's to draw.
  std::span<const TraceMark> marks = {};
  // Whether the trace is laid out on a time axis or has stretches marked: the renderers then use sampleTrace() and not resample().
  bool timed() const { return !at.empty() || domain || !broken.empty(); }
};

namespace trace_image {

// How much of `line` a stroke of brightness 0 has blended in from the background. The fill under the line is kept
// to the same share, so it is never brighter than the neutral line it lies under.
inline constexpr float kNeutralLine = 0.55f;
// The share of `line` a dashed (broken) stretch has blended in from the background: dimmer than the neutral line, so it reads as not known.
inline constexpr float kDashedLine = 0.4f;

// The line's colour at brightness `t` (0 medium, 1 the brightest). With `hdr`
// the high end is lit past white by look.hdr_gain.
inline Color lineColorAt(Color background, Color line, float hdr_gain, float t, bool hdr) {
  Color base = background.blend(kNeutralLine + (1.0f - kNeutralLine) * t, line);
  return hdr ? base * StyleProvider::litGain(t, 0.35f, hdr_gain) : base;
}
inline Color lineColorAt(const TraceLook & look, float t, bool hdr) {
  return lineColorAt(look.background, look.line, look.hdr_gain, t, hdr);
}

// `values` as `count` evenly spaced points from 0 (the lowest value) to 1
// (the highest), interpolated between neighbours. Values that are not finite
// are left out first; a series with no value gives no points, one with a
// single value (or all equal) a flat line in the middle. With `range` the
// points are where the values lie between its two ends (0 at the first, 1
// at the second), clamped to 0..1, and a series of one value is not flat in the middle.
std::vector<float> resample(std::span<const float> values, size_t count, std::optional<std::pair<float, float>> range = std::nullopt);

// A trace sampled at `count` evenly spaced columns of its box: what both versions (cells and pictures) draw, so they agree. For a trace with no
// time axis and no broken stretch it is resample() and resampleLight() with every column present; with one, each column is where look.at
// and look.domain put it, and the value there is the line's between the two values around it. Values that are not finite are left out with
// their place. A column is `present` only where the line is (not before the first value or after the last), and `dashed` where the stretch
// of line there is marked broken. `lone` is whether the last value is the end of a dashed stretch.
struct Samples {
  std::vector<float> level;   // 0 to 1, as resample() gives
  std::vector<float> light;   // as resampleLight() gives
  std::vector<uint8_t> present, dashed;
  bool lone = false;
};
Samples sampleTrace(std::span<const float> values, const TraceLook & look, size_t count);
// Where along the box, 0 (left edge) to 1 (right), the value at `index` is: even by index with no time axis. The cursor's place.
float placeOf(std::span<const float> values, const TraceLook & look, size_t index);

// The brightness of each of `count` evenly spaced points along a trace of
// `values_size` values: look.light interpolated between neighbours and kept to
// 0..1 (a value that is not finite is 0); all 0 where look.light is not one
// number for each value.
std::vector<float> resampleLight(const TraceLook & look, size_t values_size, size_t count);

// Owns all sampled geometry and decoration. No pixels or native drawing
// resources are created; display colour range is selected during replay.
std::shared_ptr<const Graphics> record(std::span<const float> values, const TraceLook & look, unsigned width, unsigned height, float scale = 1.0f);

// For picture producers outside the scene: record and replay
// synchronously on the caller's thread.
// The trace as pixels, `width` x `height`, at `scale`, the display scale
// (line widths are in logical units). Plain traces use the direct kernel;
// decorated traces use the shared Graphics rasteriser.
Picture renderPicture(std::span<const float> values, const TraceLook & look, unsigned width, unsigned height, float scale, bool prefer_float);

std::vector<uint32_t> render(std::span<const float> values, const TraceLook & look, unsigned width, unsigned height, float scale = 1.0f);

}  // namespace trace_image

}  // namespace cellui

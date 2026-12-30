#include <cellui/Gauge.h>

#include "SpanDrawing.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <tuple>

namespace cellui {

namespace {

constexpr double kPi = std::numbers::pi_v<double>;

int stepOf(float fraction, int steps) {
  if (!(fraction > 0.0f)) return 0;  // NaN too
  return static_cast<int>(std::min(static_cast<double>(fraction), 1.0) * steps + 0.5);
}

// Keep a pie's 64 discrete steps shareable across positions and frames.
std::shared_ptr<const Graphics> pieGraphics(int step, const GaugeLook & look, int width, int height, float scale) {
  const float unit = std::max(1.0f, std::round(scale));
  const auto key = std::tuple{step, graphics::colorKey(look.fill), graphics::colorKey(look.track), graphics::colorKey(look.background),
                              width, height, unit};
  return graphics::cachedRecording(key, [&] {
    graphics::Context ctx(static_cast<unsigned>(width), static_cast<unsigned>(height));
    const float w = static_cast<float>(width), h = static_cast<float>(height);
    ctx.fillStyle = look.background;
    ctx.fillRect(0, 0, w, h);

    const float cx = w / 2.0f, cy = h / 2.0f;
    const float radius = std::max(1.0f, std::min(w, h) / 2.0f - 2.0f * unit);
    ctx.fillStyle = look.track;
    ctx.beginPath().arc(cx, cy, radius, 0.0, 2.0 * kPi).fill();
    const double part = static_cast<double>(step) / kPieGaugeSteps;
    if (part > 0.0) {
      // Canvas angles run clockwise from the right, so the top is -pi/2.
      ctx.fillStyle = look.fill;
      ctx.beginPath();
      if (part < 1.0) ctx.moveTo(cx, cy);
      ctx.arc(cx, cy, radius, -kPi / 2.0, -kPi / 2.0 + 2.0 * kPi * part);
      ctx.closePath().fill();
    }
    return std::move(ctx).finish(graphics::ColorRange::SDR);
  });
}

bool inRows(int row, int clip_top, int clip_bottom) { return row >= clip_top && row < clip_bottom; }

void drawPieGlyph(Plane & plane, int row, int col, float fraction, const GaugeLook & look) {
  plane.setFgColor(look.fill);
  plane.setBgColor(look.background);
  plane.putstr(row, col, std::string(static_cast<size_t>(kPieGaugeCols), ' '));
  plane.putstr(row, col, pieGaugeGlyph(fraction));
}

}  // namespace

int pieGaugeStep(float fraction) { return stepOf(fraction, kPieGaugeSteps); }
const char * pieGaugeGlyph(float fraction) { return kPieGlyphs[stepOf(fraction, 4)]; }
int barGaugeStep(float fraction, int cols) { return stepOf(fraction, std::clamp(cols, 0, INT_MAX / 8) * 8); }

void drawPieGauge(Plane & plane, int row, int col, float fraction, const GaugeLook & look, int clip_top, int clip_bottom) {
  if (!inRows(row, clip_top, clip_bottom)) return;
  int cell_h = 0, cell_w = 0;
  if (!plane.cellPixelSize(cell_h, cell_w) || cell_h <= 0 || cell_w <= 0) {
    drawPieGlyph(plane, row, col, fraction, look);
    return;
  }
  if (cell_w > INT_MAX / kPieGaugeCols) return;
  const auto drawing = pieGraphics(pieGaugeStep(fraction), look, kPieGaugeCols * cell_w, cell_h, static_cast<float>(plane.displayScale()));
  plane.drawGraphicsAt(row, col, drawing, 0, clip_top, clip_bottom, "pie");
}

void drawBarGauge(Plane & plane, int row, int col, int cols, float fraction, const GaugeLook & look, int clip_top, int clip_bottom) {
  if (cols <= 0 || !inRows(row, clip_top, clip_bottom)) return;
  int cell_h = 0, cell_w = 0;
  if (plane.cellPixelSize(cell_h, cell_w) && cell_h > 0 && cell_w > 0) {
    if (cols > INT_MAX / cell_w) return;
    const int width = cols * cell_w, filled = stepOf(fraction, width);
    control_drawing::drawPixelSpan(plane, row, col, width, cell_h, 0, filled, look.fill, look.track, clip_top, clip_bottom, "bar");
    return;
  }
  // Only a terminal with no pictures draws with block characters.
  static constexpr const char * kEighths[] = {" ", "▏", "▎", "▍", "▌", "▋", "▊", "▉", "█"};
  const int step = barGaugeStep(fraction, cols);
  std::string bar;
  for (int i = 0; i < cols; i++) bar += kEighths[std::clamp(step - i * 8, 0, 8)];
  plane.setFgColor(look.fill);
  plane.setBgColor(look.track);
  plane.putstr(row, col, bar);
}

}  // namespace cellui

#include <cellui/Gauge.h>

#include <cellui/StageStats.h>

#include "NativeContext.h"

#include <canvas/Context.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace cellui {

namespace {

constexpr double kPi = 3.14159265358979323846;

int stepOf(float fraction, int steps) {
  if (!(fraction > 0.0f)) return 0;  // NaN too
  return static_cast<int>(std::min(fraction, 1.0f) * static_cast<float>(steps) + 0.5f);
}

canvas::Color toCanvas(const Color & c) { return canvas::Color(c.r(), c.g(), c.b(), 1.0f); }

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
int barGaugeStep(float fraction, int cols) { return stepOf(fraction, std::max(0, cols) * 8); }

void drawPieGauge(Plane & plane, int row, int col, float fraction, const GaugeLook & look, int clip_top, int clip_bottom) {
  if (!inRows(row, clip_top, clip_bottom)) return;
  int cell_h = 0, cell_w = 0;
  if (!plane.cellPixelSize(cell_h, cell_w)) {
    drawPieGlyph(plane, row, col, fraction, look);
    return;
  }
  const int step = pieGaugeStep(fraction);
  const float scale = static_cast<float>(plane.displayScale());
  const int width = kPieGaugeCols * cell_w, height = cell_h;
  // Shared by what it shows, so every pie at the same step is one picture.
  uint64_t hash = 14695981039346656037ull;
  auto mix = [&](uint64_t v) { hash = (hash ^ v) * 1099511628211ull; };
  mix(static_cast<uint64_t>(step));
  for (const auto & color : {look.fill, look.track, look.background}) {
    for (auto v : color.toSrgb8()) mix(v);
  }
  bool no_pixels = false;
  plane.drawSharedImageAt(
    row, col, ImageKey{"pie", hash}, width, height,
    [&]() {
      auto pixels = gauge_image::renderPie(static_cast<float>(step) / static_cast<float>(kPieGaugeSteps), look, static_cast<unsigned>(width),
                                           static_cast<unsigned>(height), scale);
      no_pixels = pixels.empty();
      return pixels;
    },
    clip_top, clip_bottom);
  if (no_pixels) drawPieGlyph(plane, row, col, fraction, look);
}

void drawBarGauge(Plane & plane, int row, int col, int cols, float fraction, const GaugeLook & look, int clip_top, int clip_bottom) {
  if (cols <= 0 || !inRows(row, clip_top, clip_bottom)) return;
  static constexpr const char * kEighths[] = {" ", "▏", "▎", "▍", "▌", "▋", "▊", "▉", "█"};
  const int step = barGaugeStep(fraction, cols);
  std::string bar;
  for (int i = 0; i < cols; i++) bar += kEighths[std::clamp(step - i * 8, 0, 8)];
  plane.setFgColor(look.fill);
  plane.setBgColor(look.track);
  plane.putstr(row, col, bar);
}

namespace gauge_image {

std::vector<uint32_t> renderPie(float fraction, const GaugeLook & look, unsigned width, unsigned height, float scale) {
  StageTimer timer(Stage::PICTURE_RENDER);
  if (width == 0 || height == 0) return {};
  auto drawn = nativeLinearContext(width, height, 1.0f, false);
  if (!drawn.context) return {};
  canvas::Context & ctx = *drawn.context;
  const float w = static_cast<float>(width), h = static_cast<float>(height);
  ctx.fillStyle = toCanvas(look.background);
  ctx.fillRect(0, 0, w, h);

  const float cx = w / 2.0f, cy = h / 2.0f;
  const float radius = std::max(1.0f, std::min(w, h) / 2.0f - 2.0f * std::max(1.0f, std::round(scale)));
  ctx.fillStyle = toCanvas(look.track);
  ctx.beginPath();
  ctx.arc(cx, cy, radius, 0.0, 2.0 * kPi);
  ctx.fill();
  const double part = fraction > 0.0f ? std::min(static_cast<double>(fraction), 1.0) : 0.0;
  if (part > 0.0) {
    // Canvas angles run clockwise from the right, so the top is -pi/2.
    ctx.fillStyle = toCanvas(look.fill);
    ctx.beginPath();
    if (part < 1.0) ctx.moveTo(cx, cy);
    ctx.arc(cx, cy, radius, -kPi / 2.0, -kPi / 2.0 + 2.0 * kPi * part);
    ctx.closePath();
    ctx.fill();
  }
  return readPicture(drawn, width, height, 1.0f).pixels;
}

}  // namespace gauge_image

}  // namespace cellui

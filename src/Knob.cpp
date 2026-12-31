#include <cellui/Knob.h>

#include "ControlDrawing.h"

#include <algorithm>
#include <cmath>

namespace cellui {

using namespace control_drawing;

namespace {

constexpr int kSteps = 192;  // positions drawn: about a pixel at the rim of a large one
constexpr double kStart = 0.75 * kPi, kSweep = 1.5 * kPi;

void paintKnob(graphics::Context & ctx, const ControlLook & look, float w, float h, float at, float origin, bool lit, float scale) {
  const float unit = std::max(1.0f, scale);
  const float cx = w / 2.0f;
  // The arc is open at the bottom, so what the height has to hold is the arc above and only the cap below.
  const float outer = std::max(4.0f, std::min(w / 2.0f - unit, (h - unit) / (1.0f + 0.87f)));
  const float cy = outer + unit;
  const float ring = std::max(2.0f * unit, outer * 0.13f);
  const double angle = kStart + kSweep * static_cast<double>(at), zero = kStart + kSweep * static_cast<double>(origin);
  const float dx = static_cast<float>(std::cos(angle)), dy = static_cast<float>(std::sin(angle));
  const float radius = outer - ring / 2.0f;
  float cap = outer - ring - 1.5f * unit;

  if (look.ticks) {
    for (int i = 0; i <= 10; i++) {
      const double a = kStart + kSweep * i / 10.0;
      const float tx = static_cast<float>(std::cos(a)), ty = static_cast<float>(std::sin(a));
      line(ctx, look.quiet, unit, cx + tx * (outer - ring), cy + ty * (outer - ring), cx + tx * outer, cy + ty * outer);
    }
  } else {
    arc(ctx, look.track, ring, cx, cy, radius, kStart, kStart + kSweep);
    if (std::abs(angle - zero) > 0.01) arc(ctx, look.accent, ring, cx, cy, radius, std::min(angle, zero), std::max(angle, zero));
  }

  const Color body = lit ? look.cap.blend(0.12f, look.ink) : look.cap;
  switch (look.cap_shape) {
  case ControlSkin::Cap::LINE:
    disc(ctx, look.background.blend(0.5f, Color(0, 0, 0)), cx, cy + unit, cap);
    disc(ctx, body, cx, cy, cap);
    line(ctx, look.pointer, 2.5f * unit, cx + dx * cap * 0.35f, cy + dy * cap * 0.35f, cx + dx * cap * 0.92f, cy + dy * cap * 0.92f);
    break;
  case ControlSkin::Cap::SKIRT:
    disc(ctx, look.pointer, cx, cy, cap);
    disc(ctx, body.blend(0.35f, Color(0, 0, 0)), cx, cy, cap * 0.68f);
    disc(ctx, body, cx, cy, cap * 0.56f);
    line(ctx, look.background, 2.5f * unit, cx + dx * cap * 0.7f, cy + dy * cap * 0.7f, cx + dx * cap, cy + dy * cap);
    line(ctx, look.pointer, 1.5f * unit, cx + dx * cap * 0.2f, cy + dy * cap * 0.2f, cx + dx * cap * 0.54f, cy + dy * cap * 0.54f);
    break;
  case ControlSkin::Cap::DOT:
    disc(ctx, body, cx, cy, cap);
    disc(ctx, look.pointer, cx + dx * cap * 0.68f, cy + dy * cap * 0.68f, std::max(1.5f * unit, cap * 0.16f));
    break;
  case ControlSkin::Cap::POINTER: {
    disc(ctx, body, cx, cy, cap);
    // A long nose towards the value, round behind.
    const float nx = -dy, ny = dx, wide = cap * 0.3f, thin = cap * 0.12f;
    ctx.fillStyle = look.pointer;
    ctx.beginPath();
    ctx.moveTo(cx - dx * cap * 0.45f + nx * wide, cy - dy * cap * 0.45f + ny * wide);
    ctx.lineTo(cx + dx * cap * 0.95f + nx * thin, cy + dy * cap * 0.95f + ny * thin);
    ctx.lineTo(cx + dx * cap * 0.95f - nx * thin, cy + dy * cap * 0.95f - ny * thin);
    ctx.lineTo(cx - dx * cap * 0.45f - nx * wide, cy - dy * cap * 0.45f - ny * wide);
    ctx.closePath();
    ctx.fill();
    disc(ctx, look.pointer, cx - dx * cap * 0.45f, cy - dy * cap * 0.45f, wide);
    line(ctx, look.accent, 1.5f * unit, cx, cy, cx + dx * cap * 0.9f, cy + dy * cap * 0.9f);
    break;
  }
  }
}

}  // namespace

Knob::Knob(ChildOf parent, std::string caption, ValueScale scale, Size size) : ValueControl(parent, std::move(caption), std::move(scale)) {
  resize(rowsOf(size), colsOf(size));
}
Knob::Knob(Plane & parent, std::string caption, ValueScale scale, Size size) : ValueControl(parent, std::move(caption), std::move(scale)) {
  resize(rowsOf(size), colsOf(size));
}

bool Knob::drawPicture(const ControlLook & look, int rows, int cols) {
  int cell_h = 0, cell_w = 0;
  if (rows <= 0 || !getPlane().cellPixelSize(cell_h, cell_w)) return false;
  const int width = cols * cell_w, height = rows * cell_h;
  const auto display = std::max(1.0f, static_cast<float>(getPlane().displayScale()));
  const auto steps = [](float at) { return static_cast<uint64_t>(std::lround(at * static_cast<float>(kSteps))); };
  const bool lit = (hovered() || turning()) && enabled();
  const auto at = steps(fraction()), origin = steps(scale().originFraction());
  const auto key = std::tuple{width, height, display, at, origin, look.cap_shape, lit, look.ticks,
    graphics::colorKey(look.background), graphics::colorKey(look.ink), graphics::colorKey(look.quiet),
    graphics::colorKey(look.accent), graphics::colorKey(look.track), graphics::colorKey(look.cap), graphics::colorKey(look.pointer)};
  auto drawing = graphics::cachedRecording(key, [&] {
    return recordPicture(width, height, look.background, [&](graphics::Context & ctx) {
      paintKnob(ctx, look, static_cast<float>(width), static_cast<float>(height), static_cast<float>(at) / kSteps, static_cast<float>(origin) / kSteps, lit, display);
    });
  });
  if (!drawing) return false;
  getPlane().drawGraphicsAt(0, 0, std::move(drawing), 0, INT_MIN, INT_MAX, "knob");
  return true;
}

void Knob::draw(const ControlLook & look) {
  const auto [rows, cols] = getDim();
  if (rows == 1) {
    // Name, bar and reading side by side.
    const int name = std::min(cols / 3, 10), reading = std::min(cols / 3, 9);
    drawCaption(look, 0, 0, name, true);
    drawSpan(getPlane(), 0, name + 1, cols - name - reading - 2, scale().originFraction(), fraction(), look.accent, look.track);
    setBgColor(look.background);
    drawReading(look, 0, cols - reading, reading, true);
    return;
  }
  const int picture = rows - 2;
  if (!drawPicture(look, picture, cols) && picture > 0) {
    drawSpan(getPlane(), picture - 1, 1, cols - 2, scale().originFraction(), fraction(), look.accent, look.track);
    setBgColor(look.background);
  }
  drawCaption(look, rows - 2, 0, cols);
  drawReading(look, rows - 1, 0, cols);
}

}  // namespace cellui

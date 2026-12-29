#include <cellui/Lamp.h>

#include "ControlDrawing.h"

#include <algorithm>
#include <cmath>

namespace cellui {

namespace {

using control_drawing::kPi;
using control_drawing::toCanvas;

struct LampLook {
  bool lit;
  Color background, glass, rim;
};

// The lamp on its background, filling a cell of width x height pixels: a round glass over a base, centred. The
// glass is nearly as wide as the cell, which leaves its glow the rows above and below.
void paintLamp(canvas::Context & ctx, const LampLook & look, float width, float height, float unit) {
  const float across = std::min(width, height * 0.7f);
  const float border = std::max(unit, across * 0.11f);
  const float radius = std::max(1.0f, across / 2.0f - border / 2.0f - 0.25f);
  const float base_w = radius * 1.3f, base_h = std::max(2.0f * unit, radius * 0.75f);
  // The base begins a little inside the circle, where the glass is about as wide as it.
  const float overlap = radius * 0.2f;
  const float cx = width / 2.0f, cy = (height - (2.0f * radius + base_h - overlap)) / 2.0f + radius;
  const float base_top = cy + radius - overlap;

  // The glow is painted here, so every display shows the same one, whether or not it blooms light of its own.
  if (look.lit) {
    const float reach = radius * 2.2f;
    auto halo = ctx.createRadialGradient(cx, cy, radius, cx, cy, reach);
    halo.addColorStop(0.0f, toCanvas(look.glass, 0.85f));
    halo.addColorStop(0.35f, toCanvas(look.glass, 0.4f));
    halo.addColorStop(1.0f, toCanvas(look.glass, 0.0f));
    ctx.fillStyle = halo;
    ctx.fillRect(0, 0, width, height);
  }

  // The base, with the groove of its thread.
  ctx.fillStyle = toCanvas(look.rim);
  ctx.fillRect(cx - base_w / 2.0f, base_top, base_w, base_h);
  control_drawing::line(ctx, look.background, std::max(1.0f, unit * 0.75f), cx - base_w / 2.0f, base_top + base_h * 0.55f, cx + base_w / 2.0f,
                        base_top + base_h * 0.55f, 0.6f);

  control_drawing::disc(ctx, look.glass, cx, cy, radius);
  control_drawing::arc(ctx, look.rim, border, cx, cy, radius, 0.0, 2.0 * kPi);

  // The glint of a light above and to the left: what makes a dark disc a glass.
  const Color glint = look.glass.blend(look.lit ? 0.45f : 0.6f, Color(255, 255, 255));
  control_drawing::disc(ctx, glint, cx - radius * 0.32f, cy - radius * 0.32f, std::max(0.6f * unit, radius * 0.24f), look.lit ? 0.9f : 0.8f);
}

}  // namespace

void drawLamp(Plane & plane, int row, int col, bool lit, const Color & background, int clip_top, int clip_bottom) {
  if (row < clip_top || row >= clip_bottom) return;
  const StyleProvider & styles = plane.getStyles();
  plane.setFgColor(styles.lampColor(lit, background));
  plane.setBgColor(background);
  int cell_h = 0, cell_w = 0;
  if (plane.cellPixelSize(cell_h, cell_w) && cell_h > 0 && cell_w > 0) {
    const LampLook look{lit, background, lit ? styles.level_full_color : styles.lampColor(false, background), styles.lampRimColor(background)};
    const float unit = std::max(1.0f, static_cast<float>(plane.displayScale()));
    control_drawing::PictureHash hash;
    hash.add(lit ? 1u : 0u).add(look.background).add(look.glass).add(look.rim).add(static_cast<uint64_t>(std::lround(unit * 100.0f)));
    bool drawn = true;
    // The cell under the picture holds no dot of an earlier drawing.
    plane.putstr(row, col, " ");
    plane.drawSharedImageAt(row, col, ImageKey{"lamp", hash.value()}, cell_w, cell_h, [&] {
      auto pixels = control_drawing::paintPicture(cell_w, cell_h, background, [&](canvas::Context & ctx) {
        paintLamp(ctx, look, static_cast<float>(cell_w), static_cast<float>(cell_h), unit);
      });
      drawn = !pixels.empty();
      return pixels;
    }, clip_top, clip_bottom);
    if (drawn) return;
  }
  plane.putstr(row, col, kLampGlyph);
}

}  // namespace cellui

#include <cellui/Lamp.h>

#include <cellui/Graphics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <tuple>

namespace cellui {

namespace {

constexpr double kPi = std::numbers::pi_v<double>;

struct LampLook {
  bool lit;
  Color background, glass, rim;
};

// The lamp from above, on its background, filling a cell of width x height pixels: a round glass in a border,
// centred, as wide as the cell allows.
void paintLamp(graphics::Context & ctx, const LampLook & look, float width, float height, float unit) {
  ctx.fillStyle = look.background;
  ctx.fillRect(0, 0, width, height);

  const float across = std::min(width, height);
  const float border = std::max(unit, across * 0.11f);
  const float radius = std::max(1.0f, across / 2.0f - border / 2.0f - 0.25f);
  const float cx = width / 2.0f, cy = height / 2.0f;

  ctx.fillStyle = look.glass;
  ctx.beginPath().arc(cx, cy, radius, 0.0, 2.0 * kPi).fill();
  ctx.strokeStyle = look.rim;
  ctx.lineWidth = border;
  ctx.beginPath().arc(cx, cy, radius, 0.0, 2.0 * kPi).stroke();

  // The glint on a dark glass, above and to the left, is what makes it a glass. A lit one is all light.
  if (!look.lit) {
    ctx.fillStyle = graphics::Ink{look.glass.blend(0.6f, Color(255, 255, 255)), 0.8f};
    ctx.beginPath().arc(cx - radius * 0.32f, cy - radius * 0.32f,
                        std::max(0.6f * unit, radius * 0.24f), 0.0, 2.0 * kPi).fill();
  }
}

// Lamps share immutable drawings, not bitmaps. Retain the small set of looks
// even while a lamp changes state; the renderer alone owns the raster cache.
std::shared_ptr<const Graphics> lampGraphics(const LampLook & look, int width, int height, float unit) {
  // Use the actual linear HDR colour components, not their quantised sRGB hash.
  auto components = [](const Color & color) { return std::array{color.r(), color.g(), color.b()}; };
  auto key = std::tuple{look.lit, components(look.background), components(look.glass), components(look.rim), width, height, unit};
  thread_local std::map<decltype(key), std::shared_ptr<const Graphics>> recordings;
  const auto found = recordings.find(key);
  if (found != recordings.end()) return found->second;
  if (recordings.size() >= 64) recordings.clear();
  graphics::Context ctx(static_cast<unsigned>(width), static_cast<unsigned>(height));
  paintLamp(ctx, look, static_cast<float>(width), static_cast<float>(height), unit);
  return recordings.emplace(key, std::move(ctx).finish()).first->second;
}

}  // namespace

void drawLamp(Plane & plane, int row, int col, bool lit, const Color & background, int clip_top, int clip_bottom) {
  if (row < clip_top || row >= clip_bottom) return;
  const StyleProvider & styles = plane.getStyles();
  plane.setFgColor(styles.lampColor(lit, background));
  plane.setBgColor(background);
  int cell_h = 0, cell_w = 0;
  if (plane.cellPixelSize(cell_h, cell_w) && cell_h > 0 && cell_w > 0) {
    const LampLook look{lit, background, styles.lampColor(lit, background), styles.lampRimColor(background)};
    const float unit = std::max(1.0f, static_cast<float>(plane.displayScale()));
    if (auto drawing = lampGraphics(look, cell_w, cell_h, unit)) {
      // The cell under the picture holds no dot of an earlier drawing.
      plane.putstr(row, col, " ");
      plane.drawGraphicsAt(row, col, std::move(drawing), 0, clip_top, clip_bottom);
      return;
    }
  }
  plane.putstr(row, col, kLampGlyph);
}

}  // namespace cellui

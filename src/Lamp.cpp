#include <cellui/Lamp.h>

#include <cellui/Picture.h>
#include <cellui/StageStats.h>

#include "ControlDrawing.h"
#include "NativeContext.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace cellui {

namespace {

using control_drawing::kPi;
using control_drawing::toCanvas;

struct LampLook {
  bool lit;
  Color background, glass, rim;
};

// The lamp from above, on its background, filling a cell of width x height pixels: a round glass in a border,
// centred, as wide as the cell allows.
void paintLamp(canvas::Context & ctx, const LampLook & look, float width, float height, float unit) {
  ctx.fillStyle = toCanvas(look.background);
  ctx.fillRect(0, 0, width, height);

  const float across = std::min(width, height);
  const float border = std::max(unit, across * 0.11f);
  const float radius = std::max(1.0f, across / 2.0f - border / 2.0f - 0.25f);
  const float cx = width / 2.0f, cy = height / 2.0f;

  control_drawing::disc(ctx, look.glass, cx, cy, radius);
  control_drawing::arc(ctx, look.rim, border, cx, cy, radius, 0.0, 2.0 * kPi);

  // The glint on a dark glass, above and to the left, is what makes it a glass. A lit one is all light.
  if (!look.lit) {
    control_drawing::disc(ctx, look.glass.blend(0.6f, Color(255, 255, 255)), cx - radius * 0.32f, cy - radius * 0.32f,
                          std::max(0.6f * unit, radius * 0.24f), 0.8f);
  }
}

// The picture of a lamp, painted once for each look and cell size: a meter bridge draws many, every frame. A float
// one where the display takes them, which holds the lit glass's light past white. UI thread only, as drawing is.
const Picture & lampPicture(const LampLook & look, int width, int height, float unit, bool prefer_float) {
  static std::map<uint64_t, Picture> pictures;
  control_drawing::PictureHash hash;
  // The lit glass is past white, which the hash's 8-bit colours do not tell apart: `lit` does.
  hash.add(look.lit ? 1u : 0u).add(look.background).add(look.glass).add(look.rim).add(prefer_float ? 1u : 0u);
  hash.add(static_cast<uint64_t>(width)).add(static_cast<uint64_t>(height)).add(static_cast<uint64_t>(std::lround(unit * 100.0f)));
  const auto found = pictures.find(hash.value());
  if (found != pictures.end()) return found->second;
  if (pictures.size() >= 64) pictures.clear();
  StageTimer timer(Stage::PICTURE_RENDER);
  Picture picture;
  const auto w = static_cast<unsigned>(width), h = static_cast<unsigned>(height);
  LinearContext drawn = nativeLinearContext(w, h, 1.0f, prefer_float);
  if (drawn.context) {
    paintLamp(*drawn.context, look, static_cast<float>(width), static_cast<float>(height), unit);
    picture = readPicture(drawn, w, h, 1.0f);
  }
  return pictures.emplace(hash.value(), std::move(picture)).first->second;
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
    const Picture & picture = lampPicture(look, cell_w, cell_h, unit, plane.hdrPictures());
    if (picture.width > 0) {
      // The cell under the picture holds no dot of an earlier drawing.
      plane.putstr(row, col, " ");
      drawPictureAt(plane, row, col, picture, 0, clip_top, clip_bottom);
      return;
    }
  }
  plane.putstr(row, col, kLampGlyph);
}

}  // namespace cellui

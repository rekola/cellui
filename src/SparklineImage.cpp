#include <cellui/SparklineImage.h>
#include <cellui/HeatmapImage.h>

#include "scene/GraphicsRasterizer.h"

#include <algorithm>
#include <cmath>

namespace cellui {

namespace sparkline_image {

std::shared_ptr<const Graphics> record(const std::vector<std::optional<SparklineReading>> & columns, const SparklineLook & look, unsigned width,
                      unsigned height, const StyleProvider & styles, float scale, float cell_height) {
  if (!width || !height || !std::isfinite(scale) || scale <= 0) return {};
  // The existing painter snaps to physical pixels. Record those coordinates
  // with scale 1, just as its executing canvas did.
  graphics::Context ctx(width, height);
  const float w = static_cast<float>(width), h = static_cast<float>(height);
  ctx.fillStyle = look.background;
  ctx.fillRect(0, 0, w, h);
  const float thickness = std::max(1.0f, std::round(scale));
  // Every slot is the same whole number of pixels, so the bars are evenly
  // spaced; what is left over is split between the left and right edges.
  const unsigned count = static_cast<unsigned>(std::max<size_t>(1, columns.size()));
  const unsigned slot = std::max(1u, width / count);
  const unsigned margin = width > slot * count ? (width - slot * count) / 2 : 0;
  const unsigned bar = std::clamp(static_cast<unsigned>(std::lround(static_cast<float>(slot) * 0.7f)), 1u, slot);
  const unsigned gap = (slot - bar) / 2;

  for (size_t i = 0; i < columns.size(); i++) {
    if (!columns[i]) continue;
    const SparklineReading & reading = *columns[i];
    // The bar in the middle of its slot, a gap either side.
    const float x0 = static_cast<float>(margin + static_cast<unsigned>(i) * slot + gap);
    const float x1 = x0 + static_cast<float>(bar);
    const float fill = std::clamp(reading.fraction, 0.0f, 1.0f) * h;
    if (fill > 0.0f) {
      if (look.color) {
        ctx.fillStyle = *look.color;
      } else {
        // The meter is one hue shaded by height, over the whole scale, its loud end lit past white so it glows
        // (levelLitColor()).
        auto gradient = ctx.createLinearGradient(0, h, 0, 0);
        for (int k = 0; k <= 16; k++) {
          float t = static_cast<float>(k) / 16.0f;
          gradient.addColorStop(t, styles.levelLitColor(t));
        }
        ctx.fillStyle = gradient;
      }
      ctx.fillRect(x0, h - fill, x1 - x0, fill);
    }
    // The peak: a line as thick as the display scale, at the peak's height, in the colour of that height.
    if (reading.peak > 0.0f) {
      float y = std::clamp(h - std::clamp(reading.peak, 0.0f, 1.0f) * h, 0.0f, std::max(0.0f, h - thickness));
      Color peak_color = look.color ? *look.color : styles.levelLitColor(reading.peak);
      ctx.fillStyle = peak_color;
      ctx.fillRect(x0, y, x1 - x0, thickness);
    }
  }

  // The label over the bars along the bottom row, white at the heatmap's label strength.
  if (!look.label.empty() && cell_height > 0.0f) {
    const float label_px = cell_height * 0.6f;
    ctx.fillStyle = graphics::Ink{Color::linear(1.0f, 1.0f, 1.0f), heatmap_image::kLabelAlpha};
    ctx.font.family = "sans-serif";
    ctx.font.size = label_px;
    ctx.textBaseline = graphics::TextBaseline::MIDDLE;
    ctx.textAlign = graphics::TextAlign::LEFT;
    ctx.fillText(look.label, std::max(1.0f, std::round(scale)), h - cell_height / 2.0f);
  }

  return std::move(ctx).finish();
}

Picture renderPicture(const std::vector<std::optional<SparklineReading>> & columns, const SparklineLook & look, unsigned width,
                      unsigned height, const StyleProvider & styles, float scale, bool prefer_float, float cell_height) {
  if (auto list = record(columns, look, width, height, styles, scale, cell_height)) {
    if (auto picture = rasterizeGraphics(*list, prefer_float); picture.width) return picture;
  }
  Picture blank;
  blank.width = static_cast<int>(width);
  blank.height = static_cast<int>(height);
  blank.pixels.assign(static_cast<size_t>(width) * height, 0);
  return blank;
}

std::vector<uint32_t> render(const std::vector<std::optional<SparklineReading>> & columns, const SparklineLook & look, unsigned width,
                             unsigned height, const StyleProvider & styles, float scale) {
  return renderPicture(columns, look, width, height, styles, scale, false).pixels;
}

}  // namespace sparkline_image

}  // namespace cellui

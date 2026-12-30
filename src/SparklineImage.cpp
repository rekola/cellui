#include <cellui/SparklineImage.h>
#include <cellui/HeatmapImage.h>

#include "scene/ShapeRasterizer.h"

#include <algorithm>
#include <cmath>

namespace cellui {

namespace sparkline_image {

std::shared_ptr<const ShapeList> shapes(const std::vector<std::optional<SparklineReading>> & columns, const SparklineLook & look, unsigned width,
                      unsigned height, const StyleProvider & styles, float scale, float cell_height) {
  if (!width || !height || !std::isfinite(scale) || scale <= 0) return {};
  std::vector<shape::Primitive> primitives;
  // Preserve the existing pixel snapping, then express the geometry in logical pixels.
  auto logical = [&](float px) { return static_cast<double>(px) / scale; };
  auto rect = [&](float x, float y, float w, float h, shape::Paint paint) {
    primitives.emplace_back(shape::Rect{logical(x), logical(y), logical(w), logical(h), std::move(paint)});
  };
  const float h = static_cast<float>(height);
  rect(0, 0, static_cast<float>(width), h, shape::Ink{look.background});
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
        rect(x0, h - fill, x1 - x0, fill, shape::Ink{*look.color});
      } else {
        // The meter is one hue shaded by height, over the whole scale, its loud end lit past white so it glows
        // (levelLitColor()).
        shape::LinearGradient gradient{0, logical(h), 0, 0, {}};
        for (int k = 0; k <= 16; k++) {
          float t = static_cast<float>(k) / 16.0f;
          gradient.stops.push_back({t, {styles.levelLitColor(t)}});
        }
        rect(x0, h - fill, x1 - x0, fill, std::move(gradient));
      }
    }
    // The peak: a line as thick as the display scale, at the peak's height, in the colour of that height.
    if (reading.peak > 0.0f) {
      float y = std::clamp(h - std::clamp(reading.peak, 0.0f, 1.0f) * h, 0.0f, std::max(0.0f, h - thickness));
      Color peak_color = look.color ? *look.color : styles.levelLitColor(reading.peak);
      rect(x0, y, x1 - x0, thickness, shape::Ink{peak_color});
    }
  }

  // The label over the bars along the bottom row, white at the heatmap's label strength.
  if (!look.label.empty() && cell_height > 0.0f) {
    const float label_px = cell_height * 0.6f;
    primitives.emplace_back(shape::Text{logical(thickness), logical(h - cell_height / 2.0f), logical(label_px), look.label,
                                        {Color::linear(1.0f, 1.0f, 1.0f), heatmap_image::kLabelAlpha}});
  }

  return ShapeList::make(width, height, scale, std::move(primitives));
}

Picture renderPicture(const std::vector<std::optional<SparklineReading>> & columns, const SparklineLook & look, unsigned width,
                      unsigned height, const StyleProvider & styles, float scale, bool prefer_float, float cell_height) {
  if (auto list = shapes(columns, look, width, height, styles, scale, cell_height)) {
    if (auto picture = rasterizeShapes(*list, prefer_float); picture.width) return picture;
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

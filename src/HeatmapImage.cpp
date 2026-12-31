#include <cellui/HeatmapImage.h>

#include "scene/GraphicsRasterizer.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace cellui::heatmap_image {

std::shared_ptr<const Graphics> record(const std::vector<float> & brightness, const std::vector<float> & saturation, int cols, int rows,
                                      const std::vector<HeatmapChart::Marker> & markers, const std::vector<HeatmapChart::Label> & labels,
                                      unsigned width, unsigned height, const StyleProvider & styles, float label_px) {
  graphics::Context ctx(width, height);
  if (!width || !height || cols <= 0 || rows <= 0) return std::move(ctx).finish();
  if (static_cast<size_t>(cols) > std::numeric_limits<size_t>::max() / static_cast<size_t>(rows)) return std::move(ctx).finish();
  const size_t cells = static_cast<size_t>(cols) * static_cast<size_t>(rows);
  if (cells > std::vector<float>().max_size() / 4 || brightness.size() != cells || saturation.size() != cells) return std::move(ctx).finish();

  // One straight, linear Rec.2020 pixel per bin, row 0 at the top.
  // Enlargement and compositing are the renderer's work, not the producer's.
  Picture pixels;
  pixels.width = cols;
  pixels.height = rows;
  pixels.hdr.resize(cells * 4);
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < cols; ++x) {
      const size_t src = static_cast<size_t>(rows - 1 - y) * static_cast<size_t>(cols) + static_cast<size_t>(x);
      const size_t dst = (static_cast<size_t>(y) * static_cast<size_t>(cols) + static_cast<size_t>(x)) * 4;
      const Color c = litCellColor(styles.window_bg_color, saturation[src], brightness[src]);
      pixels.hdr[dst] = c.r();
      pixels.hdr[dst + 1] = c.g();
      pixels.hdr[dst + 2] = c.b();
      pixels.hdr[dst + 3] = 1.0f;
    }
  }
  ctx.imageSmoothingEnabled = false;
  ctx.drawImage(std::move(pixels), 0, 0, width, height);

  // The markers remain three physical pixels across, including at the edges.
  ctx.fillStyle = styles.window_fg_color;
  for (const auto & m : markers) {
    if (!std::isfinite(m.u) || !std::isfinite(m.v)) continue;
    const double x = std::floor(static_cast<double>(m.u) * width);
    const double y = static_cast<double>(height) - 1 - std::floor(static_cast<double>(m.v) * height);
    if (x >= -1 && x <= width && y >= -1 && y <= height) ctx.fillRect(x - 1, y - 1, 3, 3);
  }

  if (std::isfinite(label_px) && label_px > 0) {
    ctx.fillStyle = graphics::Ink{Color::linear(1, 1, 1), kLabelAlpha};
    ctx.font.size = label_px;
    ctx.textBaseline = graphics::TextBaseline::MIDDLE;
    const double w = width, h = height;
    for (const auto & label : labels) {
      if (!std::isfinite(label.u) || !std::isfinite(label.v) || !std::isfinite(label.align_y)) continue;
      const double top = std::clamp((1.0 - label.v) * h - (1.0 - label.align_y) * label_px, 0.0, std::max(0.0, h - label_px));
      ctx.fillTextClamped(label.text, label.u * w, top + label_px / 2.0, label.align_x);
    }
  }
  return std::move(ctx).finish();
}

Picture renderPicture(const std::vector<float> & brightness, const std::vector<float> & saturation, int cols, int rows,
                      const std::vector<HeatmapChart::Marker> & markers, const std::vector<HeatmapChart::Label> & labels,
                      unsigned width, unsigned height, const StyleProvider & styles, float label_px, bool prefer_float) {
  const auto drawing = record(brightness, saturation, cols, rows, markers, labels, width, height, styles, label_px);
  if (!drawing) return {};
  return rasterizeGraphics(*drawing, prefer_float);
}

std::vector<uint32_t> render(const std::vector<float> & brightness, const std::vector<float> & saturation, int cols, int rows,
                             const std::vector<HeatmapChart::Marker> & markers, const std::vector<HeatmapChart::Label> & labels,
                             unsigned width, unsigned height, const StyleProvider & styles, float label_px) {
  return renderPicture(brightness, saturation, cols, rows, markers, labels, width, height, styles, label_px, false).pixels;
}

}  // namespace cellui::heatmap_image

#include <cellui/HeatmapChart.h>
#include <cellui/HeatmapImage.h>
#include <cellui/Graphics.h>
#include <cellui/Plane.h>

#include <limits>

namespace cellui {

void HeatmapChart::commit() {
  const auto [rows, cols] = getDim();
  if (brightness_.empty() || rows <= 0 || cols <= 0) return;
  int h = 0, w = 0;
  if (!getPlane().cellPixelSize(h, w) || h <= 0 || w <= 0) {
    h = graphics::kReferenceCellHeight;
    w = graphics::kReferenceCellWidth;
  }
  if (cols > std::numeric_limits<int>::max() / w || rows > std::numeric_limits<int>::max() / h) return;
  getPlane().drawGraphicsAt(0, 0, heatmap_image::record(brightness_, saturation_, gridCols(), gridRows(), markers_, labels_,
                                                        static_cast<unsigned>(cols * w), static_cast<unsigned>(rows * h), getPlane().getStyles(), h * 0.6f));
}

}  // namespace cellui

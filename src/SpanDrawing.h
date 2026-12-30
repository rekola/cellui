#pragma once

#include <cellui/Plane.h>

#include "GraphicsCache.h"

#include <algorithm>
#include <tuple>

namespace cellui::control_drawing {

// A horizontal gauge or control span, snapped to whole physical pixels. The
// geometry is shared by its colours, extent and endpoints, not its placement.
inline void drawPixelSpan(Plane & plane, int row, int col, int width, int height, int begin, int end,
                          const Color & fill, const Color & track, int clip_top = INT_MIN, int clip_bottom = INT_MAX,
                          const char * kind = "span") {
  if (width <= 0 || height <= 0) return;
  begin = std::clamp(begin, 0, width);
  end = std::clamp(end, begin, width);
  const auto key = std::tuple{width, height, begin, end, graphics::colorKey(fill), graphics::colorKey(track)};
  auto drawing = graphics::cachedRecording(key, [&] {
    graphics::Context ctx(static_cast<unsigned>(width), static_cast<unsigned>(height));
    ctx.fillStyle = track;
    ctx.fillRect(0, 0, width, height);
    if (end > begin) {
      ctx.fillStyle = fill;
      ctx.fillRect(begin, 0, end - begin, height);
    }
    return std::move(ctx).finish(graphics::ColorRange::SDR);
  });
  plane.drawGraphicsAt(row, col, std::move(drawing), 0, clip_top, clip_bottom, kind);
}

}  // namespace cellui::control_drawing

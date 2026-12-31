#ifndef CELLUI_CONTROLDRAWING_H
#define CELLUI_CONTROLDRAWING_H

#include <cellui/Color.h>
#include <cellui/Plane.h>

#include "GraphicsCache.h"

#include <tuple>

namespace cellui::control_drawing {

// A drawing in physical pixel coordinates on the control's opaque background.
// The controls are SDR as before; no raster pixels are made by this helper.
template <typename Paint>
std::shared_ptr<const Graphics> recordPicture(int width, int height, const Color & background, Paint paint) {
  if (width <= 0 || height <= 0) return {};
  graphics::Context ctx(static_cast<unsigned>(width), static_cast<unsigned>(height));
  ctx.fillStyle = background;
  ctx.fillRect(0, 0, width, height);
  paint(ctx);
  return std::move(ctx).finish(graphics::ColorRange::SDR);
}

void line(graphics::Context & ctx, const Color & color, float width, float x0, float y0, float x1, float y1, float alpha = 1.0f);
// An arc round (x, y) between two angles, clockwise from the right, in radians.
void arc(graphics::Context & ctx, const Color & color, float width, float x, float y, float radius, double from, double to, float alpha = 1.0f);
void disc(graphics::Context & ctx, const Color & color, float x, float y, float radius, float alpha = 1.0f);

// A bar from `from` to `to` (0..1) over `cols` cells of a row: a picture where the display has them, else eighths of a cell.
void drawSpan(Plane & plane, int row, int col, int cols, float from, float to, const Color & fill, const Color & track);

inline constexpr double kPi = 3.14159265358979323846;

}  // namespace cellui::control_drawing

#endif

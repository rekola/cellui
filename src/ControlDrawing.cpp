#include "ControlDrawing.h"

#include "NativeContext.h"
#include "SpanDrawing.h"

#include <cellui/StageStats.h>

#include <algorithm>
#include <cmath>

namespace cellui::control_drawing {

canvas::Color toCanvas(const Color & c, float alpha) { return canvas::Color(c.r(), c.g(), c.b(), alpha); }

std::vector<uint32_t> paintPicture(int width, int height, const Color & background, const std::function<void(canvas::Context &)> & paint) {
  StageTimer timer(Stage::PICTURE_RENDER);
  if (width <= 0 || height <= 0) return {};
  const auto w = static_cast<unsigned>(width), h = static_cast<unsigned>(height);
  auto drawn = nativeLinearContext(w, h, 1.0f, false);
  if (!drawn.context) return {};
  drawn.context->fillStyle = toCanvas(background);
  drawn.context->fillRect(0, 0, width, height);
  paint(*drawn.context);
  return readPicture(drawn, w, h, 1.0f).pixels;
}

void line(canvas::Context & ctx, const Color & color, float width, float x0, float y0, float x1, float y1, float alpha) {
  ctx.strokeStyle = toCanvas(color, alpha);
  ctx.lineWidth = width;
  ctx.beginPath();
  ctx.moveTo(x0, y0);
  ctx.lineTo(x1, y1);
  ctx.stroke();
}

void arc(canvas::Context & ctx, const Color & color, float width, float x, float y, float radius, double from, double to, float alpha) {
  if (radius <= 0.0f) return;
  ctx.strokeStyle = toCanvas(color, alpha);
  ctx.lineWidth = width;
  ctx.beginPath();
  ctx.arc(x, y, radius, from, to);
  ctx.stroke();
}

void disc(canvas::Context & ctx, const Color & color, float x, float y, float radius, float alpha) {
  if (radius <= 0.0f) return;
  ctx.fillStyle = toCanvas(color, alpha);
  ctx.beginPath();
  ctx.arc(x, y, radius, 0.0, 2.0 * kPi);
  ctx.fill();
}

void drawSpan(Plane & plane, int row, int col, int cols, float from, float to, const Color & fill, const Color & track) {
  static constexpr const char * kEighths[] = {" ", "▏", "▎", "▍", "▌", "▋", "▊", "▉"};
  if (cols <= 0) return;
  if (from > to) std::swap(from, to);
  int cell_h = 0, cell_w = 0;
  if (plane.cellPixelSize(cell_h, cell_w) && cell_h > 0 && cell_w > 0) {
    if (cols > INT_MAX / cell_w) return;
    const int width = cols * cell_w;
    auto pixel = [width](float at) { return static_cast<int>(std::lround(std::clamp(at, 0.0f, 1.0f) * static_cast<float>(width))); };
    drawPixelSpan(plane, row, col, width, cell_h, pixel(from), pixel(to), fill, track);
    return;
  }
  auto steps = [cols](float at) { return static_cast<int>(std::lround(std::clamp(at, 0.0f, 1.0f) * static_cast<float>(cols * 8))); };
  const int first = steps(from), last = steps(to);
  for (int i = 0; i < cols; i++) {
    const int begin = std::clamp(first - i * 8, 0, 8), end = std::clamp(last - i * 8, 0, 8);
    // A cell has two colours: one that both begins and ends in it is drawn from its left edge.
    if (end <= begin || (begin == 0 && end == 8)) {
      // One colour is a background, so no seams show between glyphs.
      plane.setBgColor(end <= begin ? track : fill);
      plane.putstr(row, col + i, " ");
    } else if (begin > 0 && end == 8) {
      plane.setFgColor(track);
      plane.setBgColor(fill);
      plane.putstr(row, col + i, kEighths[begin]);
    } else {
      plane.setFgColor(fill);
      plane.setBgColor(track);
      plane.putstr(row, col + i, kEighths[end]);
    }
  }
}

}  // namespace cellui::control_drawing

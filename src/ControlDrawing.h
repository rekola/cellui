#ifndef CELLUI_CONTROLDRAWING_H
#define CELLUI_CONTROLDRAWING_H

#include <cellui/Color.h>
#include <cellui/Plane.h>

#include <canvas/Context.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace cellui::control_drawing {

// The name of a picture by all it shows, for Plane::drawSharedImageAt().
class PictureHash {
 public:
  PictureHash & add(uint64_t v) {
    hash_ = (hash_ ^ v) * 1099511628211ull;
    return *this;
  }
  PictureHash & add(const Color & color) {
    for (auto v : color.toSrgb8()) add(static_cast<uint64_t>(v));
    return *this;
  }
  uint64_t value() const { return hash_; }

 private:
  uint64_t hash_ = 14695981039346656037ull;
};

canvas::Color toCanvas(const Color & c, float alpha = 1.0f);

// A picture of width x height pixels on `background`, drawn by `paint`; empty where canvas has no pixels.
std::vector<uint32_t> paintPicture(int width, int height, const Color & background, const std::function<void(canvas::Context &)> & paint);

void line(canvas::Context & ctx, const Color & color, float width, float x0, float y0, float x1, float y1, float alpha = 1.0f);
// An arc round (x, y) between two angles, clockwise from the right, in radians.
void arc(canvas::Context & ctx, const Color & color, float width, float x, float y, float radius, double from, double to, float alpha = 1.0f);
void disc(canvas::Context & ctx, const Color & color, float x, float y, float radius, float alpha = 1.0f);

// A bar from `from` to `to` (0..1) over `cols` cells of a row: a picture where the display has them, else eighths of a cell.
void drawSpan(Plane & plane, int row, int col, int cols, float from, float to, const Color & fill, const Color & track);

inline constexpr double kPi = 3.14159265358979323846;

}  // namespace cellui::control_drawing

#endif

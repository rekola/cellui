#pragma once

#include <cellui/Color.h>

#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace cellui {

// Geometry and text in local logical pixels, in drawing order. Colours are
// linear Rec.2020; alpha is straight. No renderer or canvas objects here.
namespace shape {
struct Ink {
  Color color;
  float alpha = 1.0f;
  bool operator==(const Ink &) const = default;
};
struct Stop {
  float offset;
  Ink ink;
  bool operator==(const Stop &) const = default;
};
struct LinearGradient {
  double x0, y0, x1, y1;
  std::vector<Stop> stops;
  bool operator==(const LinearGradient &) const = default;
};
using Paint = std::variant<Ink, LinearGradient>;
struct Rect {
  double x, y, width, height;
  Paint paint;
  bool operator==(const Rect &) const = default;
};
struct Text {
  double x, y, size;  // left aligned, middle baseline
  std::string text;
  Ink ink;
  std::string family = "sans-serif";
  bool operator==(const Text &) const = default;
};
using Primitive = std::variant<Rect, Text>;
}  // namespace shape

// An immutable, owned description, sized for the physical target. Scale is
// physical pixels per logical pixel; changing it requires a new list.
class ShapeList {
 public:
  static std::shared_ptr<const ShapeList> make(unsigned width, unsigned height, double scale, std::vector<shape::Primitive> shapes) {
    if (!width || !height || width > std::numeric_limits<int>::max() || height > std::numeric_limits<int>::max() ||
        !std::isfinite(scale) || scale <= 0 || size_t(width) > std::vector<float>().max_size() / 4 / height)
      return {};
    return std::shared_ptr<const ShapeList>(new const ShapeList(static_cast<int>(width), static_cast<int>(height), scale, std::move(shapes)));
  }
  int width() const { return width_; }
  int height() const { return height_; }
  double scale() const { return scale_; }
  const std::vector<shape::Primitive> & shapes() const { return shapes_; }
  bool operator==(const ShapeList &) const = default;

 private:
  ShapeList(const ShapeList &) = delete;
  ShapeList & operator=(const ShapeList &) = delete;
  ShapeList(int width, int height, double scale, std::vector<shape::Primitive> shapes)
      : width_(width), height_(height), scale_(scale), shapes_(std::move(shapes)) {}
  int width_, height_;
  double scale_;
  std::vector<shape::Primitive> shapes_;
};

}  // namespace cellui

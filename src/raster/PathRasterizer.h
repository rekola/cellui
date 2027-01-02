#pragma once

// Antialiased coverage of filled and stroked paths, in the target's pixels (plans/canvas-replacement.md, "Geometry and
// pictures"). No state outside its arguments, so any thread may call it.
//
// Pixel (i, j) covers [i, i + 1) x [j, j + 1), and nothing is snapped: a line one pixel wide is sharp when centred on
// k + 0.5, and half of two rows when centred on k.

#include <functional>
#include <vector>

namespace cellui::raster {

// How far a flattened arc may lie from the true one, in pixels.
inline constexpr double kFlatness = 1.0 / 32.0;

struct Point {
  double x = 0, y = 0;
};

struct Contour {
  std::vector<Point> points;
  bool closed = false;  // matters to a stroke: a fill closes every contour
};

// Lines and arcs, with the arcs flattened as they are added. What is not finite is left out.
class Path {
 public:
  void moveTo(double x, double y);
  void lineTo(double x, double y);
  // Angles in radians from the positive x axis towards the positive y axis, clockwise on a screen. The arc runs from
  // `from` to `to` that way, or the other way when `anticlockwise`; a whole turn or more in that direction is a circle.
  // A line joins the current point to its start.
  void arc(double x, double y, double radius, double from, double to, bool anticlockwise = false);
  void close();

  const std::vector<Contour> & contours() const { return contours_; }

 private:
  std::vector<Contour> contours_;
  bool open_ = false;  // the last contour takes more points
};

// The stroke of `path` as closed contours, all turning the same way, whose union is its shape: butt ends, and corners
// mitred up to `miter_limit` times the half width, bevelled beyond.
std::vector<Contour> strokeOutline(const Path & path, double width, double miter_limit = 10.0);

// Coverage of pixels [left, left + width) x [top, top + height), 0 to 1, row by row.
struct Mask {
  int left = 0, top = 0, width = 0, height = 0;
  std::vector<float> coverage;
  float at(int x, int y) const;  // in the target's pixels; 0 outside
};

// A stretch of a row's coverage: pixels [left, left + count) of row y, 0 to 1 each, valid during the call.
using Row = std::function<void(int y, int left, int count, const float * coverage)>;

// The union of what the contours wind around a non-zero number of times, within a target of width x height, a row at a
// time from the top. A row's stretch runs from the first pixel the contours' edges touch in it to the last, and rows
// without any are left out: a long slanted line costs by its length, not by the box round it.
void rasterize(const std::vector<Contour> & contours, int width, int height, const Row & row);

// The same, collected. The mask is no larger than the contours' bounds.
Mask rasterize(const std::vector<Contour> & contours, int width, int height);

}  // namespace cellui::raster

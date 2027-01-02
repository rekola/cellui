// Fill and stroke against shapes whose coverage is known by arithmetic, and against counting points.
#include "TestFramework.h"

#include "raster/PathRasterizer.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <random>

using namespace cellui::raster;

namespace {

constexpr double kPi = std::numbers::pi;

Path polygon(const std::vector<Point> & points) {
  Path p;
  p.moveTo(points[0].x, points[0].y);
  for (size_t i = 1; i < points.size(); i++) p.lineTo(points[i].x, points[i].y);
  p.close();
  return p;
}

Path rectangle(double x, double y, double w, double h) { return polygon({{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}}); }

Mask filled(const Path & p, int w = 64, int h = 64) { return rasterize(p.contours(), w, h); }
Mask stroked(const Path & p, double width, int w = 64, int h = 64) { return rasterize(strokeOutline(p, width), w, h); }

double area(const Mask & m) {
  double sum = 0;
  for (const float v : m.coverage) sum += v;
  return sum;
}

// How often the contours wind around a point.
int windingAt(const std::vector<Contour> & contours, double x, double y) {
  int winding = 0;
  for (const Contour & c : contours)
    for (size_t i = 0; i < c.points.size(); i++) {
      const Point a = c.points[i], b = c.points[(i + 1) % c.points.size()];
      if ((a.y <= y) == (b.y <= y)) continue;
      if (a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y) < x) winding += b.y > a.y ? 1 : -1;
    }
  return winding;
}

// The farthest any pixel of the mask is from a count of n x n points in it.
double worstAgainstPoints(const std::vector<Contour> & contours, int size, int n = 64) {
  const Mask m = rasterize(contours, size, size);
  double worst = 0;
  for (int y = 0; y < size; y++)
    for (int x = 0; x < size; x++) {
      int in = 0;
      for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) in += windingAt(contours, x + (i + 0.5) / n, y + (j + 0.5) / n) != 0;
      worst = std::max(worst, std::fabs(in / static_cast<double>(n * n) - static_cast<double>(m.at(x, y))));
    }
  return worst;
}

}  // namespace

TEST(raster_rectangle_at_a_fraction_of_a_pixel_is_exact) {
  const Mask m = filled(rectangle(2.25, 3.125, 3.5, 2.25));
  CHECK(m.left == 2 && m.top == 3 && m.width == 4 && m.height == 3);
  CHECK_NEAR(m.at(2, 3), 0.75 * 0.875, 1e-6);
  CHECK_NEAR(m.at(3, 4), 1.0, 1e-6);
  CHECK_NEAR(m.at(5, 5), 0.75 * 0.375, 1e-6);
  CHECK(m.at(6, 4) == 0 && m.at(1, 4) == 0);
  CHECK_NEAR(area(m), 3.5 * 2.25, 1e-5);
}

TEST(raster_abutting_shapes_leave_no_seam) {
  Path p = rectangle(1, 1, 4.5, 4);
  const Path right = rectangle(5.5, 1, 4.5, 4);
  std::vector<Contour> both = p.contours();
  both.push_back(right.contours()[0]);
  const Mask m = rasterize(both, 64, 64);
  CHECK_NEAR(m.at(5, 2), 1.0, 1e-6);
}

TEST(raster_overlap_is_not_counted_twice_and_the_other_way_round_is_a_hole) {
  std::vector<Contour> twice = rectangle(1.5, 1.5, 6, 6).contours();
  twice.push_back(twice[0]);
  const Mask m = rasterize(twice, 64, 64);
  CHECK_NEAR(m.at(1, 3), 0.5, 1e-6);
  CHECK_NEAR(area(m), 36.0, 1e-5);

  std::vector<Contour> ring = rectangle(0, 0, 10, 10).contours();
  ring.push_back(polygon({{2, 2}, {2, 8}, {8, 8}, {8, 2}}).contours()[0]);
  CHECK_NEAR(area(rasterize(ring, 64, 64)), 64.0, 1e-5);
}

TEST(raster_circles_have_their_area_small_ones_too) {
  for (const double r : {0.4, 1.0, 2.5, 7.0, 30.0})
    for (const double off : {0.0, 0.37}) {
      Path p;
      p.arc(32 + off, 32 + off, r, 0, 2 * kPi);
      // A flattened circle bounds the circle's area, not less by what its chords cut off.
      CHECK_NEAR(area(filled(p)), kPi * r * r, 0.002 * kPi * r * r + 0.01);
    }
}

TEST(raster_arc_runs_the_way_it_is_told) {
  Path down, up;
  down.moveTo(32, 32);
  down.arc(32, 32, 10, 0, kPi / 2);  // clockwise on a screen: the quarter below the x axis
  up.moveTo(32, 32);
  up.arc(32, 32, 10, 0, kPi / 2, true);  // the other three quarters
  CHECK(filled(down).at(36, 36) == 1 && filled(down).at(36, 27) == 0);
  CHECK(filled(up).at(36, 36) == 0 && filled(up).at(36, 27) == 1);
  CHECK_NEAR(area(filled(up)), 3 * area(filled(down)), 0.5);
}

TEST(raster_agrees_with_counting_points) {
  std::mt19937 random(7);
  std::uniform_real_distribution<double> at(-3.0, 19.0);
  for (int shape = 0; shape < 40; shape++) {
    std::vector<Point> points;
    for (int i = 0; i < 3 + shape % 5; i++) points.push_back({at(random), at(random)});  // crossing itself and clipped
    // Edges that cross inside a band are the one place the sampling is not exact.
    CHECK(worstAgainstPoints(polygon(points).contours(), 16) < 0.04);
  }
  std::vector<Point> points;
  for (int i = 0; i < 6; i++) points.push_back({at(random), at(random)});
  CHECK(worstAgainstPoints(strokeOutline(polygon(points), 1.7), 16) < 0.04);
}

TEST(raster_stroked_circle_meets_itself_without_a_notch) {
  Path p;
  p.arc(16, 16, 8, 0, 2 * kPi);
  const Mask m = stroked(p, 4);
  for (int x = 22; x < 25; x++) {
    CHECK_NEAR(m.at(x, 15), m.at(x, 16), 1e-3);
    CHECK(m.at(x, 16) > 0.995f);  // within the flattening
  }
  CHECK_NEAR(area(m), 2 * kPi * 8 * 4, 1.0);
}

// A smooth curve's stroke is one outline, covered by another method than crossing shapes are: it has to agree with the
// points that lie within half the width of the line.
TEST(raster_stroke_of_a_curve_agrees_with_distances) {
  for (const double width : {0.8, 2.0, 5.0}) {
    std::vector<Point> line;
    for (int i = 0; i <= 60; i++) line.push_back({4.3 + i * 0.9, 20.2 + 9.0 * std::sin(i * 0.12)});
    Path p;
    p.moveTo(line[0].x, line[0].y);
    for (const Point & q : line) p.lineTo(q.x, q.y);
    CHECK(strokeOutline(p, width).size() == 1);
    const Mask m = stroked(p, width);
    auto near = [&](double x, double y) {
      for (size_t i = 1; i < line.size(); i++) {
        const double dx = line[i].x - line[i - 1].x, dy = line[i].y - line[i - 1].y;
        const double t = std::clamp(((x - line[i - 1].x) * dx + (y - line[i - 1].y) * dy) / (dx * dx + dy * dy), 0.0, 1.0);
        if (std::hypot(x - line[i - 1].x - t * dx, y - line[i - 1].y - t * dy) <= width / 2) return true;
      }
      return false;
    };
    double worst = 0;
    for (int y = 6; y < 36; y++)
      for (int x = 10; x < 52; x++) {  // away from the ends, where a butt cap and a distance differ
        int inside = 0;
        for (int j = 0; j < 16; j++)
          for (int i = 0; i < 16; i++) inside += near(x + (i + 0.5) / 16, y + (j + 0.5) / 16);
        worst = std::max(worst, std::fabs(m.at(x, y) - inside / 256.0));
      }
    CHECK(worst < 0.04);
  }
}

TEST(raster_stroke_of_a_line_is_its_rectangle) {
  Path p;
  p.moveTo(3, 4);
  p.lineTo(33, 44);  // 50 long
  CHECK_NEAR(area(stroked(p, 3)), 150.0, 0.05);
  CHECK_NEAR(area(stroked(p, 0.1)), 5.0, 0.05);  // a hairline is faint, not lost
  Path flat;
  flat.moveTo(2, 10);
  flat.lineTo(12, 10);
  const Mask m = stroked(flat, 1);  // on a pixel boundary: half of each row
  CHECK_NEAR(m.at(5, 9), 0.5, 1e-6);
  CHECK_NEAR(m.at(5, 10), 0.5, 1e-6);
  CHECK(m.at(1, 10) == 0 && m.at(12, 10) == 0);  // butt ends
}

TEST(raster_stroke_joins) {
  // A square's outline: sides of 20, width 2, with square corners.
  CHECK_NEAR(area(stroked(rectangle(10, 10, 20, 20), 2)), 22.0 * 22 - 18.0 * 18, 1e-4);
  // A right angle in an open line: the two strips and the corner they leave, once each.
  Path corner;
  corner.moveTo(10, 10);
  corner.lineTo(30, 10);
  corner.lineTo(30, 30);
  CHECK_NEAR(area(stroked(corner, 4)), 20 * 4 + 20 * 4, 1e-4);
  // A needle of a corner is cut off where a mitre would run far out.
  Path needle;
  needle.moveTo(10, 30);
  needle.lineTo(40, 32);
  needle.lineTo(10, 34);
  const Mask m = stroked(needle, 2);
  CHECK(m.left + m.width <= 42);
  // Back over itself.
  Path back;
  back.moveTo(5, 5);
  back.lineTo(25, 5);
  back.lineTo(15, 5);
  CHECK_NEAR(area(stroked(back, 2)), 40.0, 1e-4);
}

TEST(raster_is_the_same_wherever_the_target_cuts) {
  Path p;
  p.arc(20, 20, 13.3, 0.3, 5.0);
  const Mask whole = stroked(p, 2.5, 64, 64), cut = stroked(p, 2.5, 20, 24);
  for (int y = 0; y < 24; y++)
    for (int x = 0; x < 20; x++) CHECK_NEAR(cut.at(x, y), whole.at(x, y), 1e-6);
}

TEST(raster_takes_what_is_not_a_shape) {
  const double inf = std::numeric_limits<double>::infinity();
  Path p;
  CHECK(filled(p).coverage.empty());
  p.moveTo(inf, 1);
  p.lineTo(1, std::numeric_limits<double>::quiet_NaN());
  p.arc(1, 1, inf, 0, 1);
  p.close();
  CHECK(filled(p).coverage.empty() && strokeOutline(p, 2).empty());
  CHECK(filled(rectangle(100, 100, 5, 5)).coverage.empty());
  CHECK_NEAR(area(filled(rectangle(-1e12, -1e12, 2e12, 2e12), 8, 8)), 64.0, 1e-4);
  CHECK(strokeOutline(rectangle(1, 1, 5, 5), 0).empty());
}

TEST(raster_a_slanted_lines_rows_are_as_short_as_the_line_is_wide) {
  // Both ways of covering: one line, and two that cross.
  Path line, cross;
  line.moveTo(3, 5);
  line.lineTo(190, 143);
  cross.moveTo(3, 5);
  cross.lineTo(190, 143);
  cross.moveTo(190, 5);
  cross.lineTo(3, 143);
  for (const Path * path : {&line, &cross}) {
    const auto outline = strokeOutline(*path, 2.0);
    int rows = 0, widest = 0;
    rasterize(outline, 200, 150, [&](int, int left, int count, const float *) {
      rows++;
      CHECK(left >= 0 && left + count <= 200);
      if (path == &line) widest = std::max(widest, count);
    });
    CHECK(rows >= 138);
    CHECK(widest <= 8);
  }
}

// Past the target's right edge a shape is cut off: its rows are covered to that edge.
TEST(raster_a_shape_over_the_right_edge_is_covered_up_to_it) {
  Path box;
  box.moveTo(5, 2);
  box.lineTo(30, 2);
  box.lineTo(30, 6);
  box.lineTo(5, 6);
  box.close();
  const Mask m = rasterize(box.contours(), 10, 10);
  CHECK(m.at(4, 3) == 0);
  CHECK(m.at(5, 3) == 1);
  CHECK(m.at(9, 3) == 1);
}

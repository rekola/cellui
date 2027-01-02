#include "PathRasterizer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>

namespace cellui::raster {

namespace {

constexpr double kTurn = 2.0 * std::numbers::pi;

// A pixel row is sampled in even bands, cut also where a horizontal edge lies: that edge is then exact, and a slope
// very nearly so. A row whose edges are all steep needs fewer.
constexpr int kBands = 16, kSteepBands = 8;
bool finite(double a, double b) { return std::isfinite(a) && std::isfinite(b); }

}  // namespace

void Path::moveTo(double x, double y) {
  if (!finite(x, y)) return;
  contours_.push_back({{{x, y}}, false});
  open_ = true;
}

void Path::lineTo(double x, double y) {
  if (!finite(x, y)) return;
  if (!open_) {
    // After close(), a line starts where the closed contour did.
    if (contours_.empty()) return moveTo(x, y);
    const Point start = contours_.back().points.front();
    contours_.push_back({{start}, false});
    open_ = true;
  }
  contours_.back().points.push_back({x, y});
}

void Path::arc(double x, double y, double radius, double from, double to, bool anticlockwise) {
  if (!finite(x, y) || !finite(from, to) || !std::isfinite(radius) || !(radius > 0)) return;
  double sweep = anticlockwise ? from - to : to - from;
  if (sweep >= kTurn) {
    sweep = kTurn;
  } else {
    sweep = std::fmod(sweep, kTurn);
    if (sweep < 0) sweep += kTurn;
  }
  // A chord of angle a is radius * (1 - cos(a / 2)) from its arc.
  const double widest = 2.0 * std::acos(std::max(0.0, 1.0 - kFlatness / radius));
  const int steps = static_cast<int>(std::clamp(std::ceil(sweep / widest), 1.0, 4096.0));
  const double step = (anticlockwise ? -sweep : sweep) / steps;
  // Points on the circle would put every chord inside it. This far out, a chord bounds the same area as its arc.
  const double out = radius * (1.0 + (1.0 - std::cos(step / 2.0)) * 2.0 / 3.0);
  auto point = [&](double a) {
    const double px = x + out * std::cos(a), py = y + out * std::sin(a);
    if (open_) lineTo(px, py);
    else moveTo(px, py);
  };
  // A very short chord at either end runs along the tangent there, so a stroke's end is square to the curve.
  const double end = std::copysign(std::min(1e-3 / radius, std::fabs(step) / 4.0), step);
  point(from);
  if (steps > 0 && sweep > 0) point(from + end);
  for (int i = 1; i < steps; i++) point(from + step * i);
  if (sweep > 0) point(from + step * steps - end);
  point(from + step * steps);
}

void Path::close() {
  if (!open_) return;
  contours_.back().closed = true;
  open_ = false;
}

namespace {

// Adds a polygon, turned so that its area is positive: overlapping ones then wind the same way.
void add(std::vector<Contour> & out, std::vector<Point> points) {
  double area = 0;
  for (size_t i = 0; i < points.size(); i++) {
    const Point & a = points[i];
    const Point & b = points[(i + 1) % points.size()];
    area += a.x * b.y - b.x * a.y;
  }
  if (area == 0) return;
  if (area < 0) std::reverse(points.begin(), points.end());
  out.push_back({std::move(points), true});
}

struct Segment {
  Point from, to;
  double dx, dy;  // of length 1
};

// The wedge a corner leaves open on its outer side.
void join(std::vector<Contour> & out, const Segment & a, const Segment & b, double half, double miter_limit) {
  const double turn = a.dx * b.dy - a.dy * b.dx;
  const double side = turn > 0 ? -half : half;
  const Point p = b.from;
  const Point first{p.x - a.dy * side, p.y + a.dx * side}, last{p.x - b.dy * side, p.y + b.dx * side};
  const double along = 1.0 + a.dx * b.dx + a.dy * b.dy;  // 2 cos^2 of half the turn
  if (along > 0 && std::sqrt(2.0 / along) <= miter_limit) {
    const Point tip{p.x + (-a.dy - b.dy) * side / along, p.y + (a.dx + b.dx) * side / along};
    add(out, {p, first, tip, last});
  } else {
    add(out, {p, first, last});
  }
}

// Where the lines of two offset sides meet, on the inner side of a corner. False if that is past an end of either
// segment: the sides then overlap in a way one outline cannot follow.
bool innerCorner(const Segment & a, const Segment & b, double offset, double limit_a, double limit_b, Point & out) {
  const double along = 1.0 + a.dx * b.dx + a.dy * b.dy;
  const double turn = a.dx * b.dy - a.dy * b.dx;
  if (!(along > 1e-6)) return false;
  const double trim = std::fabs(offset * turn / along);
  if (trim > limit_a || trim > limit_b) return false;
  out = {b.from.x + (-a.dy - b.dy) * offset / along, b.from.y + (a.dx + b.dx) * offset / along};
  return true;
}

// The side of a line that lies `offset` from it (to the left of its direction if positive), corners and all.
bool side(std::vector<Point> & out, const std::vector<Segment> & segments, bool closed, double offset, double miter_limit) {
  const size_t count = segments.size();
  auto shifted = [&](const Segment & s, const Point & p) { return Point{p.x - s.dy * offset, p.y + s.dx * offset}; };
  auto corner = [&](const Segment & a, const Segment & b) {
    const double turn = a.dx * b.dy - a.dy * b.dx;
    const double along = 1.0 + a.dx * b.dx + a.dy * b.dy;
    if (std::fabs(turn) < 1e-12 && along > 1.0) return out.push_back(shifted(b, b.from)), true;  // straight on
    if (turn * offset > 0) {  // the inner side
      Point p;
      // Each end of a segment may be trimmed by up to half of it, so that the trims never pass one another.
      const double half_a = std::hypot(a.to.x - a.from.x, a.to.y - a.from.y) / 2.0;
      const double half_b = std::hypot(b.to.x - b.from.x, b.to.y - b.from.y) / 2.0;
      if (innerCorner(a, b, offset, half_a, half_b, p)) {
        out.push_back(p);
      } else {
        // The very short chord at an arc's end (Path::arc) has no room for the corner, and needs none: the side runs
        // from the end's own point to the next corner.
        const bool at_end = !closed && ((&a == &segments.front() && half_a < 0.002) || (&b == &segments.back() && half_b < 0.002));
        return at_end;
      }
    } else if (along > 0 && std::sqrt(2.0 / along) <= miter_limit) {
      out.push_back({b.from.x + (-a.dy - b.dy) * offset / along, b.from.y + (a.dx + b.dx) * offset / along});
    } else {
      out.push_back(shifted(a, b.from));
      out.push_back(shifted(b, b.from));
    }
    return true;
  };
  if (!closed) out.push_back(shifted(segments.front(), segments.front().from));
  for (size_t i = 0; i + 1 < count; i++)
    if (!corner(segments[i], segments[i + 1])) return false;
  if (closed) return corner(segments.back(), segments.front());
  out.push_back(shifted(segments.back(), segments.back().to));
  return true;
}

// The stroke of one line as its two sides: a single outline for an open line, a ring for a closed one.
bool wholeOutline(std::vector<Contour> & out, const std::vector<Segment> & segments, bool closed, double half,
                  double miter_limit) {
  std::vector<Point> left, right;
  if (!side(left, segments, closed, half, miter_limit) || !side(right, segments, closed, -half, miter_limit)) return false;
  std::reverse(right.begin(), right.end());
  if (closed) {
    out.push_back({std::move(left), true});
    out.push_back({std::move(right), true});
  } else {
    left.insert(left.end(), right.begin(), right.end());
    out.push_back({std::move(left), true});
  }
  // Turned so that the outline goes the way the other polygons of a stroke do.
  double area = 0;
  for (size_t c = out.size() - (closed ? 2 : 1); c < out.size(); c++) {
    const auto & points = out[c].points;
    for (size_t i = 0; i < points.size(); i++) {
      const Point & a = points[i];
      const Point & b = points[(i + 1) % points.size()];
      area += a.x * b.y - b.x * a.y;
    }
  }
  if (area < 0)
    for (size_t c = out.size() - (closed ? 2 : 1); c < out.size(); c++) std::reverse(out[c].points.begin(), out[c].points.end());
  return true;
}

}  // namespace

std::vector<Contour> strokeOutline(const Path & path, double width, double miter_limit) {
  std::vector<Contour> out;
  if (!std::isfinite(width) || !(width > 0)) return out;
  const double half = width / 2.0;
  std::vector<Segment> segments;
  for (const Contour & c : path.contours()) {
    segments.clear();
    auto take = [&](const Point & from, const Point & to) {
      const double length = std::hypot(to.x - from.x, to.y - from.y);
      if (length > 1e-9) segments.push_back({from, to, (to.x - from.x) / length, (to.y - from.y) / length});
    };
    for (size_t i = 1; i < c.points.size(); i++) take(c.points[i - 1], c.points[i]);
    if (c.closed) take(c.points.back(), c.points.front());
    if (segments.empty()) continue;
    if (wholeOutline(out, segments, c.closed && segments.size() > 1, half, miter_limit)) continue;
    for (size_t i = 0; i < segments.size(); i++) {
      const Segment & s = segments[i];
      const double nx = -s.dy * half, ny = s.dx * half;
      add(out, {{s.from.x + nx, s.from.y + ny}, {s.to.x + nx, s.to.y + ny}, {s.to.x - nx, s.to.y - ny}, {s.from.x - nx, s.from.y - ny}});
      if (i + 1 < segments.size()) join(out, s, segments[i + 1], half, miter_limit);
    }
    if (c.closed && segments.size() > 1) join(out, segments.back(), segments.front(), half, miter_limit);
  }
  return out;
}

float Mask::at(int x, int y) const {
  if (x < left || y < top || x >= left + width || y >= top + height) return 0;
  return coverage[static_cast<size_t>(y - top) * static_cast<size_t>(width) + static_cast<size_t>(x - left)];
}

namespace {

// An edge that is not horizontal, from its upper end to its lower.
struct Edge {
  double top, bottom;
  double x;      // at the top
  double slope;  // of x over y
  int winding;
};

// An edge of the row being sampled, with where it crosses the latest sample line (or ends, short of it).
struct Crossing {
  double x;
  const Edge * edge;
};

double xAt(const Edge & e, double y) { return e.x + (std::clamp(y, e.top, e.bottom) - e.top) * e.slope; }

bool leftOf(const Crossing & a, const Crossing & b) { return a.x < b.x; }

// The order changes little from one sample line to the next, so it is repaired and not made again.
void repair(std::vector<Crossing> & list) {
  for (size_t i = 1; i < list.size(); i++) {
    const Crossing c = list[i];
    size_t j = i;
    for (; j > 0 && c.x < list[j - 1].x; j--) list[j] = list[j - 1];
    list[j] = c;
  }
}

// Coverage of [from, to) of a row, times `weight`: parts of a pixel into `part`, whole pixels as steps into `whole`.
void span(std::vector<double> & part, std::vector<double> & whole, double from, double to, double weight) {
  const double end = static_cast<double>(part.size());
  from = std::clamp(from, 0.0, end);
  to = std::clamp(to, 0.0, end);
  if (!(to > from)) return;
  const auto first = static_cast<size_t>(from), last = static_cast<size_t>(to);
  if (first == last) {
    part[first] += (to - from) * weight;
    return;
  }
  part[first] += (static_cast<double>(first + 1) - from) * weight;
  whole[first + 1] += weight;
  whole[last] -= weight;
  if (last < part.size()) part[last] += (to - static_cast<double>(last)) * weight;
}

// Whether no edge crosses another. Gives up, saying no, where finding out would cost more than it saves.
bool crossesItself(const std::vector<Edge> & edges) {  // sorted by their tops
  size_t budget = edges.size() * 24 + 64;
  for (size_t i = 0; i < edges.size(); i++) {
    const Edge & a = edges[i];
    const double a_end = a.x + (a.bottom - a.top) * a.slope;
    const double a_low = std::min(a.x, a_end), a_high = std::max(a.x, a_end);
    for (size_t j = i + 1; j < edges.size() && edges[j].top < a.bottom; j++) {
      if (budget-- == 0) return true;
      const Edge & b = edges[j];
      const double b_end = b.x + (b.bottom - b.top) * b.slope;
      if (std::min(b.x, b_end) >= a_high || std::max(b.x, b_end) <= a_low) continue;
      // How far a is right of b, at the top and the bottom of the heights they share.
      const double y0 = b.top, y1 = std::min(a.bottom, b.bottom);
      const double first = xAt(a, y0) - xAt(b, y0), last = xAt(a, y1) - xAt(b, y1);
      if ((first > 1e-7 && last < -1e-7) || (first < -1e-7 && last > 1e-7)) return true;
    }
  }
  return false;
}

// Whether two contours that turn the same way may cover the same ground. Edges that only coincide, or lie along a row,
// do not cross, and would be counted twice.
bool mayOverlap(const std::vector<Contour> & contours) {
  struct Bounds { double left, top, right, bottom; bool positive; };
  if (contours.size() > 16) return true;
  std::vector<Bounds> boxes;
  for (const Contour & c : contours) {
    if (c.points.size() < 3) continue;
    Bounds b{c.points[0].x, c.points[0].y, c.points[0].x, c.points[0].y, true};
    double area = 0;
    for (size_t i = 0; i < c.points.size(); i++) {
      const Point & p = c.points[i];
      const Point & q = c.points[(i + 1) % c.points.size()];
      area += p.x * q.y - q.x * p.y;
      b.left = std::min(b.left, p.x), b.right = std::max(b.right, p.x);
      b.top = std::min(b.top, p.y), b.bottom = std::max(b.bottom, p.y);
    }
    b.positive = area > 0;
    for (const Bounds & o : boxes)
      if (o.positive == b.positive && o.left < b.right && b.left < o.right && o.top < b.bottom && b.top < o.bottom) return true;
    boxes.push_back(b);
  }
  return false;
}

// The pixels the contours can reach within the target.
struct Box {
  int left, top, width, height;
};

// Exact coverage of edges that do not cross: each adds the area right of it, signed by its direction, as differences
// along the row, and a running sum gives each pixel its share.
void accumulate(const std::vector<Edge> & edges, const Box & box, const Row & sink) {  // edges sorted by their tops
  const auto width = static_cast<size_t>(box.width);
  const double limit = static_cast<double>(width);
  std::vector<double> d(width + 2);
  std::vector<float> out(width);
  std::vector<const Edge *> active;
  size_t next = 0;
  // The integral of clamp(v, 0, 1) up to u.
  auto filled = [](double u) { return u <= 0 ? 0.0 : u >= 1 ? u - 0.5 : u * u / 2.0; };
  for (int row = 0; row < box.height; row++) {
    const double top = box.top + row, bottom = top + 1.0;
    std::erase_if(active, [&](const Edge * e) { return e->bottom <= top; });
    for (; next < edges.size() && edges[next].top < bottom; next++)
      if (edges[next].bottom > top) active.push_back(&edges[next]);
    if (active.empty()) continue;
    size_t first = width + 1, last = 0;  // the differences that were touched
    for (const Edge * e : active) {
      const double y0 = std::max(e->top, top), y1 = std::min(e->bottom, bottom);
      const double x0 = xAt(*e, y0) - box.left, x1 = xAt(*e, y1) - box.left;
      const double lo = std::min(x0, x1), hi = std::max(x0, x1), weight = (y1 - y0) * e->winding;
      if (lo >= limit) continue;
      const auto from = static_cast<size_t>(std::max(lo, 0.0));
      const auto to = static_cast<size_t>(std::ceil(std::clamp(hi, 0.0, limit)));  // pixels from here on are whole
      double before = 0;
      if (hi - lo < 1e-9) {
        for (size_t x = from; x < to; x++) {
          const double share = std::clamp(static_cast<double>(x + 1) - lo, 0.0, 1.0);
          d[x] += weight * (share - before);
          before = share;
        }
      } else {
        const double per = 1.0 / (hi - lo);
        for (size_t x = from; x < to; x++) {
          const double share = per * (filled(static_cast<double>(x + 1) - lo) - filled(static_cast<double>(x + 1) - hi));
          d[x] += weight * (share - before);
          before = share;
        }
      }
      d[to] += weight * (1.0 - before);
      first = std::min(first, from), last = std::max(last, to);
    }
    if (first > last) continue;
    double running = 0;
    // Left of the first of them nothing is covered, and right of the last the coverage stays what it was.
    auto covered = [](double sum) {
      const double c = std::fabs(sum);
      return c < 1e-6 ? 0.0f : c > 1.0 - 1e-6 ? 1.0f : static_cast<float>(c);
    };
    for (size_t x = first; x < std::min(last + 1, width); x++) {
      running += d[x];
      out[x] = covered(running);
    }
    size_t end = std::min(last + 1, width);
    if (end < width && covered(running) > 0) {  // cut off by the target's right edge
      std::fill(out.begin() + static_cast<std::ptrdiff_t>(end), out.end(), covered(running));
      end = width;
    }
    if (first < end) sink(box.top + row, box.left + static_cast<int>(first), static_cast<int>(end - first), out.data() + first);
    std::fill(d.begin() + static_cast<std::ptrdiff_t>(first), d.begin() + static_cast<std::ptrdiff_t>(last) + 1, 0.0);
  }
}

// The edges of the contours that are not horizontal and have rows in the target, by their tops, and the heights of the
// horizontal ones. False where nothing can be covered.
bool prepare(const std::vector<Contour> & contours, int width, int height, std::vector<Edge> & edges, std::vector<double> & level, Box & box) {
  if (width <= 0 || height <= 0) return false;
  constexpr double kFar = std::numeric_limits<double>::infinity();
  double min_x = kFar, max_x = -kFar, min_y = kFar, max_y = -kFar;
  for (const Contour & c : contours) {
    for (size_t i = 0; i < c.points.size(); i++) {
      Point a = c.points[i], b = c.points[(i + 1) % c.points.size()];
      min_x = std::min(min_x, a.x), max_x = std::max(max_x, a.x);
      min_y = std::min(min_y, a.y), max_y = std::max(max_y, a.y);
      if (a.y == b.y) {
        level.push_back(a.y);
        continue;
      }
      const int winding = a.y < b.y ? 1 : -1;
      if (winding < 0) std::swap(a, b);
      if (b.y <= 0 || a.y >= height) continue;
      edges.push_back({a.y, b.y, a.x, (b.x - a.x) / (b.y - a.y), winding});
    }
  }
  if (edges.empty()) return false;
  auto bound = [](double v, int limit) { return static_cast<int>(std::clamp(v, 0.0, static_cast<double>(limit))); };
  box.left = bound(std::floor(min_x), width);
  box.top = bound(std::floor(min_y), height);
  box.width = bound(std::ceil(max_x), width) - box.left;
  box.height = bound(std::ceil(max_y), height) - box.top;
  if (box.width <= 0 || box.height <= 0) return false;
  std::sort(edges.begin(), edges.end(), [](const Edge & a, const Edge & b) { return a.top < b.top; });
  return true;
}

// Coverage of edges that may cross or overlap: each row in bands, and what is inside along each band's middle line.
void sample(const std::vector<Edge> & edges, std::vector<double> & level, const Box & box, const Row & sink) {
  std::sort(level.begin(), level.end());
  level.erase(std::unique(level.begin(), level.end()), level.end());
  auto flat = level.cbegin();
  std::vector<Crossing> active;  // from left to right
  size_t next = 0;
  std::vector<double> part(static_cast<size_t>(box.width)), whole(part.size() + 1), cuts;
  std::vector<float> out(part.size());
  for (int row = 0; row < box.height; row++) {
    const double y0 = box.top + row, y1 = y0 + 1.0;
    std::erase_if(active, [&](const Crossing & c) { return c.edge->bottom <= y0; });
    const auto kept = static_cast<std::ptrdiff_t>(active.size());
    for (; next < edges.size() && edges[next].top < y1; next++)
      if (edges[next].bottom > y0) active.push_back({xAt(edges[next], y0), &edges[next]});
    if (active.empty()) continue;
    std::sort(active.begin() + kept, active.end(), leftOf);
    std::inplace_merge(active.begin(), active.begin() + kept, active.end(), leftOf);

    cuts.clear();
    int bands = kSteepBands;
    for (const Crossing & c : active) {
      if (std::fabs(c.edge->slope) > 0.25) bands = kBands;
    }
    while (flat != level.cend() && *flat <= y0) ++flat;
    // Many of them in one row (a long flat polyline) are closer together than the bands can tell.
    for (auto at = flat; at != level.cend() && *at < y1 && cuts.size() < 64; ++at) cuts.push_back(*at);
    for (int i = 0; i <= bands; i++) cuts.push_back(y0 + static_cast<double>(i) / bands);
    std::sort(cuts.begin(), cuts.end());

    double low = box.width, high = 0;  // how far the row's spans reach
    for (size_t band = 0; band + 1 < cuts.size(); band++) {
      const double tall = cuts[band + 1] - cuts[band];
      if (!(tall > 0)) continue;
      const double y = cuts[band] + tall / 2.0;
      for (Crossing & c : active) c.x = xAt(*c.edge, y);
      repair(active);
      int winding = 0;
      double start = 0;
      for (const Crossing & c : active) {
        if (c.edge->top > y || c.edge->bottom <= y) continue;
        const bool was_inside = winding != 0;
        winding += c.edge->winding;
        if (!was_inside && winding != 0) start = c.x;
        else if (was_inside && winding == 0) {
          span(part, whole, start - box.left, c.x - box.left, tall);
          low = std::min(low, start - box.left), high = std::max(high, c.x - box.left);
        }
      }
    }

    const auto first = static_cast<size_t>(std::clamp(low, 0.0, static_cast<double>(box.width)));
    const auto end = static_cast<size_t>(std::clamp(std::ceil(high), 0.0, static_cast<double>(box.width)));
    if (first >= end) continue;
    double running = 0;
    for (size_t x = first; x < end; x++) {
      running += whole[x];
      out[x] = static_cast<float>(std::clamp(running + part[x], 0.0, 1.0));
    }
    sink(box.top + row, box.left + static_cast<int>(first), static_cast<int>(end - first), out.data() + first);
    // A span that ends on a pixel's left side leaves its step there.
    std::fill(part.begin() + static_cast<std::ptrdiff_t>(first), part.begin() + static_cast<std::ptrdiff_t>(end), 0.0);
    std::fill(whole.begin() + static_cast<std::ptrdiff_t>(first), whole.begin() + static_cast<std::ptrdiff_t>(end) + 1, 0.0);
  }
}

}  // namespace

void rasterize(const std::vector<Contour> & contours, int width, int height, const Row & row) {
  std::vector<Edge> edges;
  std::vector<double> level;
  Box box{};
  if (!prepare(contours, width, height, edges, level, box)) return;
  if (!mayOverlap(contours) && !crossesItself(edges)) accumulate(edges, box, row);
  else sample(edges, level, box, row);
}

Mask rasterize(const std::vector<Contour> & contours, int width, int height) {
  Mask mask;
  std::vector<Edge> edges;
  std::vector<double> level;
  Box box{};
  if (!prepare(contours, width, height, edges, level, box)) return mask;
  mask = {box.left, box.top, box.width, box.height, std::vector<float>(static_cast<size_t>(box.width) * static_cast<size_t>(box.height), 0.0f)};
  rasterize(contours, width, height, [&](int y, int left, int count, const float * coverage) {
    std::copy_n(coverage, count, mask.coverage.begin() + static_cast<std::ptrdiff_t>(y - mask.top) * mask.width + (left - mask.left));
  });
  return mask;
}

}  // namespace cellui::raster

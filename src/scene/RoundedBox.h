#pragma once

#include <algorithm>
#include <cmath>

namespace cellui {

// How far the point (x, y) is outside a box with rounded corners, negative inside it.
inline double roundedBoxDistance(double x, double y, double left, double top, double right, double bottom, double radius) {
  const double cx = (left + right) / 2, cy = (top + bottom) / 2;
  const double qx = std::abs(x - cx) - (right - left) / 2 + radius, qy = std::abs(y - cy) - (bottom - top) / 2 + radius;
  return std::hypot(std::max(qx, 0.0), std::max(qy, 0.0)) + std::min(std::max(qx, qy), 0.0) - radius;
}

}  // namespace cellui

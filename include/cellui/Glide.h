#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace cellui {

// A movement to an end, as a value: where it is follows from the time alone, so the thread that draws and the one that
// makes the frames agree on it without telling each other. It closes the distance exponentially, so it starts fast and
// settles, and one begun anew from where it is goes on as if it had not been.
struct Glide {
  using TimePoint = std::chrono::steady_clock::time_point;
  static constexpr double kSettleSeconds = 0.06;
  static constexpr double kSnap = 0.02;  // this near it is there

  double from = 0, to = 0;
  TimePoint start{};

  static Glide rest(double at) { return {at, at, {}}; }
  double at(TimePoint now) const {
    if (from == to) return to;
    const double seconds = std::max(0.0, std::chrono::duration<double>(now - start).count());
    const double left = (from - to) * std::exp(-seconds / kSettleSeconds);
    return std::abs(left) < kSnap ? to : to + left;
  }
  // To another end, from where it is now.
  void redirect(double end, TimePoint now) {
    if (end != to) *this = {at(now), end, now};
  }
  bool operator==(const Glide &) const = default;
};

// Where a plane's content is scrolled to, in the cells of the whole content: the plane's first row and column of cells are `origin` of
// each, and the view starts no earlier than `first` and no later than `last`: past them the plane has no cells to show.
struct ScrollGlide {
  struct Axis {
    Glide glide;
    int origin = 0;
    double first = 0, last = 0;

    double at(Glide::TimePoint now) const { return inside(glide.at(now)); }
    bool moving(Glide::TimePoint now) const { return at(now) != inside(glide.to); }
    bool operator==(const Axis &) const = default;

   private:
    double inside(double cell) const { return std::clamp(cell, first, std::max(first, last)); }
  };
  Axis rows, cols;
  // Another one says that the same numbers now mean other cells.
  uint64_t revision = 0;

  bool moving(Glide::TimePoint now) const { return rows.moving(now) || cols.moving(now); }
  bool operator==(const ScrollGlide &) const = default;
};

// Where a frame showed a plane's content: the row at the top of the plane and the column at its left.
struct ShownScroll {
  uint64_t plane = 0;  // its node's id
  double row = 0, col = 0;
  uint64_t revision = 0;
  bool operator==(const ShownScroll &) const = default;
};

}  // namespace cellui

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

// Where a plane's content is scrolled to, in the rows of the whole content: the plane's first row of cells is row
// `first` of it, and the view goes no further than `last`, beyond which the plane has no cells to show.
struct ScrollGlide {
  Glide rows;
  double first = 0, last = 0;
  // Another one says that the same numbers now mean other rows.
  uint64_t revision = 0;

  double at(Glide::TimePoint now) const { return inside(rows.at(now)); }
  bool moving(Glide::TimePoint now) const { return at(now) != inside(rows.to); }
  bool operator==(const ScrollGlide &) const = default;

 private:
  double inside(double row) const { return std::clamp(row, first, std::max(first, last)); }
};

// Where a frame showed a plane's content: the row at the top of the plane.
struct ShownScroll {
  uint64_t plane = 0;  // its node's id
  double row = 0;
  uint64_t revision = 0;
  bool operator==(const ShownScroll &) const = default;
};

}  // namespace cellui

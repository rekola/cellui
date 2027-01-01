#pragma once

#include <cellui/FrameGate.h>

#include "FrameFeedback.h"

#include <algorithm>
#include <chrono>
#include <optional>

namespace cellui {

// When an application draws, where frames are made apart from it: on its own clock, so that it goes on if the display does
// not. A step for input comes at once, unless one was made a quarter of a refresh ago; an animation's comes at the cadence,
// halfway between the frames last reported. Steps never take more than half of the time.
class StepPacer {
 public:
  using Clock = std::chrono::steady_clock;
  using TimePoint = Clock::time_point;
  using Duration = Clock::duration;
  static constexpr Duration kDefaultRefresh = CadenceBudget::kDefaultFallback;
  // A report may be the last for a while, so a slow one holds steps back by no more than this.
  static constexpr Duration kLongestPace = std::chrono::milliseconds(250);

  void request() { demand_.request(); }
  void requestAutonomous() { demand_.requestAutonomous(); }
  bool wanted() const { return demand_.dirty(); }
  bool urgent() const { return demand_.urgent(); }
  // How often an animation moves (no value: once a refresh).
  void setInterval(std::optional<Duration> interval) { interval_ = interval; }
  void reported(const FrameReport & report) {
    if (report.generation == 0) return;
    refresh_ = report.refresh > Duration{} ? report.refresh : kDefaultRefresh;
    phase_ = report.time - refresh_ / 2;
    pace_ = std::min(report.pace, kLongestPace);
  }

  std::optional<TimePoint> due() const {
    if (!wanted()) return std::nullopt;
    if (!begun_) return TimePoint{};
    const TimePoint rested = ended_ + cost_;
    return std::max(rested, urgent() ? *begun_ + refresh_ / 4 : nextSlot());
  }

  // Takes the requests. The time the step draws for: an animation's is the one it was due at, so that a step a little late
  // does not move by more than its share.
  TimePoint begin(TimePoint now) {
    TimePoint time = now;
    if (!urgent() && begun_) {
      const TimePoint slot = nextSlot();
      if (slot <= now) time = slot + interval() * ((now - slot) / interval());
      slot_ = time;
    }
    demand_.clear();
    begun_ = started_ = now;
    drawn_ = drawn_ ? std::max(*drawn_, time) : time;
    return *drawn_;
  }
  void ended(TimePoint now) {
    ended_ = now;
    cost_ = now - started_;
  }

 private:
  Duration interval() const { return std::max({interval_.value_or(refresh_), pace_, Duration(1)}); }
  // The first time on the grid of the last report that is a step after the last. Half an interval of slack, as each report
  // moves the grid a little.
  TimePoint nextSlot() const {
    const Duration every = interval();
    const TimePoint after = slot_ ? *slot_ + every / 2 : *begun_;
    if (!phase_) return (slot_ ? *slot_ : *begun_) + every;
    const Duration ahead = after - *phase_;
    auto n = ahead / every;
    if (ahead >= Duration{}) n++;
    return *phase_ + every * n;
  }

  FrameDemand demand_;
  Duration refresh_ = kDefaultRefresh;
  Duration pace_{};
  std::optional<Duration> interval_;
  std::optional<TimePoint> phase_, begun_, slot_, drawn_;
  TimePoint started_, ended_;
  Duration cost_{};
};

}  // namespace cellui

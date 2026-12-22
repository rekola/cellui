#pragma once

#include <chrono>
#include <memory>

namespace cellui {

// The time the UI thread works by: animations and their ticks, tooltip delays, the escape deadline, the prompt's quiet
// time, the clock an event's context carries. One per display (`UiContext::clock()`). Backend pacing, audio time and
// wall-clock timestamps are not UI time and do not read it.
class UiClock {
 public:
  using Clock = std::chrono::steady_clock;
  virtual ~UiClock() = default;
  virtual Clock::time_point now() const { return Clock::now(); }
};

// A clock that moves only when told to, for tests that advance time by steps. A waiting loop (`Application::run()`)
// sleeps by real time for what this clock says is due, so a program on a manual clock is stepped (`step()`, `settle()`).
class ManualClock final : public UiClock {
 public:
  Clock::time_point now() const override { return now_; }
  void advance(Clock::duration by) { now_ += by; }
  void set(Clock::time_point to) { now_ = to; }

 private:
  Clock::time_point now_ = Clock::time_point{} + std::chrono::hours(1);
};

}  // namespace cellui

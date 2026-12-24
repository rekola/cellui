#pragma once

#include <cellui/CadenceBudget.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>

namespace cellui {

// Requests from input/essential state outrank autonomous work. A frame consumes
// both: a new request made by its handler belongs to the next frame.
class FrameDemand {
 public:
  void request() { urgent_ = true; }
  void requestAutonomous() { autonomous_ = true; }
  bool dirty() const { return urgent_ || autonomous_; }
  bool urgent() const { return urgent_; }
  void clear() { urgent_ = autonomous_ = false; }

 private:
  bool urgent_ = false, autonomous_ = false;
};

// A graphical backend with a native frame clock selects complete refresh
// opportunities, not a time interval independently rounded to milliseconds.
// Times are predicted presentation times (or the frame clock's time) in us.
class NativeFrameGate {
 public:
  void request() { demand_.request(); }
  void requestAutonomous() { demand_.requestAutonomous(); }
  bool dirty() const { return demand_.dirty(); }
  void setCadence(const CadenceBudget & cadence) {
    if (cadence_ == cadence) return;
    cadence_ = cadence;
    resetPhase();
  }
  void resetPhase() {
    last_.reset();
    last_tick_.reset();
    opportunities_ = 0;
  }

  // Consumes requests only when this opportunity can be used. The caller
  // anchors spacing when a frame is actually queued for this opportunity.
  bool take(int64_t time_us) {
    if (last_tick_ && time_us == *last_tick_) return false;
    if (last_tick_ && time_us < *last_tick_) resetPhase();
    if (!last_tick_ || time_us > *last_tick_) {
      if (last_tick_ && last_ && cadence_.physical_swap_interval && cadence_.refresh_hz) {
        const double periods = static_cast<double>(time_us - *last_tick_) * *cadence_.refresh_hz / 1e6;
        // Count actual clock opportunities. If a regular clock skipped a
        // tick or the compositor runs on a harmonic of the mode, infer
        // whole missed periods only when the interval is near an integer.
        // On irregular clocks, count the delivered opportunity itself.
        const double rounded = std::round(periods);
        const double advance = rounded > 1 && std::abs(periods - rounded) < 0.2 ? rounded : 1;
        const auto remaining = *cadence_.physical_swap_interval - opportunities_;
        opportunities_ += static_cast<CadenceDivisor>(std::min(advance, static_cast<double>(remaining)));
      }
      last_tick_ = time_us;
    }
    if (!dirty()) return false;
    if (!demand_.urgent() && last_) {
      if (time_us <= *last_) return false;
      if (cadence_.physical_swap_interval && cadence_.refresh_hz) {
        if (opportunities_ < *cadence_.physical_swap_interval) return false;
      } else if (auto interval = cadence_.autonomousInterval()) {
        if (std::chrono::microseconds(time_us - *last_) < *interval) return false;
      }
    }
    demand_.clear();
    return true;
  }
  void presented(int64_t time_us) {
    last_ = last_tick_ = time_us;
    opportunities_ = 0;
  }

 private:
  FrameDemand demand_;
  CadenceBudget cadence_;
  std::optional<int64_t> last_, last_tick_;
  CadenceDivisor opportunities_ = 0;
};

// Backends without a native tick callback schedule frame work by a monotonic
// deadline. The hard minimum interval is independent of the autonomous
// cadence (and also applies to urgent frames). Preserve a fractional phase
// across timer rounding; an urgent frame or substantially missed deadline
// restarts it. This is estimated scheduling, not proof of presentation.
class FrameGate {
 public:
  using Clock = std::chrono::steady_clock;
  using TimePoint = Clock::time_point;
  using Handler = std::function<void(int64_t)>;
  using Seconds = std::chrono::duration<double>;
  using Phase = std::chrono::time_point<Clock, Seconds>;

  explicit FrameGate(std::chrono::microseconds min_interval = {}) : min_interval_(min_interval) { }

  void request() { demand_.request(); }
  void requestAutonomous() { demand_.requestAutonomous(); }
  void setMinInterval(std::chrono::microseconds interval) { min_interval_ = interval; }
  // Retained-scene presents are also subject to the hard graphical cap.
  bool canSubmit(TimePoint now) const { return !last_ || now >= *last_ + hardInterval(); }
  void submitted(TimePoint now) { last_ = now; }
  std::optional<TimePoint> nextSubmissionTime() const {
    return last_ ? std::optional<TimePoint>(*last_ + hardInterval()) : std::nullopt;
  }
  void setHandler(Handler handler) { handler_ = std::move(handler); }
  bool dirty() const { return demand_.dirty(); }

  void setCadence(const CadenceBudget & cadence) {
    if (cadence_ == cadence) return;
    cadence_ = cadence;
    resetPhase();
  }
  void resetPhase() {
    phase_.reset();
    native_.reset();
  }

  // Vulkan can obtain actual presentation feedback asynchronously. Use it
  // only for the latest submitted frame, with a matching mode period.
  // Start work half a refresh before the next chosen opportunity; a
  // native present target can prevent an early swap without queueing one
  // many refreshes ahead. Until then the deadline remains estimated.
  void observePresentation(TimePoint presented, std::chrono::nanoseconds physical_period) {
    if (!cadence_.physical_swap_interval || !cadence_.refresh_hz || physical_period.count() <= 0) return;
    const Seconds period = physical_period;
    if (std::abs(period.count() * *cadence_.refresh_hz - 1.0) > 0.05) return;
    native_ = NativePhase{presented, period};
    phase_ = native_->presented - period / 2;
  }
  // An earliest presentation bound valid only during the frame handler.
  // Urgent requests and missed deadlines never receive one.
  std::optional<TimePoint> presentationTarget() const { return presentation_target_; }

  // When the next frame may start, if one is wanted. Urgent requests bypass
  // only the autonomous cadence, never the existing backend's hard gate.
  std::optional<TimePoint> deadline() const {
    if (!dirty()) return std::nullopt;
    auto due = last_ ? *last_ + hardInterval() : TimePoint{};
    if (!demand_.urgent() && phase_) {
      if (auto interval = autonomousInterval())
        due = std::max(due, std::chrono::ceil<Clock::duration>(*phase_ + *interval));
    }
    return due;
  }

  // Calls the handler when a frame is due. An autonomous follow-up stays on
  // the planned phase despite ordinary deadline jitter. A missed physical
  // period is never followed by a burst of catch-up frames.
  void run(TimePoint now) {
    const auto due = deadline();
    if (!due || now < *due || !handler_) return;
    const auto interval = autonomousInterval();
    const Phase current = now;
    const auto previous_target = presentation_target_;
    presentation_target_.reset();
    if (!demand_.urgent() && native_ && cadence_.physical_swap_interval) {
      // Place the earliest bound between the previous and selected
      // physical ticks, leaving some room for timestamp estimate error.
      const Phase target = native_->presented + native_->period * *cadence_.physical_swap_interval;
      const Phase earliest = target - native_->period / 4;
      if (current < earliest && target - current <= native_->period)
        presentation_target_ = std::chrono::ceil<Clock::duration>(earliest);
    }
    if (!demand_.urgent() && phase_ && interval) {
      const Phase planned = *phase_ + *interval;
      const Seconds tolerance = cadence_.refresh_hz ? Seconds(0.5 / *cadence_.refresh_hz) : *interval / 2;
      phase_ = current > planned + tolerance ? current : planned;
    } else {
      phase_ = current;
    }
    native_.reset();
    demand_.clear();
    submitted(now);
    handler_(std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count());
    presentation_target_ = previous_target;
  }

 private:
  Clock::duration hardInterval() const {
    auto minimum = std::chrono::duration_cast<Clock::duration>(min_interval_);
    if (cadence_.kind == PresentationKind::GRAPHICAL) {
      if (cadence_.refresh_hz && std::isfinite(*cadence_.refresh_hz) && *cadence_.refresh_hz > 0) {
        minimum = std::max(minimum, std::chrono::ceil<Clock::duration>(Seconds(1.0 / *cadence_.refresh_hz)));
      } else {
        minimum = std::max(minimum, cadence_.fallback_interval);
      }
    }
    return minimum;
  }

  std::optional<Seconds> autonomousInterval() const {
    if (native_ && cadence_.physical_swap_interval) return native_->period * *cadence_.physical_swap_interval;
    if (cadence_.autonomous_hz) return Seconds(1.0 / *cadence_.autonomous_hz);
    if (auto interval = cadence_.autonomousInterval()) return Seconds(*interval);
    return std::nullopt;
  }

  std::chrono::microseconds min_interval_;
  Handler handler_;
  FrameDemand demand_;
  CadenceBudget cadence_;
  std::optional<TimePoint> last_;
  std::optional<Phase> phase_;
  struct NativePhase {
    Phase presented;
    Seconds period;
  };
  std::optional<NativePhase> native_;
  std::optional<TimePoint> presentation_target_;
};

}  // namespace cellui

#include "TestFramework.h"

#include <cellui/FrameGate.h>

using namespace cellui;
using namespace std::chrono;

namespace {

using Clock = FrameGate::Clock;
const auto t0 = Clock::time_point{} + seconds(100);

int64_t tickTime(int tick, double hz) {
  return 1000000 + std::llround(1e6 * tick / hz);
}

}  // namespace

TEST(native_frame_gate_selects_whole_physical_ticks_at_fractional_rates) {
  for (double hz : {25., 30., 50., 59.997, 119.88, 120., 144., 240.}) {
    for (unsigned divisor : {1u, 2u, 3u, 4u, 5u, 7u, 13u}) {
      const auto cadence = graphicalCadence(hz, RefreshSource::MODE, divisor);
      NativeFrameGate gate;
      gate.setCadence(cadence);
      gate.requestAutonomous();
      for (int tick = 0; tick < 2000; ++tick) {
        const auto us = tickTime(tick, hz);
        bool due = gate.take(us);
        CHECK(due == (static_cast<unsigned>(tick) % *cadence.physical_swap_interval == 0));
        if (due) {
          gate.presented(us);
          gate.requestAutonomous();
        }
      }
    }
  }
}

TEST(native_frame_gate_input_coalesces_and_reanchors_the_skips) {
  NativeFrameGate gate;
  gate.setCadence(graphicalCadence(100, RefreshSource::MODE, 4));
  gate.requestAutonomous();
  CHECK(gate.take(1000000));
  gate.presented(1000000);
  gate.requestAutonomous();
  CHECK(!gate.take(1010000));
  gate.request();
  gate.request();
  CHECK(gate.take(1020000));
  CHECK(!gate.dirty());
  gate.presented(1020000);
  gate.requestAutonomous();
  gate.request();
  CHECK(!gate.take(1020000));  // not a second render in one clock opportunity
  CHECK(gate.dirty());
  CHECK(gate.take(1030000));
  gate.presented(1030000);
  gate.requestAutonomous();
  for (int i = 4; i < 7; ++i) CHECK(!gate.take(1000000 + i * 10000));
  CHECK(gate.take(1070000));
  gate.presented(1070000);
  CHECK(!gate.take(1080000));  // no work, no dummy draw
}

TEST(native_frame_gate_handles_missed_ticks_irregular_clock_and_mode_change) {
  NativeFrameGate gate;
  gate.setCadence(graphicalCadence(100, RefreshSource::MODE, 4));
  gate.requestAutonomous();
  CHECK(gate.take(1000000));
  gate.presented(1000000);
  gate.requestAutonomous();
  CHECK(gate.take(1050000));  // missed physical opportunities, do not catch up
  gate.presented(1050000);
  gate.requestAutonomous();
  CHECK(!gate.take(1060000));
  CHECK(!gate.take(1075000));  // variable period counts one clock tick
  CHECK(!gate.take(1084000));
  CHECK(gate.take(1096000));
  gate.presented(1096000);
  gate.requestAutonomous();
  gate.setCadence(graphicalCadence(50, RefreshSource::MODE, 4));
  CHECK(gate.take(1116000));
  gate.presented(1116000);
  gate.resetPhase();
  gate.requestAutonomous();
  CHECK(gate.take(1136000));
  gate.presented(1136000);
  gate.requestAutonomous();
  CHECK(gate.take(1000000));  // clock epoch changed
}

TEST(estimated_frame_gate_preserves_fractional_phase_despite_timer_rounding) {
  for (double hz : {25., 50., 59.997, 119.88, 144., 240.}) {
    auto cadence = graphicalCadence(hz, RefreshSource::MODE, 4);
    FrameGate gate;
    gate.setCadence(cadence);
    unsigned frames = 0;
    gate.setHandler([&](int64_t) { frames++; gate.requestAutonomous(); });
    gate.requestAutonomous();
    gate.run(t0);
    for (unsigned i = 1; i < 2000; ++i) {
      auto due = gate.deadline();
      CHECK(due.has_value());
      const double elapsed = duration<double>(*due - t0).count();
      CHECK_NEAR(elapsed, i / *cadence.autonomous_hz, 1e-6);
      gate.run(*due - nanoseconds(1));
      CHECK(frames == i);
      gate.run(ceil<milliseconds>(*due));
      CHECK(frames == i + 1);
    }
  }
}

TEST(estimated_frame_gate_hard_caps_all_urgent_frames_to_physical_refresh) {
  for (double hz : {50., 60., 119.88, 144., 240.}) {
    FrameGate gate;
    gate.setCadence(graphicalCadence(hz, RefreshSource::MODE, 4));
    int frames = 0;
    gate.setHandler([&](int64_t) { ++frames; });
    gate.request();
    gate.run(t0);
    CHECK(frames == 1);
    gate.request();
    const auto due = *gate.deadline();
    CHECK(due >= t0 + duration_cast<Clock::duration>(duration<double>(1.0 / hz)));
    gate.run(due - nanoseconds(1));
    CHECK(frames == 1);
    gate.run(due);
    CHECK(frames == 2);
    CHECK(!gate.canSubmit(due));
    CHECK(gate.canSubmit(due + ceil<Clock::duration>(duration<double>(1.0 / hz))));
  }
}

TEST(estimated_frame_gate_urgent_bypasses_only_cadence_and_missed_frames_do_not_burst) {
  FrameGate gate(milliseconds(3));
  gate.setCadence(graphicalCadence(100, RefreshSource::MODE, 4));
  unsigned frames = 0;
  gate.setHandler([&](int64_t) { ++frames; });
  gate.requestAutonomous();
  gate.run(t0);
  CHECK(frames == 1);
  gate.requestAutonomous();
  CHECK(gate.deadline() == t0 + milliseconds(40));
  gate.request();
  gate.request();
  CHECK(gate.deadline() == t0 + milliseconds(10));
  gate.run(t0 + milliseconds(2));
  CHECK(frames == 1);
  gate.run(t0 + milliseconds(10));
  CHECK(frames == 2);
  CHECK(!gate.deadline());
  gate.requestAutonomous();
  CHECK_NEAR(duration<double>(*gate.deadline() - t0).count(), 0.050, 1e-6);
  gate.run(t0 + milliseconds(125)); // missed two slots
  CHECK(frames == 3);
  gate.requestAutonomous();
  CHECK(gate.deadline() == t0 + milliseconds(165));
  gate.run(t0 + milliseconds(125));
  CHECK(frames == 3);
  gate.setCadence(graphicalCadence(50, RefreshSource::MODE, 4));
  gate.run(t0 + milliseconds(129));
  CHECK(frames == 3);
  gate.run(t0 + milliseconds(145));
  CHECK(frames == 4);
}

TEST(estimated_frame_gate_unknown_refresh_and_transport_have_distinct_deadlines) {
  FrameGate gate;
  unsigned frames = 0;
  gate.setHandler([&](int64_t) { ++frames; gate.requestAutonomous(); });
  gate.setCadence(graphicalCadence(0, RefreshSource::UNKNOWN, 4, milliseconds(17)));
  gate.requestAutonomous();
  gate.run(t0);
  CHECK(gate.deadline() == t0 + milliseconds(17));
  gate.setCadence(transportCadence());
  CHECK(gate.deadline() == t0);
  gate.run(t0);
  CHECK(frames == 2);
  gate.setMinInterval(milliseconds(30));
  CHECK(gate.deadline() == t0 + milliseconds(30));
}

TEST(estimated_frame_gate_uses_native_feedback_and_never_targets_urgent_frames) {
  FrameGate gate;
  gate.setCadence(graphicalCadence(100, RefreshSource::MODE, 4));
  std::optional<FrameGate::TimePoint> target;
  gate.setHandler([&](int64_t) { target = gate.presentationTarget(); });
  gate.requestAutonomous();
  gate.run(t0);
  CHECK(!target);
  gate.observePresentation(t0 + milliseconds(2), milliseconds(10));
  gate.requestAutonomous();
  CHECK(gate.deadline() == t0 + milliseconds(37));
  gate.run(t0 + milliseconds(37));
  CHECK(target == t0 + microseconds(39500));
  CHECK(!gate.presentationTarget());
  gate.observePresentation(t0 + milliseconds(42), milliseconds(10));
  gate.requestAutonomous();
  gate.request();
  gate.run(t0 + milliseconds(44));
  CHECK(target == t0 + microseconds(39500));
  CHECK(gate.dirty());
  gate.run(t0 + milliseconds(47));
  CHECK(!target);
  gate.observePresentation(t0 + milliseconds(52), milliseconds(20)); // wrong mode
  gate.requestAutonomous();
  CHECK(gate.deadline() == t0 + milliseconds(87));
  gate.observePresentation(t0 + milliseconds(52), milliseconds(10));
  gate.run(t0 + milliseconds(100));  // missed the target, no delayed present
  CHECK(!target);
  gate.requestAutonomous();
  CHECK(gate.deadline() == t0 + milliseconds(140));
}

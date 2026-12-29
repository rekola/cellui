#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace cellui {

// How long things take on the way from a key to the screen, by the wall clock. Input latency and render latency are kept
// apart, since a sum would hide one behind the other. An event has its time from being read: how long it lay in the system's
// queue before that, as while the thread that reads was drawing, is in none of these.
enum class Latency {
  INPUT,       // an input event: from when the display's reader got it to when its handling begins
  ACTION,      // the same start, to where the application says it acted (InputLatency::mark())
  FRAME_WAIT,  // a frame asked for at once (not an animation's own next one): until it is begun
  FRAME_STEP,  // from there, while the application draws, to its handing the scene over
  RENDER,      // from there, composing included, until the backend has taken the frame (a terminal's bytes may still be queued)
  COUNT
};

constexpr size_t kLatencyCount = static_cast<size_t>(Latency::COUNT);

constexpr const char * latencyName(Latency kind) {
  switch (kind) {
    case Latency::INPUT: return "input";
    case Latency::ACTION: return "action";
    case Latency::FRAME_WAIT: return "frame_wait";
    case Latency::FRAME_STEP: return "frame_step";
    case Latency::RENDER: return "render";
    case Latency::COUNT: break;
  }
  return "";
}

// Counts of those times, kept only while switched on. Any thread may add and read; the figures of a summary taken while
// others add may be a sample apart. CELLUI_LATENCY_STATS=<file> switches it on for an Application, which appends report()
// to the file when it ends.
class LatencyStats {
 public:
  using Clock = std::chrono::steady_clock;

  struct Summary {
    uint64_t count = 0;
    // In microseconds. The quantiles are the upper end of a histogram's bucket: at most an eighth too high, never over `max`.
    int64_t median = 0, p99 = 0, max = 0;
  };

  static bool enabled() { return enabled_.load(std::memory_order_relaxed); }
  static void enable(bool on = true) { enabled_.store(on, std::memory_order_relaxed); }
  static void add(Latency kind, Clock::duration time);
  static void addSince(Latency kind, Clock::time_point start) {
    if (enabled()) add(kind, Clock::now() - start);
  }
  static Summary summary(Latency kind);
  // A line for each kind that has any.
  static std::string report();
  static void reset();

 private:
  static inline std::atomic<bool> enabled_{false};
};

// The input event being handled on this thread; a dialog's loop inside a handler has its own.
class InputLatency {
 public:
  explicit InputLatency(LatencyStats::Clock::time_point collected);
  ~InputLatency() { current() = previous_; }
  InputLatency(const InputLatency &) = delete;
  InputLatency & operator=(const InputLatency &) = delete;

  // Called by the application where the event took effect (a note was handed to the audio thread, say). Outside the
  // handling of an input event it does nothing.
  static void mark() {
    if (const InputLatency * event = current()) LatencyStats::addSince(Latency::ACTION, event->collected_);
  }

 private:
  static const InputLatency *& current();
  LatencyStats::Clock::time_point collected_;
  const InputLatency * previous_;
};

}  // namespace cellui

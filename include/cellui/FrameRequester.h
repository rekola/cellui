#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>

namespace cellui {

// Shared between the UI-thread owner and every thread that asks.
struct FrameRequestState {
  std::atomic<bool> wanted{ false };
  std::atomic<uint64_t> requests{ 0 };  // calls of request()
  std::atomic<uint64_t> wakes{ 0 };     // of them, the ones that woke the loop
  std::mutex mutex;                     // guards `wake` against detach(); held for one write(2) at most
  std::function<void()> wake;
  std::shared_ptr<FrameRequestState> also;  // told of each request too, on another loop; set before the first
};

// What any thread asks for a frame with: copyable, and valid for as long as anyone holds it, also after the loop
// it belongs to is gone (then it does nothing). A default one does nothing, which is what a program with no
// display (headless) gives its writers.
//
// Requests coalesce: the first one since the UI thread last looked raises a flag and wakes the loop, the rest
// find the flag up and return. The frame itself is asked for on the UI thread, which is where the backend's
// pacing is, so a thread asking 200 times a second still gets frames at the pacer's rate.
class FrameRequester {
 public:
  FrameRequester() = default;

  // Any thread. Never waits for the UI thread or for a frame.
  void request() const noexcept;
  explicit operator bool() const { return static_cast<bool>(state_); }

 private:
  friend class FrameRequests;
  static void raise(FrameRequestState & state) noexcept;
  explicit FrameRequester(std::shared_ptr<FrameRequestState> state) : state_(std::move(state)) { }
  std::shared_ptr<FrameRequestState> state_;
};

}  // namespace cellui

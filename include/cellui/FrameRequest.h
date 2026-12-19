#pragma once

#include <cellui/EventLoop.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>

namespace cellui {

// Shared between the UI-thread owner and every thread that asks.
struct FrameRequestState {
  std::atomic<bool> wanted{ false };
  std::atomic<uint64_t> requests{ 0 };  // calls of request()
  std::atomic<uint64_t> wakes{ 0 };     // of them, the ones that woke the loop
  std::mutex mutex;                     // guards `loop` against detach(); held for one write(2) at most
  EventLoop * loop = nullptr;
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
  explicit FrameRequester(std::shared_ptr<FrameRequestState> state) : state_(std::move(state)) { }
  std::shared_ptr<FrameRequestState> state_;
};

// The UI thread's end: turns the flag into a call of `wanted` (Backend::requestAutonomousFrame() in Application) at the start of a loop turn,
// and in the turn a wake started (as ThreadInbox drains). Must be destroyed before the loop; requesters that
// outlive it do nothing. UI thread only.
class FrameRequests {
 public:
  FrameRequests(EventLoop & loop, std::function<void()> wanted);
  ~FrameRequests();
  FrameRequests(const FrameRequests &) = delete;
  FrameRequests & operator=(const FrameRequests &) = delete;

  FrameRequester requester() const { return FrameRequester(state_); }

  // How many times request() was called and how many of those woke the loop (the rest coalesced).
  uint64_t requests() const { return state_->requests.load(std::memory_order_relaxed); }
  uint64_t wakes() const { return state_->wakes.load(std::memory_order_relaxed); }

 private:
  void poll();

  std::shared_ptr<FrameRequestState> state_;
  std::function<void()> wanted_;
  Connection frame_;
  Connection woken_;
};

}  // namespace cellui

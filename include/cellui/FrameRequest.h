#pragma once

#include <cellui/EventLoop.h>
#include <cellui/FrameRequester.h>

namespace cellui {

// The UI thread's end: turns the flag into a call of `wanted` (Backend::requestAutonomousFrame() in Application) at the start of a loop turn,
// and in the turn a wake started (as ThreadInbox drains). Must be destroyed before the loop; requesters that
// outlive it do nothing. UI thread only.
class FrameRequests {
 public:
  // `also`: another end, on a loop of another thread, that hears of each request made here.
  FrameRequests(EventLoop & loop, std::function<void()> wanted, const FrameRequester & also = {});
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

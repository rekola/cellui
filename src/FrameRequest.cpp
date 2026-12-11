#include <cellui/FrameRequest.h>

namespace cellui {

void FrameRequester::request() const noexcept {
  if (!state_) return;
  state_->requests.fetch_add(1, std::memory_order_relaxed);
  // Raised already: the loop has been woken and has not looked yet, or is looking now and will see this
  // request's effect in the next turn's flag. Either way one more wake adds nothing.
  if (state_->wanted.exchange(true, std::memory_order_acq_rel)) return;
  std::lock_guard<std::mutex> lock(state_->mutex);
  if (!state_->loop) return;
  state_->wakes.fetch_add(1, std::memory_order_relaxed);
  state_->loop->wake();
}

FrameRequests::FrameRequests(EventLoop & loop, std::function<void()> wanted)
  : state_(std::make_shared<FrameRequestState>()), wanted_(std::move(wanted)) {
  state_->loop = &loop;
  frame_ = loop.onFrame([this] { poll(); });
  woken_ = loop.onWake([this] { poll(); });
}

FrameRequests::~FrameRequests() {
  std::lock_guard<std::mutex> lock(state_->mutex);
  state_->loop = nullptr;
}

// The flag is cleared before the frame is asked for, so a request made meanwhile is the next turn's.
void FrameRequests::poll() {
  if (state_->wanted.exchange(false, std::memory_order_acq_rel) && wanted_) wanted_();
}

}  // namespace cellui

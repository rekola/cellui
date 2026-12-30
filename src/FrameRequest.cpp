#include <cellui/FrameRequest.h>

namespace cellui {

FrameRequests::FrameRequests(EventLoop & loop, std::function<void()> wanted, const FrameRequester & also)
  : state_(std::make_shared<FrameRequestState>()), wanted_(std::move(wanted)) {
  state_->also = also.state_;
  state_->wake = [&loop] { loop.wake(); };
  frame_ = loop.onFrame([this] { poll(); });
  woken_ = loop.onWake([this] { poll(); });
}

FrameRequests::~FrameRequests() {
  std::lock_guard<std::mutex> lock(state_->mutex);
  state_->wake = {};
}

// The flag is cleared before the frame is asked for, so a request made meanwhile is the next turn's.
void FrameRequests::poll() {
  if (state_->wanted.exchange(false, std::memory_order_acq_rel) && wanted_) wanted_();
}

}  // namespace cellui

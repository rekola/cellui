#include <cellui/FrameRequester.h>

namespace cellui {

void FrameRequester::request() const noexcept {
  if (!state_) return;
  state_->requests.fetch_add(1, std::memory_order_relaxed);
  // Raised already: the loop has been woken and has not looked yet, or is looking now and will see this
  // request's effect in the next turn's flag. Either way one more wake adds nothing.
  if (state_->wanted.exchange(true, std::memory_order_acq_rel)) return;
  std::lock_guard<std::mutex> lock(state_->mutex);
  if (!state_->wake) return;
  state_->wakes.fetch_add(1, std::memory_order_relaxed);
  state_->wake();
}

}  // namespace cellui

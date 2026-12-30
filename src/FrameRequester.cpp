#include <cellui/FrameRequester.h>

namespace cellui {

void FrameRequester::request() const noexcept {
  for (FrameRequestState * state = state_.get(); state; state = state->also.get()) raise(*state);
}

void FrameRequester::raise(FrameRequestState & state) noexcept {
  state.requests.fetch_add(1, std::memory_order_relaxed);
  // Raised already: the loop has been woken and has not looked yet, or is looking now and will see this
  // request's effect in the next turn's flag. Either way one more wake adds nothing.
  if (state.wanted.exchange(true, std::memory_order_acq_rel)) return;
  std::lock_guard<std::mutex> lock(state.mutex);
  if (!state.wake) return;
  state.wakes.fetch_add(1, std::memory_order_relaxed);
  state.wake();
}

}  // namespace cellui

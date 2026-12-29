#include <cellui/PollEventLoop.h>

#include "PollReady.h"

#include <algorithm>
#include <vector>

namespace cellui {

void PollEventLoop::wait(std::span<Wait> waits, int timeout_ms) {
  // Each descriptor once: macOS reports one that is listed twice only in the last of its entries.
  std::vector<pollfd> polled;
  std::vector<size_t> at;  // each wait's place in `polled`
  polled.reserve(waits.size());
  at.reserve(waits.size());
  for (const Wait & w : waits) {
    auto it = std::find_if(polled.begin(), polled.end(), [&](const pollfd & p) { return p.fd == w.handle; });
    if (it == polled.end()) it = polled.insert(it, { w.handle, 0, 0 });
    it->events = static_cast<short>(it->events | pollEvents(w.wanted));
    at.push_back(static_cast<size_t>(it - polled.begin()));
  }
  if (::poll(polled.data(), static_cast<nfds_t>(polled.size()), timeout_ms) <= 0) return;
  for (size_t i = 0; i < waits.size(); i++) {
    // What another entry asked of the same descriptor is not this one's.
    const Ready own = waits[i].wanted | Ready::HANGUP | Ready::FAILED | Ready::INVALID;
    waits[i].ready = pollReady(polled[at[i]].revents) & own;
  }
}

}  // namespace cellui

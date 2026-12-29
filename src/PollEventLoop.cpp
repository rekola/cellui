#include <cellui/PollEventLoop.h>

#include "PollReady.h"

namespace cellui {

void PollEventLoop::wait(std::span<Wait> waits, int timeout_ms) {
  std::vector<pollfd> polled;
  polled.reserve(waits.size());
  for (const Wait & w : waits) polled.push_back({ w.handle, pollEvents(w.wanted), 0 });
  if (::poll(polled.data(), static_cast<nfds_t>(polled.size()), timeout_ms) <= 0) return;
  for (size_t i = 0; i < waits.size(); i++) waits[i].ready = pollReady(polled[i].revents);
}

}  // namespace cellui

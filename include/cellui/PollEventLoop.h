#pragma once

#include <cellui/EventLoop.h>

namespace cellui {

// An EventLoop that waits with poll(2).
class PollEventLoop : public EventLoop {
 protected:
  void wait(std::span<Wait> waits, int timeout_ms) override;
};

}  // namespace cellui

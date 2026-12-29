#pragma once

#include <cellui/EventLoop.h>

namespace cellui::win32 {

// An EventLoop on the thread's message queue: a turn waits with MsgWaitForMultipleObjectsEx for a source's handle or a window
// message, and the messages are dispatched once the sources are checked. The handles are manual-reset events, which stay
// signalled until a handler resets them; one the wait itself resets would be lost to a nested turn. A wait takes at most 63
// different handles; what is over that is reported INVALID, as is a handle that may not be waited on (without SYNCHRONIZE).
class Win32EventLoop : public EventLoop {
 protected:
  void wait(std::span<Wait> waits, int timeout_ms) override;
  bool serve() override;
};

}  // namespace cellui::win32

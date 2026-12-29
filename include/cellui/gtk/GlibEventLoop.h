#pragma once

#include <cellui/EventLoop.h>

namespace cellui::gtk {

// An EventLoop that waits in GLib's main context, the default one: a turn is one iteration of it, with the loop's own handles
// polled beside the context's, so the toolkit's sources (windows, timers) are served in the same turns.
class GlibEventLoop : public EventLoop {
 protected:
  void wait(std::span<Wait> waits, int timeout_ms) override;
  bool serve() override;

 private:
  bool found_ = false;  // the wait ended with sources of the context's ready
};

}  // namespace cellui::gtk

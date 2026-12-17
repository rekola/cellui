#pragma once

// A host with no window: the input comes from the caller, and what is shown is kept (as 8-bit sRGB, mapped the way
// an SDR display would be) for the caller to read. What the tests and the gallery run the Vulkan backend on.

#include "Host.h"

#include <cellui/PlatformEventLoop.h>
#include <cellui/Wakeup.h>

#include <deque>

namespace cellui::vulkan {

class OffscreenHost : public Host {
 public:
  explicit OffscreenHost(const HostMetrics & metrics = {});

  HostMetrics metrics() const override { return metrics_; }
  EventLoop & eventLoop() override { return loop_; }
  int inputFd() const override { return input_.fd(); }
  int wakeFd() const override { return wake_.fd(); }
  std::vector<void *> inputHandles() const override {
    if (!input_.handle()) return {};
    return {input_.handle(), wake_.handle()};
  }
  std::vector<BackendEvent> poll() override;
  Shown show(Renderer & renderer, Image & scene, std::string * error, bool * retry) override;

  // Input, as a window would report it.
  void push(const BackendEvent & event);
  // The display changes size; the next poll() reports it.
  void resize(int rows, int cols);
  void wake() { wake_.signal(); }

  // What was shown last, as 8-bit sRGB, and how many times something was.
  Image & shown() { return shown_; }
  size_t shownCount() const { return shown_count_; }

 private:
  PlatformEventLoop loop_;
  HostMetrics metrics_;
  Wakeup input_, wake_;
  std::deque<BackendEvent> queue_;
  Image shown_;
  size_t shown_count_ = 0;
};

}  // namespace cellui::vulkan

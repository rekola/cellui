#pragma once

// A host with no window: the input comes from the caller, and what is shown is kept (as 8-bit sRGB, mapped the way
// an SDR display would be) for the caller to read. What the tests and the gallery run the Vulkan backend on.

#include "Host.h"

#include <cellui/PlatformEventLoop.h>

#include <atomic>
#include <deque>
#include <functional>
#include <mutex>

namespace cellui::vulkan {

class OffscreenHost : public Host {
 public:
  explicit OffscreenHost(const HostMetrics & metrics = {});

  HostMetrics metrics() const override { return metrics_; }
  HostMetrics frameMetrics() const override;
  void endFrames() override { shown_ = Image(); }
  EventLoop & eventLoop() override { return loop_; }
  std::optional<EventSource::TimePoint> prepareWait(std::vector<Wait> &) override {
    return queue_.empty() ? std::nullopt : std::optional<EventSource::TimePoint>(EventSource::TimePoint{});
  }
  bool checkWait(std::span<const Wait>) override { return !queue_.empty(); }
  std::vector<BackendEvent> poll() override;
  Shown show(Renderer & renderer, Image & scene, std::string * error, bool * retry) override;

  // Input, as a window would report it.
  void push(const BackendEvent & event);
  // The display changes size; the next poll() reports it.
  void resize(int rows, int cols);

  // What was shown last, as 8-bit sRGB, and how many times something was.
  Image & shown() { return shown_; }
  size_t shownCount() const { return shown_count_; }
  // Called with each frame shown, on the thread that makes it and before it goes on. Set before the backend is made.
  std::function<void()> on_show;

 private:
  PlatformEventLoop loop_;
  HostMetrics metrics_;
  mutable std::mutex mutex_;
  HostMetrics frame_metrics_;  // as poll() handed them over
  std::deque<BackendEvent> queue_;
  Image shown_;
  std::atomic<size_t> shown_count_ = 0;
};

}  // namespace cellui::vulkan

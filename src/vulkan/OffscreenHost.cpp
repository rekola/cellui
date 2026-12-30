#include "OffscreenHost.h"

namespace cellui::vulkan {

OffscreenHost::OffscreenHost(const HostMetrics & metrics) : metrics_(metrics), frame_metrics_(metrics) { }

HostMetrics OffscreenHost::frameMetrics() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return frame_metrics_;
}

std::vector<BackendEvent> OffscreenHost::poll() {
  std::vector<BackendEvent> out(queue_.begin(), queue_.end());
  queue_.clear();
  std::lock_guard<std::mutex> lock(mutex_);
  frame_metrics_ = metrics_;
  return out;
}

void OffscreenHost::push(const BackendEvent & event) {
  queue_.push_back(event);
}

void OffscreenHost::resize(int rows, int cols) {
  metrics_.rows = rows;
  metrics_.cols = cols;
  push(BackendEvent::makeResize(rows, cols));
}

Host::Shown OffscreenHost::show(Renderer & renderer, Image & scene, std::string * error, bool *) {
  if (!shown_ || shown_.width() != scene.width() || shown_.height() != scene.height()) {
    shown_ = renderer.makeSdrTarget(scene, error);
    if (!shown_) return Shown::FAILED;
  }
  if (!renderer.toSdr(scene, shown_, error)) return Shown::FAILED;
  shown_count_++;
  if (on_show) on_show();
  return Shown::SHOWN;
}

}  // namespace cellui::vulkan

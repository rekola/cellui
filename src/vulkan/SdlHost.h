#pragma once

// A host on an SDL3 window: the window, its Vulkan surface and swap chain, and SDL's events turned into the ones
// the application reads. The scene is encoded for the installed output profile and copied into the swap chain.

#include "Host.h"

#include <cellui/PlatformEventLoop.h>

#include <deque>
#include <functional>
#include <iosfwd>
#include <memory>
#include <string>

namespace cellui::vulkan {

class SdlHost final : public Host {
 public:
  // Null, with why in `error`, where SDL cannot open a window.
  static std::unique_ptr<SdlHost> create(const std::string & title, std::string * error, bool allow_cpu = true);
  ~SdlHost() override;

  HostMetrics metrics() const override;
  bool probeOutput(const Device & device, std::ostream & out, std::string * error) const;
  HostMetrics frameMetrics() const override;
  double refreshHz() const override;
  bool waitsForDisplay() const override;
  bool hasWindowNews() const override;
  bool canUseWorker() const override;
  void leaveBehind() override;
  void beginFrames(EventLoop & loop) override;
  void endFrames() override;
  std::string windowSystem() const override;
  std::optional<PresentationTiming> presentationTiming() override;
  void setPresentationTarget(std::optional<std::chrono::steady_clock::time_point> target) override;
  const SurfaceProvider * surface() const override;
  bool attach(Device & device, Renderer & renderer, bool on_worker, std::string * error) override;
  std::optional<HdrInfo> hdr() const override;
  OutputReady updateOutput(std::string * error) override;
  bool takeOutputChanged() override;
  void setTextCursor(bool visible, int row, int col) override;
  void setMouseCursors(const std::vector<CursorArea> & areas) override;
  void setClipboardText(const std::string & text) override;
  void releaseCapsLock() override;
  bool canFullscreen() const override { return true; }
  void clearComposition() override;
  bool setFullscreen(bool on) override;
  bool fullscreen() const override;
  // Failures a test makes the next frames meet, to see them recovered from: the next queue submit returns
  // `submit`, the next `out_of_date` acquires say the surface is out of date, the next swap chain made fails
  // after it was created.
  struct Faults {
    VkResult submit = VK_SUCCESS;
    int out_of_date = 0;
    bool publish = false;
    bool minimised = false;  // A window with no presentable extent.
    VkResult present = VK_SUCCESS;  // Status simulated after a real present.
    std::function<void()> in_show;  // Called with each frame before it is shown: a driver that keeps it.
  };
  Faults & faults();
  // How many frames have been handed to the display, for a test.
  size_t presentCount() const;
  // The shape the pointer shows now.
  MouseCursor shownCursor() const;
  EventLoop & eventLoop() override { return loop_; }
  // See DisplayWait in SdlHost.cpp.
  std::optional<EventSource::TimePoint> prepareWait(std::vector<Wait> & waits) override;
  bool checkWait(std::span<const Wait> waits) override;
  void cancelWait() override;
  std::vector<BackendEvent> poll() override;
  Shown show(Renderer & renderer, Image & scene, std::string * error, bool * retry) override;
  bool takeRepaint() override;

  struct Impl;

 private:
  SdlHost();
  std::unique_ptr<Impl> impl_;
  PlatformEventLoop loop_;
};

}  // namespace cellui::vulkan

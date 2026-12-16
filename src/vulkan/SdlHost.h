#pragma once

// A host on an SDL3 window: the window, its Vulkan surface and swap chain, and SDL's events turned into the ones
// the application reads. The scene is mapped to 8-bit sRGB and copied into the swap chain's image.

#include "Host.h"

#include <cellui/Wakeup.h>
#include <cellui/PlatformEventLoop.h>

#include <deque>
#include <memory>
#include <string>

namespace cellui::vulkan {

class SdlHost final : public Host {
 public:
  // Null, with why in `error`, where SDL cannot open a window.
  static std::unique_ptr<SdlHost> create(const std::string & title, std::string * error);
  ~SdlHost() override;

  HostMetrics metrics() const override;
  const SurfaceProvider * surface() const override;
  bool attach(Device & device, std::string * error) override;
  void setTextCursor(bool visible, int row, int col) override;
  void setMouseCursors(const std::vector<CursorArea> & areas) override;
  bool setFullscreen(bool on) override;
  bool fullscreen() const override;
  // The shape the pointer shows now.
  MouseCursor shownCursor() const;
  EventLoop & eventLoop() override { return loop_; }
  int inputFd() const override;
  int wakeFd() const override { return wake_.fd(); }
  std::vector<BackendEvent> poll() override;
  bool show(Renderer & renderer, Image & scene, std::string * error) override;

  struct Impl;

 private:
  SdlHost();
  std::unique_ptr<Impl> impl_;
  PlatformEventLoop loop_;
  Wakeup input_, wake_;
};

}  // namespace cellui::vulkan

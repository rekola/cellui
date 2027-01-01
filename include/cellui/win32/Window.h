#pragma once

#include <cellui/Backend.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <string>

namespace cellui::win32 {

struct WindowOptions {
  std::string title = "cellui";
  // The size of the window in cells at start.
  int rows = 40, cols = 120;
  // The font that sets the cell size, and its size in points.
  std::string font = "Consolas";
  double font_points = 11;
  // The caller runs a render worker where framesOnWorker() says so, as Application does. CELLUI_WIN32_WORKER=0 keeps
  // the frames on the application's thread all the same.
  bool may_use_worker = false;
};

// The Windows backend: a Win32 window whose client area shows the composed
// frame - cells, the images over them and the backdrops' dimming - drawn
// with Direct2D and DirectWrite, and which turns the window's key, mouse,
// wheel and paste messages into BackendEvents. Per-monitor DPI aware: sizes
// are pixels and display().display_scale follows the monitor.
//
// The window has a thread of its own, which turns its messages into events: while the person drags its edge or has its menu
// open, when Windows holds that thread, the application and its frames go on. The object itself belongs to the thread that
// opened it, which runs eventLoop(), and with a worker its frames to that.
class Window : public Backend {
 public:
  // Opens a window; nullptr (with *error set) when Windows or Direct2D
  // cannot give one.
  static std::unique_ptr<Window> open(const WindowOptions & options = {}, std::string * error = nullptr);
  ~Window() override;
  Window(const Window &) = delete;
  Window & operator=(const Window &) = delete;

  const DisplayInfo & display() const override;
  int rows() const override;
  int cols() const override;
  std::unique_ptr<TextMeasure> makeTextMeasure() const override;

  EventLoop & eventLoop() override;
  void requestFrame() override;
  void requestAutonomousFrame() override;
  void setFrameHandler(FrameHandler handler) override;
  void recordFramePreparation(double ms) override;
  void recordFramePreparation(RenderingCostSample sample) override;
  void invalidateRenderingCostHistory() override;
  LinkStatus linkStatus() const override;
  void setLinkHandler(LinkHandler handler) override;
  void setQualityPin(std::optional<QualityLevel> pin) override;
  void setCadencePin(std::optional<CadenceDivisor> pin) override;

  void present(const CellBuffer & frame, const CursorRequest & cursor = {}, const std::vector<ImagePlacement> & images = {},
               const FrameInfo * info = nullptr) override;
  bool lastFrameShown() const override;
  bool framesApart() const override;
  bool framesOnWorker() const override;
  void beginFrames(EventLoop & loop) override;
  void endFrames() override;
  void leaveBehind() override;
  void redraw() override;
  void setClipboardText(const std::string & text) override;
  bool setFullscreen(bool on) override;
  bool fullscreen() const override;

  // The window (an HWND), for tests and for dialogs owned by it. Its messages are another thread's.
  void * nativeHandle() const;

  // For tests. `in_paint` is called on the frames' thread before each drawing; set it before there are frames.
  void setInPaint(std::function<void()> in_paint);
  size_t paintCount() const;
  MouseCursor shownCursor() const;

  // The window's state, private to the implementation.
  struct Impl;

 protected:
  std::vector<BackendEvent> readEvents() override;
  std::optional<TimePoint> prepareWait(std::vector<Wait> & waits) override;
  bool checkWait(std::span<const Wait> waits) override;

 private:
  Window();
  std::unique_ptr<Impl> impl_;
};

}  // namespace cellui::win32

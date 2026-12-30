#pragma once

// What a Vulkan backend needs of whatever provides the window, the input and the place a frame ends up: the
// size of the display, the events, and somewhere to show the scene. The renderer knows nothing of any of it.

#include "Renderer.h"

#include <cellui/BackendEvent.h>
#include <cellui/Color.h>
#include <cellui/DisplayInfo.h>
#include <cellui/EventLoop.h>
#include <cellui/PlaneInfo.h>

#include <chrono>

namespace cellui::vulkan {

struct HostMetrics {
  int rows = 24, cols = 80;
  // One cell in pixels, and the display's scale (1 for 96 dpi).
  int cell_w = 8, cell_h = 16;
  double scale = 1.0;
  // The colours cells without one are drawn in.
  Color default_fg = Color(230, 230, 230), default_bg = Color(30, 30, 30);
};

// Two threads may use one: the window's, where the application is, and the one that makes the frames. Without a render
// worker they are the same.
class Host {
 public:
  virtual ~Host() = default;

  // ---- The window's thread.

  virtual HostMetrics metrics() const = 0;
  // The window system the window is on, "x11" or "wayland"; empty without one.
  virtual std::string windowSystem() const { return {}; }
  // A host with a window gives the device its surface (null: it shows its frames some other way), and is told
  // when the device and renderer exist, before the first frame; both outlive the host's use of them. `on_worker`: the
  // frames will come from a thread of their own.
  virtual const SurfaceProvider * surface() const { return nullptr; }
  virtual bool attach(Device &, Renderer &, bool /*on_worker*/, std::string *) { return true; }
  // Whether frames may be shown from another thread without holding this one up. Asked once there is a surface.
  virtual bool canUseWorker() const { return true; }

  // Where text is being typed (a cell, in the frame just drawn), or that none is: the host turns the keyboard's
  // text input on there (dead keys, input methods) and puts an input method's windows by it.
  virtual void setTextCursor(bool /*visible*/, int /*row*/, int /*col*/) { }
  // As Backend::clearComposition().
  virtual void clearComposition() { }
  // The areas planes asked a pointer shape for (see mouseCursorAt()), after each frame.
  virtual void setMouseCursors(const std::vector<CursorArea> &) { }
  virtual bool canFullscreen() const { return false; }
  // The window fills the screen, or not; says whether it could be asked for.
  virtual bool setFullscreen(bool) { return false; }
  // The text goes on the system clipboard.
  virtual void setClipboardText(const std::string &) { }
  virtual void releaseCapsLock() { }
  virtual bool fullscreen() const { return false; }

  // The loop the application runs on, and the host's part in its wait (Backend::prepareWait() and the others).
  virtual EventLoop & eventLoop() = 0;
  virtual std::optional<EventSource::TimePoint> prepareWait(std::vector<Wait> & waits) = 0;
  virtual bool checkWait(std::span<const Wait> waits) = 0;
  virtual void cancelWait() { }
  // Every event available now, without blocking. The state of the window is handed to the frames' thread with it.
  virtual std::vector<BackendEvent> poll() = 0;
  // Whether poll() left something there that has not been taken.
  virtual bool hasWindowNews() const { return false; }
  // As Backend::leaveBehind().
  virtual void leaveBehind() { }

  // ---- The frames' thread. What it knows of the window is what poll() handed over last.

  // Around the frames of a worker, on its thread: `loop` is the worker's. After endFrames() nothing of the device is held.
  virtual void beginFrames(EventLoop & /*loop*/) { }
  virtual void endFrames() { }
  // Rechecks the output if the window changed, even before a scene exists, and takes over what is new of the window.
  enum class OutputReady { READY, SKIPPED, FAILED, LOST };
  virtual OutputReady updateOutput(std::string *) { return OutputReady::READY; }
  virtual HostMetrics frameMetrics() const { return metrics(); }
  // Configured fractional refresh rate for the window's current display;
  // zero when unknown. Never inferred from submission speed.
  virtual double refreshHz() const { return 0; }
  // The display has not said yet that it can use another picture. Nothing but a repaint is worth showing until then.
  virtual bool waitsForDisplay() const { return false; }

  struct PresentationTiming {
    std::chrono::steady_clock::time_point presented;
    std::chrono::nanoseconds physical_period;
  };
  // Only new feedback for the most recently queued frame, when supported.
  virtual std::optional<PresentationTiming> presentationTiming() { return std::nullopt; }
  // An optional earliest presentation time for the next (autonomous)
  // frame. Urgent frames pass no target; never hold an image far ahead.
  virtual void setPresentationTarget(std::optional<std::chrono::steady_clock::time_point>) { }
  // The installed HDR output state; unset for a host with no HDR presentation path.
  virtual std::optional<HdrInfo> hdr() const { return HdrInfo{}; }
  // An installed output profile changed, not merely a requested mode.
  virtual bool takeOutputChanged() { return false; }

  // Shows the scene (FP16, linear Rec.2020, 1.0 SDR white) the renderer drew: the host maps it to what it presents.
  // SKIPPED is a frame that could not be shown for now (a minimised window, a surface that keeps going out of date)
  // and is no failure: `retry` says it is worth asking again soon. FAILED is one that was lost; LOST is a host that
  // can show nothing more.
  enum class Shown { SHOWN, SKIPPED, FAILED, LOST };
  virtual Shown show(Renderer & renderer, Image & scene, std::string * error, bool * retry = nullptr) = 0;
  // True once after something happened that leaves the screen not showing the last scene (a resize, a restore,
  // an expose): the backend shows it again without the application.
  virtual bool takeRepaint() { return false; }
};

}  // namespace cellui::vulkan

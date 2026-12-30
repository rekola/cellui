#pragma once

#include <cellui/BackendEvent.h>
#include <cellui/CellBuffer.h>
#include <cellui/DisplayInfo.h>
#include <cellui/EventLoop.h>
#include <cellui/Image.h>
#include <cellui/LinkStatus.h>
#include <cellui/PlaneInfo.h>
#include <cellui/RenderingBudget.h>
#include <cellui/TextStyle.h>
#include <cellui/Utf8.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cellui {

class Charts;

// What an application needs of the thing it is shown on: the display and its
// size, the events that come from it, and somewhere to put a frame.
// term::TerminalSession is the terminal's, test::TestBackend keeps the
// frames and takes its input from the test, so an application can be
// exercised without a tty.
class Backend {
 public:
  using TimePoint = std::chrono::steady_clock::time_point;

  virtual ~Backend() = default;

  virtual const DisplayInfo & display() const = 0;
  // What draws, in one line for a log (a GPU and its driver); empty where there is nothing to say.
  virtual std::string description() const { return {}; }
  // Create a renderer owned by the caller (the default is graphical). Separate instances may be used on
  // a worker thread with private planes; never share a mutable renderer across threads.
  virtual std::unique_ptr<Charts> createCharts() const;
  virtual int rows() const = 0;
  virtual int cols() const = 0;

  // The loop the application runs on, made by the backend because the platform decides what it waits in. The backend's own
  // input is one source of it.
  virtual EventLoop & eventLoop() = 0;
  // Who takes the events, one at a time and in order; the backend's source is on the loop while there is one. A handler may
  // run the loop (a dialog): the events that follow are then delivered in there, before any newer ones.
  using EventHandler = std::function<void(const BackendEvent &)>;
  void setEventHandler(EventHandler handler);

  // Immediately before present(): time spent preparing this frame on the
  // UI thread (application hook, widget rendering and composition). Native
  // backends may combine it with matching renderer measurements, but never
  // measure the wall interval between frame callbacks as rendering cost.
  virtual void recordFramePreparation(double /*ms*/) { }
  virtual void recordFramePreparation(RenderingCostSample sample) { recordFramePreparation(sample.ui_ms); }
  virtual void invalidateRenderingCostHistory() { }

  // Shows a frame. `info` has the backdrops' layers, which the backend
  // applies; its planes and focus are given only when wantsFrameInfo() says
  // they are used.
  virtual void present(const CellBuffer & frame, const CursorRequest & cursor = {},
                       const std::vector<ImagePlacement> & images = {}, const FrameInfo * info = nullptr) = 0;
  // As present(), but the backend may take what `info` holds instead of copying it (a
  // screen of scrolled planes has a whole frame of cells for each).
  virtual void presentTaking(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & images, FrameInfo && info) {
    present(frame, cursor, images, &info);
  }
  virtual bool wantsFrameInfo() const { return false; }
  // The next frame is drawn in full.
  virtual void redraw() = 0;

  // Frame pacing. The application never schedules a render itself: it calls
  // requestFrame() when its state changed (idempotent; requests made before
  // the frame starts make one frame), and the backend calls the handler when
  // it is time to render the *current* state, on the UI thread, with a time
  // in microseconds: the frame clock's presentation time in a window, the
  // monotonic clock in a terminal. The handler requests an autonomous frame
  // to continue animating. Input/essential requests bypass autonomous skips.
  // Frames are coalesced, never queued. UI thread only.
  using FrameHandler = std::function<void(int64_t frame_time_us)>;
  virtual void requestFrame() = 0;
  // Optional work, coalesced with explicit requests. On graphical hosts
  // it is paced by the physical swap interval; terminals keep their pacer.
  virtual void requestAutonomousFrame() { requestFrame(); }
  virtual void setFrameHandler(FrameHandler handler) = 0;
  // Presentation cadence, independent quality and the backend's diagnostics.
  virtual LinkStatus linkStatus() const { return {}; }
  // Cadence and visual quality are independent policies from the status snapshot.
  RenderingBudget renderingBudget() const {
    const auto status = linkStatus();
    return {status.cadence, qualityBudgetFor(status.quality_level, status.cadence.kind)};
  }
  // The handler is called on the UI thread when cadence, quality or pins change.
  using LinkHandler = std::function<void(const LinkStatus &)>;
  virtual void setLinkHandler(LinkHandler) { }
  // Independent quality and cadence pins; empty returns to automatic policy.
  virtual void setQualityPin(std::optional<QualityLevel>) { }
  virtual void setCadencePin(std::optional<CadenceDivisor>) { }
  // Whether the user selects text with the mouse instead of the application
  // getting the clicks. Application selects in the scene unless the display
  // has its own selection (for example a terminal).
  virtual void setNativeSelection(bool on) { if (selection_handler_) selection_handler_(on); }
  // Puts `text` (UTF-8) on the system clipboard, for a program that selects and copies by itself. A terminal asks its
  // own terminal to (OSC 52, which one may refuse); default no-op.
  virtual void setClipboardText(const std::string &) { }
  // Turns the display's Caps Lock off after a press of the key that the application took as a key (Application does it
  // for a focused widget with Widget::setCapsLockKey()). Default no-op: a terminal is told nothing of the lock and cannot
  // change it, and a Wayland client cannot either.
  virtual void releaseCapsLock() { }
  // Fills the screen with the window (no frame, no title bar) or goes back to its normal size; says whether
  // the display can, which a terminal cannot (its window is the user's to resize). The size reported
  // through the event handler follows once the display has changed.
  virtual bool setFullscreen(bool) { return false; }
  virtual bool fullscreen() const { return false; }
  // How wide `text` is when the display lays it out in `face` (Plane::putText() in a proportional face), in cells
  // and not whole ones: what a wrapping dialog needs to fill its lines. The default is the cells' own width.
  virtual double textWidth(const std::string & text, const TextFace &) const { return utf8::displayWidth(text); }
  // How much of the pointer the application wants reported, for a link that cannot afford all of
  // it: `hover` is motion with no button held (a terminal then asks for drag motion only), `shapes`
  // is the pointer's shape following what it is over. A window ignores both.
  virtual void setPointerDetail(bool /*hover*/, bool /*shapes*/) { }
  // A backend that can fail while it runs (a GPU window whose frames stop reaching the screen) says so here:
  // each distinct message once, however often it recurs, and `fatal` when it cannot go on, after which it shows
  // nothing more. The default never fails.
  using FailureHandler = std::function<void(const std::string & message, bool fatal)>;
  virtual void setFailureHandler(FailureHandler) { }

  // Every event available now, without blocking and without a turn of the loop: for a driver that hands them on itself. What
  // it returns does not go to the event handler.
  virtual std::vector<BackendEvent> poll() = 0;

 protected:
  // How the backend takes part in the loop's wait: prepare(), check() and cancel() of its EventSource. checkWait() may do
  // the display's own input and output, and says whether poll() has something to give; it is called with no waits to ask that
  // again after the platform's handlers have run.
  virtual std::optional<TimePoint> prepareWait(std::vector<Wait> & waits) = 0;
  virtual bool checkWait(std::span<const Wait> waits) = 0;
  virtual void cancelWait() { }

 private:
  friend class Application;
  std::function<void(bool)> selection_handler_;
  class InputSource;
  Connection input_source_;
};

}  // namespace cellui

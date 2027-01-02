#pragma once

#include <cellui/BackendEvent.h>
#include <cellui/BackendRequest.h>
#include <cellui/BackendState.h>
#include <cellui/CellBuffer.h>
#include <cellui/scene/CellGraphicsRenderer.h>
#include <cellui/DisplayInfo.h>
#include <cellui/EventLoop.h>
#include <cellui/Image.h>
#include <cellui/LinkStatus.h>
#include <cellui/PlaneInfo.h>
#include <cellui/RenderingBudget.h>
#include <cellui/TextMeasure.h>
#include <cellui/TextStyle.h>
#include <cellui/Utf8.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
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
//
// An application asks it nothing while it runs: takeState() gives what there is to know once, events (poll()) say what
// changed, and send() takes what the application wants of it. The accessors are for the backend itself, its tests and
// programs that use one without an Application.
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
  // Only backends with a cell Graphics representation provide this.
  virtual CellGraphicsRenderer createCellGraphicsRenderer() const { return {}; }
  virtual int rows() const = 0;
  virtual int cols() const = 0;

  // The loop the application runs on, made by the backend because the platform decides what it waits in. The backend's own
  // input is one source of it.
  virtual EventLoop & eventLoop() = 0;
  // Who takes the events, one at a time and in order; the backend's source is on the loop while there is one. A handler may
  // run the loop (a dialog): the events that follow are then delivered in there, before any newer ones.
  using EventHandler = std::function<void(const BackendEvent &)>;
  void setEventHandler(EventHandler handler);

  // Everything an application keeps of the backend, as it is now. From here on poll() reports every change of the link's
  // status and of full screen.
  BackendState takeState();
  // Does what the message asks. An event tells what came of it.
  void send(const BackendRequest & request);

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
  // Whether the frame presented last reached the screen. One that did not is made again when a frame is next asked for,
  // though nothing has changed.
  virtual bool lastFrameShown() const { return true; }
  // Whether frames are made apart from the application's drawing: it then draws on its own clock and commits, and the
  // frame handler shows what was committed last. Otherwise it draws when the handler is called, as a part of the frame.
  // Asked once.
  virtual bool framesApart() const { return false; }
  // Whether frames are made by a thread of cellui's own (RenderWorker), and so apart from the application's drawing. That thread has
  // everything about showing frames from beginFrames() on: the present calls, redraw(), the frame requests and their handler,
  // the pins, the costs and linkStatus(). The rest stays the application's thread's. Asked once.
  virtual bool framesOnWorker() const { return false; }
  // On the worker's thread, before its first frame: frames are started from `loop` from now on, which the worker runs.
  virtual void beginFrames(EventLoop & /*loop*/) { }
  // On the worker's thread, after its last frame: what was made to show them goes.
  virtual void endFrames() { }
  // On the application's thread, when the worker did not end: it may be inside a driver still, so this object is kept for as
  // long as the process runs. What the person sees of it is to go, by means that do not wait for that thread.
  virtual void leaveBehind() { }
  // The number of the frame shown last, for the events collected from now on (BackendEvent::generation). Any thread.
  void setShownGeneration(uint64_t generation) { shown_generation_.store(generation); }
  // How far apart the way to the display keeps frames like the last, where linkStatus().cadence does not say it: an animation
  // that draws more often does so for nothing. Zero where there is nothing to say.
  virtual std::chrono::steady_clock::duration framePace() const { return {}; }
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
    return renderingBudgetFor(linkStatus());
  }
  // The handler is called on the UI thread when cadence, quality or pins change.
  using LinkHandler = std::function<void(const LinkStatus &)>;
  virtual void setLinkHandler(LinkHandler) { }
  // Independent quality and cadence pins; empty returns to automatic policy.
  virtual void setQualityPin(std::optional<QualityLevel>) { }
  virtual void setCadencePin(std::optional<CadenceDivisor>) { }
  // Whether the user selects text with the mouse instead of the application
  // getting the clicks. Default no-op.
  virtual void setNativeSelection(bool) { }
  // A drag with the left button that begins in `area` reaches the application all the same. Default no-op.
  virtual void setSelectionExclusion(const CellArea &) { }
  // Puts `text` (UTF-8) on the system clipboard, for a program that selects and copies by itself. A terminal asks its
  // own terminal to (OSC 52, which one may refuse); default no-op.
  virtual void setClipboardText(const std::string &) { }
  // Has the input method give up the text it is composing (the field it was shown in has lost the input).
  virtual void clearComposition() { }
  // Turns the display's Caps Lock off after a press of the key that the application took as a key (Application does it
  // for a focused widget with Widget::setCapsLockKey()). Default no-op: a terminal is told nothing of the lock and cannot
  // change it, and a Wayland client cannot either.
  virtual void releaseCapsLock() { }
  // Fills the screen with the window (no frame, no title bar) or goes back to its normal size; says whether
  // the display can (DisplayInfo::fullscreen), which a terminal cannot (its window is the user's to resize). The size reported
  // through the event handler follows once the display has changed.
  virtual bool setFullscreen(bool) { return false; }
  virtual bool fullscreen() const { return false; }
  // What measures text as the display lays it out, for its cells as they are now: a DISPLAY event says to make another.
  // It is the caller's, and used without the backend.
  virtual std::unique_ptr<TextMeasure> makeTextMeasure() const { return std::make_unique<TextMeasure>(); }
  // How much of the pointer the application wants reported, for a link that cannot afford all of
  // it: `hover` is motion with no button held (a terminal then asks for drag motion only), `shapes`
  // is the pointer's shape following what it is over. A window ignores both.
  virtual void setPointerDetail(bool /*hover*/, bool /*shapes*/) { }

  // Every event available now, without blocking and without a turn of the loop: for a driver that hands them on itself. What
  // it returns does not go to the event handler. A DISPLAY event has the display as it is now, and of sizes that follow
  // each other only the last is left.
  std::vector<BackendEvent> poll();

 protected:
  // Every event the display has now, without blocking. A DISPLAY event is given its values by poll().
  virtual std::vector<BackendEvent> readEvents() = 0;
  // For a backend that stamps an event itself (BackendEvent::generation), on the thread that collects it.
  uint64_t shownGeneration() const { return shown_generation_.load(); }
  // An event of the backend's own (a failure), which poll() gives before the display's and which wakes the loop. Any thread.
  void report(BackendEvent event);
  // How the backend takes part in the loop's wait: prepare(), check() and cancel() of its EventSource. checkWait() may do
  // the display's own input and output, and says whether poll() has something to give; it is called with no waits to ask that
  // again after the platform's handlers have run.
  virtual std::optional<TimePoint> prepareWait(std::vector<Wait> & waits) = 0;
  virtual bool checkWait(std::span<const Wait> waits) = 0;
  virtual void cancelWait() { }

 private:
  class InputSource;
  DisplayState displayState() const;
  // Whether poll() has news that is not the display's.
  bool hasNews() const;
  mutable std::mutex reported_mutex_;
  std::vector<BackendEvent> reported_;
  std::atomic<uint64_t> shown_generation_{0};
  // What the application was last told; unset while nobody took the state.
  struct Told {
    std::optional<LinkStatus> link;  // unset where the worker tells of it
    bool fullscreen;
  };
  std::optional<Told> told_;
  Connection input_source_;
};

}  // namespace cellui

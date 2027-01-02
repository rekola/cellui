#pragma once

#include <cellui/Backend.h>
#include <cellui/FrameGate.h>
#include <cellui/PlatformEventLoop.h>
#include <cellui/term/BackdropEmulation.h>

#include <deque>
#include <string>
#include <vector>

namespace cellui::test {

// The backend of a test: it has no screen, tty or window. The frames an
// application presents are kept for the test to read (frame(), text(),
// info()), and the input comes from the test, so what the UI shows can be
// asserted on without a pty or an emulator. Input is queued with the push
// functions and handed to the event handler by the loop's next turn, as a
// session's would be, or taken with poll().
//
// A window backend's features - a pointer, say - join it as that backend's
// interface is defined, so the same tests can run on both.
class TestBackend : public Backend {
 public:
  explicit TestBackend(int rows = 24, int cols = 80, DisplayInfo display = {});
  ~TestBackend() override;
  TestBackend(const TestBackend &) = delete;
  TestBackend & operator=(const TestBackend &) = delete;

  // Backend.
  const DisplayInfo & display() const override { return display_; }
  std::unique_ptr<Charts> createCharts() const override;
  CellGraphicsRenderer createCellGraphicsRenderer() const override;
  int rows() const override { return rows_; }
  int cols() const override { return cols_; }
  EventLoop & eventLoop() override { return loop_; }
  // When a frame the gate holds back may start, so a loop that waits on it (Application::run()) does not sleep past it.
  std::optional<TimePoint> nextDeadline() const { return gate_.deadline(); }
  void present(const CellBuffer & frame, const CursorRequest & cursor = {},
               const std::vector<ImagePlacement> & images = {}, const FrameInfo * info = nullptr) override;
  bool wantsFrameInfo() const override { return true; }
  void redraw() override { redraws_++; }
  // The frames presented from now on do not reach the screen (or do again).
  void loseFrames(bool lose) { losing_ = lose; }
  bool lastFrameShown() const override { return !lost_; }
  // Frames are handed out at the start of the next loop turn, with no
  // minimum interval.
  void requestFrame() override { gate_.request(); }
  void requestAutonomousFrame() override { gate_.requestAutonomous(); }
  void setFrameHandler(FrameHandler handler) override { gate_.setHandler(std::move(handler)); }
  // Frames are made apart from the application's drawing (framesApart()), still on its thread: its steps are paced by its own
  // clock and the frames by the gate. To be said before the application is made.
  void setFramesApart(bool apart) { frames_apart_ = apart; }
  bool framesApart() const override { return frames_apart_; }
  void beginFrames(EventLoop & loop) override;
  void endFrames() override;
  // The gate goes by this clock instead of the system's; the application is given the same one.
  void setClock(std::shared_ptr<UiClock> clock) { clock_ = std::move(clock); }
  // No frame sooner than this after the last (a pacer's rate); a frame held back starts in the first turn after.
  void setMinFrameInterval(std::chrono::microseconds interval) { gate_.setMinInterval(interval); }
  // Shows backdrops as a terminal would (blurred cells or pictures); off,
  // the layers are stacked as they are, and info().backdrops has them.
  void emulateBackdrops(bool on) { emulate_backdrops_ = on; }
  LinkStatus linkStatus() const override { return link_.status(); }
  void setLinkHandler(LinkHandler handler) override { link_.setHandler(std::move(handler)); }
  void setQualityPin(std::optional<QualityLevel> pin) override { link_.pinQuality(pin); }
  void setCadencePin(std::optional<CadenceDivisor> pin) override { link_.pinCadence(pin); gate_.setCadence(link_.status().cadence); }
  // The link is this from now on; the handler is told if its class changed.
  void setLinkStatus(const LinkStatus & status) { link_.set(status); gate_.setCadence(status.cadence); }
  void setNativeSelection(bool on) override { native_selection_ = on; }
  void setSelectionExclusion(const CellArea & area) override { selection_exclusion_ = area; }
  const CellArea & selectionExclusion() const { return selection_exclusion_; }
  void setClipboardText(const std::string & text) override { clipboard_ = text; }
  const std::string & clipboardText() const { return clipboard_; }
  void releaseCapsLock() override { caps_lock_releases_++; }
  void clearComposition() override { compositions_cleared_++; }
  int compositionsCleared() const { return compositions_cleared_; }
  int capsLockReleases() const { return caps_lock_releases_; }
  bool setFullscreen(bool on) override { return fullscreen_ = on, true; }
  bool fullscreen() const override { return fullscreen_; }
  void setPointerDetail(bool hover, bool shapes) override { hover_reported_ = hover, shapes_followed_ = shapes; }
  bool hoverReported() const { return hover_reported_; }
  bool shapesFollowed() const { return shapes_followed_; }
  bool nativeSelection() const { return native_selection_; }

  // The display reports `hdr` from now on (unset: a backend with no HDR
  // path), and the next poll() tells the application so.
  void setHdr(std::optional<HdrInfo> hdr);

  // Input.
  void push(const BackendEvent & event);
  // `mods` are the kMod bits (Input.h).
  void pushKey(int key, unsigned mods = 0, Input::Kind kind = Input::Kind::UNKNOWN) { push(BackendEvent::makeInput(keyInput(key, mods, kind))); }
  // Each character of `text` as a key (UTF-8 aware).
  void pushText(const std::string & text);
  void pushMouse(int y, int x, int key, unsigned mods = 0, Input::Kind kind = Input::Kind::PRESS);
  // The pointer moving to a cell: a drag when a button is held (the dispatcher knows).
  void pushMotion(int y, int x, unsigned mods = 0);
  void pushPaste(const std::string & text);
  // An input method's unfinished text; empty ends it.
  void pushComposition(const std::string & text, int start = 0, int length = 0) { push(BackendEvent::makeComposition(text, start, length)); }
  // The terminal's size changes; the next poll() reports it.
  void resize(int rows, int cols);
  // The window gains or loses the focus.
  void pushWindowFocus(bool focused);
  // The terminal goes away (the end of input).
  void pushEnd();

  // Output.
  size_t frameCount() const { return frames_; }
  size_t redrawCount() const { return redraws_; }
  const CellBuffer & frame() const { return frame_; }
  // The last frame as a display that shows only sRGB draws it: every colour
  // through Color::toSrgb8().
  CellBuffer sdrFrame() const;
  // The last frame's cells as text, one line per row.
  std::string text() const { return frame_.toPlainText(); }
  const CursorRequest & cursor() const { return cursor_; }
  const std::vector<ImagePlacement> & images() const { return images_; }
  const FrameInfo & info() const { return info_; }

 protected:
  std::vector<BackendEvent> readEvents() override;
  std::optional<TimePoint> prepareWait(std::vector<Wait> &) override {
    if (!queue_.empty()) return TimePoint{};
    if (framesOnWorker()) return std::nullopt;  // the gate is the worker's
    const auto due = gate_.deadline();
    return due && clock_ ? std::optional<TimePoint>(loop_.systemTime(*due)) : due;
  }
  bool checkWait(std::span<const Wait>) override { return !queue_.empty(); }

 private:
  PlatformEventLoop loop_;
  FrameGate gate_;
  bool frames_apart_ = false;
  bool losing_ = false, lost_ = false;
  std::shared_ptr<UiClock> clock_;
  LinkMonitor link_{{}, graphicalCadence()};
  Connection frames_hook_, worker_hook_, worker_deadline_;
  DisplayInfo display_;
  int rows_, cols_;
  std::deque<BackendEvent> queue_;
  CellBuffer frame_;
  CursorRequest cursor_;
  std::vector<ImagePlacement> images_;
  FrameInfo info_;
  term::BackdropEmulation backdrops_;
  bool emulate_backdrops_ = false;
  size_t frames_ = 0, redraws_ = 0;
  bool native_selection_ = false;
  CellArea selection_exclusion_;
  std::string clipboard_;
  int caps_lock_releases_ = 0;
  int compositions_cleared_ = 0;
  bool fullscreen_ = false;
  bool hover_reported_ = true, shapes_followed_ = true;
};

}  // namespace cellui::test

#include <limits>
#include <cellui/win32/Window.h>

#include "Painter.h"
#include "WindowThread.h"

#include <cellui/FrameGate.h>
#include <cellui/win32/Win32EventLoop.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <memory>
#include <string_view>
#include <utility>

namespace cellui::win32 {

struct Window::Impl {
  Win32EventLoop loop;
  bool on_worker = false;
  std::unique_ptr<WindowThread> window;  // wakes the loop

  // The application's.
  DisplayInfo display_info;
  int rows = 0, cols = 0;
  std::string font;
  double font_points = 0;
  UINT dpi = 96;
  void follow(const WindowState & state);

  // The rest is the frames'.
  Window * owner = nullptr;
  std::unique_ptr<Painter> painter;
  FrameGate gate;
  LinkMonitor link{{}, graphicalCadence()};
  std::optional<RenderingCostSample> next_preparation;
  WindowState seen;
  std::vector<CursorArea> told_cursors;
  Connection frames_hook, frames_deadline;
  // The last frame has to be drawn again: it was covered, the window has another size, or it did not get there.
  bool repaint = false;
  std::optional<TimePoint> retry_at;
  int failures = 0;
  bool shown = true;
  std::function<void()> in_paint;
  std::atomic<size_t> painted = 0;
  static constexpr int kMaxFailures = 5;

  void followWindow();
  void followOutput();
  void frameTurn();
  void show();
  std::optional<TimePoint> repaintDue() const;
  std::optional<TimePoint> nextDeadline() const;
};

void Window::Impl::follow(const WindowState & state) {
  rows = state.rows();
  cols = state.cols();
  dpi = state.dpi;
  display_info.cell_px_height = state.cell.height;
  display_info.cell_px_width = state.cell.width;
  display_info.display_scale = state.scale();
  display_info.default_fg = state.fg;
  display_info.default_bg = state.bg;
}

void Window::Impl::followOutput() {
  next_preparation.reset();
  link.invalidateRenderingCostHistory();
  link.setDescription(refreshRateText(seen.refresh_hz, false));
  link.setGraphicalRefresh(seen.refresh_hz, seen.refresh_hz > 0 ? RefreshSource::MODE : RefreshSource::UNKNOWN);
  gate.setCadence(link.status().cadence);
  gate.resetPhase();
}

void Window::Impl::followWindow() {
  const auto news = window->takeForFrames();
  if (!news) return;
  const WindowState before = std::exchange(seen, news->state);
  painter->follow(seen);
  if (seen.output != before.output) followOutput();
  if (seen.visible != before.visible) gate.resetPhase();
  // The application's next frame, if the grid changed, replaces it.
  repaint |= news->exposed || seen.width != before.width || seen.height != before.height || seen.dpi != before.dpi || seen.fg != before.fg || seen.bg != before.bg;
}

// Not more often than any other frame.
std::optional<Backend::TimePoint> Window::Impl::repaintDue() const {
  if (!repaint) return std::nullopt;
  return std::max(gate.nextSubmissionTime().value_or(TimePoint{}), retry_at.value_or(TimePoint{}));
}

std::optional<Backend::TimePoint> Window::Impl::nextDeadline() const {
  const auto frame = gate.deadline(), again = repaintDue();
  return frame && again ? std::min(*frame, *again) : frame ? frame : again;
}

void Window::Impl::frameTurn() {
  followWindow();
  gate.run(FrameGate::Clock::now());
  const auto now = FrameGate::Clock::now();
  if (const auto due = repaintDue(); due && *due <= now) {
    gate.submitted(now);
    show();
  }
}

void Window::Impl::show() {
  repaint = false;
  retry_at.reset();
  // A window that is seen again says it is exposed.
  if (!seen.visible) return;
  if (in_paint) in_paint();
  shown = painter->paint();
  if (shown) {
    painted++;
    failures = 0;
    window->frameShown();
  } else if (++failures < kMaxFailures) {
    repaint = true;
    retry_at = FrameGate::Clock::now() + std::chrono::milliseconds(16);
  } else if (failures == kMaxFailures) {
    owner->report(BackendEvent::makeFailure("Direct2D cannot draw into the window", false));
  }
}

std::unique_ptr<Window> Window::open(const WindowOptions & options, std::string * error) {
  std::unique_ptr<Window> w(new Window());
  Impl & impl = *w->impl_;
  impl.owner = w.get();
  const char * worker = std::getenv("CELLUI_WIN32_WORKER");
  impl.on_worker = options.may_use_worker && !(worker && std::string_view(worker) == "0");
  impl.window = WindowThread::start(options, impl.loop, [self = w.get()] { return self->shownGeneration(); }, error);
  if (!impl.window) return nullptr;
  impl.window->take(impl.seen);
  impl.follow(impl.seen);
  impl.font = options.font;
  impl.font_points = options.font_points;
  impl.painter = Painter::create(impl.window->hwnd(), options.font, options.font_points, impl.seen);
  if (!impl.painter) {
    if (error) *error = "Direct2D or the font is not available";
    return nullptr;
  }
  impl.followOutput();
  DisplayInfo & info = impl.display_info;
  info.pictures = true;
  info.smooth_scroll = true;
  info.proportional_text = true;
  info.max_font_scale = std::numeric_limits<double>::infinity();  // what is outside the box or the screen is not drawn
  info.frosted_popups = true;
  info.keymap_profile = KeymapProfile::DESKTOP;
  info.escape_as_meta = false;
  info.key_release = true;
  info.precise_mouse = true;
  info.hover = true;
  info.fullscreen = true;
  if (!impl.on_worker) impl.frames_hook = impl.loop.onFrame([&impl] { impl.frameTurn(); });
  impl.window->show();
  return w;
}

Window::Window() : impl_(new Impl) { }

Window::~Window() {
  // A worker has let go of it in endFrames().
  impl_->painter.reset();
  impl_->window.reset();
}

const DisplayInfo & Window::display() const { return impl_->display_info; }
std::unique_ptr<TextMeasure> Window::makeTextMeasure() const {
  return textFormatsMeasure(impl_->font, impl_->font_points, impl_->dpi, impl_->display_info.cell_px_width);
}
int Window::rows() const { return impl_->rows; }
int Window::cols() const { return impl_->cols; }
EventLoop & Window::eventLoop() { return impl_->loop; }
void * Window::nativeHandle() const { return impl_->window->hwnd(); }

std::vector<BackendEvent> Window::readEvents() {
  WindowState state;
  std::vector<BackendEvent> events = impl_->window->take(state);
  impl_->follow(state);
  return events;
}

std::optional<Backend::TimePoint> Window::prepareWait(std::vector<Wait> &) {
  if (impl_->window->hasEvents()) return TimePoint{};
  return impl_->on_worker ? std::nullopt : impl_->nextDeadline();
}

bool Window::checkWait(std::span<const Wait>) { return impl_->window->hasEvents(); }

void Window::setClipboardText(const std::string & text) { impl_->window->setClipboardText(text); }

bool Window::setFullscreen(bool on) {
  impl_->window->setFullscreen(on);
  return true;
}

bool Window::fullscreen() const { return impl_->window->fullscreen(); }

bool Window::framesApart() const { return impl_->on_worker; }
bool Window::framesOnWorker() const { return impl_->on_worker; }

void Window::beginFrames(EventLoop & loop) {
  // Ends the wait of the worker's loop when a frame may start.
  struct Deadline final : EventSource {
    const Impl & impl;
    explicit Deadline(const Impl & i) : impl(i) { }
    std::optional<TimePoint> prepare(std::vector<Wait> &) override { return impl.nextDeadline(); }
    bool check(std::span<const Wait>) override { return false; }
    void dispatch() override { }
  };
  impl_->window->setFramesLoop(&loop);
  impl_->frames_deadline = loop.add(std::make_shared<Deadline>(*impl_));
  impl_->frames_hook = loop.onFrame([this] { impl_->frameTurn(); });
}

void Window::endFrames() {
  impl_->window->setFramesLoop(nullptr);
  impl_->frames_hook.disconnect();
  impl_->frames_deadline.disconnect();
  impl_->painter.reset();
}

void Window::leaveBehind() { impl_->window->hide(); }

void Window::requestFrame() { impl_->gate.request(); }
void Window::requestAutonomousFrame() { impl_->gate.requestAutonomous(); }
void Window::setFrameHandler(FrameHandler handler) { impl_->gate.setHandler(std::move(handler)); }
LinkStatus Window::linkStatus() const { return impl_->link.status(); }
void Window::setLinkHandler(LinkHandler handler) { impl_->link.setHandler(std::move(handler)); }
void Window::setQualityPin(std::optional<QualityLevel> pin) { impl_->link.pinQuality(pin); }
void Window::setCadencePin(std::optional<CadenceDivisor> pin) {
  impl_->link.pinCadence(pin);
  impl_->gate.setCadence(impl_->link.status().cadence);
}

void Window::recordFramePreparation(double ms) { recordFramePreparation(RenderingCostSample{ms, std::nullopt}); }
void Window::recordFramePreparation(RenderingCostSample sample) { impl_->next_preparation = sample; }
void Window::invalidateRenderingCostHistory() {
  impl_->next_preparation.reset();
  impl_->link.invalidateRenderingCostHistory();
}

void Window::present(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & images, const FrameInfo * info) {
  Impl & i = *impl_;
  const auto start = FrameGate::Clock::now();
  auto prep = std::exchange(i.next_preparation, std::nullopt);
  i.painter->setFrame(frame, cursor, images, info);
  if (info && info->mouse_cursors != i.told_cursors) {
    i.told_cursors = info->mouse_cursors;
    i.window->setCursors(i.told_cursors);
  }
  if (prep) {
    const auto now = FrameGate::Clock::now();
    // Direct2D EndDraw may wait for GPU/compositor work. Only the known
    // preparation/copy phase is evidence until finer timing is available.
    prep->ui_ms += std::chrono::duration<double, std::milli>(now - start).count();
    i.link.observeRenderingCost(now, *prep);
    i.gate.setCadence(i.link.status().cadence);
  }
  i.failures = 0;  // a new frame has its own tries
  i.show();
}

void Window::setInPaint(std::function<void()> in_paint) { impl_->in_paint = std::move(in_paint); }
size_t Window::paintCount() const { return impl_->painted; }
MouseCursor Window::shownCursor() const { return impl_->window->shownCursor(); }

bool Window::lastFrameShown() const { return impl_->shown; }

void Window::redraw() {
  impl_->painter->forgetPictures();
  impl_->repaint = true;
}

}  // namespace cellui::win32

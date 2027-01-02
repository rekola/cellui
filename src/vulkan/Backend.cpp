#include "Backend.h"

#include "TextRunRasterizer.h"

#include <limits>
#include <cmath>
#include <algorithm>
#include <utility>

namespace cellui::vulkan {

namespace {

// NVIDIA's own driver reads the display server's connection in ways of its own, and whether it holds up another thread that
// reads it has not been tried.
bool triedWithWorker(const Device & device) { return device.driverId() != VK_DRIVER_ID_NVIDIA_PROPRIETARY; }

}  // namespace

std::unique_ptr<Backend> Backend::create(std::unique_ptr<Host> host, bool allow_cpu, std::string * error, Frames frames) {
  std::unique_ptr<Backend> backend(new Backend);
  backend->host_ = std::move(host);
  if (!backend->host_->surface()) backend->link_ = LinkMonitor{};
  backend->device_ = Device::create(allow_cpu, error, backend->host_->surface());
  if (!backend->device_) return nullptr;
  backend->renderer_ = Renderer::create(*backend->device_, error);
  if (!backend->renderer_) return nullptr;
  backend->on_worker_ = frames != Frames::WITH_APPLICATION && backend->host_->canUseWorker() &&
                        (frames == Frames::ON_WORKER_ALWAYS || triedWithWorker(*backend->device_));
  if (!backend->host_->attach(*backend->device_, *backend->renderer_, backend->on_worker_, error)) return nullptr;
  if (backend->host_->surface()) backend->renderer_->enableCostTiming();
  if (!backend->on_worker_) backend->frames_hook_ = backend->host_->eventLoop().onFrame([self = backend.get()] { self->frameTurn(); });
  backend->refreshDisplay();
  backend->display_.hdr = backend->host_->hdr();
  backend->refreshFrames();
  backend->host_->takeOutputChanged();  // the initial profile is already reported
  backend->start_ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - backend->device_->instanceInfo().started).count();
  backend->description_ = backend->describe();
  return backend;
}

Backend::~Backend() { release(); }

void Backend::release() {
  if (!device_) return;
  // The GPU is done with everything before the pieces go.
  device_->waitIdle(nullptr);
  scene_ = Image();
  host_->endFrames();
  renderer_.reset();
  device_.reset();
}

void Backend::beginFrames(EventLoop & loop) {
  // Ends the wait of the worker's loop when a frame may start.
  struct Deadline final : EventSource {
    const Backend & backend;
    explicit Deadline(const Backend & b) : backend(b) { }
    std::optional<TimePoint> prepare(std::vector<Wait> &) override { return backend.nextDeadline(); }
    bool check(std::span<const Wait>) override { return false; }
    void dispatch() override { }
  };
  {
    std::lock_guard<std::mutex> lock(mutex_);
    frames_loop_ = &loop;
  }
  host_->beginFrames(loop);
  frames_deadline_ = loop.add(std::make_shared<Deadline>(*this));
  frames_hook_ = loop.onFrame([this] {
    followWindow();
    frameTurn();
  });
  followWindow();
}

void Backend::endFrames() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    frames_loop_ = nullptr;
  }
  frames_hook_.disconnect();
  frames_deadline_.disconnect();
  // Here and not in the destructor: a driver that hangs then hangs a thread that can be left behind.
  release();
}

void Backend::frameTurn() {
  if (host_->waitsForDisplay()) return;
  if (auto feedback = host_->presentationTiming()) gate_.observePresentation(feedback->presented, feedback->physical_period);
  const FrameGate::TimePoint now = FrameGate::Clock::now();
  shown_in_gate_ = false;
  gate_.run(now);
  if (shown_in_gate_) measureFrame(now);
  retryShow(now);
  if (host_->takeOutputChanged()) {
    refreshFrames();
    tellOutput();
  }
}

std::string Backend::describe() const {
  const DeviceInfo & info = device_->info();
  std::string text = "Vulkan " + std::to_string(VK_API_VERSION_MAJOR(info.api_version)) + "." + std::to_string(VK_API_VERSION_MINOR(info.api_version)) +
                     "." + std::to_string(VK_API_VERSION_PATCH(info.api_version)) + " on " + info.name;
  if (!info.driver.empty()) text += ", driver " + info.driver;
  if (const std::string system = host_->windowSystem(); !system.empty()) text += ", " + system;
  if (on_worker_) text += ", frames on a thread of their own";
  const std::vector<std::string> & others = device_->otherDevices();
  for (size_t i = 0; i < others.size(); i++) text += (i ? ", " : "; not used: ") + others[i];
  const auto ms = [](double t) { return std::to_string(std::llround(t)) + " ms"; };
  return text + "; GPUs found in " + ms(device_->instanceInfo().devices_ms) + ", ready in " + ms(start_ms_);
}

void Backend::refreshFrames() {
  renderer_->clearBackdropCache();
  const HostMetrics m = host_->frameMetrics();
  if (host_->surface()) {
    const double hz = host_->refreshHz();
    link_.setDescription(refreshRateText(hz, false, frame_rate_.rate()));
    link_.setGraphicalRefresh(hz, hz > 0 ? RefreshSource::MODE : RefreshSource::UNKNOWN);
    gate_.setCadence(link_.status().cadence);
  }
  params_.cell_w = m.cell_w;
  params_.cell_h = m.cell_h;
  params_.default_fg = m.default_fg;
  params_.default_bg = m.default_bg;
  params_.display_scale = m.scale;
}

// But for HDR, which is known once there is an output (tellOutput()).
void Backend::refreshDisplay() {
  const HostMetrics m = host_->metrics();
  display_.cell_px_width = m.cell_w;
  display_.cell_px_height = m.cell_h;
  display_.display_scale = m.scale;
  display_.default_fg = m.default_fg;
  display_.default_bg = m.default_bg;
  display_.pictures = true;
  display_.hdr_pictures = true;
  display_.smooth_scroll = true;
  display_.cell_borders = true;
  display_.proportional_text = true;
  display_.max_font_scale = std::numeric_limits<double>::infinity();  // what is outside the box or the screen is not drawn
  display_.frosted_popups = true;
  display_.caps_lock_key = true;
  display_.keymap_profile = KeymapProfile::DESKTOP;
  display_.escape_as_meta = false;
  display_.key_release = true;
  display_.precise_mouse = true;
  display_.hover = true;
  display_.drag_drop = true;
  display_.toolkit_selection = true;
  display_.fullscreen = host_->canFullscreen();
}

std::vector<BackendEvent> Backend::readEvents() {
  std::vector<BackendEvent> events = host_->poll();
  const auto has = [&events](BackendEvent::Type type) {
    return std::any_of(events.begin(), events.end(), [type](const BackendEvent & e) { return e.type == type; });
  };
  const bool resized = has(BackendEvent::Type::RESIZE), display = has(BackendEvent::Type::DISPLAY);
  if (resized || display) refreshDisplay();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for_frames_.resized |= resized;
    for_frames_.display |= display;
    if (frames_loop_ && (resized || display || host_->hasWindowNews())) frames_loop_->wake();
  }
  if (!on_worker_) followWindow();
  FromFrames news;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    news = std::exchange(from_frames_, {});
  }
  if (news.output) {
    display_.hdr = *news.output;
    if (!display) events.push_back(BackendEvent::makeDisplay());
  }
  if (news.text) host_->setTextCursor(news.text->visible, news.text->row, news.text->col);
  if (news.cursors) host_->setMouseCursors(*news.cursors);
  return events;
}

void Backend::followWindow() {
  ForFrames news;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    news = std::exchange(for_frames_, {});
  }
  if (dead_) return;
  std::string why;
  const Host::OutputReady output = host_->updateOutput(&why);
  if (output == Host::OutputReady::FAILED || output == Host::OutputReady::LOST) {
    error_ = std::move(why);
    fail(output == Host::OutputReady::LOST);
  }
  bool changed = host_->takeOutputChanged();
  if (news.display || changed) gate_.resetPhase();
  if (news.resized || news.display || changed) {
    invalidateRenderingCostHistory();
    refreshFrames();
    told_text_.reset();  // the same cell is at another place now
  }
  // A window that was resized, restored or exposed shows the last scene again at once; the application's next
  // frame, if the grid changed, replaces it.
  if (host_->takeRepaint() && scene_ && !dead_ && output == Host::OutputReady::READY) {
    retries_ = 0;
    gate_.resetPhase();
    submitScene();
    // Acquiring the retained frame may itself have installed a different output.
    if (host_->takeOutputChanged()) {
      changed = true;
      refreshFrames();
    }
  }
  if (changed) tellOutput();
}

void Backend::tellOutput() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    from_frames_.output = host_->hdr();
  }
  host_->eventLoop().wake();
}

void Backend::tellPlaces(const CursorRequest & cursor, const FrameInfo * info) {
  const TextPlace text{cursor.visible || cursor.takes_text, cursor.y, cursor.x};
  if (!on_worker_) {
    host_->setTextCursor(text.visible, text.row, text.col);
    if (info) host_->setMouseCursors(info->mouse_cursors);
    return;
  }
  // The application is woken only for what is new to it, not by each frame.
  const bool moved = told_text_ != text, shapes = info && told_cursors_ != info->mouse_cursors;
  if (!moved && !shapes) return;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (moved) from_frames_.text = told_text_ = text;
    if (shapes) from_frames_.cursors = told_cursors_ = info->mouse_cursors;
  }
  host_->eventLoop().wake();
}

bool Backend::framesHaveNews() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return from_frames_.output || from_frames_.text || from_frames_.cursors;
}

// There is no frame clock to tick when nothing is drawn, so the ticks the meter needs are made up: a frame that no other
// was waiting for lasted until the display's next refresh, or until it was done if that is later.
void Backend::measureFrame(FrameGate::TimePoint start) {
  using namespace std::chrono;
  constexpr auto kPause = milliseconds(250);
  auto us = [](FrameGate::TimePoint at) { return duration_cast<microseconds>(at.time_since_epoch()).count(); };
  const double hz = host_->refreshHz();
  if (last_shown_ && !last_shown_->more) {
    const auto refresh = duration_cast<FrameGate::Clock::duration>(duration<double>(1.0 / (hz > 0 ? hz : 60.0)));
    const auto until = std::max(last_shown_->end, last_shown_->start + refresh);
    if (until < start) frame_rate_.tick(us(until), false);
    if (start - last_shown_->start > kPause) frame_rate_.pause();
  }
  frame_rate_.tick(us(start), true);
  last_shown_ = ShownFrame{start, FrameGate::Clock::now(), gate_.dirty()};
  // A reading a second of running time.
  const int64_t running = frame_rate_.runningUs();
  if (running - rate_told_us_ < 1'000'000) return;
  const auto fps = frame_rate_.rate();
  if (!fps) return;
  rate_told_us_ = running;
  link_.setDescription(refreshRateText(hz, false, fps), true);
}

std::optional<Backend::TimePoint> Backend::nextDeadline() const {
  if (host_->waitsForDisplay()) return std::nullopt;
  std::optional<TimePoint> at = gate_.deadline();
  if (retry_at_ && (!at || *retry_at_ < *at)) at = *retry_at_;
  return at;
}

std::optional<Backend::TimePoint> Backend::prepareWait(std::vector<Wait> & waits) {
  const auto host = host_->prepareWait(waits);
  if (framesHaveNews()) return TimePoint{};
  if (on_worker_) return host;
  const auto frame = nextDeadline();
  return host && frame ? std::min(*host, *frame) : host ? host : frame;
}

bool Backend::checkWait(std::span<const Wait> waits) {
  const bool window = host_->checkWait(waits);
  return window || framesHaveNews();
}

void Backend::retryShow(FrameGate::TimePoint now) {
  if (!retry_at_ || now < *retry_at_ || !scene_ || dead_) return;
  retry_at_.reset();
  submitScene();
}

// Says a failure once however often it recurs; a run of them is more than the screen can be expected to recover from.
void Backend::fail(bool fatal) {
  if (++failures_ >= kMaxFailures) {
    fatal = true;
    error_ += " (" + std::to_string(failures_) + " frames in a row)";
  }
  if (fatal) dead_ = true;
  if (fatal ? reported_fatal_ : error_ == reported_) return;
  reported_ = error_;
  reported_fatal_ |= fatal;
  report(BackendEvent::makeFailure(error_, fatal));
}

// Retained-scene repaints and retries cannot bypass the refresh bound.
bool Backend::submitScene() {
  const auto now = FrameGate::Clock::now();
  if (!gate_.canSubmit(now)) {
    // Retry at the hard gate's actual next deadline, rather than spin.
    const auto due = gate_.nextSubmissionTime().value_or(now);
    if (!retry_at_ || *retry_at_ < due) retry_at_ = due;
    return false;
  }
  gate_.submitted(now);
  return showScene();
}

bool Backend::showScene() {
  bool retry = false;
  switch (host_->show(*renderer_, scene_, &error_, &retry)) {
    case Host::Shown::SHOWN:
      last_shown_ok_ = true;
      error_.clear();
      failures_ = 0;
      retries_ = 0;
      retry_at_.reset();
      reported_.clear();
      return true;
    case Host::Shown::SKIPPED:
      // Nothing is wrong: a minimised window waits for its size, a surface out of date for another try.
      if (retry && retries_ < kMaxRetries) {
        retries_++;
        retry_at_ = FrameGate::Clock::now() + std::chrono::milliseconds(16);
      } else {
        retry_at_.reset();
      }
      return false;
    case Host::Shown::FAILED: fail(false); return false;
    case Host::Shown::LOST: fail(true); return false;
  }
  return false;
}

void Backend::present(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & images, const FrameInfo * info) {
  auto prep = std::exchange(next_preparation_, std::nullopt);
  error_.clear();
  last_shown_ok_ = false;
  retries_ = 0;  // a new frame has its own tries
  retry_at_.reset();
  if (dead_) {
    error_ = "the Vulkan backend has stopped showing frames";
    return;
  }
  tellPlaces(cursor, info);
  if (!scene_ || scene_.width() != static_cast<uint32_t>(frame.cols() * params_.cell_w) || scene_.height() != static_cast<uint32_t>(frame.rows() * params_.cell_h)) {
    if (scene_) device_->waitIdle(nullptr);  // the last frame shown may still be read from it
    scene_ = renderer_->makeTarget(frame.rows(), frame.cols(), params_, &error_);
    if (!scene_) {
      fail(false);
      return;
    }
  }
  params_.freeze_backdrops = renderingBudget().quality.backdrop_mode == BackdropMode::STATIC;
  params_.caret = cursor.visible ? std::optional<CaretCell>(CaretCell{cursor.y, cursor.x}) : std::nullopt;
  static const FrameInfo none;
  if (!renderer_->render(frame, params_, images, info ? *info : none, scene_, &error_)) {
    fail(false);
    return;
  }
  // Only the frame built in this gate dispatch uses its target. Retries
  // and explicit repaint of the old scene must never wait for it.
  host_->setPresentationTarget(gate_.presentationTarget());
  const auto scene_gpu_ms = renderer_->lastSceneGpuMs();
  if (showScene()) {
    frames_++;
    shown_in_gate_ = true;
  }
  host_->setPresentationTarget(std::nullopt);
  // The scene query ends before any swapchain acquisition/present, and
  // preparation stopped before render submission. Never time showScene().
  if (prep) {
    prep->gpu_ms = scene_gpu_ms;
    link_.observeRenderingCost(FrameGate::Clock::now(), *prep);
    gate_.setCadence(link_.status().cadence);
  }
}

std::unique_ptr<TextMeasure> Backend::makeTextMeasure() const {
  return canvasTextMeasure(display_.cell_px_width, display_.cell_px_height, params_.proportional_family, params_.family, display_.display_scale);
}

}  // namespace cellui::vulkan

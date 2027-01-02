#include <cellui/Backend.h>
#include <cellui/Charts.h>

#include <deque>
#include <utility>

namespace cellui {

class Backend::InputSource final : public EventSource {
 public:
  InputSource(Backend & backend, EventHandler handler) : backend_(backend), handler_(std::move(handler)) { }
  std::optional<TimePoint> prepare(std::vector<Wait> & waits) override {
    const auto due = backend_.prepareWait(waits);
    return queue_.empty() && !backend_.hasNews() ? due : TimePoint{};
  }
  bool check(std::span<const Wait> waits) override { return backend_.checkWait(waits) || backend_.hasNews() || !queue_.empty(); }
  void cancel() override { backend_.cancelWait(); }
  bool pending() const override { return !queue_.empty() || backend_.hasNews() || backend_.checkWait({}); }
  // The queue is the source's and not the call's: a dialog that an event opens takes the ones behind it from here.
  void dispatch() override {
    for (BackendEvent & event : backend_.poll()) queue_.push_back(std::move(event));
    EventLoop & loop = backend_.eventLoop();
    while (!queue_.empty()) {
      const BackendEvent event = std::move(queue_.front());
      queue_.pop_front();
      const bool ending = loop.quitting();
      handler_(event);
      // It closed the dialog: what follows is for the run outside.
      if (!ending && loop.quitting()) break;
    }
  }
  bool reentrant() const override { return true; }

 private:
  Backend & backend_;
  EventHandler handler_;
  std::deque<BackendEvent> queue_;
};

void Backend::setEventHandler(EventHandler handler) {
  input_source_.disconnect();
  if (handler) input_source_ = eventLoop().add(std::make_shared<InputSource>(*this, std::move(handler)));
}

DisplayState Backend::displayState() const {
  return {display(), rows(), cols(), makeTextMeasure(), createCharts()};
}

BackendState Backend::takeState() {
  const LinkStatus link = linkStatus();
  told_ = Told{framesOnWorker() ? std::nullopt : std::optional(link), fullscreen()};
  return {displayState(), link, told_->fullscreen, wantsFrameInfo(), framesApart(), framesOnWorker()};
}

bool Backend::hasNews() const {
  {
    std::lock_guard<std::mutex> lock(reported_mutex_);
    if (!reported_.empty()) return true;
  }
  return told_ && (told_->fullscreen != fullscreen() || (told_->link && *told_->link != linkStatus()));
}

void Backend::report(BackendEvent event) {
  {
    std::lock_guard<std::mutex> lock(reported_mutex_);
    reported_.push_back(std::move(event));
  }
  eventLoop().wake();
}

std::vector<BackendEvent> Backend::poll() {
  std::vector<BackendEvent> read = readEvents();
  std::vector<BackendEvent> events;
  {
    std::lock_guard<std::mutex> lock(reported_mutex_);
    events.swap(reported_);
  }
  std::shared_ptr<const DisplayState> display;
  for (BackendEvent & event : read) {
    if (event.type == BackendEvent::Type::DISPLAY) {
      if (!display) display = std::make_shared<const DisplayState>(displayState());
      event.display = display;
    }
    if (event.type == BackendEvent::Type::RESIZE && !events.empty() && events.back().type == BackendEvent::Type::RESIZE) events.back() = std::move(event);
    else events.push_back(std::move(event));
  }
  if (told_) {
    if (told_->link) {
      if (LinkStatus link = linkStatus(); link != *told_->link) {
        told_->link = link;
        events.push_back(BackendEvent::makeLink(std::move(link)));
      }
    }
    if (const bool on = fullscreen(); on != told_->fullscreen) {
      told_->fullscreen = on;
      events.push_back(BackendEvent::makeFullscreen(on));
    }
  }
  for (BackendEvent & event : events) if (!event.generation) event.generation = shown_generation_.load();
  return events;
}

void Backend::send(const BackendRequest & request) {
  struct Visitor {
    Backend & b;
    void operator()(const SetClipboardText & r) { b.setClipboardText(r.text); }
    void operator()(const SetFullscreen & r) { b.setFullscreen(r.on); }
    void operator()(const SetNativeSelection & r) { b.setNativeSelection(r.on); }
    void operator()(const SetSelectionExclusion & r) { b.setSelectionExclusion(r.area); }
    void operator()(const SetPointerDetail & r) { b.setPointerDetail(r.hover, r.shapes); }
    void operator()(const SetQualityPin & r) { b.setQualityPin(r.pin); }
    void operator()(const SetCadencePin & r) { b.setCadencePin(r.pin); }
    void operator()(const ClearComposition &) { b.clearComposition(); }
    void operator()(const ReleaseCapsLock &) { b.releaseCapsLock(); }
    void operator()(const RedrawScreen &) { b.redraw(); }
    void operator()(const ForgetRenderingCosts &) { b.invalidateRenderingCostHistory(); }
  };
  std::visit(Visitor{*this}, request);
}

}  // namespace cellui

#include <cellui/Backend.h>

#include <deque>
#include <utility>

namespace cellui {

class Backend::InputSource final : public EventSource {
 public:
  InputSource(Backend & backend, EventHandler handler) : backend_(backend), handler_(std::move(handler)) { }
  std::optional<TimePoint> prepare(std::vector<Wait> & waits) override {
    const auto due = backend_.prepareWait(waits);
    return queue_.empty() ? due : TimePoint{};
  }
  bool check(std::span<const Wait> waits) override { return backend_.checkWait(waits) || !queue_.empty(); }
  void cancel() override { backend_.cancelWait(); }
  bool pending() const override { return !queue_.empty() || backend_.checkWait({}); }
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

}  // namespace cellui

#pragma once

#include <functional>
#include <memory>
#include <mutex>

namespace cellui {

// What a worker thread changes the UI with: `post(fn)` from any thread runs `fn` once on the UI thread, in a loop
// turn, and then a frame is asked for, so `fn` may change widgets freely and need not know about frames or the
// loop. Copyable, valid for as long as anyone holds it; once the application is gone `post()` returns false and
// `fn` is dropped without running. A default one does nothing (headless programs). Application::uiPoster().
class UiPoster {
 public:
  UiPoster() = default;

  // Any thread. False when `fn` will not run (no application any more, or a high-water mark of the inbox).
  bool post(std::function<void()> fn) const {
    if (!state_) return false;
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->sink && state_->sink(std::move(fn));
  }
  explicit operator bool() const { return static_cast<bool>(state_); }

 private:
  friend class Application;
  struct State {
    std::mutex mutex;  // held while the application's inbox is used and while it goes
    std::function<bool(std::function<void()>)> sink;
  };
  explicit UiPoster(std::shared_ptr<State> state) : state_(std::move(state)) { }
  std::shared_ptr<State> state_;
};

}  // namespace cellui

#include "RenderWorker.h"

#include "FrameRenderer.h"

#include <cellui/FrameRequest.h>
#include <cellui/PlatformEventLoop.h>
#include <cellui/StageStats.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <utility>
#include <variant>

#ifndef _WIN32
#include <signal.h>
#endif

namespace cellui {

namespace {

// Signals go to the threads there were before: their handlers are written for the application's. Those that a fault raises
// stay with the thread that made it.
class SignalsBlocked {
 public:
#ifdef _WIN32
  SignalsBlocked() { }
#else
  SignalsBlocked() {
    sigset_t all;
    sigfillset(&all);
    for (const int fault : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT, SIGTRAP, SIGSYS}) sigdelset(&all, fault);
    pthread_sigmask(SIG_SETMASK, &all, &before_);
  }
  ~SignalsBlocked() { pthread_sigmask(SIG_SETMASK, &before_, nullptr); }

 private:
  sigset_t before_;
#endif
};

}  // namespace

// What both threads use; the thread has a hold of its own on it.
struct RenderWorker::State {
  State(Backend & b, scene::FrameSource s, std::shared_ptr<FrameFeedback> f, std::function<void()> n)
    : backend(b), scene(std::move(s)), feedback(std::move(f)), news(std::move(n)), writers(loop, [this] { backend.requestAutonomousFrame(); }) { }

  Backend & backend;
  scene::FrameSource scene;
  std::shared_ptr<FrameFeedback> feedback;
  PlatformEventLoop loop;  // the thread's, but for wake()

  std::mutex mutex;
  std::condition_variable ended_changed;
  std::function<void()> news;  // empty once the application has gone
  // To the thread, the last of each kind.
  bool urgent = false, autonomous = false, forced = false, stopping = false;
  std::optional<TimePoint> committed;
  std::array<std::optional<BackendRequest>, std::variant_size_v<BackendRequest>> requests;
  // From it.
  std::optional<LinkStatus> link;
  std::optional<TimePoint> frame_since;
  bool tell_when_done = false;
  bool ended = false;

  FrameRequests writers;

  void tell() {
    std::lock_guard<std::mutex> lock(mutex);
    if (news) news();
  }
};

RenderWorker::RenderWorker(Backend & backend, scene::FrameSource scene, std::shared_ptr<FrameFeedback> feedback, std::function<void()> news)
  : state_(std::make_shared<State>(backend, std::move(scene), std::move(feedback), std::move(news))) {
  const SignalsBlocked blocked;  // a thread begins with its maker's mask
  thread_ = std::thread([state = state_] { main(state); });
}

RenderWorker::~RenderWorker() { stop(); }

void RenderWorker::main(const std::shared_ptr<State> & state) {
  State & s = *state;
  StageStats::markRenderThread();
  {
    FrameRenderer renderer(s.scene, s.backend, s.feedback);
    s.backend.setFrameHandler([&](int64_t frame_time_us) {
      {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.stopping) return;
        s.frame_since = std::chrono::steady_clock::now();
      }
      renderer.render(frame_time_us);
      bool tell = false;
      {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.frame_since.reset();
        tell = std::exchange(s.tell_when_done, false);
      }
      if (tell) s.tell();
    });
    s.backend.beginFrames(s.loop);
    LinkStatus told = s.backend.linkStatus();
    // After the backend's turn and before the wait, which may be a long one.
    auto tell_link = s.loop.onFrame([&] {
      LinkStatus link = s.backend.linkStatus();
      if (link == told) return;
      told = link;
      {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.link = std::move(link);
      }
      s.tell();
    });
    for (;;) {
      std::array<std::optional<BackendRequest>, std::variant_size_v<BackendRequest>> requests;
      bool urgent = false, autonomous = false;
      {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.stopping) break;
        urgent = std::exchange(s.urgent, false);
        autonomous = std::exchange(s.autonomous, false);
        if (std::exchange(s.forced, false)) renderer.force();
        if (const auto at = std::exchange(s.committed, std::nullopt)) renderer.committed(*at);
        requests.swap(s.requests);
      }
      for (const auto & request : requests) if (request) s.backend.send(*request);
      if (urgent) s.backend.requestFrame();
      else if (autonomous) s.backend.requestAutonomousFrame();
      s.loop.iterate(true);
    }
    tell_link.disconnect();
    s.backend.endFrames();
    s.backend.setFrameHandler({});
  }
  std::lock_guard<std::mutex> lock(s.mutex);
  s.ended = true;
  s.ended_changed.notify_all();
}

void RenderWorker::request(bool urgent) {
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    (urgent ? state_->urgent : state_->autonomous) = true;
  }
  state_->loop.wake();
}

void RenderWorker::force() {
  std::lock_guard<std::mutex> lock(state_->mutex);
  state_->forced = true;
}

void RenderWorker::committed(TimePoint at) {
  std::lock_guard<std::mutex> lock(state_->mutex);
  if (!state_->committed) state_->committed = at;
}

void RenderWorker::send(const BackendRequest & request) {
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->requests[request.index()] = request;
    // Together: a frame in between would take the one without the other.
    if (std::holds_alternative<RedrawScreen>(request)) state_->forced = true;
  }
  state_->loop.wake();
}

FrameRequester RenderWorker::requester() const { return state_->writers.requester(); }

std::optional<LinkStatus> RenderWorker::link() {
  std::lock_guard<std::mutex> lock(state_->mutex);
  return std::exchange(state_->link, std::nullopt);
}

std::optional<RenderWorker::TimePoint> RenderWorker::frameSince() const {
  std::lock_guard<std::mutex> lock(state_->mutex);
  return state_->frame_since;
}

bool RenderWorker::tellWhenDone() {
  std::lock_guard<std::mutex> lock(state_->mutex);
  return state_->tell_when_done = state_->frame_since.has_value();
}

bool RenderWorker::stop() {
  if (!thread_.joinable()) return true;
  std::unique_lock<std::mutex> lock(state_->mutex);
  state_->stopping = true;
  state_->news = {};
  state_->loop.wake();
  const bool ended = state_->ended_changed.wait_for(lock, kStopWithin, [this] { return state_->ended; });
  lock.unlock();
  if (ended) thread_.join();
  else thread_.detach();
  return ended;
}

}  // namespace cellui

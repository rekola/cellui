#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/TestBackend.h>

#include <atomic>
#include <chrono>
#include <thread>

using namespace cellui;
using namespace std::chrono;

namespace {

struct Fixture {
  test::TestBackend * backend;
  std::unique_ptr<Application> app;
  int steps = 0;
  Fixture() {
    auto owned = std::make_unique<test::TestBackend>(6, 30);
    backend = owned.get();
    app = Application::adopt(std::move(owned));
    // Each step draws something else: one that changes nothing makes no frame.
    app->setBeforeRefresh([this] { app->root().putstr(0, 0, std::to_string(steps++)); });
  }
  // Runs the application's own loop for `ms`: a turn at least every 2 ms, as a program with a timer would.
  void runFor(int ms) {
    auto end = steady_clock::now() + milliseconds(ms);
    app->setBeforeTurn([] { return 2; });
    app->setAfterTurn([&](bool) {
      if (steady_clock::now() >= end) app->quit();
    });
    app->run();
  }
};

}  // namespace

TEST(frame_request_from_another_thread_asks_the_backend_for_a_frame) {
  Fixture f;
  size_t before = f.backend->frameCount();
  FrameRequester requester = f.app->frameRequester();
  CHECK(static_cast<bool>(requester));
  f.app->setBeforeTurn([] { return 1000; });
  f.app->setAfterTurn([&](bool) {
    if (f.backend->frameCount() > before + 1) f.app->quit();
  });
  // run() asks for a first frame itself; the thread's request is the second.
  std::thread t([&] {
    std::this_thread::sleep_for(milliseconds(20));
    requester.request();
  });
  f.app->run();
  t.join();
  CHECK(f.backend->frameCount() > before + 1);
  CHECK(f.app->frameRequests().wakes() == 1);
}

TEST(frame_requests_coalesce_and_frames_stay_at_the_pacers_rate) {
  Fixture f;
  f.backend->setMinFrameInterval(milliseconds(20));
  FrameRequester requester = f.app->frameRequester();
  std::atomic<bool> stop{ false };
  std::thread t([&] {
    while (!stop.load(std::memory_order_relaxed)) requester.request();
  });
  size_t before = f.backend->frameCount();
  f.runFor(400);
  stop = true;
  t.join();
  size_t frames = f.backend->frameCount() - before;
  uint64_t requests = f.app->frameRequests().requests(), wakes = f.app->frameRequests().wakes();
  // A thread asking as fast as it can: far more requests than wakes, and at most one frame per 20 ms
  // however many were asked for (400 ms / 20 ms, and the first, and the loop's own).
  CHECK(requests > 1000);
  CHECK(wakes < requests / 4);
  CHECK(frames >= 5);
  CHECK(frames <= 22);
}

TEST(frame_requester_outlives_the_application_and_does_nothing) {
  FrameRequester requester;
  {
    Fixture f;
    requester = f.app->frameRequester();
    requester.request();
  }
  requester.request();  // the loop is gone
  FrameRequester none;
  none.request();       // a default one is inert
  CHECK(!none);
  CHECK(static_cast<bool>(requester));
}

TEST(a_frame_the_pacer_holds_back_has_a_deadline_the_loop_waits_for) {
  Fixture f;
  f.backend->setMinFrameInterval(milliseconds(60));
  f.runFor(30);  // the first frame
  CHECK(!f.backend->nextDeadline());
  f.backend->requestFrame();
  CHECK(f.backend->nextDeadline().has_value());
  // No other wake: run() sleeps to the deadline and starts the frame itself.
  size_t before = f.backend->frameCount();
  f.runFor(300);
  CHECK(f.backend->frameCount() > before);
  CHECK(!f.backend->nextDeadline());
}

TEST(autonomous_application_requests_wait_for_cadence_but_input_does_not) {
  Fixture f;
  LinkStatus status;
  status.cadence = graphicalCadence(50, RefreshSource::MODE, 50);
  f.backend->setLinkStatus(status);
  f.app->requestFrame();
  f.app->settle();

  // A continuous producer (including a worker) may not defeat the cadence.
  f.app->requestAutonomousFrame();
  f.app->frameRequester().request();
  f.app->settle();
  const auto due = f.backend->nextDeadline();
  CHECK(due.has_value());
  CHECK(due && *due > steady_clock::now());
  const size_t before = f.backend->frameCount();

  // A key arrives while that autonomous frame is pending. The next frame
  // includes both updates, without waiting for the scheduled interval.
  f.backend->pushKey('a');
  f.app->settle();
  if (f.backend->frameCount() == before) {
    const auto urgent = f.backend->nextDeadline();
    CHECK(urgent.has_value());
    CHECK(urgent && due && *urgent < *due);
    if (urgent) std::this_thread::sleep_until(*urgent);
    f.app->settle();
  }
  CHECK(f.backend->frameCount() > before);
  f.app->requestAutonomousFrame();
  const auto next = f.backend->nextDeadline();
  CHECK(next.has_value());
  CHECK(next && *next > steady_clock::now());
}

TEST(a_step_that_changes_nothing_makes_no_frame) {
  Fixture f;
  f.app->requestFrame();
  f.app->settle();
  f.app->setBeforeRefresh({});
  const size_t before = f.backend->frameCount();
  f.app->requestFrame();
  f.app->settle();
  CHECK(f.backend->frameCount() == before);
  // Unless the screen may be damaged, or the program says so.
  f.app->redrawScreen();
  f.app->requestFrame();
  f.app->settle();
  CHECK(f.backend->frameCount() == before + 1);
  f.app->present();
  CHECK(f.backend->frameCount() == before + 2);
}

TEST(a_frame_that_was_not_shown_is_made_again) {
  Fixture f;
  f.app->settle();
  f.backend->loseFrames(true);
  f.app->requestFrame();
  f.app->settle();
  const size_t before = f.backend->frameCount();
  const std::string drawn = "0123456789";
  f.app->setBeforeRefresh({});
  f.app->root().putstr(1, 0, drawn);
  f.app->requestFrame();
  f.app->settle();
  CHECK(f.backend->frameCount() == before);
  f.backend->loseFrames(false);
  f.app->requestFrame();
  f.app->settle();
  CHECK(f.backend->frameCount() == before + 1);
  CHECK(f.backend->text().find(drawn) != std::string::npos);
}

TEST(rendering_cost_is_sampled_only_for_frames_actually_prepared) {
  struct CostBackend : test::TestBackend {
    using test::TestBackend::TestBackend;
    int preparations = 0;
    double last_ms = -1;
    void recordFramePreparation(double ms) override { ++preparations; last_ms = ms; }
  };
  auto owned = std::make_unique<CostBackend>(6, 30);
  auto * backend = owned.get();
  auto app = Application::adopt(std::move(owned));
  int steps = 0;
  app->setBeforeRefresh([&] { app->root().putstr(0, 0, std::to_string(steps++)); });
  app->requestFrame();
  app->settle();
  CHECK(backend->preparations > 0);
  CHECK(backend->last_ms >= 0);
  const int count = backend->preparations;
  app->setFrameHook([] { return false; });
  app->requestFrame();
  app->settle();
  CHECK(backend->preparations == count);
  app->setFrameHook([] { return true; });
  app->requestFrame();
  app->settle();
  CHECK(backend->preparations > count);
}

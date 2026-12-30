#include "TestFramework.h"
#include "Gate.h"
#include "VulkanFixtureSkip.h"

#include "Backend.h"
#include "OffscreenHost.h"

#include <cellui/Application.h>

#include <mutex>
#include <thread>

using namespace cellui;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {

// An application on the Vulkan backend with no window. What it shows is taken as pixels on the thread that makes the frames.
struct Offscreen {
  test::Gate gate;
  vulkan::OffscreenHost * host = nullptr;
  vulkan::Backend * backend = nullptr;
  std::unique_ptr<Application> app;
  std::mutex mutex;
  std::vector<uint8_t> pixels;

  explicit Offscreen(vulkan::Backend::Frames frames = vulkan::Backend::Frames::ON_WORKER) {
    vulkan::HostMetrics m;
    m.rows = 6;
    m.cols = 30;
    m.cell_w = 8;
    m.cell_h = 16;
    auto owned = std::make_unique<vulkan::OffscreenHost>(m);
    host = owned.get();
    host->on_show = [this] {
      std::vector<uint8_t> now;
      std::string error;
      backend->device().download(host->shown(), now, &error);
      {
        std::lock_guard<std::mutex> lock(mutex);
        pixels = std::move(now);
      }
      gate.pass();
    };
    std::string error;
    auto made = vulkan::Backend::create(std::move(owned), true, &error, frames);
    if (!made) {
      vulkanFixtureUnavailable("no Vulkan device", error.c_str());
      return;
    }
    backend = made.get();
    app = Application::adopt(std::move(made));
  }
  ~Offscreen() {
    gate.open();
    app.reset();  // the worker uses the rest
  }
  explicit operator bool() const { return app != nullptr; }
  void put(const std::string & text) {
    app->root().putstr(0, 0, text);
    app->present();
  }
  template <class F>
  bool turnUntil(F done) {
    const auto end = Clock::now() + 10s;
    while (!done()) {
      if (Clock::now() > end) return false;
      app->settle();
      std::this_thread::sleep_for(1ms);
    }
    return true;
  }
  std::vector<uint8_t> shown() {
    std::lock_guard<std::mutex> lock(mutex);
    return pixels;
  }
};

}  // namespace

TEST(vulkan_worker_shows_what_one_thread_shows) {
  Offscreen one(vulkan::Backend::Frames::WITH_APPLICATION), two;
  if (!one || !two) return;
  CHECK(!one.backend->framesOnWorker() && two.backend->framesOnWorker());
  for (Offscreen * f : {&one, &two}) {
    f->put("the same picture");
    const size_t before = f->host->shownCount();
    f->put("the same picture, changed");
    CHECK(f->turnUntil([&] { return f->host->shownCount() > before; }));
  }
  CHECK(two.turnUntil([&] { return !one.shown().empty() && one.shown() == two.shown(); }));
}

TEST(vulkan_worker_that_is_held_up_leaves_the_application_its_input) {
  Offscreen f;
  if (!f) return;
  f.gate.close();
  f.put("held");
  CHECK(f.gate.waitHeld());
  const size_t before = f.host->shownCount();
  std::string typed;
  f.app->setInputHook([&](const Input & in) {
    typed += static_cast<char>(in.getId());
    return true;
  });
  const auto begun = Clock::now();
  for (char c = 'a'; c <= 'e'; c++) {
    f.host->push(BackendEvent::makeInput(Input(c, -1, -1, false, false, false, false, Input::Kind::PRESS, 0)));
    f.app->settle();
  }
  CHECK(typed == "abcde");
  CHECK(Clock::now() - begun < 5s);
  CHECK(f.host->shownCount() == before);
  f.gate.open();
}

TEST(vulkan_worker_takes_the_windows_newest_size) {
  Offscreen f;
  if (!f) return;
  f.put("one");
  f.gate.close();
  f.put("two");
  CHECK(f.gate.waitHeld());
  for (int i = 0; i < 20; i++) {
    f.host->resize(6 + i % 5, 30 + i);
    f.app->settle();
  }
  f.host->resize(10, 50);
  f.app->settle();
  CHECK(f.app->rows() == 10 && f.app->cols() == 50);
  f.gate.open();
  CHECK(f.turnUntil([&] {
    f.app->requestFrame();
    return f.shown().size() == static_cast<size_t>(10 * 16 * 50 * 8 * 4);
  }));
}

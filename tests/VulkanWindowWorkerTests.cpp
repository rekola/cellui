#include "TestFramework.h"
#include "Gate.h"
#include "VulkanFixtureSkip.h"

#include "Backend.h"
#include "Device.h"
#include "SdlHost.h"

#include <cellui/Application.h>
#include <cellui/PlaneScroll.h>
#include <cellui/vulkan/Open.h>

#include <SDL3/SDL.h>

#include <atomic>
#include <cstdlib>
#include <optional>
#include <string>
#include <thread>

using namespace cellui;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {

// An application in a window, its frames made by the worker.
struct WorkerWindow {
  std::shared_ptr<test::Gate> gate = std::make_shared<test::Gate>();  // outlives a worker that is left behind
  vulkan::SdlHost * host = nullptr;
  vulkan::Backend * backend = nullptr;
  std::unique_ptr<Application> app;

  WorkerWindow() {
    std::string error;
    auto owned = vulkan::SdlHost::create("cellui worker test", &error);
    if (!owned) {
      vulkanFixtureUnavailable("no window", error.c_str());
      return;
    }
    host = owned.get();
    host->faults().in_show = [gate = gate] { gate->pass(); };
    auto made = vulkan::Backend::create(std::move(owned), true, &error, vulkan::Backend::Frames::ON_WORKER_ALWAYS);
    if (!made) {
      vulkanFixtureUnavailable("no Vulkan device for the window", error.c_str());
      return;
    }
    if (!made->framesOnWorker()) {
      vulkanFixtureUnavailable("no worker for this window", made->description().c_str());
      return;
    }
    backend = made.get();
    app = Application::adopt(std::move(made));
  }
  ~WorkerWindow() { gate->open(); }
  explicit operator bool() const { return app != nullptr; }
  SDL_Window * window() const {
    int n = 0;
    SDL_Window ** windows = SDL_GetWindows(&n);
    SDL_Window * last = nullptr;
    for (int i = 0; i < n; i++)
      if (std::string(SDL_GetWindowTitle(windows[i])) == "cellui worker test") last = windows[i];
    SDL_free(windows);
    return last;
  }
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
  // Runs the loop, which sleeps where it can. Returns how many turns it took.
  int run(std::chrono::milliseconds time) {
    EventLoop & loop = app->eventLoop();
    int turns = 0;
    loop.setAfter([&](bool) { turns++; });
    auto end = loop.addTimer(EventLoop::Clock::now() + time, [&] { loop.quit(); });
    loop.run();
    loop.setAfter({});
    return turns;
  }
  // The first frame is shown, and what opening the window brings is over.
  bool ready() {
    put("ready");
    const bool shown = turnUntil([this] { return host->presentCount() > 0; });
    run(700ms);
    return shown;
  }
};

}  // namespace

TEST(sdl_window_worker_is_default_for_applications_and_can_be_disabled) {
  // Restore the caller's environment even if the display fixture is unavailable.
  struct Environment {
    const char * name;
    std::optional<std::string> saved;
    explicit Environment(const char * n) : name(n) {
      if (const char * value = std::getenv(name)) saved = value;
    }
    void set(const char * value) {
      CHECK((value ? setenv(name, value, 1) : unsetenv(name)) == 0);
    }
    ~Environment() {
      if (saved) setenv(name, saved->c_str(), 1);
      else unsetenv(name);
    }
  } worker("CELLUI_VULKAN_WORKER"), cpu("CELLUI_VULKAN_ALLOW_CPU");
  cpu.set("1");
  worker.set(nullptr);
  std::string error;
  auto made = vulkan::openBackend("cellui worker default test", &error, true);
  if (!made) {
    vulkanFixtureUnavailable("no Vulkan window", error.c_str());
    return;
  }
  auto & native = static_cast<vulkan::Backend &>(*made);
  const bool eligible = native.host().canUseWorker() && native.device().driverId() != VK_DRIVER_ID_NVIDIA_PROPRIETARY;
  CHECK(made->framesOnWorker() == eligible);
  made.reset();

  auto checkMode = [&](const char * value, bool may_use_worker, bool expected) {
    worker.set(value);
    auto backend = vulkan::openBackend("cellui worker mode test", &error, may_use_worker);
    CHECK(backend != nullptr);
    if (backend) CHECK(backend->framesOnWorker() == expected);
  };
  checkMode("0", true, false);
  checkMode("1", true, eligible);
  checkMode(nullptr, false, false);
  checkMode("force", false, false);
}

TEST(sdl_worker_shows_frames_and_then_both_threads_sleep) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  const size_t before = w.host->presentCount();
  w.put("another");
  CHECK(w.turnUntil([&] { return w.host->presentCount() > before; }));
  w.run(300ms);
  const size_t shown = w.host->presentCount();
  CHECK(w.run(500ms) < 10);
  CHECK(w.host->presentCount() == shown);
}

TEST(sdl_worker_keeps_to_the_displays_pace) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  std::atomic<bool> stop{false};
  std::thread writer([&, frames = w.app->frameRequester()] {
    while (!stop) {
      frames.request();
      std::this_thread::sleep_for(1ms);
    }
  });
  const size_t before = w.host->presentCount();
  const auto begun = Clock::now();
  int n = 0;
  auto more = w.app->eventLoop().addTimer(EventLoop::Clock::duration(2ms), [&] { w.put(std::to_string(n++)); });
  w.run(1s);
  more.disconnect();
  stop = true;
  writer.join();
  const double hz = w.app->linkStatus().cadence.refresh_hz.value_or(60);
  const size_t shown = w.host->presentCount() - before;
  CHECK(shown > 0);
  CHECK(static_cast<double>(shown) <= hz * std::chrono::duration<double>(Clock::now() - begun).count() + 2);
}

TEST(sdl_worker_sends_the_pointers_shape_and_the_text_cursor_back) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  SDL_Event move{};
  move.type = SDL_EVENT_MOUSE_MOTION;
  move.motion.x = 30;
  move.motion.y = 30;
  SDL_PushEvent(&move);
  auto plane = w.app->root().createChild();
  plane->resize(10, 20);
  plane->setMouseCursor(MouseCursor::TEXT);
  w.app->present();
  CHECK(w.turnUntil([&] { return w.host->shownCursor() == MouseCursor::TEXT; }));
  plane->setMouseCursor(MouseCursor::DEFAULT);
  w.app->present();
  CHECK(w.turnUntil([&] { return w.host->shownCursor() == MouseCursor::DEFAULT; }));
  CHECK(!SDL_TextInputActive(w.window()));
  // A Wayland compositor can lack text input of its own.
  if (!SDL_StartTextInput(w.window())) return;
  SDL_StopTextInput(w.window());
  w.app->root().setCaret(scene::Caret{2, 3});
  w.app->present();
  CHECK(w.turnUntil([&] { return SDL_TextInputActive(w.window()); }));
  w.app->root().setCaret(std::nullopt);
  w.app->present();
  CHECK(w.turnUntil([&] { return !SDL_TextInputActive(w.window()); }));
}

TEST(sdl_worker_held_in_a_frame_leaves_the_keys_to_wake_the_application) {
  WorkerWindow w;
  if (!w) return;
  if (w.host->windowSystem() != "x11" || std::system("command -v xdotool > /dev/null 2>&1") != 0) return;
  CHECK(w.ready());
  std::string typed;
  w.app->setInputHook([&](const Input & in) {
    if (in.getKind() == Input::Kind::PRESS && in.getId() >= 'a' && in.getId() <= 'z') typed += static_cast<char>(in.getId());
    if (typed.size() == 8) w.app->eventLoop().quit();
    return true;
  });
  w.gate->close();
  w.put("held");
  CHECK(w.gate->waitHeld());
  std::thread person([] {
    CHECK(std::system("xdotool search --name 'cellui worker test' windowfocus > /dev/null 2>&1; xdotool type --delay 25 abcdefgh > /dev/null 2>&1") == 0);
  });
  w.run(5s);
  person.join();
  CHECK(typed == "abcdefgh");
  w.gate->open();
}

TEST(sdl_worker_shows_the_newest_size_after_it_was_held) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  w.gate->close();
  w.put("held");
  CHECK(w.gate->waitHeld());
  for (int i = 0; i < 10; i++) {
    SDL_SetWindowSize(w.window(), 500 + 20 * i, 300 + 10 * i);
    w.app->settle();
  }
  const int cols = w.app->cols();
  CHECK(w.turnUntil([&] { return w.app->cols() != cols || w.app->cols() < 80; }));
  const size_t before = w.host->presentCount();
  w.gate->open();
  CHECK(w.turnUntil([&] { return w.host->presentCount() > before; }));
  w.run(300ms);
  CHECK(!w.backend->dead());
}

// A compositor asks a hidden window for no picture. That must not keep the worker, or the program could not end.
TEST(sdl_worker_of_a_hidden_window_ends_at_once_and_a_window_shown_again_goes_on) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  SDL_HideWindow(w.window());
  const size_t visible = w.host->presentCount();
  for (int i = 0; i < 20; i++) {
    w.put("hidden " + std::to_string(i));
    w.run(20ms);
  }
  // The one frame after which it is waited for, and one that was on its way.
  if (w.host->windowSystem() == "wayland") CHECK(w.host->presentCount() <= visible + 2);
  SDL_ShowWindow(w.window());
  const size_t before = w.host->presentCount();
  w.put("back");
  CHECK(w.turnUntil([&] { return w.host->presentCount() > before; }));
  SDL_HideWindow(w.window());
  for (int i = 0; i < 20; i++) {
    w.put("hidden " + std::to_string(i));
    w.run(20ms);
  }
  const auto begun = Clock::now();
  w.app.reset();
  CHECK(Clock::now() - begun < 1500ms);
}

TEST(sdl_worker_that_never_comes_back_leaves_no_window_on_the_screen) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  SDL_Window * window = w.window();
  bool hidden = false;
  w.app->setStuckRendererHandler([&] { hidden = (SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN) != 0; });
  w.gate->close();
  w.put("held");
  CHECK(w.gate->waitHeld());
  w.app.reset();
  CHECK(hidden);
  w.gate = std::make_shared<test::Gate>();  // the thread stays where it is until the process ends
}

// The rows go on moving while the application does something else, and a click that waited for it has the time it was made.
TEST(sdl_window_worker_scrolls_a_list_while_the_application_is_busy) {
  WorkerWindow w;
  if (!w || !w.ready()) return;
  ScrollAxis axis;
  PlaneScroll scroll;
  auto list = w.app->root().createChild();
  list->resize(10, 20);
  const auto draw = [&] {
    axis.setSmooth(list->smoothScroll());
    axis.setExtent(200, 10);
    scroll.advance(*list, axis, 0);
    const auto drawn = scroll.place(*list, axis);
    list->erase();
    for (int i = 0; i < drawn.count; i++) list->putstr(i, 0, "row " + std::to_string(drawn.first + i));
    w.app->present();
  };
  CHECK(list->glides());
  draw();
  w.run(300ms);
  const auto still = w.host->presentCount();
  axis.scrollTo(8);
  draw();
  std::this_thread::sleep_for(600ms);
  const auto moved = w.host->presentCount();
  CHECK(moved > still + 5);
  std::this_thread::sleep_for(200ms);
  CHECK(w.host->presentCount() == moved);

  std::optional<Clock::time_point> made;
  w.app->setInputHook([&](const Input & in) {
    if (in.getId() == Key::Button1 && in.getKind() == Input::Kind::PRESS) made = in.getTimestamp();
    return false;
  });
  SDL_Event press{};
  press.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  press.button.windowID = SDL_GetWindowID(w.window());
  press.button.button = SDL_BUTTON_LEFT;
  press.button.down = true;
  press.button.x = press.button.y = 20;
  press.button.timestamp = SDL_GetTicksNS();
  const auto before = Clock::now();
  CHECK(SDL_PushEvent(&press));
  std::this_thread::sleep_for(300ms);
  CHECK(w.turnUntil([&] { return made.has_value(); }));
  if (made) CHECK(*made < before + 100ms && *made > before - 100ms);
  w.app->setInputHook({});
}

// Whether it was hidden, or minimised where the window system can do that (a compositor may take seconds to say so).
TEST(sdl_window_that_cannot_be_seen_pauses_what_moves) {
  WorkerWindow w;
  if (!w || !w.ready()) return;
  int steps = 0;
  auto moves = w.app->frame_started.connect([&](double) {
    steps++;
    w.app->requestAutonomousFrame();
  });
  const auto made = [&](std::chrono::milliseconds time) {
    const int before = steps;
    w.run(time);
    return steps - before;
  };
  w.app->requestFrame();
  CHECK(made(500ms) > 5);
  CHECK(SDL_HideWindow(w.window()));
  w.run(300ms);
  CHECK(made(500ms) == 0);
  CHECK(SDL_ShowWindow(w.window()));
  w.run(300ms);
  CHECK(made(500ms) > 5);

  if (std::string(SDL_GetCurrentVideoDriver()) != "wayland") return;  // X11 minimises by its window manager
  CHECK(SDL_MinimizeWindow(w.window()));
  const auto end = Clock::now() + 6s;
  while (made(300ms) > 0 && Clock::now() < end) { }
  CHECK(made(500ms) == 0);
}

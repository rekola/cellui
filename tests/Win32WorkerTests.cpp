#include "DisplayRequired.h"
#include "Gate.h"
#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/win32/Window.h>

#include "win32/TextFormats.h"

#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

using namespace cellui;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {

// An application in a window, its frames made by the worker unless `worker` is false.
struct WorkerWindow {
  std::shared_ptr<test::Gate> gate = std::make_shared<test::Gate>();  // outlives a worker that is left behind
  win32::Window * window = nullptr;
  HWND hwnd = nullptr;
  std::unique_ptr<Application> app;

  explicit WorkerWindow(bool worker = true) {
    win32::WindowOptions options;
    options.title = "cellui worker test";
    options.rows = 20;
    options.cols = 60;
    options.may_use_worker = worker;
    std::string error;
    auto made = win32::Window::open(options, &error);
    if (!made) {
      displayUnavailable(error.c_str());
      return;
    }
    made->setInPaint([gate = gate] { gate->pass(); });
    window = made.get();
    hwnd = static_cast<HWND>(made->nativeHandle());
    app = Application::adopt(std::move(made));
  }
  ~WorkerWindow() { gate->open(); }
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
  bool showsAnother(const std::string & text) {
    const size_t before = window->paintCount();
    put(text);
    return turnUntil([&] { return window->paintCount() > before; });
  }
  // The first frame is shown, and what opening the window brings is over.
  bool ready() {
    const bool shown = showsAnother("ready");
    run(300ms);
    return shown;
  }
  bool inModalLoop() const {
    GUITHREADINFO info = {};
    info.cbSize = sizeof info;
    return GetGUIThreadInfo(GetWindowThreadProcessId(hwnd, nullptr), &info) && (info.flags & GUI_INMOVESIZE);
  }
};

}  // namespace

TEST(win32_window_has_a_thread_of_its_own_and_frames_follow_the_option) {
  for (const bool asked : {true, false}) {
    WorkerWindow w(asked);
    if (!w) return;
    CHECK(GetWindowThreadProcessId(w.hwnd, nullptr) != GetCurrentThreadId());
    CHECK(w.window->framesOnWorker() == asked);
    CHECK(w.ready());
  }
  _putenv("CELLUI_WIN32_WORKER=0");
  WorkerWindow w;
  _putenv("CELLUI_WIN32_WORKER=");
  if (!w) return;
  CHECK(!w.window->framesOnWorker());
  CHECK(w.ready());
}

TEST(win32_worker_shows_frames_and_then_the_application_sleeps) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  CHECK(w.showsAnother("another"));
  w.run(300ms);
  const size_t shown = w.window->paintCount();
  CHECK(w.run(500ms) < 10);
  CHECK(w.window->paintCount() == shown);
}

// Windows moves and resizes in a loop of its own, inside the thread that has the window.
TEST(win32_moving_the_window_holds_up_neither_the_application_nor_its_frames) {
  for (const bool worker : {true, false}) {
    WorkerWindow w(worker);
    if (!w) return;
    CHECK(w.ready());
    PostMessageW(w.hwnd, WM_SYSCOMMAND, SC_MOVE, 0);
    const bool moving = w.turnUntil([&] { return w.inModalLoop(); });
    CHECK(moving);
    if (moving) {
      for (int i = 0; i < 5; i++) CHECK(w.showsAnother("moving " + std::to_string(i)));
      CHECK(w.inModalLoop());
    }
    PostMessageW(w.hwnd, WM_KEYDOWN, VK_ESCAPE, 1);
    CHECK(w.turnUntil([&] { return !w.inModalLoop(); }));
  }
}

TEST(win32_application_can_end_while_the_window_is_moved) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  PostMessageW(w.hwnd, WM_SYSCOMMAND, SC_MOVE, 0);
  CHECK(w.turnUntil([&] { return w.inModalLoop(); }));
  w.app.reset();
  CHECK(!IsWindow(w.hwnd));
}

TEST(win32_worker_held_in_a_frame_leaves_the_keys_to_wake_the_application) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  int keys = 0;
  w.app->setInputHook([&](const Input & in) {
    if (in.getKind() == Input::Kind::PRESS && in.getId() == Key::Up && ++keys == 8) w.app->eventLoop().quit();
    return true;
  });
  w.gate->close();
  w.put("held");
  CHECK(w.gate->waitHeld());
  std::thread person([hwnd = w.hwnd] {
    for (int i = 0; i < 8; i++) {
      std::this_thread::sleep_for(20ms);
      PostMessageW(hwnd, WM_KEYDOWN, VK_UP, 1);
      PostMessageW(hwnd, WM_KEYUP, VK_UP, 1 | (1 << 30) | static_cast<LPARAM>(1u << 31));
    }
  });
  const auto begun = Clock::now();
  w.run(5s);
  person.join();
  CHECK(keys == 8);
  CHECK(Clock::now() - begun < 3s);
  w.app->setInputHook({});
}

TEST(win32_worker_shows_the_newest_size_after_it_was_held) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  w.gate->close();
  w.put("held");
  CHECK(w.gate->waitHeld());
  int wanted = 0;
  for (int i = 1; i <= 10; i++) {
    SetWindowPos(w.hwnd, nullptr, 0, 0, 500 + 20 * i, 300 + 10 * i, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    RECT client;
    GetClientRect(w.hwnd, &client);
    wanted = static_cast<int>(client.right) / w.window->display().cell_px_width;
  }
  CHECK(w.turnUntil([&] { return w.app->cols() == wanted; }));
  const size_t before = w.window->paintCount();
  w.gate->open();
  // The frame that was held, and one at the last size.
  CHECK(w.turnUntil([&] { return w.window->paintCount() >= before + 2; }));
  CHECK(w.window->lastFrameShown());
}

TEST(win32_an_exposed_window_is_drawn_again_without_the_application) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  const size_t before = w.window->paintCount();
  InvalidateRect(w.hwnd, nullptr, FALSE);
  const auto end = Clock::now() + 5s;
  while (w.window->paintCount() == before && Clock::now() < end) std::this_thread::sleep_for(1ms);
  CHECK(w.window->paintCount() > before);
}

TEST(win32_worker_sends_the_pointers_shape_back) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  auto plane = w.app->root().createChild();
  plane->resize(10, 20);
  plane->setMouseCursor(MouseCursor::TEXT);
  w.app->present();
  SendMessageW(w.hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(30, 30));
  const auto shows = [&](MouseCursor cursor) {
    return w.turnUntil([&] {
      SendMessageW(w.hwnd, WM_SETCURSOR, reinterpret_cast<WPARAM>(w.hwnd), MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
      return w.window->shownCursor() == cursor;
    });
  };
  CHECK(shows(MouseCursor::TEXT));
  plane->setMouseCursor(MouseCursor::DEFAULT);
  w.app->present();
  CHECK(shows(MouseCursor::DEFAULT));
}

TEST(win32_places_of_the_pointer_do_not_pile_up_and_a_press_is_kept) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  w.window->poll();
  // While the application does something else.
  for (int i = 0; i < 50; i++) SendMessageW(w.hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(20 + i, 30));
  SendMessageW(w.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(69, 30));
  for (int i = 0; i < 50; i++) SendMessageW(w.hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(70 + i, 30));
  SendMessageW(w.hwnd, WM_LBUTTONUP, 0, MAKELPARAM(119, 30));
  // Windows may say in between that the pointer has left, as the desktop's own is elsewhere. Places that follow each other
  // directly are one.
  int presses = 0, releases = 0;
  bool after_move = false;
  for (const BackendEvent & e : w.window->poll()) {
    const bool input = e.type == BackendEvent::Type::INPUT;
    const bool button = input && e.input.getId() == Key::Button1;
    const bool release = button && e.input.getKind() == Input::Kind::RELEASE;
    const bool press = button && !release && presses == 0;
    const bool move = input && !press && !release;
    CHECK(!(move && after_move));
    presses += press;
    releases += release;
    after_move = move;
  }
  CHECK(presses == 1);
  CHECK(releases == 1);
}

TEST(win32_text_copied_just_before_the_end_is_on_the_clipboard) {
  const std::string text = "line one\nline two";
  {
    WorkerWindow w;
    if (!w) return;
    CHECK(w.ready());
    w.window->setClipboardText(text);
  }
  CHECK(OpenClipboard(nullptr));
  std::wstring read;
  if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
    read = static_cast<const wchar_t *>(GlobalLock(data));
    GlobalUnlock(data);
  }
  CloseClipboard();
  CHECK(read == L"line one\r\nline two");
}

TEST(win32_full_screen_is_reported_once_the_window_is) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  const int cols = w.app->cols();
  w.app->setFullscreen(true);
  CHECK(w.turnUntil([&] { return w.app->fullscreen() && w.app->cols() > cols; }));
  w.app->setFullscreen(false);
  CHECK(w.turnUntil([&] { return !w.app->fullscreen() && w.app->cols() == cols; }));
}

TEST(win32_window_that_cannot_be_seen_pauses_what_moves) {
  for (const int how : {SW_HIDE, SW_MINIMIZE}) {
    WorkerWindow w;
    if (!w) return;
    CHECK(w.ready());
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
    ShowWindow(w.hwnd, how);
    w.run(200ms);
    CHECK(made(500ms) == 0);
    ShowWindow(w.hwnd, how == SW_HIDE ? SW_SHOW : SW_RESTORE);
    w.run(200ms);
    CHECK(made(500ms) > 5);
  }
}

TEST(win32_display_with_another_scale_gives_the_application_another_cell) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  const int cell = w.app->display().cell_px_width;
  const UINT dpi = static_cast<UINT>(w.app->display().display_scale * 96) * 2;
  const size_t before = w.window->paintCount();
  // With the place Windows suggests, without which it does not pass the message on to another thread.
  RECT place;
  GetWindowRect(w.hwnd, &place);
  place.right += 200;
  SendMessageW(w.hwnd, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&place));
  CHECK(w.turnUntil([&] { return w.app->display().cell_px_width > cell && w.window->paintCount() > before; }));
  CHECK(w.app->cols() == w.window->cols());
}

TEST(win32_application_measures_text_in_the_font_it_is_drawn_in_at_any_scale) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  const win32::WindowOptions font;
  const auto measured = [&] {
    const auto & display = w.app->display();
    const auto alone = win32::textFormatsMeasure(font.font, font.font_points, static_cast<UINT>(std::lround(display.display_scale * 96)), display.cell_px_width);
    return w.app->root().textWidth("Hill, Mill and Hall", kBoldFace) == alone->width("Hill, Mill and Hall", kBoldFace);
  };
  CHECK(measured());
  CHECK(w.app->root().textWidth("iiii", kPlainFace) < w.app->root().textWidth("MMMM", kPlainFace));
  const double scale = w.app->display().display_scale;
  const UINT dpi = static_cast<UINT>(std::lround(scale * 96 * 1.5));
  RECT place;
  GetWindowRect(w.hwnd, &place);
  SendMessageW(w.hwnd, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&place));
  CHECK(w.turnUntil([&] { return w.app->display().display_scale > scale; }));
  CHECK(measured());
}

TEST(win32_worker_that_never_comes_back_leaves_no_window_on_the_screen) {
  WorkerWindow w;
  if (!w) return;
  CHECK(w.ready());
  bool hidden = false;
  w.app->setStuckRendererHandler([&] { hidden = !IsWindowVisible(w.hwnd); });
  w.gate->close();
  w.put("held");
  CHECK(w.gate->waitHeld());
  w.app.reset();
  CHECK(hidden);
  w.gate = std::make_shared<test::Gate>();  // the thread stays where it is until the process ends
}

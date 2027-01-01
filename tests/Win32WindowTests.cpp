#include "DisplayRequired.h"
#include "TestFramework.h"

#include <cellui/win32/Window.h>

#include <windows.h>

using namespace cellui;

namespace {

// Without a desktop (a service session) the window cannot open; the tests then
// say so (displayUnavailable) and skip, or fail where CELLUI_REQUIRE_DISPLAY is set.
win32::Window * theWindow() {
  static std::unique_ptr<win32::Window> window;
  static bool tried = false;
  if (!tried) {
    tried = true;
    win32::WindowOptions options;
    options.title = "cellui-test";
    options.rows = 20;
    options.cols = 60;
    std::string error;
    window = win32::Window::open(options, &error);
    if (!window) displayUnavailable(error.c_str());
  }
  return window.get();
}

// The events so far, but for those of the desktop's own pointer: Windows says it has left a window that was only sent a move.
std::vector<BackendEvent> taken(win32::Window & window) {
  std::vector<BackendEvent> events = window.poll();
  std::erase_if(events, [](const BackendEvent & e) {
    return e.type == BackendEvent::Type::POINTER_LEAVE || (e.type == BackendEvent::Type::INPUT && e.input.getId() == Key::Motion);
  });
  return events;
}

}  // namespace

TEST(win32_window_reports_its_cells_and_a_cell_size) {
  win32::Window * w = theWindow();
  if (!w) return;
  CHECK(w->display().cell_px_width > 0);
  CHECK(w->display().cell_px_height > 0);
  CHECK(w->display().pictures);
  CHECK(w->display().keymap_profile == KeymapProfile::DESKTOP);
  CHECK(w->rows() > 0);
  CHECK(w->cols() > 0);
}

TEST(win32_window_turns_key_messages_into_input) {
  win32::Window * w = theWindow();
  if (!w) return;
  w->poll();
  HWND hwnd = static_cast<HWND>(w->nativeHandle());
  SendMessageW(hwnd, WM_KEYDOWN, VK_UP, 1);
  SendMessageW(hwnd, WM_KEYUP, VK_UP, 1 | (1 << 30) | (1u << 31));
  std::vector<BackendEvent> events = taken(*w);
  CHECK(events.size() == 2);
  if (events.size() == 2) {
    CHECK(events[0].type == BackendEvent::Type::INPUT);
    CHECK(events[0].input.getId() == Key::Up);
    CHECK(events[0].input.getKind() == Input::Kind::PRESS);
    CHECK(events[1].input.getKind() == Input::Kind::RELEASE);
  }
}

TEST(win32_window_reports_pointer_departure_and_reentry_at_the_same_position) {
  win32::Window * w = theWindow();
  if (!w) return;
  w->poll();
  HWND hwnd = static_cast<HWND>(w->nativeHandle());
  const LPARAM position = MAKELPARAM(30, 40);
  SendMessageW(hwnd, WM_MOUSEMOVE, 0, position);
  w->poll();
  SendMessageW(hwnd, WM_MOUSELEAVE, 0, 0);
  SendMessageW(hwnd, WM_MOUSEMOVE, 0, position);
  auto events = w->poll();
  bool left = false, returned = false;
  for (const auto & e : events) {
    if (e.type == BackendEvent::Type::POINTER_LEAVE) left = true;
    if (left && e.type == BackendEvent::Type::INPUT && e.input.getId() == Key::Motion) returned = true;
  }
  CHECK(left && returned);
}

TEST(win32_window_close_is_an_event_not_the_end_of_the_window) {
  win32::Window * w = theWindow();
  if (!w) return;
  w->poll();
  SendMessageW(static_cast<HWND>(w->nativeHandle()), WM_CLOSE, 0, 0);
  std::vector<BackendEvent> events = taken(*w);
  CHECK(events.size() == 1);
  if (!events.empty()) CHECK(events[0].type == BackendEvent::Type::CLOSE);
  CHECK(IsWindow(static_cast<HWND>(w->nativeHandle())));
}

TEST(win32_window_messages_reach_the_event_handler_in_the_turn_that_takes_them) {
  win32::Window * w = theWindow();
  if (!w) return;
  w->poll();
  std::vector<int> keys;
  w->setEventHandler([&](const BackendEvent & e) {
    if (e.type == BackendEvent::Type::INPUT && e.input.getId() == Key::Up) keys.push_back(e.input.getId());
  });
  PostMessageW(static_cast<HWND>(w->nativeHandle()), WM_KEYDOWN, VK_UP, 1);
  // A turn can be for something else the window's thread has to say.
  for (int i = 0; i < 20 && keys.empty(); i++) w->eventLoop().iterate(true);
  CHECK(keys.size() == 1);
  w->setEventHandler(nullptr);
  SendMessageW(static_cast<HWND>(w->nativeHandle()), WM_KEYUP, VK_UP, 1 | (1 << 30) | (1u << 31));
  w->poll();
}

TEST(win32_window_presents_a_frame_without_failing) {
  win32::Window * w = theWindow();
  if (!w) return;
  CellBuffer frame(w->rows(), w->cols());
  CellBuffer::Style style;
  style.fg = Color(255, 200, 0);
  style.bg = Color(0, 0, 80);
  frame.write(1, 2, "hello", style);
  w->present(frame, CursorRequest{ true, 1, 2 });
  w->eventLoop().iterate(false);
  CHECK(IsWindow(static_cast<HWND>(w->nativeHandle())));
}

TEST(win32_window_reports_focus_and_lets_go_of_held_keys_on_losing_it) {
  win32::Window * w = theWindow();
  if (!w) return;
  w->poll();
  HWND hwnd = static_cast<HWND>(w->nativeHandle());
  SendMessageW(hwnd, WM_SETFOCUS, 0, 0);
  SendMessageW(hwnd, WM_KEYDOWN, VK_UP, 1);
  SendMessageW(hwnd, WM_KILLFOCUS, 0, 0);
  std::vector<BackendEvent> events = taken(*w);
  // focus in, the key down, the key let go, focus out
  CHECK(events.size() == 4);
  if (events.size() == 4) {
    CHECK(events[0].type == BackendEvent::Type::FOCUS && events[0].focused);
    CHECK(events[1].input.getId() == Key::Up && events[1].input.getKind() == Input::Kind::PRESS);
    CHECK(events[2].input.getId() == Key::Up && events[2].input.getKind() == Input::Kind::RELEASE);
    CHECK(events[3].type == BackendEvent::Type::FOCUS && !events[3].focused);
  }
  // Nothing is held any more, so the next loss lets go of nothing.
  SendMessageW(hwnd, WM_KILLFOCUS, 0, 0);
  events = taken(*w);
  CHECK(events.size() == 1);
}

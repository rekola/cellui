#include "TestFramework.h"
#include "VulkanFixtureSkip.h"

#include "Backend.h"
#include "SdlHost.h"

#include <cellui/Application.h>
#include <cellui/FormModal.h>
#include <cellui/SurfacePlane.h>
#include <tuple>
#include <cellui/Gallery.h>
#include <cellui/InputDispatcher.h>

#include <SDL3/SDL.h>

#include <unistd.h>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <thread>

#include <cstdio>

using cellui::CellBuffer;
using cellui::Color;
using namespace cellui::vulkan;

namespace {

// A window on whatever display there is (the CPU device counts); none where there is no display.
struct TestWindow {
  std::unique_ptr<Backend> backend;
  TestWindow() {
    std::string error;
    auto host = SdlHost::create("cellui test", &error);
    if (!host) {
      vulkanFixtureUnavailable("no window", error.c_str());
      return;
    }
    backend = Backend::create(std::move(host), true, &error);
    if (!backend) vulkanFixtureUnavailable("no Vulkan device for the window", error.c_str());
  }
  explicit operator bool() const { return backend != nullptr; }
  // What the window reports after `push` put one more event to it.
  std::vector<cellui::BackendEvent> events() {
    auto out = backend->poll();
    for (const auto & e : out) {
      if (e.type == cellui::BackendEvent::Type::FAILURE) said.push_back(e.text);
    }
    return out;
  }
  // Why frames did not reach the screen, of the events read so far.
  std::vector<std::string> said;
};

void pushKey(SDL_Keycode key, SDL_Scancode scancode, bool down, bool repeat = false, SDL_Keymod mod = SDL_KMOD_NONE) {
  SDL_Event e{};
  e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  e.key.key = key;
  e.key.scancode = scancode;
  e.key.down = down;
  e.key.repeat = repeat;
  e.key.mod = mod;
  SDL_PushEvent(&e);
}

}  // namespace

TEST(sdl_window_translates_synthetic_keypad_and_caps_lock_press_and_release) {
  TestWindow w;
  if (!w) return;
  w.events();
  for (auto [key, scan, expected] : std::vector<std::tuple<SDL_Keycode, SDL_Scancode, int>>{
         {SDLK_KP_0, SDL_SCANCODE_KP_0, '0'}, {SDLK_KP_1, SDL_SCANCODE_KP_1, '1'},
         {SDLK_KP_9, SDL_SCANCODE_KP_9, '9'}, {SDLK_KP_PERIOD, SDL_SCANCODE_KP_PERIOD, '.'},
         {SDLK_KP_ENTER, SDL_SCANCODE_KP_ENTER, cellui::Key::Enter},
         {SDLK_CAPSLOCK, SDL_SCANCODE_CAPSLOCK, cellui::Key::CapsLock}}) {
    pushKey(key, scan, true);
    pushKey(key, scan, false);
    std::vector<cellui::Input> keys;
    for (const auto & e : w.events())
      if (e.type == cellui::BackendEvent::Type::INPUT && e.input.getId() == expected) keys.push_back(e.input);
    CHECK(keys.size() == 2 && keys.front().getKind() == cellui::Input::Kind::PRESS &&
          keys.back().getKind() == cellui::Input::Kind::RELEASE);
  }
}

TEST(sdl_window_dialog_selection_uses_the_system_clipboard) {
  TestWindow w;
  if (!w) return;
  auto app = cellui::Application::adopt(std::move(w.backend));
  auto card = app->root().createChild();
  card->setElevation(2);
  card->resize(4, 12);
  card->move(2, 5);
  card->putstr(0, 1, "alpha beta");
  card->putstr(1, 1, "gamma delta");
  app->root().putstr(0, 0, "outside");
  app->setNativeSelection(true);
  app->present();
  const auto & display = app->display();
  auto drag = [&](int row, int col, int y, int x) {
    SDL_Event e{};
    e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    e.button.button = SDL_BUTTON_LEFT;
    e.button.down = true;
    e.button.x = float(col * display.cell_px_width + display.cell_px_width / 2);
    e.button.y = float(row * display.cell_px_height + display.cell_px_height / 2);
    SDL_PushEvent(&e);
    SDL_Event move{};
    move.type = SDL_EVENT_MOUSE_MOTION;
    move.motion.x = float(x * display.cell_px_width + display.cell_px_width / 2);
    move.motion.y = float(y * display.cell_px_height + display.cell_px_height / 2);
    SDL_PushEvent(&move);
    e.type = SDL_EVENT_MOUSE_BUTTON_UP;
    e.button.down = false;
    e.button.x = move.motion.x;
    e.button.y = move.motion.y;
    SDL_PushEvent(&e);
    pushKey(SDLK_C, SDL_SCANCODE_C, true, false, SDL_KMOD_LCTRL);
    pushKey(SDLK_C, SDL_SCANCODE_C, false, false, SDL_KMOD_LCTRL);
    app->eventLoop().iterate(false);
    char * text = SDL_GetClipboardText();
    std::string copied = text ? text : "";
    SDL_free(text);
    return copied;
  };
  // A headless Wayland compositor can have no input seat or data device.
  if (!SDL_SetClipboardText("unchanged")) {
    vulkanFixtureUnavailable("no clipboard", SDL_GetError());
    return;
  }
  CHECK(drag(2, 9, 3, 7) == "ha beta\n ga");
  // Check an outside drag against our own last copy. The compositor can
  // announce its initial clipboard while the first input batch is pumped.
  CHECK(drag(0, 0, 0, 6).find("outside") == std::string::npos);
  CHECK(drag(2, 6, 3, 25) == "alpha beta\n gamma delta");
  CHECK(drag(3, 7, 2, 9) == "ha beta\n ga");
  auto upper = app->root().createChild();
  upper->setElevation(4);
  upper->resize(2, 6);
  upper->move(2, 7);
  upper->putstr(0, 0, "upper!");
  upper->putstr(1, 0, "second");
  app->present();
  CHECK(drag(2, 7, 3, 22) == "upper!\nsecond");
  upper.reset();
  card->putText(2, 0, 12, "Ångström");
  card->putstr(3, 0, "é界ß");
  app->present();
  CHECK(drag(4, 5, 4, 16) == "Ångström");
  CHECK(drag(5, 5, 5, 8) == "é界ß");
  auto stale = [&] {
    app->present();
    app->setClipboardText("sentinel");
    pushKey(SDLK_C, SDL_SCANCODE_C, true, false, SDL_KMOD_LCTRL);
    pushKey(SDLK_C, SDL_SCANCODE_C, false, false, SDL_KMOD_LCTRL);
    app->eventLoop().iterate(false);
    char * text = SDL_GetClipboardText();
    CHECK(text && std::string(text) == "sentinel");
    SDL_free(text);
  };
  card->setScrollOffset(.75, 0);
  stale();
  card->setScrollOffset(0, 0);
  card->putstr(0, 1, "alpha beta");
  app->present();
  CHECK(drag(2, 6, 2, 10) == "alpha");
  card.reset();
  card = app->root().createChild();
  card->setElevation(2);
  card->resize(4, 12);
  card->move(2, 5);
  card->putstr(0, 1, "alpha beta");
  stale();
  CHECK(drag(2, 6, 2, 10) == "alpha");
  card.reset();
  stale();
  app->setNativeSelection(false);
  CHECK(drag(2, 6, 2, 8) == "sentinel");
}

namespace { void pushText(const char * text); }

TEST(sdl_window_form_modal_draws_and_accepts_input) {
  TestWindow w;
  if (!w) return;
  auto * window = w.backend.get();
  auto app = cellui::Application::adopt(std::move(w.backend));
  app->step();
  auto & loop = app->eventLoop();
  cellui::FormModal form(app->widgets(), app->root(), loop, "Order",
      {{"Quantity", cellui::FieldKind::NUMBER, "", "", false},
       {"Date", cellui::FieldKind::DATE, "2026-12-01", "YYYY-MM-DD", false}});
  const auto before = window->frameCount();
  bool typed = false, accepted = false;
  auto drive = loop.addTimer(std::chrono::milliseconds(20), [&] {
    if (!typed && window->frameCount() > before && app->widgets().activeModal() == &form) {
      typed = true;
      pushKey(SDLK_4, SDL_SCANCODE_4, true);
      pushText("4");
      pushKey(SDLK_4, SDL_SCANCODE_4, false);
      pushKey(SDLK_2, SDL_SCANCODE_2, true);
      pushText("2");
      pushKey(SDLK_2, SDL_SCANCODE_2, false);
    } else if (typed && !accepted && form.text(0) == "42") {
      accepted = true;
      pushKey(SDLK_RETURN, SDL_SCANCODE_RETURN, true);
      pushKey(SDLK_RETURN, SDL_SCANCODE_RETURN, false);
    }
  });
  auto timeout = loop.addTimer(cellui::EventLoop::Clock::now() + std::chrono::seconds(5), [&] { loop.quit(); });
  app->requestFrame();
  CHECK(form.showModal() == 0);
  CHECK(typed && accepted && form.number(0) == 42.0);
  CHECK(!app->widgets().activeModal());
}

TEST(sdl_window_x11_keypad_with_server_num_lock_disabled) {
  // The XTEST events and the lock change belong on a dedicated test server.
  if (!std::getenv("CELLUI_REQUIRE_DISPLAY") && !std::getenv("CELLUI_TEST_X11_KEYPAD")) return;
  TestWindow w;
  if (!w || std::string(SDL_GetCurrentVideoDriver()) != "x11") return;
  auto num = [](const char * state) {
    return std::system((std::string("LC_ALL=C xset q | grep -Eq 'Num Lock: +") + state + "'").c_str()) == 0;
  };
  const bool restore = num("on");
  if (restore) CHECK(std::system("xdotool key Num_Lock") == 0);
  CHECK(num("off"));
  w.events();
  int count = 0;
  auto windows = SDL_GetWindows(&count);
  auto id = count == 1 ? SDL_GetNumberProperty(SDL_GetWindowProperties(windows[0]), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0) : 0;
  SDL_free(windows);
  CHECK(id > 0);
  if (id > 0) {
    CHECK(std::system(("xdotool windowfocus " + std::to_string(id) + " key KP_End").c_str()) == 0);
    std::vector<cellui::Input> keys;
    for (int i = 0; i < 100 && keys.size() < 2; ++i) {
      SDL_Delay(5);
      for (const auto & e : w.events())
        if (e.type == cellui::BackendEvent::Type::INPUT && e.input.getId() == '1') keys.push_back(e.input);
    }
    CHECK(keys.size() == 2 && keys.front().getKind() == cellui::Input::Kind::PRESS &&
          keys.back().getKind() == cellui::Input::Kind::RELEASE);
    CHECK(num("off"));
  }
  if (restore) CHECK(std::system("xdotool key Num_Lock") == 0);
}

TEST(sdl_window_an_idle_loop_sleeps_and_an_applications_descriptor_wakes_it) {
  TestWindow w;
  if (!w) return;
  using namespace std::chrono_literals;
  cellui::EventLoop & loop = w.backend->eventLoop();
  w.backend->setEventHandler([](const cellui::BackendEvent &) { });
  int turns = 0;
  loop.setAfter([&](bool) { turns++; });
  // What opening the window brings is over.
  auto settled = loop.addTimer(cellui::EventLoop::Clock::now() + 1s, [&] { loop.quit(); });
  loop.run();
  turns = 0;
  auto end = loop.addTimer(cellui::EventLoop::Clock::now() + 500ms, [&] { loop.quit(); });
  loop.run();
  CHECK(turns < 10);

  int fds[2];
  CHECK(::pipe(fds) == 0);
  int read = 0;
  auto source = loop.addSource(fds[0], [&] {
    char c;
    CHECK(::read(fds[0], &c, 1) == 1);
    read++;
    loop.quit();
  });
  std::thread device([&] {
    std::this_thread::sleep_for(50ms);
    CHECK(::write(fds[1], "x", 1) == 1);
  });
  loop.run();
  device.join();
  CHECK(read == 1);
  ::close(fds[0]);
  ::close(fds[1]);
}

// An input method on D-Bus commits its text by a message that no descriptor of ours shows.
TEST(sdl_window_looks_for_an_input_methods_text_while_a_text_cursor_is_shown) {
  const char * had = std::getenv("XMODIFIERS");
  const std::string before = had ? had : "";
  ::setenv("XMODIFIERS", "@im=ibus", 1);
  {
    TestWindow w;
    if (w) {
      using namespace std::chrono_literals;
      cellui::EventLoop & loop = w.backend->eventLoop();
      w.backend->setEventHandler([](const cellui::BackendEvent &) { });
      int turns = 0;
      loop.setAfter([&](bool) { turns++; });
      auto turnsIn = [&](std::chrono::milliseconds time) {
        turns = 0;
        auto end = loop.addTimer(cellui::EventLoop::Clock::now() + time, [&] { loop.quit(); });
        loop.run();
        return turns;
      };
      turnsIn(1s);  // what opening the window brings is over
      const int without = turnsIn(1s);
      w.backend->present(CellBuffer(w.backend->rows(), w.backend->cols()), cellui::CursorRequest{ true, 1, 1 });
      turnsIn(500ms);
      const int with = turnsIn(1s);
      CHECK(with >= without + 3);
      CHECK(with < 60);  // and is not looking every few milliseconds with no key pressed
    }
  }
  if (had) ::setenv("XMODIFIERS", before.c_str(), 1);
  else ::unsetenv("XMODIFIERS");
}

TEST(sdl_window_input_that_comes_while_a_frame_is_held_up_is_all_there_after_it) {
  TestWindow w;
  if (!w) return;
  if (w.backend->host().windowSystem() != "x11" || std::system("command -v xdotool > /dev/null 2>&1") != 0) return;
  using namespace std::chrono_literals;
  cellui::EventLoop & loop = w.backend->eventLoop();
  CellBuffer frame(w.backend->rows(), w.backend->cols());
  bool stall = false;
  w.backend->setFrameHandler([&](int64_t) {
    w.backend->present(frame);
    if (stall) std::this_thread::sleep_for(60ms);
    w.backend->requestAutonomousFrame();
  });
  std::string typed;
  w.backend->setEventHandler([&](const cellui::BackendEvent & e) {
    if (e.type != cellui::BackendEvent::Type::INPUT || e.input.getKind() != cellui::Input::Kind::PRESS) return;
    if (e.input.getId() >= 'a' && e.input.getId() <= 'z') typed += static_cast<char>(e.input.getId());
    if (typed.size() == 8) loop.quit();
  });
  w.backend->requestFrame();
  auto settled = loop.addTimer(cellui::EventLoop::Clock::now() + 500ms, [&] { loop.quit(); });
  loop.run();
  stall = true;
  std::thread person([] {
    CHECK(std::system("xdotool search --name 'cellui test' windowfocus > /dev/null 2>&1; xdotool type --delay 25 abcdefgh > /dev/null 2>&1") == 0);
  });
  auto limit = loop.addTimer(cellui::EventLoop::Clock::now() + 5s, [&] { loop.quit(); });
  loop.run();
  person.join();
  CHECK(typed == "abcdefgh");
}

TEST(sdl_window_probe_reports_the_surface_and_sdr_choice) {
  std::string error;
  auto host = SdlHost::create("cellui output probe test", &error);
  if (!host) { vulkanFixtureUnavailable("no window", error.c_str()); return; }
  auto device = Device::create(true, &error, host->surface());
  if (!device) { vulkanFixtureUnavailable("no Vulkan device for the window", error.c_str()); return; }
  std::ostringstream report;
  CHECK(host->probeOutput(*device, report, &error));
  CHECK(report.str().find("selected: SDR") != std::string::npos);
  CHECK(report.str().find("window HDR:") != std::string::npos);
  CHECK(report.str().find("colour space") != std::string::npos);
}

TEST(sdl_window_shows_frames_and_knows_its_size) {
  TestWindow w;
  if (!w) return;
  CHECK(w.backend->rows() > 0 && w.backend->cols() > 0);
  CHECK(w.backend->display().cell_px_width > 0);
  CellBuffer frame(w.backend->rows(), w.backend->cols());
  w.backend->present(frame);
  CHECK(w.backend->lastError().empty());
  CHECK(w.backend->frameCount() == 1);
  w.backend->present(frame);
  CHECK(w.backend->frameCount() == 2);
}

TEST(sdl_window_shows_many_frames_in_flight_and_survives_a_resize) {
  TestWindow w;
  if (!w) return;
  CellBuffer frame(w.backend->rows(), w.backend->cols());
  for (int i = 0; i < 12; i++) {
    CellBuffer::Cell cell;
    cell.text = "x";
    frame.put(0, i % frame.cols(), cell);
    w.backend->present(frame);
    CHECK(w.backend->lastError().empty());
  }
  CHECK(w.backend->frameCount() == 12);
  int n = 0;
  SDL_Window ** windows = SDL_GetWindows(&n);
  if (n) SDL_SetWindowSize(windows[0], 500, 300);
  SDL_free(windows);
  // The resize arrives as an event; the frame after it is drawn at the new size.
  for (int i = 0; i < 50 && w.backend->cols() == frame.cols(); i++) {
    SDL_Delay(20);
    w.events();
  }
  CHECK(w.backend->cols() != frame.cols());
  CellBuffer smaller(w.backend->rows(), w.backend->cols());
  for (int i = 0; i < 4; i++) w.backend->present(smaller);
  CHECK(w.backend->lastError().empty());
  CHECK(w.backend->frameCount() == 16);
}

TEST(sdl_window_reports_keys_as_the_application_reads_them) {
  TestWindow w;
  if (!w) return;
  w.events();
  pushKey(SDLK_A, SDL_SCANCODE_A, true);
  pushKey(SDLK_A, SDL_SCANCODE_A, true, true);
  pushKey(SDLK_A, SDL_SCANCODE_A, false);
  pushKey(SDLK_UP, SDL_SCANCODE_UP, true);
  pushKey(SDLK_UP, SDL_SCANCODE_UP, false);
  pushKey(SDLK_F5, SDL_SCANCODE_F5, true, false, SDL_KMOD_LCTRL);
  pushKey(SDLK_LCTRL, SDL_SCANCODE_LCTRL, true); // not reported on its own, Shift is
  pushKey(SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, true);
  pushKey(SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, false);
  auto events = w.events();
  CHECK(events.size() == 8);
  if (events.size() != 8) {
    for (const auto & e : events) std::printf("  event type %d id %d\n", static_cast<int>(e.type), e.input.getId());
    return;
  }
  using Kind = cellui::Input::Kind;
  CHECK(events[0].input.getId() == 'a' && events[0].input.getKind() == Kind::PRESS);
  CHECK(events[1].input.getKind() == Kind::REPEAT);
  CHECK(events[2].input.getKind() == Kind::RELEASE);
  CHECK(events[3].input.getId() == cellui::Key::Up);
  CHECK(events[5].input.getId() == cellui::Key::F5 && events[5].input.hasCtrl());
  CHECK(events[6].input.getId() == cellui::Key::LeftShift && events[6].input.getKind() == Kind::PRESS && events[6].input.hasShift());
  CHECK(events[7].input.getId() == cellui::Key::LeftShift && events[7].input.getKind() == Kind::RELEASE && !events[7].input.hasShift());
}

namespace {
void pushText(const char * text) {
  SDL_Event e{};
  e.type = SDL_EVENT_TEXT_INPUT;
  e.text.text = text;
  SDL_PushEvent(&e);
}
void pushEditing(const char * text, int start = 0, int length = 0) {
  SDL_Event e{};
  e.type = SDL_EVENT_TEXT_EDITING;
  e.edit.text = text;
  e.edit.start = start;
  e.edit.length = length;
  SDL_PushEvent(&e);
}
// Tells the window a text field has the cursor, as the next frame would.
void editing(TestWindow & w) {
  CellBuffer frame(w.backend->rows(), w.backend->cols());
  w.backend->present(frame, cellui::CursorRequest{true, 1, 1});
  w.events();
}
}  // namespace

TEST(sdl_window_text_that_comes_with_a_key_is_the_key) {
  TestWindow w;
  if (!w) return;
  editing(w);
  pushKey(SDLK_A, SDL_SCANCODE_A, true);
  pushText("a");
  pushKey(SDLK_A, SDL_SCANCODE_A, false);
  auto events = w.events();
  CHECK(events.size() == 2);
  if (events.size() != 2) return;
  CHECK(events[0].input.getId() == 'a' && events[0].input.getKind() == cellui::Input::Kind::PRESS);
  CHECK(events[1].input.getKind() == cellui::Input::Kind::RELEASE);
}

TEST(sdl_window_a_dead_key_makes_nothing_and_the_next_key_makes_the_character) {
  TestWindow w;
  if (!w) return;
  editing(w);
  // The dead key: no text. Then 'e' with the sequence's result.
  pushKey(SDLK_APOSTROPHE, SDL_SCANCODE_APOSTROPHE, true);
  pushKey(SDLK_APOSTROPHE, SDL_SCANCODE_APOSTROPHE, false);
  pushKey(SDLK_E, SDL_SCANCODE_E, true);
  pushText("\xC3\xA9");
  pushKey(SDLK_E, SDL_SCANCODE_E, false);
  auto events = w.events();
  CHECK(events.size() == 2);
  if (events.size() != 2) return;
  CHECK(events[0].input.getId() == 0xE9 && events[0].input.getKind() == cellui::Input::Kind::PRESS);
  CHECK(events[1].input.getId() == 0xE9 && events[1].input.getKind() == cellui::Input::Kind::RELEASE);
}

TEST(sdl_window_text_with_no_key_is_typed_as_keys) {
  TestWindow w;
  if (!w) return;
  editing(w);
  pushText("\xC3\xB6k");
  auto events = w.events();
  CHECK(events.size() == 4);
  if (events.size() != 4) return;
  CHECK(events[0].input.getId() == 0xF6 && events[2].input.getId() == 'k');
}

TEST(sdl_window_reports_composed_text) {
  TestWindow w;
  if (!w) return;
  CHECK(std::string(SDL_GetHint(SDL_HINT_IME_IMPLEMENTED_UI)) == "composition");
  w.events();  // what opening it brought
  pushEditing("xy", 1, 1);
  pushEditing("");
  const auto events = w.events();
  CHECK(events.size() == 2);
  if (events.size() != 2) return;
  CHECK(events[0].type == cellui::BackendEvent::Type::COMPOSITION && events[0].text == "xy" && events[0].start == 1 && events[0].length == 1);
  CHECK(events[1].type == cellui::BackendEvent::Type::COMPOSITION && events[1].text.empty());
}

TEST(sdl_window_leaves_an_input_methods_keys_to_it_while_it_composes) {
  TestWindow w;
  if (!w) return;
  const auto tap = [](SDL_Keycode key, SDL_Scancode scancode) {
    pushKey(key, scancode, true);
    pushKey(key, scancode, false);
  };
  w.events();  // what opening it brought
  pushEditing("xy");
  tap(SDLK_RETURN, SDL_SCANCODE_RETURN);
  tap(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
  tap(SDLK_LEFT, SDL_SCANCODE_LEFT);
  tap(SDLK_BACKSPACE, SDL_SCANCODE_BACKSPACE);
  CHECK(w.events().size() == 1);
  pushEditing("");
  tap(SDLK_RETURN, SDL_SCANCODE_RETURN);
  CHECK(w.events().size() == 3);
}

TEST(sdl_window_takes_text_where_a_frame_says_so_with_or_without_a_cursor_shown) {
  TestWindow w;
  if (!w) return;
  int n = 0;
  SDL_Window ** windows = SDL_GetWindows(&n);
  SDL_Window * window = n ? windows[0] : nullptr;
  SDL_free(windows);
  CHECK(window);
  const CellBuffer frame(w.backend->rows(), w.backend->cols());
  w.backend->present(frame, cellui::CursorRequest{false, 1, 1, true});
  CHECK(SDL_TextInputActive(window));
  w.backend->present(frame);
  CHECK(!SDL_TextInputActive(window));
}

TEST(sdl_window_a_keypad_digit_is_typed_once) {
  TestWindow w;
  if (!w) return;
  editing(w);
  pushKey(SDLK_KP_1, SDL_SCANCODE_KP_1, true, false, SDL_KMOD_NUM);
  pushText("1");
  pushKey(SDLK_KP_1, SDL_SCANCODE_KP_1, false, false, SDL_KMOD_NUM);
  auto events = w.events();
  CHECK(events.size() == 2);
  CHECK(!events.empty() && events[0].input.getId() == '1');
  // A layout whose keypad has a decimal comma types that.
  pushKey(SDLK_KP_PERIOD, SDL_SCANCODE_KP_PERIOD, true, false, SDL_KMOD_NUM);
  pushText(",");
  pushKey(SDLK_KP_PERIOD, SDL_SCANCODE_KP_PERIOD, false, false, SDL_KMOD_NUM);
  events = w.events();
  CHECK(events.size() == 2);
  CHECK(!events.empty() && events[0].input.getId() == ',');
  // The keys that are shortcuts of their own type their character in a field.
  pushKey(SDLK_KP_DIVIDE, SDL_SCANCODE_KP_DIVIDE, true);
  pushText("/");
  pushKey(SDLK_KP_DIVIDE, SDL_SCANCODE_KP_DIVIDE, false);
  events = w.events();
  CHECK(events.size() == 2);
  CHECK(!events.empty() && events[0].input.getId() == '/');
  // With no text behind it the key is still a key.
  pushKey(SDLK_KP_1, SDL_SCANCODE_KP_1, true);
  pushKey(SDLK_KP_1, SDL_SCANCODE_KP_1, false);
  events = w.events();
  CHECK(events.size() == 2);
}

TEST(sdl_window_keys_are_keys_when_no_text_is_being_typed) {
  TestWindow w;
  if (!w) return;
  w.backend->present(CellBuffer(w.backend->rows(), w.backend->cols()));
  w.events();
  pushKey(SDLK_APOSTROPHE, SDL_SCANCODE_APOSTROPHE, true);
  auto events = w.events();
  CHECK(events.size() == 1);
}

namespace {
// The one press `events` holds, as what a widget would be handed.
cellui::KeyDown pressed(const std::vector<cellui::BackendEvent> & events) {
  for (const auto & e : events)
    if (e.type == cellui::BackendEvent::Type::INPUT && e.input.getKind() != cellui::Input::Kind::RELEASE)
      return cellui::InputDispatcher::keyDownFor(e.input);
  return {};
}
}  // namespace

TEST(sdl_window_shift_with_a_letter_types_the_capital_and_stays_that_key) {
  TestWindow w;
  if (!w) return;
  editing(w);
  struct Case { SDL_Keycode key; SDL_Scancode scancode; SDL_Keymod mod; const char * text; int id; bool shift; };
  const Case cases[] = {
    {SDLK_Z, SDL_SCANCODE_Z, SDL_KMOD_LSHIFT, "Z", 'z', true},
    {SDLK_Z, SDL_SCANCODE_Z, SDL_KMOD_CAPS, "Z", 'z', false},
    {SDLK_Z, SDL_SCANCODE_Z, static_cast<SDL_Keymod>(SDL_KMOD_CAPS | SDL_KMOD_LSHIFT), "z", 'z', true},
    // Outside ASCII: a key of a layout that has such a letter.
    {0xE4, SDL_SCANCODE_APOSTROPHE, SDL_KMOD_LSHIFT, "\xC3\x84", 0xE4, true},
    {0xE4, SDL_SCANCODE_APOSTROPHE, SDL_KMOD_CAPS, "\xC3\x84", 0xE4, false},
    // A key whose text is not its own id: a layout whose shortcuts go by Latin letters.
    {SDLK_F, SDL_SCANCODE_F, SDL_KMOD_NONE, "f", 'f', false},
  };
  for (const Case & c : cases) {
    pushKey(c.key, c.scancode, true, false, c.mod);
    pushText(c.text);
    pushKey(c.key, c.scancode, true, true, c.mod);
    pushText(c.text);
    pushKey(c.key, c.scancode, false, false, c.mod);
    const auto events = w.events();
    CHECK(events.size() == 3);
    if (events.size() != 3) continue;
    for (int i = 0; i < 2; i++) {
      const cellui::KeyDown down = cellui::InputDispatcher::keyDownFor(events[static_cast<size_t>(i)].input);
      CHECK(down.key == c.id && down.mods.shift == c.shift && down.text == c.text && down.repeat == (i == 1));
    }
    CHECK(events[2].input.getId() == c.id && events[2].input.getKind() == cellui::Input::Kind::RELEASE);
  }
}

TEST(sdl_window_shortcuts_are_the_unshifted_key_and_type_nothing) {
  TestWindow w;
  if (!w) return;
  for (const bool typing : {false, true}) {
    if (typing) editing(w);
    for (const SDL_Keymod mod : {SDL_KMOD_LCTRL, SDL_KMOD_LALT, SDL_KMOD_LGUI}) {
      for (const SDL_Keymod shift : {SDL_KMOD_NONE, SDL_KMOD_LSHIFT, SDL_KMOD_CAPS}) {
        const auto both = static_cast<SDL_Keymod>(mod | shift);
        pushKey(SDLK_Z, SDL_SCANCODE_Z, true, false, both);
        pushKey(SDLK_Z, SDL_SCANCODE_Z, false, false, both);
        const cellui::KeyDown down = pressed(w.events());
        CHECK(down.key == 'z' && down.text.empty() && down.mods.shift == (shift == SDL_KMOD_LSHIFT));
      }
    }
  }
}

// The pixels round the cells: 2 at scale 1.
static int margin(const TestWindow & w) { return static_cast<int>(std::lround(2 * w.backend->display().display_scale)); }

TEST(sdl_window_reports_the_pointer_in_cells_and_the_wheel_as_buttons) {
  TestWindow w;
  if (!w) return;
  w.events();
  const int cw = w.backend->display().cell_px_width, ch = w.backend->display().cell_px_height;
  SDL_Event move{};
  move.type = SDL_EVENT_MOUSE_MOTION;
  move.motion.x = static_cast<float>(margin(w) + cw * 5 + cw / 2);
  move.motion.y = static_cast<float>(margin(w) + ch * 3 + ch / 2);
  SDL_PushEvent(&move);
  SDL_Event press{};
  press.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  press.button.button = SDL_BUTTON_LEFT;
  press.button.down = true;
  press.button.x = move.motion.x;
  press.button.y = move.motion.y;
  SDL_PushEvent(&press);
  SDL_Event wheel{};
  wheel.type = SDL_EVENT_MOUSE_WHEEL;
  wheel.wheel.y = -1.0f;  // towards the person: down
  SDL_PushEvent(&wheel);
  auto events = w.events();
  CHECK(events.size() == 3);
  if (events.size() < 3) return;
  CHECK(events[0].input.getId() == cellui::Key::Motion && events[0].input.getX() == 5 && events[0].input.getY() == 3);
  CHECK(events[0].input.getFx() > 5.4f && events[0].input.getFx() < 5.6f);
  CHECK(events[1].input.getId() == cellui::Key::Button1 && events[1].input.getKind() == cellui::Input::Kind::PRESS);
  CHECK(events[2].input.getId() == cellui::Key::Button5 && events[2].input.getX() == 5);
}

TEST(sdl_window_reports_pointer_departure_and_reentry_at_the_same_position) {
  TestWindow w;
  if (!w) return;
  w.events();
  SDL_Event move{};
  move.type = SDL_EVENT_MOUSE_MOTION;
  move.motion.x = static_cast<float>(margin(w) + w.backend->display().cell_px_width * 3);
  move.motion.y = static_cast<float>(margin(w) + w.backend->display().cell_px_height * 2);
  SDL_PushEvent(&move);
  w.events();

  SDL_Event leave{};
  leave.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
  SDL_PushEvent(&leave);
  SDL_PushEvent(&move);
  bool left = false, returned = false;
  for (const auto & e : w.events()) {
    if (e.type == cellui::BackendEvent::Type::POINTER_LEAVE) left = true;
    if (left && e.type == cellui::BackendEvent::Type::INPUT && e.input.getId() == cellui::Key::Motion) returned = true;
  }
  CHECK(left && returned);
}

TEST(sdl_window_shows_the_pointer_shape_the_frame_asked_for_where_the_pointer_is) {
  TestWindow w;
  if (!w) return;
  auto & host = dynamic_cast<SdlHost &>(w.backend->host());
  const int cw = w.backend->display().cell_px_width, ch = w.backend->display().cell_px_height;
  SDL_Event move{};
  move.type = SDL_EVENT_MOUSE_MOTION;
  move.motion.x = static_cast<float>(margin(w) + cw * 2);
  move.motion.y = static_cast<float>(margin(w) + ch * 2);
  SDL_PushEvent(&move);
  w.events();
  cellui::FrameInfo info;
  info.mouse_cursors.push_back({1, 1, 4, 4, cellui::MouseCursor::TEXT});
  w.backend->present(CellBuffer(w.backend->rows(), w.backend->cols()), {}, {}, &info);
  CHECK(host.shownCursor() == cellui::MouseCursor::TEXT);
  // The pointer leaves the area: the arrow.
  move.motion.x = static_cast<float>(margin(w) + cw * 20);
  SDL_PushEvent(&move);
  w.events();
  CHECK(host.shownCursor() == cellui::MouseCursor::DEFAULT);
}

TEST(sdl_window_goes_fullscreen_and_back) {
  TestWindow w;
  if (!w) return;
  // Whether the screen then fills is the window manager's to say; the request is what is ours.
  CHECK(w.backend->setFullscreen(true));
  CHECK(w.backend->setFullscreen(false));
}

TEST(sdl_window_shares_what_is_left_over_of_the_cells_between_the_sides) {
  TestWindow w;
  if (!w) return;
  w.events();
  const int cw = w.backend->display().cell_px_width, ch = w.backend->display().cell_px_height;
  SDL_Window * window = SDL_GetKeyboardFocus();
  if (!window) {
    int count = 0;
    SDL_Window ** windows = SDL_GetWindows(&count);
    if (count == 1) window = windows[0];
    SDL_free(windows);
  }
  CHECK(window != nullptr);
  if (!window) return;
  // Ten pixels more than a whole number of cells each way: five on each side.
  CHECK(SDL_SetWindowSize(window, cw * 40 + 10, ch * 12 + 10));
  SDL_SyncWindow(window);
  w.events();
  CHECK(w.backend->cols() == 40 && w.backend->rows() == 12);
  SDL_Event move{};
  move.type = SDL_EVENT_MOUSE_MOTION;
  move.motion.x = static_cast<float>(5 + cw * 3);
  move.motion.y = static_cast<float>(5 + ch * 2);
  SDL_PushEvent(&move);
  bool seen = false;
  for (const auto & e : w.events()) {
    if (e.type != cellui::BackendEvent::Type::INPUT || e.input.getId() != cellui::Key::Motion) continue;
    seen = true;
    CHECK(e.input.getFx() == 3.0f && e.input.getFy() == 2.0f);
  }
  CHECK(seen);
}

TEST(sdl_window_reports_a_close_and_the_focus) {
  TestWindow w;
  if (!w) return;
  w.events();
  SDL_Event lost{};
  lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
  SDL_PushEvent(&lost);
  SDL_Event quit{};
  quit.type = SDL_EVENT_QUIT;
  SDL_PushEvent(&quit);
  auto events = w.events();
  CHECK(events.size() == 2);
  if (events.size() < 2) return;
  CHECK(events[0].type == cellui::BackendEvent::Type::FOCUS && !events[0].focused);
  CHECK(events[1].type == cellui::BackendEvent::Type::CLOSE);
}

// For a person to look at: CELLUI_HOLD_MS keeps the gallery page on the window that long.
TEST(sdl_window_shows_the_gallery_page) {
  const char * hold = std::getenv("CELLUI_HOLD_MS");
  if (!hold) return;
  TestWindow w;
  if (!w) return;
  const int rows = w.backend->rows(), cols = w.backend->cols();
  const cellui::DisplayInfo & display = w.backend->display();
  cellui::Theme theme = cellui::Theme::dark();
  cellui::StyleProvider styles(theme);
  CellBuffer buffer(rows, cols);
  cellui::SurfacePlane plane(buffer, styles);
  plane.setProportionalText(display.proportional_text);
  plane.setCellPixelSize(display.cell_px_height, display.cell_px_width);
  plane.setDisplayScale(display.display_scale);
  plane.setHdrPictures(display.hdr_pictures);
  cellui::Gallery gallery(plane, theme, w.backend->createCharts());
  plane.refresh();
  cellui::FrameInfo info;
  info.text_runs = plane.takeTextRuns();
  info.borders = plane.takeBorders();
  w.backend->present(buffer, {}, plane.images(), &info);
  CHECK(w.backend->lastError().empty());
  SDL_Delay(static_cast<Uint32>(std::atoi(hold)));
}

namespace {

void pushWheel(float x, float y) {
  SDL_Event e{};
  e.type = SDL_EVENT_MOUSE_WHEEL;
  e.wheel.x = x;
  e.wheel.y = y;
  SDL_PushEvent(&e);
}

// The buttons the wheel made of what has been pushed, in order.
std::vector<int> wheelButtons(TestWindow & w) {
  std::vector<int> out;
  for (const auto & e : w.events())
    if (e.type == cellui::BackendEvent::Type::INPUT) out.push_back(e.input.getId());
  return out;
}

}  // namespace

TEST(sdl_window_a_half_notch_never_comes_out_as_the_opposite_button) {
  namespace Key = cellui::Key;
  TestWindow w;
  if (!w) return;
  w.events();
  // Down (towards the person) is Button5, up Button4; right Button7, left Button6.
  pushWheel(0, -0.5f);
  CHECK((wheelButtons(w) == std::vector<int>{Key::Button5}));
  pushWheel(0, -0.5f);
  CHECK(wheelButtons(w).empty());  // the other half of the first event's rounding
  pushWheel(0, -0.5f);
  pushWheel(0, -0.5f);
  CHECK((wheelButtons(w) == std::vector<int>{Key::Button5}));  // four halves are two notches
  pushWheel(0, 0.5f);
  CHECK((wheelButtons(w) == std::vector<int>{Key::Button4}));
  pushWheel(0, 0.5f);
  CHECK(wheelButtons(w).empty());
  pushWheel(0.5f, 0);
  CHECK((wheelButtons(w) == std::vector<int>{Key::Button7}));
  pushWheel(0.5f, 0);
  CHECK(wheelButtons(w).empty());
  pushWheel(-0.5f, 0);
  CHECK((wheelButtons(w) == std::vector<int>{Key::Button6}));
  pushWheel(-0.5f, 0);
  CHECK(wheelButtons(w).empty());
}

TEST(sdl_window_the_wheel_keeps_what_it_has_not_yet_made_into_a_notch) {
  namespace Key = cellui::Key;
  TestWindow w;
  if (!w) return;
  w.events();
  pushWheel(0, -3.0f);
  CHECK((wheelButtons(w) == std::vector<int>{Key::Button5, Key::Button5, Key::Button5}));
  pushWheel(0, 2.0f);
  CHECK((wheelButtons(w) == std::vector<int>{Key::Button4, Key::Button4}));
  // Ten quarters of a notch come to two and a half: two or three, all the one way, the rest kept.
  int total = 0;
  for (int i = 0; i < 10; i++) {
    pushWheel(0, -0.25f);
    for (int button : wheelButtons(w)) {
      CHECK(button == Key::Button5);
      total++;
    }
  }
  CHECK(total == 2 || total == 3);
  // Both axes at once.
  w.events();
  pushWheel(2.0f, -1.0f);
  CHECK((wheelButtons(w) == std::vector<int>{Key::Button5, Key::Button7, Key::Button7}));
}

TEST(sdl_window_a_flipped_wheel_keeps_the_system_direction) {
  namespace Key = cellui::Key;
  TestWindow w;
  if (!w) return;
  w.events();
  SDL_Event e{};
  e.type = SDL_EVENT_MOUSE_WHEEL;
  e.wheel.y = -1.0f;
  e.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
  SDL_PushEvent(&e);
  CHECK((wheelButtons(w) == std::vector<int>{Key::Button5}));
}

namespace {

void resizeWindow(int width, int height) {
  int n = 0;
  SDL_Window ** windows = SDL_GetWindows(&n);
  if (n) SDL_SetWindowSize(windows[0], width, height);
  SDL_free(windows);
}

// The events a window sends as it comes up, taken before a test counts on the window being quiet.
void settle(TestWindow & w) {
  for (int i = 0; i < 10; i++) {
    SDL_Delay(20);
    w.events();
  }
}

// Waits for `done`, pumping the window's events (the ones the application would read are kept).
template <typename Done>
bool waitFor(TestWindow & w, std::vector<cellui::BackendEvent> & seen, Done done) {
  for (int i = 0; i < 150; i++) {
    for (auto & e : w.events()) seen.push_back(std::move(e));
    if (done()) return true;
    SDL_Delay(20);
  }
  return false;
}

}  // namespace

namespace {
// The state of a minimized window is simulated rather than depending on a
// window manager being present in Xvfb.
void postWindowEvent(SDL_EventType type) {
  int n = 0;
  SDL_Window ** windows = SDL_GetWindows(&n);
  CHECK(n > 0);
  SDL_Event event{};
  event.type = type;
  event.window.windowID = n > 0 ? SDL_GetWindowID(windows[0]) : 0;
  SDL_free(windows);
  SDL_PushEvent(&event);
}
}

TEST(sdl_window_equivalent_hdr_events_do_not_repaint_or_announce_a_display_change) {
  TestWindow w;
  if (!w) return;
  auto & host = dynamic_cast<SdlHost &>(w.backend->host());
  settle(w);
  w.backend->present(CellBuffer(w.backend->rows(), w.backend->cols()));
  CHECK(w.backend->lastError().empty());
  settle(w);
  const size_t before = host.presentCount();
  const auto hdr = w.backend->display().hdr;
  for (int i = 0; i < 3; ++i) postWindowEvent(SDL_EVENT_WINDOW_HDR_STATE_CHANGED);
  for (const auto & e : w.events()) CHECK(e.type != cellui::BackendEvent::Type::DISPLAY);
  CHECK(w.backend->display().hdr == hdr);
  CHECK(host.presentCount() == before);
}

TEST(sdl_window_restoring_a_minimised_output_repaints_without_a_new_frame) {
  TestWindow w;
  if (!w) return;
  auto & host = dynamic_cast<SdlHost &>(w.backend->host());
  settle(w);
  w.backend->present(CellBuffer(w.backend->rows(), w.backend->cols()));
  settle(w);
  const size_t before = host.presentCount();
  const size_t frames = w.backend->frameCount();
  host.faults().minimised = true;
  postWindowEvent(SDL_EVENT_WINDOW_MINIMIZED);
  w.events();
  CHECK(host.presentCount() == before);
  CHECK(w.backend->display().hdr && !w.backend->display().hdr->available);
  w.backend->present(CellBuffer(w.backend->rows(), w.backend->cols()));
  CHECK(host.presentCount() == before && w.backend->frameCount() == frames);
  CHECK(!w.backend->nextDeadline().has_value());
  host.faults().minimised = false;
  postWindowEvent(SDL_EVENT_WINDOW_RESTORED);
  std::vector<cellui::BackendEvent> seen;
  CHECK(waitFor(w, seen, [&] { return host.presentCount() > before; }));
  CHECK(w.backend->frameCount() == frames && w.backend->lastError().empty());
}

TEST(sdl_window_out_of_date_present_retries_the_retained_frame_and_suboptimal_recreates) {
  TestWindow w;
  if (!w) return;
  auto & host = dynamic_cast<SdlHost &>(w.backend->host());
  settle(w);
  const size_t before = host.presentCount();
  CellBuffer frame(w.backend->rows(), w.backend->cols());
  host.faults().present = VK_ERROR_OUT_OF_DATE_KHR;
  w.backend->present(frame);
  CHECK(host.presentCount() == before && w.backend->frameCount() == 0);
  CHECK(w.backend->nextDeadline().has_value() && w.backend->lastError().empty());
  for (int i = 0; i < 40 && host.presentCount() == before; ++i) {
    SDL_Delay(20);
    w.backend->eventLoop().iterate(false);
    w.events();
  }
  CHECK(host.presentCount() > before && w.backend->frameCount() == 0);
  host.faults().present = VK_SUBOPTIMAL_KHR;
  w.backend->present(frame);
  w.backend->present(frame);
  CHECK(w.backend->frameCount() == 2 && w.backend->lastError().empty());
}

TEST(sdl_window_a_resize_within_the_same_cells_shows_the_scene_again_with_no_frame_from_the_application) {
  TestWindow w;
  if (!w) return;
  auto & host = dynamic_cast<SdlHost &>(w.backend->host());
  std::vector<cellui::BackendEvent> seen;
  settle(w);
  CellBuffer frame(w.backend->rows(), w.backend->cols());
  w.backend->present(frame);
  CHECK(w.backend->lastError().empty());
  seen.clear();
  const size_t before = host.presentCount();
  const size_t frames = w.backend->frameCount();
  const int cell_w = w.backend->display().cell_px_width;
  int width = 0, height = 0;
  {
    int n = 0;
    SDL_Window ** windows = SDL_GetWindows(&n);
    if (n) SDL_GetWindowSizeInPixels(windows[0], &width, &height);
    SDL_free(windows);
  }
  // A few pixels, not a cell: the grid stays.
  const int nudge = std::max(1, cell_w / 4);
  const int cols = w.backend->cols();
  resizeWindow(width + nudge, height);
  CHECK(waitFor(w, seen, [&] { return host.presentCount() > before; }));
  CHECK(w.backend->cols() == cols);
  for (const auto & e : seen) CHECK(e.type != cellui::BackendEvent::Type::RESIZE);
  CHECK(w.backend->frameCount() == frames);  // the application drew nothing
  CHECK(w.backend->lastError().empty());
}

TEST(sdl_window_a_resize_to_other_cells_shows_the_old_scene_and_then_the_applications_frame) {
  TestWindow w;
  if (!w) return;
  auto & host = dynamic_cast<SdlHost &>(w.backend->host());
  std::vector<cellui::BackendEvent> seen;
  settle(w);
  CellBuffer frame(w.backend->rows(), w.backend->cols());
  w.backend->present(frame);
  seen.clear();
  const size_t before = host.presentCount();
  const int cols = w.backend->cols();
  const int cell_w = w.backend->display().cell_px_width;
  int width = 0, height = 0;
  {
    int n = 0;
    SDL_Window ** windows = SDL_GetWindows(&n);
    if (n) SDL_GetWindowSizeInPixels(windows[0], &width, &height);
    SDL_free(windows);
  }
  resizeWindow(width + 3 * cell_w, height);
  auto resized = [&] {
    for (const auto & e : seen)
      if (e.type == cellui::BackendEvent::Type::RESIZE) return true;
    return false;
  };
  CHECK(waitFor(w, seen, resized));
  CHECK(w.backend->cols() > cols);
  CHECK(host.presentCount() > before);  // shown again at once, as it was
  CellBuffer bigger(w.backend->rows(), w.backend->cols());
  const size_t frames = w.backend->frameCount();
  w.backend->present(bigger);
  CHECK(w.backend->lastError().empty());
  CHECK(w.backend->frameCount() == frames + 1);
  CHECK(w.backend->scene().width() == static_cast<uint32_t>(w.backend->cols() * cell_w));
}

TEST(sdl_window_a_failed_submit_after_an_acquire_leaves_the_next_frame_able_to_show) {
  TestWindow w;
  if (!w) return;
  auto & host = dynamic_cast<SdlHost &>(w.backend->host());
  std::vector<cellui::BackendEvent> seen;
  settle(w);
  CellBuffer frame(w.backend->rows(), w.backend->cols());
  for (int i = 0; i < 3; i++) w.backend->present(frame);
  CHECK(w.backend->frameCount() == 3);
  host.faults().submit = VK_ERROR_OUT_OF_HOST_MEMORY;
  w.backend->present(frame);
  CHECK(w.backend->frameCount() == 3);
  CHECK(w.backend->lastError().find("vkQueueSubmit2") != std::string::npos);
  w.events();
  CHECK(w.said.size() == 1 && !w.backend->dead());
  // The slot's fence still signals and the acquire's semaphore was taken back: frames go on, in every slot.
  for (int i = 0; i < 6; i++) {
    w.backend->present(frame);
    CHECK(w.backend->lastError().empty());
  }
  CHECK(w.backend->frameCount() == 9);
}

TEST(sdl_window_a_surface_that_keeps_going_out_of_date_is_skipped_and_asked_again_a_bounded_number_of_times) {
  TestWindow w;
  if (!w) return;
  auto & host = dynamic_cast<SdlHost &>(w.backend->host());
  std::vector<cellui::BackendEvent> seen;
  settle(w);
  CellBuffer frame(w.backend->rows(), w.backend->cols());
  w.backend->present(frame);
  const size_t before = host.presentCount();
  // Enough to eat the first try and all its retries: three acquires each, six tries.
  host.faults().out_of_date = 1000;
  w.backend->present(frame);
  CHECK(w.backend->lastError().empty() && w.backend->frameCount() == 1);
  CHECK(w.backend->nextDeadline().has_value());
  for (int i = 0; i < 40; i++) {
    SDL_Delay(20);
    w.backend->eventLoop().iterate(false);
  }
  CHECK(host.faults().out_of_date == 1000 - 3 * 6);
  CHECK(!w.backend->nextDeadline().has_value());
  w.events();
  CHECK(w.said.empty() && !w.backend->dead());
  // Out of date a few times and then fine: shown by the retry, with no frame from the application.
  host.faults().out_of_date = 4;
  w.backend->present(frame);
  for (int i = 0; i < 40 && host.presentCount() == before; i++) {
    SDL_Delay(20);
    w.backend->eventLoop().iterate(false);
  }
  CHECK(host.presentCount() > before);
  CHECK(host.faults().out_of_date == 0);
  w.events();
  CHECK(w.said.empty());
}

TEST(sdl_window_a_swap_chain_is_published_only_whole) {
  TestWindow w;
  if (!w) return;
  auto & host = dynamic_cast<SdlHost &>(w.backend->host());
  std::vector<cellui::BackendEvent> seen;
  settle(w);
  CellBuffer frame(w.backend->rows(), w.backend->cols());
  w.backend->present(frame);
  // The next swap chain is made and then fails before it is whole.
  host.faults().publish = true;
  int width = 0, height = 0;
  {
    int n = 0;
    SDL_Window ** windows = SDL_GetWindows(&n);
    if (n) SDL_GetWindowSizeInPixels(windows[0], &width, &height);
    SDL_free(windows);
  }
  const size_t before = host.presentCount();
  resizeWindow(width + std::max(1, w.backend->display().cell_px_width / 4), height);
  CHECK(waitFor(w, seen, [&] { return !w.said.empty(); }));
  CHECK(host.presentCount() == before);
  CHECK(w.said.size() == 1 && !w.backend->dead());
  // It is made again, whole, by the next frame, and no half of the old one is used.
  for (int i = 0; i < 4; i++) {
    w.backend->present(frame);
    CHECK(w.backend->lastError().empty());
  }
  CHECK(host.presentCount() == before + 4);
}

TEST(sdl_window_releases_the_server_caps_lock_on_x11) {
  // Inject only on the dedicated display used for window tests.
  if (!std::getenv("CELLUI_REQUIRE_DISPLAY") && !std::getenv("CELLUI_TEST_X11_CAPS_LOCK")) return;
  TestWindow w;
  if (!w || std::string(SDL_GetCurrentVideoDriver()) != "x11") return;
  if (std::system("command -v xdotool >/dev/null && command -v xset >/dev/null") != 0) return;
  auto locked = [](const char * state) {
    return std::system((std::string("LC_ALL=C xset q | grep -Eq 'Caps Lock: +") + state + "'").c_str()) == 0;
  };
  CHECK(locked("off"));
  if (!locked("off")) return;
  w.events();
  int count = 0;
  SDL_Window ** windows = SDL_GetWindows(&count);
  if (!windows || count != 1) {
    SDL_free(windows);
    CHECK(false);
    return;
  }
  auto props = SDL_GetWindowProperties(windows[0]);
  SDL_free(windows);
  auto id = SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
  CHECK(id > 0);
  if (!id) return;
  auto send = [&](const char * key) {
    const auto command = "xdotool windowfocus " + std::to_string(id) + " key " + key;
    CHECK(std::system(command.c_str()) == 0);
    std::vector<cellui::Input> inputs;
    for (int i = 0; i < 100 && inputs.size() < 2; ++i) {
      SDL_Delay(5);
      for (const auto & event : w.events())
        if (event.type == cellui::BackendEvent::Type::INPUT && (event.input.getId() == cellui::Key::CapsLock || event.input.getId() == 'a')) inputs.push_back(event.input);
    }
    return inputs;
  };
  for (int i = 0; i < 2; ++i) {
    auto keys = send("Caps_Lock");
    CHECK(keys.size() == 2 && keys[0].getId() == cellui::Key::CapsLock && keys[0].getKind() == cellui::Input::Kind::PRESS &&
          keys[1].getId() == cellui::Key::CapsLock && keys[1].getKind() == cellui::Input::Kind::RELEASE);
    CHECK(locked("on"));
    w.backend->releaseCapsLock();
    CHECK(locked("off"));
  }
  auto letters = send("a");
  CHECK(!letters.empty() && letters.front().getTrueCaseId() == 'a');
}

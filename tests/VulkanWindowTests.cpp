#include "TestFramework.h"

#include "Backend.h"
#include "SdlHost.h"

#include <cellui/BufferPlane.h>
#include <cellui/Gallery.h>

#include <SDL3/SDL.h>

#include <cstdlib>

#include <cstdio>

using cellui::CellBuffer;
using cellui::Color;
using namespace cellui::vulkan;

namespace {

// A window on whatever display there is (the CPU device counts); none where there is no display.
struct Window {
  std::unique_ptr<Backend> backend;
  Window() {
    std::string error;
    auto host = SdlHost::create("cellui test", &error);
    if (!host) {
      std::printf("SKIP: no window (%s)\n", error.c_str());
      return;
    }
    backend = Backend::create(std::move(host), true, &error);
    if (!backend) std::printf("SKIP: no Vulkan device for the window (%s)\n", error.c_str());
  }
  explicit operator bool() const { return backend != nullptr; }
  // What the window reports after `push` put one more event to it.
  std::vector<cellui::BackendEvent> events() { return backend->poll(); }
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

TEST(sdl_window_shows_frames_and_knows_its_size) {
  Window w;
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
  Window w;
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
  Window w;
  if (!w) return;
  w.events();
  pushKey(SDLK_A, SDL_SCANCODE_A, true);
  pushKey(SDLK_A, SDL_SCANCODE_A, true, true);
  pushKey(SDLK_A, SDL_SCANCODE_A, false);
  pushKey(SDLK_UP, SDL_SCANCODE_UP, true);
  pushKey(SDLK_UP, SDL_SCANCODE_UP, false);
  pushKey(SDLK_F5, SDL_SCANCODE_F5, true, false, SDL_KMOD_LCTRL);
  pushKey(SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, true);
  auto events = w.events();
  CHECK(events.size() == 6);
  if (events.size() != 6) {
    for (const auto & e : events) std::printf("  event type %d id %d\n", static_cast<int>(e.type), e.input.getId());
    return;
  }
  using Kind = cellui::Input::Kind;
  CHECK(events[0].input.getId() == 'a' && events[0].input.getKind() == Kind::PRESS);
  CHECK(events[1].input.getKind() == Kind::REPEAT);
  CHECK(events[2].input.getKind() == Kind::RELEASE);
  CHECK(events[3].input.getId() == cellui::Key::Up);
  CHECK(events[5].input.getId() == cellui::Key::F5 && events[5].input.hasCtrl());
}

namespace {
void pushText(const char * text) {
  SDL_Event e{};
  e.type = SDL_EVENT_TEXT_INPUT;
  e.text.text = text;
  SDL_PushEvent(&e);
}
// Tells the window a text field has the cursor, as the next frame would.
void editing(Window & w) {
  CellBuffer frame(w.backend->rows(), w.backend->cols());
  w.backend->present(frame, cellui::CursorRequest{true, 1, 1});
  w.events();
}
}  // namespace

TEST(sdl_window_text_that_comes_with_a_key_is_the_key) {
  Window w;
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
  Window w;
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
  Window w;
  if (!w) return;
  editing(w);
  pushText("\xC3\xB6k");
  auto events = w.events();
  CHECK(events.size() == 4);
  if (events.size() != 4) return;
  CHECK(events[0].input.getId() == 0xF6 && events[2].input.getId() == 'k');
}

TEST(sdl_window_keys_are_keys_when_no_text_is_being_typed) {
  Window w;
  if (!w) return;
  w.backend->present(CellBuffer(w.backend->rows(), w.backend->cols()));
  w.events();
  pushKey(SDLK_APOSTROPHE, SDL_SCANCODE_APOSTROPHE, true);
  auto events = w.events();
  CHECK(events.size() == 1);
}

TEST(sdl_window_reports_the_pointer_in_cells_and_the_wheel_as_buttons) {
  Window w;
  if (!w) return;
  w.events();
  const int cw = w.backend->display().cell_px_width, ch = w.backend->display().cell_px_height;
  SDL_Event move{};
  move.type = SDL_EVENT_MOUSE_MOTION;
  move.motion.x = static_cast<float>(cw * 5 + cw / 2);
  move.motion.y = static_cast<float>(ch * 3 + ch / 2);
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

TEST(sdl_window_shows_the_pointer_shape_the_frame_asked_for_where_the_pointer_is) {
  Window w;
  if (!w) return;
  auto & host = dynamic_cast<SdlHost &>(w.backend->host());
  const int cw = w.backend->display().cell_px_width, ch = w.backend->display().cell_px_height;
  SDL_Event move{};
  move.type = SDL_EVENT_MOUSE_MOTION;
  move.motion.x = static_cast<float>(cw * 2);
  move.motion.y = static_cast<float>(ch * 2);
  SDL_PushEvent(&move);
  w.events();
  cellui::FrameInfo info;
  info.mouse_cursors.push_back({1, 1, 4, 4, cellui::MouseCursor::TEXT});
  w.backend->present(CellBuffer(w.backend->rows(), w.backend->cols()), {}, {}, &info);
  CHECK(host.shownCursor() == cellui::MouseCursor::TEXT);
  // The pointer leaves the area: the arrow.
  move.motion.x = static_cast<float>(cw * 20);
  SDL_PushEvent(&move);
  w.events();
  CHECK(host.shownCursor() == cellui::MouseCursor::DEFAULT);
}

TEST(sdl_window_goes_fullscreen_and_back) {
  Window w;
  if (!w) return;
  // Whether the screen then fills is the window manager's to say; the request is what is ours.
  CHECK(w.backend->setFullscreen(true));
  CHECK(w.backend->setFullscreen(false));
}

TEST(sdl_window_reports_a_close_and_the_focus) {
  Window w;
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
  Window w;
  if (!w) return;
  const int rows = w.backend->rows(), cols = w.backend->cols();
  const cellui::DisplayInfo & display = w.backend->display();
  cellui::Theme theme = cellui::Theme::dark();
  cellui::StyleProvider styles(theme);
  CellBuffer buffer(rows, cols);
  cellui::BufferPlane plane(buffer, styles);
  plane.setProportionalText(display.proportional_text);
  plane.setCellPixelSize(display.cell_px_height, display.cell_px_width);
  plane.setDisplayScale(display.display_scale);
  plane.setHdrPictures(display.hdr_pictures);
  cellui::Gallery gallery(plane, theme, display);
  plane.refresh();
  cellui::FrameInfo info;
  info.text_runs = plane.takeTextRuns();
  info.borders = plane.takeBorders();
  w.backend->present(buffer, {}, plane.images(), &info);
  CHECK(w.backend->lastError().empty());
  SDL_Delay(static_cast<Uint32>(std::atoi(hold)));
}

#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/TestBackend.h>
#include <cellui/TextInput.h>
#include <cellui/UiClock.h>

using namespace cellui;

namespace {
struct Fixture {
  test::TestBackend * backend;
  std::unique_ptr<Application> app;
  Fixture() {
    auto owned = std::make_unique<test::TestBackend>(3, 20);
    backend = owned.get();
    app = Application::adopt(std::move(owned));
  }
};
}  // namespace

TEST(text_input_takes_typing_once_focused_and_says_what_changed) {
  Fixture f;
  TextInput in(f.app->screen());
  in.resize(1, 12);
  int changes = 0, submits = 0;
  auto a = in.changed.connect([&] { changes++; });
  auto b = in.submitted.connect([&] { submits++; });
  CHECK(f.app->input().focusNext());
  CHECK(f.app->input().focused() == &in);
  f.backend->pushKey('h');
  f.backend->pushKey('i');
  f.app->settle();
  CHECK(in.text() == "hi" && changes == 2 && submits == 0);
  f.backend->pushKey(Key::Backspace);
  f.app->settle();
  CHECK(in.text() == "h" && changes == 3);
  f.backend->pushKey(Key::Enter);
  f.app->settle();
  CHECK(submits == 1 && in.text() == "h");
  CHECK(f.backend->text().find('h') != std::string::npos);
}

TEST(text_input_makes_a_paste_one_line_and_leaves_escape_to_the_keymap) {
  Fixture f;
  TextInput in(f.app->screen());
  in.resize(1, 12);
  int changes = 0;
  auto a = in.changed.connect([&] { changes++; });
  CHECK(f.app->input().focusNext());
  f.backend->pushPaste("a\nb");
  f.app->settle();
  CHECK(in.text() == "a b" && changes == 1);
  KeyDown esc;
  esc.key = Key::Escape;
  CHECK(in.post(esc) == Handled::no);
}

TEST(text_input_shows_its_hint_only_while_empty_and_unfocused) {
  Fixture f;
  TextInput in(f.app->screen());
  in.resize(1, 12);
  in.setHint("name");
  f.app->settle();
  CHECK(f.backend->text().find("name") != std::string::npos);
  in.setText("x");
  f.app->settle();
  CHECK(f.backend->text().find("name") == std::string::npos);
}

TEST(text_input_desktop_keys_select_replace_and_copy) {
  Fixture f;
  f.app->setKeymapProfile(KeymapProfile::DESKTOP);
  TextInput in(f.app->screen());
  in.resize(1, 12);
  in.setText("hello world");
  CHECK(f.app->input().focusNext());
  f.backend->pushKey('a', kModCtrl);  // select all
  f.backend->pushKey('c', kModCtrl);
  f.app->settle();
  CHECK(f.backend->clipboardText() == "hello world" && in.text() == "hello world");
  f.backend->pushKey('x');  // replaces the selection
  f.app->settle();
  CHECK(in.text() == "x");
  f.backend->pushKey(Key::Left, kModShift);
  f.backend->pushKey('x', kModCtrl);  // cut
  f.app->settle();
  CHECK(in.text().empty() && f.backend->clipboardText() == "x");
}

TEST(text_input_terminal_keys_keep_the_emacs_meaning_of_ctrl_a) {
  Fixture f;
  TextInput in(f.app->screen());
  in.resize(1, 12);
  in.setText("ab");
  CHECK(f.app->input().focusNext());
  f.backend->pushKey('a', kModCtrl);  // beginning of line, no selection
  f.backend->pushKey('z');
  f.app->settle();
  CHECK(in.text() == "zab");
}

TEST(text_input_a_click_places_the_cursor_and_a_drag_selects) {
  Fixture f;
  f.app->setKeymapProfile(KeymapProfile::DESKTOP);
  TextInput in(f.app->screen());
  in.resize(1, 12);
  in.setText("abcdef");
  f.app->settle();
  f.backend->pushMouse(0, 3, Key::Button1);  // the text starts after a cell of padding
  f.backend->pushMouse(0, 3, Key::Button1, 0, Input::Kind::RELEASE);
  f.app->settle();
  f.backend->pushKey('X');
  f.app->settle();
  CHECK(in.text() == "abXcdef");
  f.backend->pushMouse(0, 2, Key::Button1);
  f.backend->pushMotion(0, 5);  // the pointer moving with the button held
  f.backend->pushMouse(0, 5, Key::Button1, 0, Input::Kind::RELEASE);
  f.app->settle();
  f.backend->pushKey(Key::Backspace);
  f.app->settle();
  CHECK(in.text() == "adef");
}

TEST(text_input_a_second_press_selects_the_word) {
  Fixture f;
  f.app->setKeymapProfile(KeymapProfile::DESKTOP);
  TextInput in(f.app->screen());
  in.resize(1, 20);
  in.setText("foo bar baz");
  f.app->settle();
  for (int i = 0; i < 2; i++) {
    f.backend->pushMouse(0, 5, Key::Button1);
    f.backend->pushMouse(0, 5, Key::Button1, 0, Input::Kind::RELEASE);
  }
  f.app->settle();
  f.backend->pushKey('X');
  f.app->settle();
  CHECK(in.text() == "foo X baz");
}

TEST(text_input_repeated_moves_past_the_edge_scroll_and_select_on) {
  Fixture f;
  f.app->setKeymapProfile(KeymapProfile::DESKTOP);
  TextInput in(f.app->screen());
  in.resize(1, 6);
  in.setText("abcdefghijklmnop");
  f.app->settle();
  f.backend->pushMouse(0, 3, Key::Button1);  // focuses it (elsewhere than the press below, which would be a double click)
  f.backend->pushMouse(0, 3, Key::Button1, 0, Input::Kind::RELEASE);
  f.backend->pushKey(Key::Home);
  f.app->settle();
  f.backend->pushMouse(0, 0, Key::Button1);
  for (int i = 0; i < 8; i++) f.backend->pushMotion(0, 12);  // well past the right edge
  f.backend->pushMouse(0, 12, Key::Button1, 0, Input::Kind::RELEASE);
  f.app->settle();
  f.backend->pushKey(Key::Backspace);
  f.app->settle();
  CHECK(in.text() == "ijklmnop");  // eight moves selected eight clusters, not the whole line
}


TEST(text_input_stationary_drag_keeps_requesting_frames_until_the_edge) {
  Fixture f;
  auto clock = std::make_shared<ManualClock>();
  f.app->setClock(clock);
  f.app->setKeymapProfile(KeymapProfile::DESKTOP);
  TextInput in(f.app->screen());
  in.resize(1, 6);
  in.setText("abcdefghijklmnop");
  CHECK(f.app->input().focusNext());
  f.backend->pushKey(Key::Home);
  f.app->settle();
  f.backend->pushMouse(0, 1, Key::Button1);
  f.backend->pushMotion(0, 12);  // just one move, then the pointer stays there
  f.app->step();
  const auto frames = f.backend->frameCount();
  for (int i = 0; i < 50; i++) {
    clock->advance(std::chrono::milliseconds(20));
    f.app->step();
  }
  CHECK(f.backend->frameCount() > frames + 15);
  const auto stopped = f.backend->frameCount();
  for (int i = 0; i < 5; i++) {
    clock->advance(std::chrono::milliseconds(20));
    f.app->step();
  }
  CHECK(f.backend->frameCount() == stopped);  // no more animation at the end
  f.backend->pushMouse(0, 12, Key::Button1, 0, Input::Kind::RELEASE);
  f.backend->pushKey(Key::Backspace);
  f.app->settle();
  CHECK(in.text().empty());
}

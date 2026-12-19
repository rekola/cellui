#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/TestBackend.h>
#include <cellui/TextInput.h>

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

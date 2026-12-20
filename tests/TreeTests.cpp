#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/TestBackend.h>
#include <cellui/Tree.h>

using namespace cellui;

namespace {
struct Fixture {
  test::TestBackend * backend;
  std::unique_ptr<Application> app;
  Fixture() {
    auto owned = std::make_unique<test::TestBackend>(8, 30);
    backend = owned.get();
    app = Application::adopt(std::move(owned));
  }
};

std::vector<TreeRow> rows() {
  return {{0, "Song", true}, {1, "Piano", false}, {1, "Organ", false}, {0, "Library", true}, {1, "a", false}};
}
}  // namespace

TEST(tree_widget_takes_the_focus_and_its_keys_open_close_and_activate) {
  Fixture f;
  Tree tree(f.app->screen());
  tree.resize(6, 30);
  tree.setRows(rows());
  int activated = -1;
  auto a = tree.activated.connect([&](int i) { activated = i; });
  CHECK(f.app->input().focusNext());
  CHECK(f.app->input().focused() == &tree);
  f.backend->pushKey(Key::Down);
  f.app->settle();
  CHECK(tree.cursor() == 0);
  f.backend->pushKey(Key::Down);
  f.backend->pushKey(Key::Enter);  // on Piano: no children
  f.app->settle();
  CHECK(activated == 1);
  f.backend->pushKey(Key::Up);
  f.backend->pushKey(Key::Left);  // up to Song
  f.backend->pushKey(Key::Left);  // closes it
  f.app->settle();
  CHECK(f.backend->text().find("Piano") == std::string::npos);
  CHECK(f.backend->text().find("Library") != std::string::npos);
}

TEST(tree_widget_a_click_on_a_heading_puts_the_cursor_there_and_toggles_it) {
  Fixture f;
  Tree tree(f.app->screen());
  tree.resize(6, 30);
  tree.setRows(rows());
  f.app->settle();
  CHECK(f.backend->text().find("Piano") != std::string::npos);
  f.backend->pushMouse(0, 3, Key::Button1);
  f.backend->pushMouse(0, 3, Key::Button1, 0, Input::Kind::RELEASE);
  f.app->settle();
  CHECK(tree.cursor() == 0);
  CHECK(f.backend->text().find("Piano") == std::string::npos);
}

TEST(tree_widget_a_release_off_the_pressed_row_does_nothing) {
  Fixture f;
  Tree tree(f.app->screen());
  tree.resize(6, 30);
  tree.setRows(rows());
  f.app->settle();
  f.backend->pushMouse(0, 3, Key::Button1);
  f.backend->pushMouse(1, 3, Key::Button1, 0, Input::Kind::RELEASE);
  f.app->settle();
  CHECK(f.backend->text().find("Piano") != std::string::npos);
}

TEST(tree_widget_owned_by_a_focus_holder_takes_keys_only_from_the_owner_and_clicks_itself) {
  Fixture f;
  Tree tree(f.app->screen());
  tree.setFocusable(false);
  tree.resize(6, 30);
  tree.setRows(rows());
  tree.setFocused(true);
  CHECK(!f.app->input().focusNext());
  f.backend->pushKey(Key::Down);
  f.app->settle();
  CHECK(tree.cursor() == -1);
  KeyDown down;
  down.key = Key::Down;
  CHECK(tree.keyDown(down));
  CHECK(tree.cursor() == 0);
  CHECK(tree.keyDown(down));
  CHECK(tree.cursor() == 1);
  f.backend->pushMouse(3, 3, Key::Button1);
  f.backend->pushMouse(3, 3, Key::Button1, 0, Input::Kind::RELEASE);
  f.app->settle();
  CHECK(tree.cursor() == 3);
}

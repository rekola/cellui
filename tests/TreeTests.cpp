#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/TestBackend.h>
#include <cellui/Tree.h>

#include <chrono>
#include <thread>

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

TEST(tree_widget_render_asks_for_a_frame_only_when_it_drew) {
  Fixture f;
  Tree tree(f.app->screen());
  tree.setFocusable(false);
  tree.resize(6, 30);
  tree.setRows(rows());
  // An owner that calls render() from its frame hook must still let the loop go idle.
  f.app->setFrameHook([&] {
    tree.setFocused(true);
    tree.render();
    return true;
  });
  CHECK(f.app->settle(100) < 10);
  tree.setCursor(2);
  CHECK(f.backend->text().find("Organ") != std::string::npos);
  CHECK(f.app->settle(100) < 10);
}

namespace {
struct ProfileFixture : Fixture {
  explicit ProfileFixture(KeymapProfile profile) { app->setKeymapProfile(profile); }
};
}  // namespace

TEST(tree_widget_emacs_keys_move_the_cursor_under_the_terminal_profile) {
  ProfileFixture f(KeymapProfile::TERMINAL);
  Tree tree(f.app->screen());
  tree.resize(6, 30);
  tree.setRows(rows());
  CHECK(f.app->input().focusNext());
  f.backend->pushKey('n', kModCtrl);
  f.backend->pushKey('n', kModCtrl);
  f.app->settle();
  CHECK(tree.cursor() == 1);
  f.backend->pushKey('p', kModCtrl);
  f.app->settle();
  CHECK(tree.cursor() == 0);
  f.backend->pushKey('f', kModCtrl);  // goes in
  f.app->settle();
  CHECK(tree.cursor() == 1);
  f.backend->pushKey('b', kModCtrl);  // up to the heading
  f.app->settle();
  CHECK(tree.cursor() == 0);
  f.backend->pushKey('>', kModAlt);
  f.app->settle();
  CHECK(tree.cursor() == tree.count() - 1);
  f.backend->pushKey('<', kModAlt);
  f.app->settle();
  CHECK(tree.cursor() == 0);
  CHECK(!tree.bindingFor("tree-next").empty());
}

TEST(tree_widget_emacs_keys_are_not_bound_under_the_desktop_profile) {
  ProfileFixture f(KeymapProfile::DESKTOP);
  Tree tree(f.app->screen());
  tree.resize(6, 30);
  tree.setRows(rows());
  CHECK(f.app->input().focusNext());
  f.backend->pushKey('n', kModCtrl);
  f.app->settle();
  CHECK(tree.cursor() == -1);
  f.backend->pushKey(Key::Down);
  f.app->settle();
  CHECK(tree.cursor() == 0);
  CHECK(tree.bindingFor("tree-next") == "Down");
}

TEST(tree_widget_a_modified_arrow_or_a_bare_letter_is_not_taken) {
  Fixture f;
  Tree tree(f.app->screen());
  tree.resize(6, 30);
  tree.setRows(rows());
  tree.view().setCursor(0);
  KeyDown e;
  e.key = Key::Down;
  e.mods.ctrl = true;
  CHECK(!tree.keyDown(e));
  e.mods = {};
  e.mods.alt = true;
  CHECK(!tree.keyDown(e));
  CHECK(tree.cursor() == 0);
  e.mods = {};
  e.key = 'n';
  CHECK(!tree.keyDown(e));
  e.key = Key::Down;
  e.mods = {};
  e.mods.ctrl = true;
  CHECK(!tree.view().keyDown(e));
  CHECK(tree.cursor() == 0);
}

TEST(tree_widget_swap_plane_can_leave_the_owner_of_the_plane_alone) {
  struct Probe : Widget {
    explicit Probe(Plane & p) : Widget(p) { }
    using Widget::swapPlane;
    using Widget::getPlane;
  };
  Fixture f;
  Probe probe(f.app->root());
  const auto tag = probe.getPlane().ownerTag();
  CHECK(tag != 0);
  auto other = probe.getPlane().createChild();
  CHECK(other->ownerTag() == 0);
  probe.swapPlane(other, false);
  CHECK(probe.getPlane().ownerTag() == 0);
  probe.swapPlane(other, false);
  CHECK(other->ownerTag() == 0);
  probe.swapPlane(other);
  CHECK(probe.getPlane().ownerTag() == tag);
}

TEST(tree_first_frame_after_an_idle_period_does_not_jump_by_the_idle_time) {
  DisplayInfo display;
  display.smooth_scroll = true;
  auto owned = std::make_unique<test::TestBackend>(8, 30, display);
  auto app = Application::adopt(std::move(owned));
  auto clock = std::make_shared<ManualClock>();
  app->setClock(clock);
  app->styles().reduced_motion = false;
  app->stylesChanged();
  Tree tree(app->screen());
  tree.resize(4, 30);
  std::vector<TreeRow> many;
  for (int i = 0; i < 30; i++) many.push_back({0, "row " + std::to_string(i), false});
  tree.setRows(many);
  app->settle();
  clock->advance(std::chrono::milliseconds(250));  // idle past the longest tick
  Wheel down{0, 0, 1, 1, 0, -1, {}};
  CHECK(tree.wheel(down));
  // The scroll starts from where it was: no step for the time spent idle.
  CHECK(tree.view().scrollPosition() == 0.0);
  CHECK(tree.view().animating());
}

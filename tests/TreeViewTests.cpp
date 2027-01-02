#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/TestBackend.h>
#include <cellui/Tree.h>
#include <cellui/SurfacePlane.h>
#include <cellui/Input.h>
#include <cellui/TreeView.h>

#include <sstream>

using namespace cellui;

namespace {

// Song > Instruments > Piano, Organ; Tracks > T0; Library > Instruments > a, b.
std::vector<TreeRow> sampleRows() {
  return {
      {0, "Song", true},       {1, "Instruments", true}, {2, "Piano", false}, {2, "Organ", false}, {1, "Tracks", true},
      {2, "T0", false},        {0, "Library", true},     {1, "Instruments", true}, {2, "a", false}, {2, "b", false},
  };
}

struct Fixture {
  StyleProvider styles;
  CellBuffer buffer{12, 30};
  SurfacePlane root{buffer, styles};
  TreeView tree{root};
  Fixture() {
    tree.setRows(sampleRows());
    tree.setArea(0, 0, 12, 30);
  }
  // The tree as drawn, a row to a line, trailing spaces gone.
  std::vector<std::string> lines() {
    tree.render(styles, true);
    root.refresh();
    std::vector<std::string> out;
    std::istringstream in(buffer.toPlainText());
    for (std::string line; std::getline(in, line);) {
      while (!line.empty() && line.back() == ' ') line.pop_back();
      out.push_back(line);
    }
    return out;
  }
  bool key(int k) {
    KeyDown e;
    e.key = k;
    return tree.keyDown(e);
  }
};

}  // namespace

TEST(tree_view_draws_chevrons_on_headings_and_indents_by_level) {
  Fixture f;
  auto lines = f.lines();
  CHECK(lines.size() >= 10);
  CHECK(lines[0] == "▾ Song");
  CHECK(lines[1] == "  ▾ Instruments");
  CHECK(lines[2] == "      Piano");  // a leaf's name lines up with its siblings'
  CHECK(lines[6] == "▾ Library");
}

TEST(tree_view_left_closes_a_heading_and_right_opens_it) {
  Fixture f;
  f.tree.setCursor(0);
  CHECK(f.key(Key::Left));
  CHECK(f.tree.collapsed(0));
  CHECK(f.tree.count() == 5);  // Song, then Library and its rows
  auto lines = f.lines();
  CHECK(lines[0] == "▸ Song");
  CHECK(lines[1] == "▾ Library");
  CHECK(f.key(Key::Right));
  CHECK(!f.tree.collapsed(0));
  CHECK(f.tree.count() == 10);
}

TEST(tree_view_left_on_a_row_goes_up_to_its_heading_and_right_goes_down_into_an_open_one) {
  Fixture f;
  f.tree.setCursor(2);  // Piano
  f.key(Key::Left);
  CHECK(f.tree.cursor() == 1);  // Instruments
  f.key(Key::Left);             // closes it
  CHECK(f.tree.collapsed(1));
  f.key(Key::Left);
  CHECK(f.tree.cursor() == 0);  // Song
  f.key(Key::Right);
  CHECK(f.tree.cursor() == 1);  // open: goes in
  f.key(Key::Right);            // closed Instruments opens
  CHECK(!f.tree.collapsed(1));
  CHECK(f.tree.cursor() == 1);
}

TEST(tree_view_enter_toggles_a_heading_and_activates_any_other_row) {
  Fixture f;
  int activated = -1;
  auto connection = f.tree.activated.connect([&](int row) { activated = row; });
  f.tree.setCursor(1);
  f.key(Key::Enter);
  CHECK(f.tree.collapsed(1));
  CHECK(activated == -1);
  f.key(Key::Enter);
  CHECK(!f.tree.collapsed(1));
  f.tree.setCursor(2);
  f.key(Key::Enter);
  CHECK(activated == 2);
}

TEST(tree_view_headings_named_closed_by_default_start_closed_and_map_back_to_the_rows_given) {
  Fixture f;
  f.tree.setClosedByDefault({"/Library/Instruments"});
  CHECK(f.tree.count() == 8);
  CHECK(f.tree.collapsed(f.tree.shownIndex(7)));
  CHECK(f.tree.shownIndex(8) == -1);  // "a" is hidden
  CHECK(f.tree.sourceIndex(f.tree.count() - 1) == 7);
  CHECK(f.tree.path(f.tree.count() - 1) == "/Library/Instruments");
  // Song's Instruments is another heading of the same name, and starts open.
  CHECK(!f.tree.collapsed(1));
  f.tree.toggle(f.tree.count() - 1);
  CHECK(f.tree.count() == 10);
}

TEST(tree_view_keeps_what_was_opened_or_closed_when_the_rows_change) {
  Fixture f;
  CHECK(!f.tree.setRows(sampleRows()));  // the same rows: nothing changed
  f.tree.toggle(4);                      // Tracks
  CHECK(f.tree.count() == 9);
  auto rows = sampleRows();
  rows.insert(rows.begin() + 6, TreeRow{2, "T1", false});  // a new track, under the closed Tracks
  CHECK(f.tree.setRows(rows));
  CHECK(f.tree.collapsed(4));
  CHECK(f.tree.count() == 9);
}

TEST(tree_view_a_click_moves_the_cursor_and_toggles_a_heading) {
  Fixture f;
  f.lines();
  CHECK(f.tree.rowAt(1, 5) == 1);
  CHECK(f.tree.rowAt(30, 5) == -1);
  CHECK(f.tree.rowAt(10, 5) == -1);  // below the last row
  f.tree.setPressed(1);
  CHECK(f.tree.pressed() == 1);
  f.tree.click(1);
  CHECK(f.tree.cursor() == 1);
  CHECK(f.tree.collapsed(1));
  f.tree.setPressed(-1);
  f.tree.click(2);  // Tracks now
  CHECK(f.tree.cursor() == 2);
}

TEST(tree_view_the_wheel_scrolls_the_view_and_leaves_the_cursor) {
  Fixture f;
  f.tree.setArea(0, 0, 4, 30);
  f.tree.setCursor(0);
  Wheel e;
  e.dy = -1;
  f.tree.wheel(e);
  auto lines = f.lines();
  CHECK(lines[0] == "  ▾ Instruments");
  CHECK(f.tree.cursor() == 0);
}

TEST(tree_view_reduced_motion_finishes_the_scroll_and_cursor) {
  Fixture f;
  f.root.setSmoothScroll(true);
  f.tree.setArea(0, 0, 4, 30);
  f.tree.setCursor(0);
  f.lines();
  f.tree.setCursor(9);
  CHECK(f.tree.animating());
  f.styles.reduced_motion = true;
  f.lines();
  CHECK(!f.tree.animating());
  CHECK(f.tree.rowAt(3, 1) == 9);
  CHECK(f.tree.cursor() == 9);
  f.styles.reduced_motion = false;
  f.lines();
  f.tree.setCursor(0);
  CHECK(f.tree.animating());
}

TEST(tree_view_the_last_rows_scroll_out_from_under_an_overlay_and_a_page_leaves_them) {
  Fixture f;
  f.tree.setArea(0, 0, 6, 30);
  f.tree.setBottomInset(3);
  f.tree.setCursor(0);
  f.key(Key::PageDown);
  CHECK(f.tree.cursor() == 3);  // 6 rows less the 3 under the overlay
  f.tree.setCursor(9);
  f.lines();
  CHECK(f.tree.rowAt(2, 1) == 9);  // the last row is 3 rows above the bottom, clear of the overlay
}

TEST(tree_view_ensure_cursor_puts_it_on_the_first_row_in_view_only_once) {
  Fixture f;
  CHECK(f.tree.cursor() == -1);
  f.tree.ensureCursor();
  CHECK(f.tree.cursor() == 0);
  f.tree.setCursor(3);
  f.tree.ensureCursor();
  CHECK(f.tree.cursor() == 3);
}

TEST(tree_draws_the_steps_that_waited_once_at_the_next_frame) {
  auto made = std::make_unique<test::TestBackend>(12, 30);
  test::TestBackend & screen = *made;
  auto app = Application::adopt(std::move(made));
  Tree tree(ChildOf(app->screen()));
  tree.resize(12, 30);
  std::vector<TreeRow> rows;
  for (int i = 0; i < 200; i++) rows.push_back({0, "row " + std::to_string(i) + ".", false});
  tree.setRows(rows);
  app->input().setFocus(&tree);
  tree.setCursor(0);
  app->settle();
  KeyDown down;
  down.key = Key::Down;
  CHECK(tree.keyDown(down));
  CHECK(tree.view().render(app->styles(), true));  // it was not drawn yet
  for (int i = 0; i < 50; i++) screen.pushKey(Key::Down, 0, Input::Kind::REPEAT);
  app->settle();
  CHECK(tree.cursor() == 51);
  CHECK(screen.frame().toPlainText().find("row 51.") != std::string::npos);
  CHECK(!tree.view().render(app->styles(), true));
  Wheel notch;
  notch.dy = -1;
  CHECK(tree.wheel(notch));
  CHECK(tree.view().render(app->styles(), true));
}

#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/ScrollBody.h>

#include <string>
#include <vector>

using namespace cellui;

namespace {

// A 20 x 40 screen with a box at row 2, column 5; a body of 4 lines from its row 3, 29 columns wide, so the
// scrollbar is on screen column 34, rows 5-8.
struct Fixture {
  StyleProvider styles;
  CellBuffer buffer{20, 40};
  SurfacePlane root{buffer, styles};
  std::unique_ptr<Plane> box = root.createChild();
  ScrollBody body;
  Fixture() {
    box->resize(10, 30);
    box->move(2, 5);
    body.setCount(50);
    layout();
  }
  void layout() {
    const Color c = Color::srgb(0.5f, 0.5f, 0.5f);
    body.layout(root, *box, 2, 5, 3, 4, 29, c, c, c, c);
  }
};

}  // namespace

TEST(scrollbody_scrollbar_drag_follows_the_pointer_and_stops_at_the_end) {
  Fixture f;
  CHECK(f.body.firstLine() == 0);
  CHECK(f.body.press(8, 34));  // the bare track at its bottom: the thumb jumps there
  CHECK(f.body.dragging());
  f.layout();
  CHECK(f.body.firstLine() == 46);
  CHECK(f.body.drag(5, 34));
  f.layout();
  CHECK(f.body.firstLine() == 0);
  CHECK(f.body.release(5, 34));
  CHECK(!f.body.dragging());
}

TEST(scrollbody_press_off_the_scrollbar_is_not_taken) {
  Fixture f;
  CHECK(!f.body.press(8, 10));
  CHECK(!f.body.drag(8, 10));
  CHECK(!f.body.release(8, 10));
}

TEST(scrollbody_has_no_scrollbar_when_everything_fits) {
  Fixture f;
  f.body.setCount(3);
  f.layout();
  CHECK(!f.body.press(5, 34));
}

TEST(scrollbody_keys_scroll_by_lines_and_to_the_ends) {
  Fixture f;
  f.body.scrollBy(7);
  f.layout();
  CHECK(f.body.firstLine() == 7);
  f.body.end();
  f.layout();
  CHECK(f.body.firstLine() == 46);
  f.body.home();
  f.layout();
  CHECK(f.body.firstLine() == 0);
  CHECK(f.body.page() == 3);
}

TEST(scrollbody_reduced_motion_finishes_the_scroll_and_restores_smooth_scrolling) {
  Fixture f;
  f.root.setSmoothScroll(true);
  f.layout();
  f.body.scrollBy(7);
  CHECK(f.body.animating());
  f.styles.reduced_motion = true;
  f.layout();
  CHECK(f.body.firstLine() == 7 && !f.body.animating());
  CHECK(f.body.drawnRows() == 4);
  f.body.end();
  f.layout();
  CHECK(f.body.firstLine() == 46);
  f.styles.reduced_motion = false;
  f.layout();
  f.body.home();
  CHECK(f.body.animating());
  CHECK(f.body.drawnRows() == 5);
}

TEST(scrollbody_lines_have_no_background_of_their_own_over_a_box_that_is_glass) {
  for (bool frosted : {true, false}) {
    Fixture f;
    f.root.setFrostedPopups(frosted);
    f.layout();
    f.root.refresh();
    // The body's own plane is shown over the box: its blank lines are see-through only over glass.
    CHECK(f.body.plane().frostedPopups() == frosted);
    f.body.plane().putstr(0, 0, "line");
    f.root.refresh();
    bool see_through = false;
    for (int r = 0; r < f.buffer.rows(); r++)
      for (int c = 0; c < f.buffer.cols(); c++) see_through |= f.buffer.at(r, c).see_through;
    CHECK(see_through == frosted);
  }
}

TEST(scrollbody_lines_of_several_rows_show_the_same_cut_of_the_whole_text_at_every_offset) {
  Fixture f;
  std::vector<int> heights;
  for (int i = 0; i < 30; i++) heights.push_back(i == 11 ? 200 : 1 + i % 3);
  f.body.setHeights(heights);
  // The text as one long column, a line's name on its first row and its number of rows on each after.
  std::vector<std::string> whole;
  for (size_t i = 0; i < heights.size(); i++) {
    for (int r = 0; r < heights[i]; r++) whole.push_back(std::to_string(i) + "." + std::to_string(r));
  }
  for (int offset = 0; offset + 4 <= static_cast<int>(whole.size()); offset++) {
    f.layout();
    for (int i = f.body.firstLine(); i < f.body.firstLine() + f.body.lineCount(); i++) {
      for (int r = 0; r < heights[static_cast<size_t>(i)]; r++) {
        const int row = f.body.rowOf(i) + r;
        if (row >= 0 && row < f.body.drawnRows()) f.body.plane().putstr(row, 0, std::to_string(i) + "." + std::to_string(r));
      }
    }
    f.root.refresh();
    for (int row = 0; row < 4; row++) {
      const std::string & want = whole[static_cast<size_t>(offset + row)];
      std::string got;
      for (size_t c = 0; c < want.size(); c++) got += f.buffer.at(5 + row, 5 + static_cast<int>(c)).text;
      CHECK(got == want);
    }
    f.body.scrollBy(1);
  }
  // The end of the track is the end of the rows.
  f.body.home();
  f.layout();
  CHECK(f.body.press(8, 34));
  f.layout();
  CHECK(f.body.rowOf(29) + heights[29] == 4);
}

TEST(scrollbody_lines_that_fit_in_rows_have_no_scrollbar) {
  Fixture f;
  f.body.setHeights({2, 2});
  f.layout();
  CHECK(!f.body.press(5, 34));
  CHECK(f.body.lineCount() == 2);
  f.body.setHeights({2, 3});
  f.layout();
  CHECK(f.body.press(5, 34));
}

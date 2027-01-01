#include <cellui/Viewport.h>

#include "TestFramework.h"

#include <cmath>

using namespace cellui;

TEST(scroll_axis_keeps_its_offset_inside_the_content) {
  ScrollAxis axis;
  axis.setExtent(20, 5);
  axis.scrollTo(100);
  CHECK(axis.offset() == 15 && axis.atEnd());
  axis.scrollBy(-100);
  CHECK(axis.offset() == 0 && !axis.atEnd());
  axis.scrollTo(10);
  // The content shrinks: the offset follows it in.
  axis.setExtent(12, 5);
  CHECK(axis.offset() == 7);
  // A content that fits does not scroll at all.
  axis.setExtent(3, 5);
  CHECK(axis.offset() == 0 && axis.maxOffset() == 0);
}

TEST(scroll_axis_reveal_moves_only_as_far_as_needed) {
  ScrollAxis axis;
  axis.setExtent(100, 10);
  axis.reveal(5);
  CHECK(axis.offset() == 0);
  axis.reveal(12);
  CHECK(axis.offset() == 3 && axis.shows(12) && !axis.shows(2));
  axis.reveal(4);
  CHECK(axis.offset() == 3);
  axis.reveal(1);
  CHECK(axis.offset() == 1);
}

TEST(scroll_axis_reveal_keeps_a_margin_from_the_edges) {
  ScrollAxis axis;
  axis.setExtent(100, 10);
  axis.scrollTo(20);
  axis.reveal(28, 3);  // 3 cells below it must show
  CHECK(axis.offset() == 22);
  axis.reveal(24, 3);  // above the margin: 3 cells above it
  CHECK(axis.offset() == 21);
  // The ends of the content stop the slide.
  axis.reveal(0, 3);
  CHECK(axis.offset() == 0);
  axis.reveal(99, 3);
  CHECK(axis.offset() == 90);
  // A margin the view cannot hold is cut down to what fits.
  axis.setExtent(100, 5);
  axis.reveal(50, 10);
  CHECK(axis.shows(50) && axis.offset() == 48);
}

TEST(scroll_axis_reveal_can_keep_room_for_something_drawn_over_the_end) {
  ScrollAxis axis;
  axis.setExtent(100, 10);
  // Three rows at the bottom are covered: the cursor stays above them.
  axis.reveal(9, 0, 3);
  CHECK(axis.offset() == 3);
  axis.reveal(5, 0, 3);
  CHECK(axis.offset() == 3);
  axis.reveal(2, 0, 3);
  CHECK(axis.offset() == 2);
  // A view too small for the margins keeps the index at its top.
  axis.setExtent(100, 2);
  axis.reveal(40, 0, 3);
  CHECK(axis.shows(40) && axis.offset() == 40);
}

TEST(viewport_wheel_scrolls_the_view_and_detaches_it) {
  Viewport view;
  view.setExtent(50, 30, 10, 10);
  CHECK(!view.detached());
  view.wheel(1, false);
  view.wheel(1, false);
  view.wheel(1, true, 4);
  CHECK(view.rows.offset() == 2 && view.cols.offset() == 4 && view.detached());
  view.wheel(-1, false);
  CHECK(view.rows.offset() == 1);
  view.attach();
  CHECK(!view.detached());
  // Not past the ends.
  for (int i = 0; i < 100; i++) view.wheel(1, false);
  CHECK(view.rows.offset() == 40);
}

TEST(scroll_axis_animates_toward_its_offset_when_smooth) {
  ScrollAxis axis;
  axis.setExtent(100, 10);
  axis.setSmooth(true);
  axis.scrollTo(10);
  // The offset is where the view is going, shown() where it is.
  CHECK(axis.offset() == 10 && axis.shown() == 0.0 && axis.animating());
  axis.tick(0);
  axis.tick(ScrollAxis::kSettleSeconds);
  CHECK(axis.shown() > 5.0 && axis.shown() < 7.0);
  CHECK(axis.firstShown() == static_cast<int>(axis.shown()) && axis.fraction() > 0.0 && axis.fraction() < 1.0);
  for (int i = 0; i < 100 && axis.animating(); i++) axis.tick(0.016);
  CHECK(!axis.animating() && axis.shown() == 10.0 && axis.fraction() == 0.0);
  // Back the other way, passing through the fractions.
  axis.scrollTo(0);
  axis.tick(0.016);
  CHECK(axis.shown() < 10.0 && axis.shown() > 0.0);
}

// The seconds a caller has are since its last frame, and before the first one of a movement the view was at rest.
TEST(scroll_axis_does_not_jump_when_a_movement_begins_after_a_rest) {
  const auto begin = [](double seconds) {
    ScrollAxis axis;
    axis.setExtent(100, 10);
    axis.setSmooth(true);
    axis.scrollTo(9);
    axis.tick(seconds);
    return axis;
  };
  ScrollAxis axis = begin(0.1);
  CHECK(axis.shown() > 0 && axis.shown() == begin(1.0 / 60).shown());
  CHECK(begin(0.005).shown() < axis.shown());
  // Under way, all of the time counts, also when it is sent elsewhere.
  const double before = axis.shown();
  axis.scrollTo(20);
  axis.tick(0.1);
  CHECK_NEAR(axis.shown(), 20 - (20 - before) * std::exp(-0.1 / ScrollAxis::kSettleSeconds), 1e-9);
  // And after the next rest it begins anew, by a drag that is let go as well.
  for (int i = 0; i < 100; i++) axis.tick(0.016);
  CHECK(!axis.animating());
  axis.scrollTo(11);
  axis.tick(0.1);
  CHECK_NEAR(20 - axis.shown(), begin(0.1).shown(), 1e-9);
  for (int i = 0; i < 100; i++) axis.tick(0.016);
  axis.dragBy(0.4);
  axis.tick(0.1);
  CHECK(axis.shown() > 11.2);
}

TEST(scroll_axis_index_at_is_what_is_shown_under_a_cell) {
  ScrollAxis axis;
  axis.setExtent(100, 10);
  axis.scrollTo(7);
  CHECK(axis.indexAt(0) == 7 && axis.indexAt(3) == 10);
  axis.setSmooth(true);
  axis.scrollTo(8);
  axis.tick(0);
  axis.tick(ScrollAxis::kSettleSeconds);
  // Between 7 and 8, the view moved more than half a row: row 8 is under the top cell.
  CHECK(axis.shown() > 7.5 && axis.indexAt(0) == 8);
}

TEST(scroll_axis_jumps_when_not_smooth) {
  ScrollAxis axis;
  axis.setExtent(100, 10);
  axis.scrollTo(7);
  CHECK(axis.shown() == 7.0 && !axis.animating() && axis.fraction() == 0.0);
  axis.reveal(40);
  CHECK(axis.shown() == static_cast<double>(axis.offset()));
  // Smooth off again in the middle of an animation: the view lands.
  axis.setSmooth(true);
  axis.scrollTo(0);
  CHECK(axis.animating());
  axis.setSmooth(false);
  CHECK(!axis.animating() && axis.shown() == 0.0);
}

// Smooth and not eased: a drag goes by parts of a cell and rests there; all else is at the offset at once.
TEST(scroll_axis_that_is_not_eased_still_follows_a_drag) {
  ScrollAxis axis;
  axis.setExtent(100, 10);
  axis.setSmooth(true, false);
  axis.scrollTo(20);
  CHECK(axis.shown() == 20.0 && !axis.animating());
  CHECK(axis.dragBy(1.3) == 1.3 || std::abs(axis.shown() - 21.3) < 1e-9);
  CHECK(!axis.animating() && axis.offset() == 21);
  axis.tick(1.0);
  axis.setSmooth(true, false);  // said again, as a widget does before each move
  axis.reveal(25);              // in view already
  CHECK(std::abs(axis.shown() - 21.3) < 1e-9);
  axis.scrollBy(2);
  CHECK(axis.shown() == 23.0);
  // Taken away in the middle of an animation, the easing lands.
  axis.setSmooth(true);
  axis.scrollTo(40);
  axis.tick(0.016);
  CHECK(axis.animating());
  axis.setSmooth(true, false);
  CHECK(axis.shown() == 40.0 && !axis.animating());
}

TEST(scroll_axis_keeps_the_shown_position_inside_a_shrunk_content) {
  ScrollAxis axis;
  axis.setExtent(100, 10);
  axis.setSmooth(true);
  axis.scrollTo(80);
  for (int i = 0; i < 200; i++) axis.tick(0.016);
  axis.setExtent(30, 10);
  CHECK(axis.offset() == 20 && axis.shown() == 20.0);
}

TEST(viewport_reveal_by_page_jumps_to_the_far_end_and_then_holds_still) {
  ScrollAxis axis;
  axis.setExtent(100, 10);
  axis.revealByPage(5);
  CHECK(axis.offset() == 0);
  // Going forward past the end of the view, the cell comes to the first one: a page of 10 cells to go.
  axis.revealByPage(10);
  CHECK(axis.offset() == 10);
  for (int i = 11; i < 20; i++) {
    axis.revealByPage(i);
    CHECK(axis.offset() == 10);
  }
  axis.revealByPage(20);
  CHECK(axis.offset() == 20);
  // Going back, it comes to the last one.
  axis.revealByPage(19);
  CHECK(axis.offset() == 10);
  // The content's ends still hold it.
  axis.revealByPage(0);
  CHECK(axis.offset() == 0);
}

TEST(scroll_axis_without_ends_goes_anywhere_and_reveals_there) {
  ScrollAxis axis;
  axis.setUnbounded(10);
  axis.scrollBy(-25);
  CHECK(axis.offset() == -25 && axis.shown() == -25.0);
  axis.reveal(-40, 2);
  CHECK(axis.offset() == -42);
  axis.reveal(100, 2);
  CHECK(axis.offset() == 93);
}

TEST(scroll_axis_dragged_follows_by_parts_and_settles_on_the_nearest_cell) {
  ScrollAxis axis;
  axis.setExtent(100, 10);
  axis.setSmooth(true);
  CHECK(axis.dragBy(3.75) == 3.75);
  CHECK(axis.shown() == 3.75 && axis.offset() == 4);
  for (int i = 0; i < 100 && axis.animating(); i++) axis.tick(0.016);
  CHECK(axis.shown() == 4.0);
  // The end of the content stops it.
  CHECK(axis.dragBy(-6.5) == -4.0);
  CHECK(axis.shown() == 0.0 && axis.offset() == 0);
}

TEST(scroll_axis_dragged_by_whole_cells_says_what_is_left) {
  ScrollAxis axis;
  axis.setUnbounded(10);
  double pointer = 0.0;
  for (int i = 0; i < 40; i++) {
    pointer -= 0.3;
    pointer -= axis.dragBy(pointer);
    CHECK(axis.fraction() == 0.0 && !axis.animating());
  }
  CHECK(axis.offset() == -12);
}

// Where the display moves the view by itself, a view put between two rows stays there too.
TEST(scroll_axis_put_between_cells_rests_where_the_display_moves_it) {
  ScrollAxis axis;
  axis.setSmooth(true);
  axis.setExtent(100, 10);
  axis.setTimed(true);
  const Glide::TimePoint start{};
  axis.scrollTo(20);
  axis.advance(start, 0);  // on its way
  axis.jumpTo(5.5);
  axis.advance(start + std::chrono::seconds(1), 0);
  CHECK(axis.shown() == 5.5 && !axis.animating());
  CHECK(axis.glide().from == 5.5 && axis.glide().to == 5.5);
}

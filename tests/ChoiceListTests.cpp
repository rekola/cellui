#include "TestFramework.h"

#include <cellui/ChoiceList.h>

using namespace cellui;

TEST(choice_list_starts_on_the_requested_entry_and_clamps_it) {
  ChoiceList list;
  list.reset(5, 3);
  CHECK(list.selected() == 3);
  list.reset(5, 99);
  CHECK(list.selected() == 4);
  list.reset(5, -2);
  CHECK(list.selected() == 0);
}

TEST(choice_list_stops_at_the_ends_instead_of_wrapping) {
  ChoiceList list;
  list.reset(3, 0);
  list.move(-1);
  CHECK(list.selected() == 0);
  list.move(10);
  CHECK(list.selected() == 2);
  list.home();
  CHECK(list.selected() == 0);
  list.end();
  CHECK(list.selected() == 2);
}

TEST(choice_list_empty_has_nothing_to_select_and_does_not_crash) {
  ChoiceList list;
  list.reset(0, 0);
  list.move(1);
  list.end();
  CHECK(list.selected() == 0);
  CHECK(list.firstVisible(4) == 0);
  list.scroll(3, 4);
  CHECK(list.selected() == 0);
}

TEST(choice_list_window_scrolls_only_as_far_as_needed) {
  ChoiceList list;
  list.reset(10, 0);
  CHECK(list.firstVisible(4) == 0);
  list.move(3); // still inside rows 0..3
  CHECK(list.firstVisible(4) == 0);
  list.move(1); // one past the window: it moves by exactly one
  CHECK(list.firstVisible(4) == 1);
  list.move(-1); // back inside - the window stays put
  CHECK(list.firstVisible(4) == 1);
  list.home();
  CHECK(list.firstVisible(4) == 0);
  list.end();
  CHECK(list.firstVisible(4) == 6);
}

TEST(choice_list_opens_scrolled_to_a_selection_below_the_first_window) {
  ChoiceList list;
  list.reset(10, 8);
  auto first = list.firstVisible(4);
  CHECK(first <= 8 && 8 < first + 4);
  CHECK(first == 5);
}

TEST(choice_list_a_window_taller_than_the_list_never_scrolls) {
  ChoiceList list;
  list.reset(3, 2);
  CHECK(list.firstVisible(8) == 0);
}

TEST(choice_list_wheel_scroll_leaves_the_selection_where_it_is_even_out_of_view) {
  ChoiceList list;
  list.reset(10, 0);
  list.scroll(3, 4); // window now 3..6; the selection stays at 0, out of view
  CHECK(list.firstVisible(4) == 3);
  CHECK(list.selected() == 0 && list.detached());
  list.scroll(100, 4); // can't scroll past the end
  CHECK(list.firstVisible(4) == 6);
  list.scroll(-100, 4);
  CHECK(list.firstVisible(4) == 0);
  CHECK(list.selected() == 0);
}

TEST(choice_list_window_returns_to_the_selection_when_it_moves) {
  ChoiceList list;
  list.reset(10, 0);
  list.scroll(5, 4);
  CHECK(list.firstVisible(4) == 5);
  list.move(1);  // the selection is at 1, far above the window
  CHECK(!list.detached());
  CHECK(list.firstVisible(4) == 1);
}

TEST(choice_list_pressed_entry_is_one_that_exists) {
  ChoiceList list;
  list.reset(3, 0);
  list.setPressed(2);
  CHECK(list.pressed() == 2);
  list.setPressed(7);
  CHECK(list.pressed() == -1);
}

TEST(choice_list_thumb_is_unset_while_everything_fits_and_follows_the_window_otherwise) {
  ChoiceList list;
  list.reset(4, 0);
  CHECK(!list.thumb(4, 4));
  list.reset(20, 0);
  list.firstVisible(5);
  auto top = list.thumb(5, 5);
  CHECK(top && top->top == 0 && top->size == 1.25);  // 5 of 20 rows of a 5-cell track
  list.end();
  list.firstVisible(5);
  auto bottom = list.thumb(5, 5);
  CHECK(bottom && bottom->top + bottom->size == 5);
}

TEST(choicelist_dragging_the_thumb_scrolls_without_moving_the_selection) {
  cellui::ChoiceList list;
  list.reset(100, 0);
  list.firstVisible(10);
  // Grab the thumb at its top, drag to the middle of the 10-cell track: the window follows, the selection stays.
  CHECK(list.beginThumbDrag(10, 0));
  list.dragThumb(10, 4);
  CHECK(list.offset() > 30 && list.offset() < 60);
  CHECK(list.selected() == 0);
  list.dragThumb(10, 50);  // past the end: the thumb stops there
  CHECK(list.offset() == 90);
  list.dragThumb(10, -5);
  CHECK(list.offset() == 0);
  list.endThumbDrag();
  CHECK(!list.thumbDragging());
  // A press on the bare track jumps the thumb to the pointer.
  CHECK(list.beginThumbDrag(10, 9));
  CHECK(list.offset() == 90);
  list.endThumbDrag();
  // Everything fits: no drag.
  list.reset(5, 0);
  CHECK(!list.beginThumbDrag(10, 0));
}

TEST(choicelist_thumb_drag_does_not_ease) {
  ChoiceList list;
  list.setSmooth(true);
  list.reset(100, 0);
  list.firstVisible(10);
  CHECK(list.beginThumbDrag(10, 0));
  list.dragThumb(10, 5);
  CHECK(!list.animating());
  CHECK(list.shown() == static_cast<double>(list.offset()));
}

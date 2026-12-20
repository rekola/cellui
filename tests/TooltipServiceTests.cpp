#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/InputDispatcher.h>
#include <cellui/TooltipService.h>

using namespace cellui;
using namespace std::chrono_literals;

namespace {

using Clock = TooltipService::Clock;

struct Fixture {
  StyleProvider styles;
  CellBuffer buffer{10, 40};
  SurfacePlane root{buffer, styles};
  Widget top{root};
  InputDispatcher input{top};
  Widget a{root}, b{root};
  int frames = 0;
  TooltipService svc{root, input, [this] { frames++; }};
  Clock::time_point base = Clock::now();

  Fixture() {
    a.attach(top);
    b.attach(top);
    a.resize(1, 10).move(2, 5);  // rows 2, columns 5..14
    b.resize(1, 10).move(5, 5);
    a.setFocusable(true);
    b.setFocusable(true);
    a.setTooltip("Octave");
    layout();
  }
  Clock::time_point at(int ms) const { return base + std::chrono::milliseconds(ms); }
  // Draws the frame, so the dispatcher's hit areas are the plane tree's now.
  void layout() {
    root.refresh();
    input.setHitAreas(root.takeHitAreas());
  }
  std::string text() {
    root.refresh();
    root.takeHitAreas();
    return buffer.toPlainText();
  }
  bool shows(const std::string & s) { return text().find(s) != std::string::npos; }
};

}  // namespace

TEST(a_tooltip_shows_after_the_hover_delay_under_the_pointer) {
  Fixture f;
  f.svc.pointerMoved(2, 6, false, f.at(0));
  CHECK(!f.svc.tick(f.at(499)) && !f.svc.visible());
  CHECK(f.svc.tick(f.at(500)) && f.svc.visible());
  CHECK(f.svc.shownText() == "Octave" && f.shows("Octave"));
  CHECK(f.svc.popup().place().row == 3);  // under the pointer's cell
  CHECK(f.frames > 0);
}

TEST(a_tooltip_waits_again_from_each_move_and_not_over_a_widget_without_one) {
  Fixture f;
  f.svc.pointerMoved(2, 6, false, f.at(0));
  f.svc.pointerMoved(2, 8, false, f.at(400));
  f.svc.tick(f.at(600));
  CHECK(!f.svc.visible());  // the pointer was still moving at 400
  f.svc.tick(f.at(900));
  CHECK(f.svc.visible());
  // b has no tooltip: a pointer resting on it shows nothing, and the one of a is gone.
  f.svc.pointerMoved(5, 6, false, f.at(1000));
  CHECK(!f.svc.visible() && !f.svc.due());
  f.svc.tick(f.at(5000));
  CHECK(!f.svc.visible());
}

TEST(a_shown_tooltip_stays_where_it_opened_while_the_pointer_moves_in_the_widget) {
  Fixture f;
  f.svc.pointerMoved(2, 6, false, f.at(0));
  f.svc.tick(f.at(500));
  const int col = f.svc.popup().place().col;
  f.svc.pointerMoved(2, 12, false, f.at(600));
  CHECK(f.svc.visible() && f.svc.popup().place().col == col);
}

TEST(a_tooltip_hides_when_the_pointer_leaves_the_widget_or_the_display) {
  Fixture f;
  f.svc.pointerMoved(2, 6, false, f.at(0));
  f.svc.tick(f.at(500));
  CHECK(f.shows("Octave"));
  f.svc.pointerMoved(8, 30, false, f.at(600));  // over nothing
  CHECK(!f.svc.visible() && !f.shows("Octave"));
  f.svc.pointerMoved(2, 6, false, f.at(700));
  f.svc.tick(f.at(1200));
  CHECK(f.svc.visible());
  f.svc.pointerLeft();
  CHECK(!f.svc.visible());
}

TEST(a_tooltip_hides_on_a_key_press_and_stays_hidden_until_the_pointer_comes_again) {
  Fixture f;
  f.svc.pointerMoved(2, 6, false, f.at(0));
  f.svc.tick(f.at(500));
  CHECK(f.svc.visible());
  f.svc.dismiss();
  CHECK(!f.svc.visible() && !f.shows("Octave"));
  f.svc.pointerMoved(2, 7, false, f.at(600));  // still on the same widget
  f.svc.tick(f.at(5000));
  CHECK(!f.svc.visible());
  f.svc.pointerMoved(8, 30, false, f.at(6000));
  f.svc.pointerMoved(2, 6, false, f.at(6100));
  f.svc.tick(f.at(6600));
  CHECK(f.svc.visible());
}

TEST(a_tooltip_waiting_is_given_up_by_a_key_press_too) {
  Fixture f;
  f.svc.pointerMoved(2, 6, false, f.at(0));
  f.svc.dismiss();
  f.svc.tick(f.at(5000));
  CHECK(!f.svc.visible());
}

TEST(a_drag_shows_no_tooltip_and_hides_the_one_shown) {
  Fixture f;
  f.svc.pointerMoved(2, 6, false, f.at(0));
  f.svc.tick(f.at(500));
  f.svc.pointerMoved(2, 7, true, f.at(600));
  CHECK(!f.svc.visible());
}

TEST(the_focused_widgets_tooltip_shows_after_the_focus_delay_with_no_pointer) {
  Fixture f;
  f.input.setFocus(&f.a);
  f.svc.focusMayHaveChanged(f.at(0));
  f.svc.tick(f.at(999));
  CHECK(!f.svc.visible());
  f.svc.tick(f.at(1000));
  CHECK(f.svc.visible() && f.shows("Octave"));
  CHECK(f.svc.popup().place().row == 3 && f.svc.popup().place().col == 5);  // under the widget, from its left edge
}

TEST(a_focus_tooltip_goes_with_a_key_and_does_not_come_back_by_typing_or_with_the_focus_elsewhere) {
  Fixture f;
  f.input.setFocus(&f.a);
  f.svc.tick(f.at(0));
  f.svc.tick(f.at(1000));
  CHECK(f.svc.visible());
  f.svc.dismiss();
  CHECK(!f.svc.visible());
  f.svc.focusMayHaveChanged(f.at(1100));
  f.svc.tick(f.at(9000));
  CHECK(!f.svc.visible());
  // The focus moves to a widget with none, and back.
  f.input.setFocus(&f.b);
  f.svc.tick(f.at(9100));
  f.input.setFocus(&f.a);
  f.svc.tick(f.at(9200));
  f.svc.tick(f.at(10200));
  CHECK(f.svc.visible());
  f.input.setFocus(&f.b);
  f.svc.tick(f.at(10300));
  CHECK(!f.svc.visible());
}

TEST(the_pointers_tooltip_is_not_taken_by_the_focus) {
  Fixture f;
  f.b.setTooltip("Other");
  f.layout();
  f.svc.pointerMoved(5, 6, false, f.at(0));
  f.input.setFocus(&f.a);
  f.svc.tick(f.at(1));
  f.svc.tick(f.at(500));
  CHECK(f.svc.shownText() == "Other");
}

TEST(a_tooltip_near_the_screen_edge_stays_on_the_screen_and_off_the_pointer) {
  Fixture f;
  f.a.resize(1, 6).move(9, 34);  // the last row, to the right edge
  f.a.setTooltip("A rather long tooltip\nof two lines");
  f.layout();
  f.svc.pointerMoved(9, 38, false, f.at(0));
  f.svc.tick(f.at(500));
  CHECK(f.svc.visible());
  const auto p = f.svc.popup().place();
  CHECK(p.row >= 0 && p.col >= 0 && p.row + p.height <= 10 && p.col + p.width <= 40);
  CHECK(p.row + p.height <= 9);  // over the pointer's row, since there is no room under
}

TEST(a_tooltip_follows_a_change_of_its_text_while_shown_and_goes_when_it_is_empty) {
  Fixture f;
  f.svc.pointerMoved(2, 6, false, f.at(0));
  f.svc.tick(f.at(500));
  f.a.setTooltip("Fifth octave");
  CHECK(f.svc.tick(f.at(600)));
  CHECK(f.svc.shownText() == "Fifth octave" && f.shows("Fifth octave") && !f.shows("Octave\n"));
  f.a.setTooltip("");
  f.svc.tick(f.at(700));
  CHECK(!f.svc.visible() && !f.shows("Fifth"));
}

TEST(a_tooltip_goes_with_its_widget) {
  Fixture f;
  {
    Widget c(f.root);
    c.attach(f.top);
    c.resize(1, 5).move(7, 5);
    c.setTooltip("Gone soon");
    f.layout();
    f.svc.pointerMoved(7, 6, false, f.at(0));
    f.svc.tick(f.at(500));
    CHECK(f.svc.visible());
  }
  f.svc.tick(f.at(600));
  CHECK(!f.svc.visible());
}

TEST(a_disabled_service_shows_nothing) {
  Fixture f;
  f.svc.setEnabled(false);
  f.svc.pointerMoved(2, 6, false, f.at(0));
  f.svc.tick(f.at(5000));
  CHECK(!f.svc.visible());
}

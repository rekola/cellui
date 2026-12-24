#include <chrono>
#include <thread>
#include "TestFramework.h"

#include <cellui/InputDispatcher.h>
#include <cellui/SurfacePlane.h>
#include <cellui/Spinner.h>

using namespace cellui;

namespace {

bool offer(Spinner & s, const Input & in) {
  int id = in.getId();
  bool release = in.getKind() == Input::Kind::RELEASE;
  if (id == Key::Button1) return release ? s.release(in.getY(), in.getX()) : s.press(in.getY(), in.getX());
  if (id == Key::Button4 || id == Key::Button5) return s.wheel(id == Key::Button4);
  if (release) return s.keyUp();
  return s.key(InputDispatcher::keyDownFor(in));
}

Input wheel(int id) { return Input(id, 0, 0, false, false, false, false, Input::Kind::PRESS); }
Input clickAt(int y, int x) { return Input(cellui::Key::Button1, y, x, false, false, false, false, Input::Kind::RELEASE); }
Input typed(int id) { return Input(id, 0, 0, false, false, false, false, Input::Kind::PRESS); }

struct Fixture {
  StyleProvider styles;
  CellBuffer buffer{3, 30};
  SurfacePlane root{buffer, styles};
  int value = 4;
  Spinner spin{root, Spinner::Form::COMPACT, "Octave", 0, 8, [this] { return value; }, [this](int v) { value = v; }, Color("#202020"), Color("#c0c0c0")};
  int minus_x = -1, plus_x = -1, field_x = -1;
  Fixture() {
    spin.setAnimated(false);
    spin.resize(1, spin.preferredWidth());
    spin.move(1, 2);
    spin.render(styles, true);
    root.refresh();
    // Find the cells by probing: the arrows are hit-tested, the field is where
    // a click starts editing.
    for (int x = 2; x < 2 + spin.preferredWidth(); x++) {
      if (spin.hitsArrow(1, x)) {
        if (minus_x < 0) minus_x = x;
        plus_x = x;
      }
    }
    field_x = (minus_x + plus_x) / 2;
  }
};

}  // namespace

TEST(spinner_shows_label_arrows_and_value) {
  Fixture f;
  CHECK(f.buffer.toPlainText() == "\n  Octave ◂ 4 ▸\n");
}

TEST(spinner_width_fits_the_widest_value) {
  Fixture f;
  CHECK(f.spin.preferredWidth() == 13);
}

TEST(spinner_render_only_redraws_when_something_changed) {
  Fixture f;
  CHECK(!f.spin.render(f.styles, false));
  f.value = 5;
  CHECK(f.spin.render(f.styles, false));
  f.root.refresh();
  CHECK(f.buffer.toPlainText() == "\n  Octave ◂ 5 ▸\n");
}

TEST(compact_spinner_slides_when_the_value_changes) {
  Fixture f;
  f.spin.setAnimated(true);
  f.value = 5;
  CHECK(f.spin.render(f.styles, false));
  CHECK(f.spin.animating());
}

TEST(spinner_on_a_smooth_display_settles_on_the_new_value) {
  Fixture f;
  auto clock = std::make_shared<ManualClock>();
  f.root.uiContext()->setClock(clock);
  f.root.setSmoothScroll(true);
  f.spin.setAnimated(true);
  f.spin.render(f.styles, true);
  f.value = 5;
  CHECK(f.spin.render(f.styles, false));
  CHECK(f.spin.animating());
  clock->advance(std::chrono::milliseconds(250));
  CHECK(f.spin.render(f.styles, false));
  CHECK(!f.spin.animating());
  f.root.refresh();
  CHECK(f.buffer.toPlainText() == "\n  Octave ◂ 5 ▸\n");
}

TEST(spinner_does_not_slide_with_reduced_motion) {
  Fixture f;
  f.spin.setAnimated(true);
  f.styles.reduced_motion = true;
  f.value = 5;
  CHECK(f.spin.render(f.styles, false));
  CHECK(!f.spin.animating());
  f.root.refresh();
  CHECK(f.buffer.toPlainText() == "\n  Octave ◂ 5 ▸\n");
}

TEST(spinner_reduced_motion_repaints_a_slide_that_is_already_in_progress) {
  Fixture f;
  f.root.setSmoothScroll(true);
  f.spin.setAnimated(true);
  f.spin.render(f.styles, true);
  f.value = 5;
  CHECK(f.spin.render(f.styles, false));
  CHECK(f.spin.animating());
  f.styles.reduced_motion = true;
  CHECK(f.spin.render(f.styles, false));
  CHECK(!f.spin.animating());
  f.root.refresh();
  CHECK(f.buffer.toPlainText() == "\n  Octave ◂ 5 ▸\n");
  f.styles.reduced_motion = false;
  f.value = 6;
  CHECK(f.spin.render(f.styles, false));
  CHECK(f.spin.animating());
}

TEST(spinner_arrow_clicks_and_wheel_step_within_the_range) {
  Fixture f;
  CHECK(offer(f.spin, clickAt(1, f.plus_x)));
  CHECK(f.value == 5);
  CHECK(offer(f.spin, clickAt(1, f.minus_x)));
  CHECK(offer(f.spin, clickAt(1, f.minus_x)));
  CHECK(f.value == 3);
  CHECK(offer(f.spin, wheel(cellui::Key::Button4)));
  CHECK(f.value == 4);
  CHECK(offer(f.spin, wheel(cellui::Key::Button5)));
  CHECK(offer(f.spin, wheel(cellui::Key::Button5)));
  CHECK(f.value == 2);
  f.value = 8;
  offer(f.spin, wheel(cellui::Key::Button4));
  CHECK(f.value == 8);  // clamped at the maximum
}

TEST(spinner_pressing_an_arrow_is_pending_until_release) {
  Fixture f;
  Input press(cellui::Key::Button1, 1, f.plus_x, false, false, false, false, Input::Kind::PRESS);
  CHECK(offer(f.spin, press));
  CHECK(f.spin.arrowPressPending());
  CHECK(f.value == 4);
  CHECK(offer(f.spin, clickAt(1, f.plus_x)));
  CHECK(!f.spin.arrowPressPending());
  CHECK(f.value == 5);
}

TEST(spinner_typing_a_value_commits_when_no_digit_could_follow) {
  Fixture f;
  CHECK(!f.spin.isEditing());
  CHECK(!offer(f.spin, typed('5')));  // not editing: left to the app
  CHECK(offer(f.spin, clickAt(1, f.field_x)));
  CHECK(f.spin.isEditing());
  CHECK(offer(f.spin, typed('7')));  // 70 > 8, so 7 is final
  CHECK(!f.spin.isEditing());
  CHECK(f.value == 7);
}

TEST(spinner_escape_cancels_an_edit_and_other_keys_end_it) {
  Fixture f;
  offer(f.spin, clickAt(1, f.field_x));
  CHECK(offer(f.spin, typed(cellui::Key::Escape)));
  CHECK(!f.spin.isEditing());
  CHECK(f.value == 4);
  offer(f.spin, clickAt(1, f.field_x));
  CHECK(!offer(f.spin, typed('x')));  // ended, and left for the app
  CHECK(!f.spin.isEditing());
}

TEST(spinner_a_paste_types_its_digits_while_editing) {
  Fixture f;
  CHECK(!f.spin.paste("7"));  // not editing
  offer(f.spin, clickAt(1, f.field_x));
  CHECK(f.spin.isEditing());
  CHECK(f.spin.paste(" 7\n"));
  CHECK(!f.spin.isEditing() && f.value == 7);  // 70 > 8: no further digit applies
}

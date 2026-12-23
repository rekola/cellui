#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/Button.h>
#include <cellui/Label.h>
#include <cellui/NumberInput.h>
#include <cellui/TestBackend.h>

#include <limits>
#include <memory>

using namespace cellui;

namespace {
std::unique_ptr<Application> app() { return Application::adopt(std::make_unique<test::TestBackend>(8, 30)); }
}

TEST(number_input_reads_only_a_whole_finite_number) {
  auto a = app();
  NumberInput in(a->screen(), "Amount", 12);
  auto reads = [&](const char * text) {
    in.setText(text);
    return in.value();
  };
  CHECK(reads("12") == 12.0);
  CHECK(reads(" -3.5 ") == -3.5);
  CHECK(reads("+4") == 4.0);
  CHECK(reads("1e3") == 1000.0);
  CHECK(reads(".5") == 0.5);
  for (const char * text : {"", " ", "+", "+-1", "-", "1,5", "12a", "0x10", "inf", "nan", "1e999", "1 2"}) CHECK(!reads(text));
  in.setValue(33.8);
  CHECK(in.text() == "33.8");
  in.setValue(std::numeric_limits<double>::infinity());
  CHECK(in.text() == "33.8");
}

TEST(text_input_says_edited_for_the_user_and_not_for_the_program) {
  auto a = app();
  TextInput in(a->screen(), 10);
  int changed = 0, edited = 0;
  auto c = in.changed.connect([&] { ++changed; });
  auto e = in.edited.connect([&] { ++edited; });
  CHECK(in.getDim() == std::pair(1, 10));
  in.setText("a");
  CHECK(changed == 1 && edited == 0);
  CHECK(in.perform({Action::SetValue, std::string("b")}) == ActionResult::Applied);
  CHECK(changed == 2 && edited == 1);
}

TEST(label_made_with_its_text_is_as_large_as_it_until_resized) {
  auto a = app();
  Label label(a->screen(), "9");
  CHECK(label.getDim() == std::pair(1, 1));
  label.setText("10");
  CHECK(label.getDim() == std::pair(1, 2));
  label.resize(2, 7);
  label.setText("100");
  CHECK(label.getDim() == std::pair(2, 7));
}

TEST(button_with_a_word_for_a_face_is_named_by_it) {
  auto a = app();
  Button word(a->screen(), "Count");
  Button symbol(a->screen(), kInfoGlyph);
  CHECK(word.semantics().name == "Count");
  CHECK(symbol.semantics().name.empty());
}

TEST(text_input_is_a_sunk_box_whose_border_shows_the_focus) {
  auto a = app();
  auto & backend = static_cast<test::TestBackend &>(a->backend());
  TextInput in(a->screen(), 10);
  auto area = [&] {
    a->settle();
    for (const ElevatedArea & e : backend.info().elevations) if (e.inset_shadow) return e;
    return ElevatedArea{};
  };
  const ElevatedArea idle = area();
  CHECK(idle.inset_shadow && idle.cols == 10 && idle.border_px > 0 && !idle.shadow);
  CHECK(a->input().focusNext());
  const ElevatedArea focused = area();
  CHECK(focused.border_px > idle.border_px);
  // The cursor's cell stands above the field, casting nothing, so the inner shadow leaves it alone.
  bool cursor_lifted = false;
  for (const ElevatedArea & e : backend.info().elevations) {
    cursor_lifted |= !e.shadow && !e.inset_shadow && e.elevation > focused.elevation && e.row == focused.row && e.col == focused.col + 1 && e.cols == 1;
  }
  CHECK(cursor_lifted);
}

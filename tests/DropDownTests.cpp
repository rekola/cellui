#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/Button.h>
#include <cellui/DateInput.h>
#include <cellui/DropDown.h>
#include <cellui/TestBackend.h>

#include <memory>

using namespace cellui;

namespace {
std::unique_ptr<Application> app() { return Application::adopt(std::make_unique<test::TestBackend>(10, 40)); }
}

TEST(drop_down_is_as_wide_as_its_widest_option_and_chooses_without_opening) {
  auto a = app();
  DropDown list(a->screen(), "Size", {"small", "very large"});
  CHECK(list.getDim() == std::pair(1, 14));
  int changes = 0;
  auto c = list.changed.connect([&] { ++changes; });
  CHECK(list.selected() == 0 && list.text() == "small");
  list.select(1);
  list.select(1);
  list.select(2);
  list.select(-1);
  CHECK(list.selected() == 1 && changes == 1);
  CHECK(list.perform({Action::SetValue, std::string("small")}) == ActionResult::Applied);
  CHECK(list.perform({Action::SetValue, std::string("none")}) == ActionResult::InvalidArgument);
  CHECK(list.text() == "small" && changes == 2);
}

TEST(date_input_reads_only_a_date_and_marks_the_rest_invalid) {
  using namespace std::chrono_literals;
  auto a = app();
  DateInput date(a->screen(), "Day");
  CHECK(!date.value() && !date.invalid());  // nothing has changed yet
  date.setValue(2028y / 2 / 29);
  CHECK(date.text() == "2028-02-29" && date.value() == 2028y / 2 / 29 && !date.invalid());
  date.setText("2027-02-29");
  CHECK(!date.value() && date.invalid() && date.semantics().state.invalid);
  date.setText("");
  CHECK(date.invalid());
}

TEST(a_disabled_container_disables_and_redraws_what_is_in_it) {
  auto a = app();
  auto & backend = static_cast<test::TestBackend &>(a->backend());
  Widget box{ChildOf(a->screen())};
  box.resize(3, 20);
  Button button(box, "Book");
  int presses = 0;
  auto c = button.clicked.connect([&] { ++presses; });
  auto ink = [&] {
    a->settle();
    return backend.frame().at(0, 1).fg;
  };
  const auto idle = ink();
  box.setEnabled(false);
  CHECK(!button.enabled() && !(ink() == idle));
  CHECK(button.perform({Action::Press}) == ActionResult::Unavailable);
  box.setEnabled(true);
  CHECK(ink() == idle);
  CHECK(presses == 0);
}

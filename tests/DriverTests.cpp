#include "TestFramework.h"

#include <cellui/Button.h>
#include <cellui/Checkbox.h>
#include <cellui/InfoDialog.h>
#include <cellui/TextInput.h>
#include <cellui/testing/Driver.h>

using namespace cellui;
using namespace cellui::testing;

namespace {
struct Form {
  Driver driver;
  Button save{driver.app().screen(), ButtonFace("S", "Save")};
  Button cancel{driver.app().screen(), ButtonFace("C", "Cancel")};
  bool flag = false;
  Checkbox check{driver.app().screen(), "Loop", [this] { return flag; }, [this](bool v) { flag = v; }};
  TextInput name{driver.app().screen()};
  int saved = 0;
  Connection connection;
  Form() {
    connection = save.clicked.connect([this] { saved++; });
    name.setAccessibleName("Name");
    name.setFocusable(true);
    driver.settle();
  }
};
}  // namespace

TEST(driver_finds_a_control_by_role_and_name_and_presses_it) {
  Form f;
  Target save = f.driver.find(Role::Button, "Save");
  CHECK(save.valid());
  CHECK(f.driver.read(save).name == "Save");
  CHECK(f.driver.press(save) == ActionResult::Applied);
  CHECK(f.saved == 1);
}

TEST(driver_toggles_a_checkbox_and_reads_its_state) {
  Form f;
  Target loop = f.driver.find(Role::CheckBox, "Loop");
  CHECK(!f.driver.read(loop).state.checked.value_or(true));
  CHECK(f.driver.act(loop, Action::Toggle) == ActionResult::Applied);
  CHECK(f.flag);
  CHECK(f.driver.read(loop).state.checked.value_or(false));
}

TEST(driver_types_into_the_focused_input) {
  Form f;
  Target name = f.driver.find(Role::TextInput, "Name");
  CHECK(f.driver.act(name, Action::Focus) == ActionResult::Applied);
  f.driver.type("abc");
  CHECK(std::get<std::string>(f.driver.read(name).value) == "abc");
}

TEST(driver_says_why_a_find_failed_and_a_gone_control_is_unavailable) {
  Form f;
  CHECK(!f.driver.find(Role::Button, "Missing").valid());
  CHECK(!f.driver.error().empty());
  Button twin(f.driver.app().screen(), ButtonFace("S", "Save"));
  CHECK(!f.driver.find(Role::Button, "Save").valid());
  CHECK(f.driver.error().find("2 controls") != std::string::npos);
  Target cancel = f.driver.find(Role::Button, "Cancel");
  CHECK(cancel.valid());
  f.cancel.setFace(ButtonFace("C", "Close"));
  CHECK(f.driver.press(cancel) == ActionResult::Unavailable);
  CHECK(f.driver.read(cancel).role == Role::None);
}

TEST(driver_runs_a_script_inside_a_modal_loop_and_time_moves_only_when_told) {
  Form f;
  bool ran = false;
  f.driver.nextTurn([&] { ran = true; f.driver.app().quit(); });
  f.driver.app().backend().eventLoop().iterate(false);
  CHECK(ran);
  auto before = f.driver.app().now();
  f.driver.settle();
  CHECK(f.driver.app().now() == before);
  f.driver.advance(std::chrono::milliseconds(300));
  CHECK(f.driver.app().now() - before == std::chrono::milliseconds(300));
}

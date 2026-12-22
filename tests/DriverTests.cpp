#include "TestFramework.h"

#include <cellui/Button.h>
#include <cellui/Checkbox.h>
#include <cellui/InfoDialog.h>
#include <cellui/Table.h>
#include <cellui/TextInput.h>
#include <cellui/Tree.h>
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

namespace {
struct People : TableModel {
  struct Person { uint64_t key; std::string name; double age; };
  std::vector<Person> people{{7, "Ada", 36}, {3, "Grace", 85}, {9, "Alan", 41}};
  int rowCount() const override { return static_cast<int>(people.size()); }
  std::string text(int row, int column) const override {
    const auto & p = people[static_cast<size_t>(row)];
    return column == 0 ? p.name : std::to_string(static_cast<int>(p.age));
  }
  std::optional<double> number(int row, int column) const override {
    return column == 1 ? std::optional<double>(people[static_cast<size_t>(row)].age) : std::nullopt;
  }
  std::optional<uint64_t> rowKey(int row) const override { return people[static_cast<size_t>(row)].key; }
};

struct TableFixture {
  Driver driver;
  std::shared_ptr<People> model = std::make_shared<People>();
  Table table{driver.app().screen(), driver.app().charts()};
  int activated = -1;
  Connection connection;
  TableFixture() {
    table.setAccessibleName("People");
    table.setColumns({TableColumn{"Name", 12}, TableColumn{"Age", 6, Align::RIGHT}});
    table.setModel(model);
    connection = table.activated.connect([this](int row) { activated = row; });
    driver.settle();
  }
};
}  // namespace

TEST(driver_reads_a_tables_rows_and_cells_from_its_model) {
  TableFixture f;
  Target table = f.driver.find(Role::Table, "People");
  CHECK(table.valid());
  Target grace = f.driver.findPart(table, Role::Row, "Grace");
  CHECK(grace.valid());
  Target age = f.driver.findPart(grace, Role::Cell, "Age");
  CHECK(age.valid());
  CHECK(std::get<double>(f.driver.read(age).value) == 85.0);
  CHECK(std::get<std::string>(f.driver.read(f.driver.findPart(grace, Role::Cell, "Name")).value) == "Grace");
}

TEST(driver_selects_and_activates_a_row_and_sorts_by_a_heading) {
  TableFixture f;
  Target table = f.driver.find(Role::Table, "People");
  Target alan = f.driver.findPart(table, Role::Row, "Alan");
  CHECK(!f.driver.read(alan).state.selected);
  CHECK(f.driver.act(alan, Action::Select) == ActionResult::Applied);
  CHECK(f.driver.read(alan).state.selected);
  CHECK(f.table.selectedRow() == 2);
  CHECK(f.driver.press(alan) == ActionResult::Applied);
  CHECK(f.activated == 2);
  Target heading = f.driver.findPart(table, Role::ColumnHeader, "Age");
  CHECK(f.driver.press(heading) == ActionResult::Applied);
  CHECK(std::get<std::string>(f.driver.read(heading).value) == "ascending");
  auto rows = f.driver.parts(table);
  std::vector<std::string> order;
  for (auto & p : rows) if (p.role == Role::Row) order.push_back(p.name);
  CHECK((order == std::vector<std::string>{"Ada", "Alan", "Grace"}));
}

TEST(driver_keeps_a_row_by_its_key_when_the_model_changes) {
  TableFixture f;
  Target table = f.driver.find(Role::Table, "People");
  Target grace = f.driver.findPart(table, Role::Row, "Grace");
  f.model->people.insert(f.model->people.begin(), {1, "Zed", 20});
  f.table.modelChanged();
  CHECK(f.driver.act(grace, Action::Select) == ActionResult::Applied);
  CHECK(f.table.model()->text(f.table.selectedRow(), 0) == "Grace");
  f.model->people.erase(f.model->people.begin() + 2);
  f.table.modelChanged();
  CHECK(f.driver.act(grace, Action::Select) == ActionResult::Unavailable);
  CHECK(f.driver.read(grace).role == Role::None);
}

TEST(driver_reads_and_operates_a_tree) {
  Driver driver;
  Tree tree(driver.app().screen());
  tree.setAccessibleName("Settings");
  tree.resize(10, 30);
  tree.setRows({{0, "Audio", true}, {1, "Device", false}, {1, "Rate", false}, {0, "Display", true}, {1, "Theme", false}});
  int activated = -1;
  auto connection = tree.activated.connect([&](int i) { activated = i; });
  driver.settle();
  Target t = driver.find(Role::Tree, "Settings");
  CHECK(t.valid());
  auto roots = driver.parts(t);
  CHECK(roots.size() == 2);
  CHECK(roots[0].children.size() == 2);
  Target audio = driver.findPart(t, Role::TreeItem, "Audio");
  CHECK(driver.read(audio).state.expanded.value_or(false));
  CHECK(driver.act(audio, Action::Collapse) == ActionResult::Applied);
  CHECK(!driver.read(audio).state.expanded.value_or(true));
  CHECK(!driver.findPart(t, Role::TreeItem, "Device").valid());  // hidden while closed
  CHECK(driver.act(audio, Action::Expand) == ActionResult::Applied);
  Target theme = driver.findPart(t, Role::TreeItem, "Theme");
  CHECK(driver.act(theme, Action::Select) == ActionResult::Applied);
  CHECK(driver.read(theme).state.selected);
  CHECK(driver.press(theme) == ActionResult::Applied);
  CHECK(activated == tree.view().shownIndex(4));
}

TEST(a_table_and_a_tree_are_user_operated_controls_that_need_a_name) {
  Driver driver;
  Table table(driver.app().screen(), driver.app().charts());
  Tree tree(driver.app().screen());
  CHECK(!hasRequiredSemanticName(table.semantics()));
  CHECK(!hasRequiredSemanticName(tree.semantics()));
  table.setAccessibleName("People");
  tree.setAccessibleName("Settings");
  CHECK(hasRequiredSemanticName(table.semantics()));
  CHECK(hasRequiredSemanticName(tree.semantics()));
}

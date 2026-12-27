#include "TestFramework.h"

#include <cellui/Button.h>
#include <cellui/Cards.h>
#include <cellui/MenuBarWidget.h>
#include <cellui/Checkbox.h>
#include <cellui/ChoiceModal.h>
#include <cellui/FormModal.h>
#include <cellui/ChartModal.h>
#include <cellui/InfoModal.h>
#include <cellui/PopupMenu.h>
#include <cellui/InfoDialog.h>
#include <cellui/Table.h>
#include <cellui/TextInput.h>
#include <cellui/Tree.h>
#include <cellui/testing/Driver.h>

#include <functional>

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

TEST(driver_operates_a_choice_list_in_its_dialog) {
  Driver driver;
  Widget & root = driver.app().widgets();
  ChoiceModal modal(root, driver.app().root(), driver.app().backend().eventLoop(), "Scale", {"12-EDO", "19-EDO", "31-EDO"}, 1);
  std::vector<std::string> seen;
  driver.nextTurn([&] {
    Target dialog = driver.modal();
    CHECK(dialog.role == Role::Dialog);
    CHECK(dialog.name == "Scale");
    Target current = driver.findPart(dialog, Role::ListItem, "19-EDO");
    CHECK(driver.read(current).state.checked.value_or(false));
    CHECK(driver.read(current).state.selected);
    Target third = driver.findPart(dialog, Role::ListItem, "31-EDO");
    CHECK(driver.act(third, Action::Select) == ActionResult::Applied);
    CHECK(driver.read(third).state.selected);
    CHECK(!driver.read(current).state.selected);
    CHECK(driver.act(third, Action::Press) == ActionResult::Applied);
  });
  CHECK(modal.showModal() == 2);
  CHECK(!driver.modal().valid());
  CHECK(!driver.error().empty());
}

TEST(driver_operates_a_menu_and_skips_what_is_disabled) {
  Driver driver;
  Widget & root = driver.app().widgets();
  std::vector<PopupMenu::Item> items{{"Cut"}, {"", true}, {"Paste", false, false}, {"Delete"}};
  PopupMenu menu(root, driver.app().root(), driver.app().backend().eventLoop(), items);
  driver.nextTurn([&] {
    Target m = driver.modal();
    CHECK(m.role == Role::Menu);
    CHECK(driver.parts(m).size() == 3);  // the separator is not an item
    Target paste = driver.findPart(m, Role::MenuItem, "Paste");
    CHECK(!driver.read(paste).state.enabled);
    CHECK(driver.act(paste, Action::Press) == ActionResult::Unavailable);
    Target del = driver.findPart(m, Role::MenuItem, "Delete");
    CHECK(driver.act(del, Action::Press) == ActionResult::Applied);
  });
  CHECK(menu.showModal() == 3);
}

TEST(driver_types_into_the_command_palette_and_chooses_a_command) {
  Driver driver;
  int ran = 0;
  driver.app().commands().define(Command{"first-thing"}, "", "Does the first thing", [&] { ran = 1; });
  driver.app().commands().define(Command{"second-thing"}, "", "Does the second thing", [&] { ran = 2; });
  CHECK(!driver.modal().valid());
  driver.command("command-palette");
  Target palette = driver.modal();
  CHECK(palette.name == "Command palette");
  Target query = driver.findPart(palette, Role::TextInput, "Command");
  CHECK(driver.act(query, Action::SetValue, std::string("second")) == ActionResult::Applied);
  CHECK(driver.parts(palette).size() == 2);  // the query and the one command that matches
  Target second = driver.findPart(palette, Role::ListItem, "second-thing");
  CHECK(second.valid());
  CHECK(driver.read(second).state.selected);
  CHECK(driver.press(second) == ActionResult::Applied);
  CHECK(ran == 2);
  CHECK(!driver.modal().valid());
}

TEST(driver_fills_in_a_form_and_cannot_accept_it_while_it_is_wrong) {
  Driver driver;
  FormField name{"Name"};
  name.required = true;
  FormField qty{"Quantity", FieldKind::NUMBER};
  FormField mode{"Mode", FieldKind::CHOICE};
  mode.options = {"Buy", "Sell"};
  FormField scale{"Scale", FieldKind::SPINNER};
  scale.options = {"12", "19", "31"};
  FormField fee{"Fee", FieldKind::CHECKBOX};
  FormModal form(driver.app().widgets(), driver.app().root(), driver.app().backend().eventLoop(), "Order", {name, qty, mode, scale, fee});
  form.setAnimated(false);
  driver.nextTurn([&] {
    Target d = driver.modal();
    CHECK(d.role == Role::Dialog && d.name == "Order");
    Target ok = driver.findPart(d, Role::Button, "OK");
    CHECK(driver.act(ok, Action::Press) == ActionResult::Unavailable);  // Name is required
    CHECK(driver.read(d).description == "Name is required");
    Target n = driver.findPart(d, Role::TextInput, "Name");
    CHECK(driver.read(n).state.invalid);
    CHECK(driver.act(n, Action::SetValue, std::string("Ada")) == ActionResult::Applied);
    CHECK(!driver.read(n).state.invalid);
    Target q = driver.findPart(d, Role::TextInput, "Quantity");
    CHECK(driver.act(q, Action::SetValue, std::string("12,5")) == ActionResult::Applied);
    CHECK(std::get<double>(driver.read(q).value) == 12.5);
    Target m = driver.findPart(d, Role::SpinButton, "Mode");
    CHECK(driver.act(m, Action::SetValue, std::string("Hold")) == ActionResult::InvalidArgument);
    CHECK(driver.act(m, Action::SetValue, std::string("Sell")) == ActionResult::Applied);
    Target sc = driver.findPart(d, Role::SpinButton, "Scale");
    CHECK(driver.act(sc, Action::SetValue, std::string("31")) == ActionResult::Applied);
    Target f = driver.findPart(d, Role::CheckBox, "Fee");
    CHECK(!driver.read(f).state.checked.value_or(true));
    CHECK(driver.act(f, Action::Toggle) == ActionResult::Applied);
    CHECK(driver.read(f).state.checked.value_or(false));
    CHECK(driver.act(ok, Action::Press) == ActionResult::Applied);
  });
  CHECK(form.showModal() == 0);
  CHECK((form.texts() == std::vector<std::string>{"Ada", "12,5", "Sell", "31", "1"}));
}

TEST(driver_cancels_a_form) {
  Driver driver;
  FormModal form(driver.app().widgets(), driver.app().root(), driver.app().backend().eventLoop(), "Order", {FormField{"Name"}});
  driver.nextTurn([&] { driver.press(driver.findPart(driver.modal(), Role::Button, "Cancel")); });
  CHECK(form.showModal() == ModalDialog::kClosed);
}

TEST(driver_reads_an_info_dialog_and_closes_it) {
  Driver driver;
  InfoModal info(driver.app().widgets(), driver.app().root(), driver.app().backend().eventLoop(), "About", "Some **text**");
  driver.nextTurn([&] {
    Target d = driver.modal();
    CHECK(d.name == "About");
    CHECK(std::get<std::string>(driver.read(d).value) == "Some **text**");
    CHECK(driver.press(driver.findPart(d, Role::Button, "Close")) == ActionResult::Applied);
  });
  CHECK(info.showModal() == 0);
}

TEST(driver_moves_a_charts_cursor_and_reads_the_value_under_it) {
  Driver driver;
  ChartData data;
  data.title = "Price";
  data.values = {1.f, 2.f, 3.f, 4.f};
  data.labels = {"a", "b", "c", "d"};
  ChartModal chart(driver.app().widgets(), driver.app().root(), driver.app().backend().eventLoop(), driver.app().charts(), data);
  driver.nextTurn([&] {
    Target d = driver.modal();
    CHECK(d.name == "Price");
    Target cursor = driver.findPart(d, Role::SpinButton, "Cursor");
    Target reading = driver.findPart(d, Role::Text, "Reading");
    CHECK(std::get<RangeValue>(driver.read(cursor).value).value == 3.0);  // starts at the latest
    CHECK(driver.act(cursor, Action::SetValue, int64_t(1)) == ActionResult::Applied);
    CHECK(chart.cursor() == 1);
    CHECK(std::get<std::string>(driver.read(reading).value) == chart.reading());
    CHECK(driver.act(cursor, Action::SetValue, int64_t(9)) == ActionResult::InvalidArgument);
    CHECK(driver.press(driver.findPart(d, Role::Button, "Close")) == ActionResult::Applied);
  });
  CHECK(chart.showModal() == 0);
}

TEST(driver_says_a_chart_with_no_values_is_loading) {
  Driver driver;
  ChartData data;
  data.title = "Price";
  data.status = "Loading history...";
  ChartModal chart(driver.app().widgets(), driver.app().root(), driver.app().backend().eventLoop(), driver.app().charts(), data);
  driver.nextTurn([&] {
    Target d = driver.modal();
    CHECK(driver.read(d).description == "Loading history...");
    CHECK(!driver.findPart(d, Role::SpinButton, "Cursor").valid());
    driver.press(driver.findPart(d, Role::Button, "Close"));
  });
  chart.showModal();
}

namespace {
CardContent testCard(const std::string & title, const std::string & value) {
  CardContent c;
  c.title = title;
  c.subtitle = "SYM";
  c.value = value;
  c.change = "+1.00 %";
  c.trace = {1, 2, 3};
  c.light = {0.2f, 0.2f, 0.2f};
  return c;
}
}  // namespace

TEST(driver_reads_and_operates_cards_by_section_and_card) {
  Driver driver(Options{30, 80, {}});
  Cards cards(driver.app().screen(), driver.app().charts());
  cards.setAccessibleName("Watchlist");
  cards.resize(30, 80);
  cards.setSections({{"1 day", "", {testCard("Alpha", "4.23"), testCard("Beta", "9.10")}}, {"1 month", "median of 3", {testCard("Gamma", "1.00")}}});
  int section = -1, index = -1;
  auto connection = cards.activated.connect([&](int s, int i) { section = s; index = i; });
  driver.settle();
  Target list = driver.find(Role::List, "Watchlist");
  CHECK(list.valid());
  auto groups = driver.parts(list);
  CHECK(groups.size() == 2);
  CHECK(groups[1].name == "1 month");
  CHECK(std::get<std::string>(groups[1].value) == "median of 3");
  Target beta = driver.findPart(list, Role::Card, "Beta");
  CHECK(beta.valid());
  CHECK(std::get<std::string>(driver.read(beta).value) == "9.10");
  CHECK(std::get<std::string>(driver.read(driver.findPart(beta, Role::Text, "Change")).value) == "+1.00 %");
  CHECK(driver.act(beta, Action::Select) == ActionResult::Applied);
  CHECK(driver.read(beta).state.selected);
  CHECK((cards.cursor() == CardPos{0, 1}));
  CHECK(driver.press(driver.findPart(list, Role::Card, "Gamma")) == ActionResult::Applied);
  CHECK(section == 1 && index == 0);
}

TEST(driver_moves_the_cards_cursor_by_keys_as_a_person_does) {
  Driver driver(Options{30, 80, {}});
  Cards cards(driver.app().screen(), driver.app().charts());
  cards.setAccessibleName("Watchlist");
  cards.resize(30, 80);
  cards.setSections({{"1 day", "", {testCard("Alpha", "4.23"), testCard("Beta", "9.10")}}});
  int index = -1;
  auto connection = cards.activated.connect([&](int, int i) { index = i; });
  driver.settle();
  Target list = driver.find(Role::List, "Watchlist");
  CHECK(driver.act(list, Action::Focus) == ActionResult::Applied);
  driver.key(Key::Right);  // the first key shows where the cursor starts
  driver.key(Key::Right);
  CHECK(driver.read(driver.findPart(list, Role::Card, "Beta")).state.selected);
  driver.key(Key::Enter);
  CHECK(index == 1);
}

TEST(cards_need_a_name) {
  Driver driver;
  Cards cards(driver.app().screen(), driver.app().charts());
  CHECK(!hasRequiredSemanticName(cards.semantics()));
  cards.setAccessibleName("Watchlist");
  CHECK(hasRequiredSemanticName(cards.semantics()));
}

TEST(driver_finds_a_dialog_in_the_tree_and_an_outer_one_waits_for_the_inner) {
  Driver driver;
  FormField mode{"Mode", FieldKind::CHOICE};
  mode.options = {"Buy", "Sell"};
  FormModal form(driver.app().widgets(), driver.app().root(), driver.app().backend().eventLoop(), "Order", {mode});
  bool inner_seen = false;
  driver.nextTurn([&] {
    Target outer = driver.find(Role::Dialog, "Order");
    CHECK(outer.valid());
    CHECK(driver.modal().name == "Order");
    Target field = driver.findPart(outer, Role::SpinButton, "Mode");
    CHECK(driver.act(field, Action::Focus) == ActionResult::Applied);
    // Space opens the drop-down: a menu over the form, run inside the key's own loop.
    // The turn that runs it may come before the key has been taken: wait until the menu is up.
    std::function<void()> inner = [&] {
      Target menu = driver.modal();
      if (menu.role != Role::Menu) {
        driver.nextTurn(inner);
        return;
      }
      inner_seen = true;
      CHECK(!driver.read(outer).state.enabled);
      CHECK(driver.act(field, Action::SetValue, std::string("Sell")) == ActionResult::Unavailable);
      CHECK(driver.act(driver.findPart(menu, Role::MenuItem, "Sell"), Action::Press) == ActionResult::Applied);
    };
    driver.nextTurn(inner);
    driver.key(' ');
    CHECK(inner_seen);
    CHECK(driver.read(outer).state.enabled);
    CHECK(driver.modal().role == Role::Dialog);
    CHECK(std::get<std::string>(driver.read(field).value) == "Sell");
    driver.press(driver.findPart(outer, Role::Button, "Cancel"));
  });
  CHECK(form.showModal() == ModalDialog::kClosed);
  CHECK(!driver.find(Role::Dialog, "Order").valid());
}

TEST(driver_menu_bar_leaves_a_dialog_its_keys) {
  Driver driver;
  MenuBarWidget bar(driver.app().screen());
  bar.setSections({{"File", 'f', {{"Open"}}}});
  driver.settle();
  InfoModal info(driver.app().widgets(), driver.app().root(), driver.app().backend().eventLoop(), "About", "text");
  bool seen = false;
  driver.nextTurn([&] {
    seen = true;
    driver.key('f', kModAlt);
    CHECK(!bar.bar().isOpen());
    driver.key(Key::Escape);
  });
  info.showModal();
  CHECK(seen);
  driver.key('f', kModAlt);
  CHECK(bar.bar().isOpen());
}

TEST(driver_menu_bar_covers_only_its_header_while_closed) {
  Driver driver;
  Widget below{ChildOf(driver.app().screen())};
  below.resize(10, 40);
  MenuBarWidget bar(driver.app().screen());
  bar.setSections({{"File", 'f', {{"One"}, {"Two"}, {"Three"}}}});
  driver.app().backend().requestFrame();
  driver.settle();
  CHECK(driver.app().input().hitTest(0, 5) == &bar);
  CHECK(driver.app().input().hitTest(3, 5) == &below);
  driver.key('f', kModAlt);
  CHECK(driver.app().input().hitTest(3, 5) == &bar);
}

TEST(driver_operates_a_menu_bar_by_its_sections_and_by_keys) {
  Driver driver;
  MenuBarWidget bar(driver.app().screen());
  bar.setAccessibleName("Menu bar");
  bar.setSections({{"File", 'f', {{"Open"}, {"", true}, {"Quit"}}}, {"Help", 'h', {{"About"}}}});
  std::pair<int, int> chosen{-1, -1};
  auto connection = bar.activated.connect([&](int s, int i) { chosen = {s, i}; });
  driver.settle();
  Target menu = driver.find(Role::Menu, "Menu bar");
  CHECK(menu.valid());
  Target file = driver.findPart(menu, Role::Menu, "File");
  CHECK(file.valid());
  CHECK(driver.act(file, Action::Expand) == ActionResult::Applied);
  CHECK(bar.bar().isOpen());
  CHECK(driver.act(driver.findPart(file, Role::MenuItem, "Quit"), Action::Press) == ActionResult::Applied);
  CHECK(chosen == std::pair(0, 2));
  CHECK(!bar.bar().isOpen());
  // Alt and the mnemonic open a section as a person's key does, with no focus on the bar.
  driver.key('h', kModAlt);
  CHECK(bar.bar().openSection() == 1);
  driver.key(Key::Down);
  driver.key(Key::Enter);
  CHECK(chosen == std::pair(1, 0));
}

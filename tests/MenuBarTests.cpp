#include "TestFramework.h"

#include <cellui/InputDispatcher.h>
#include <cellui/SurfacePlane.h>
#include <cellui/MenuBar.h>
#include <cellui/Keymap.h>

using namespace cellui;

namespace {

bool offer(MenuBar & m, const Input & in) {
  int id = in.getId();
  bool release = in.getKind() == Input::Kind::RELEASE;
  if (id == Key::Button1) return release && m.mouseUp(in.getY(), in.getX());
  if (id == Key::Button4 || id == Key::Button5) return m.wheel(id == Key::Button4);
  if (release) return false;
  return m.keyDown(InputDispatcher::keyDownFor(in));
}

std::vector<MenuBar::Section> sections() {
  return {
    {"File", 'f', {{"Open"}, {"", true}, {"Quit"}}},
    {"Help", 'h', {{"About"}}},
  };
}

Input key(int id, bool alt = false) { return Input(id, -1, -1, alt, false, false, false); }
Input click(int y, int x) { return Input(cellui::Key::Button1, y, x, false, false, false, false, Input::Kind::RELEASE); }

}  // namespace

TEST(menubar_header_and_open_section) {
  StyleProvider styles;
  styles.reduced_motion = true;
  CellBuffer b(8, 30);
  SurfacePlane root(b, styles);
  auto plane = root.createChild();
  MenuBar menu(*plane);
  menu.setSections(sections());
  menu.layout(30);
  CHECK(plane->getDim() == std::pair(1, 30));
  root.refresh();
  CHECK(b.toPlainText() == "  File  Help\n");
  CHECK(b.at(0, 2).bold() && !b.at(0, 3).bold());
  CHECK(offer(menu, key('f', true)));
  CHECK(plane->getDim() == std::pair(5, 30));
  root.refresh();
  CHECK(b.toPlainText() == "  File  Help\n   Open\n   ────\n   Quit\n");
  // Nothing is selected until a key or the pointer chooses an item.
  CHECK(menu.selectedItem() < 0);
  offer(menu, key(cellui::Key::Down));
  CHECK(menu.selectedItem() == 0);
  // Down skips the separator, and wraps.
  offer(menu, key(cellui::Key::Down));
  CHECK(menu.selectedItem() == 2);
  offer(menu, key(cellui::Key::Down));
  CHECK(menu.selectedItem() == 0);
  offer(menu, key(cellui::Key::Right));
  CHECK(menu.openSection() == 1 && menu.selectedItem() < 0);
  offer(menu, key(cellui::Key::Down));
  offer(menu, key(cellui::Key::Enter));
  CHECK(!menu.isOpen());
  auto a = menu.takeActivated();
  CHECK(a && a->first == 1 && a->second == 0);
  CHECK(!menu.takeActivated());
}

TEST(menubar_displays_effective_command_bindings_in_the_current_profile) {
  StyleProvider styles;
  styles.reduced_motion = true;
  CellBuffer b(8, 40);
  SurfacePlane root(b, styles);
  auto plane = root.createChild();
  MenuBar menu(*plane);
  Keymap keymap;
  CHECK(keymap.bind(Shortcut{"C-x C-s"}, Command{"save"}));
  CHECK(keymap.bind(Shortcut{.terminal = "C-x C-c", .desktop = "C-q"}, Command{"quit"}));
  CHECK(keymap.bind(Shortcut{.desktop = "Esc"}, Command{"cancel"}));
  root.uiContext()->setCommandBindingProvider([&](const Command & command) { return keymap.bindingFor(command, root.uiContext()->keymapProfile()); });
  menu.setSections({{"File", 'f', {
    {.label = "Save", .command = Command{"save"}},
    {.label = "Quit", .command = Command{"quit"}},
    {.label = "Cancel", .command = Command{"cancel"}},
    {.label = "Choice"},
  }}});
  menu.layout(40);
  menu.open(0);
  root.refresh();
  std::string text = b.toPlainText();
  CHECK(text.find("C-x C-s") != std::string::npos && text.find("C-x C-c") != std::string::npos);
  CHECK(text.find("Ctrl+") == std::string::npos && text.find("Esc") == std::string::npos);
  root.uiContext()->setKeymapProfile(KeymapProfile::DESKTOP);
  menu.draw();
  root.refresh();
  text = b.toPlainText();
  CHECK(text.find("Ctrl+X Ctrl+S") != std::string::npos && text.find("Ctrl+Q") != std::string::npos);
  CHECK(text.find("Esc") != std::string::npos && text.find("C-x") == std::string::npos);
  // A remap changes the menu's displayed shortcut without rebuilding the items.
  keymap.bind(KeymapProfile::DESKTOP, "C-q", Command{"another-command"});
  keymap.bind(KeymapProfile::DESKTOP, "F10", Command{"quit"});
  menu.draw();
  root.refresh();
  text = b.toPlainText();
  CHECK(text.find("Ctrl+Q") == std::string::npos && text.find("F10") != std::string::npos);
}

TEST(menubar_mouse) {
  StyleProvider styles;
  styles.reduced_motion = true;
  CellBuffer b(8, 30);
  SurfacePlane root(b, styles);
  auto plane = root.createChild();
  MenuBar menu(*plane);
  menu.setSections(sections());
  menu.layout(30);
  CHECK(offer(menu, click(0, 3)));
  CHECK(menu.openSection() == 0);
  CHECK(!offer(menu, click(2, 4)));  // the separator
  CHECK(offer(menu, click(3, 4)));
  auto a = menu.takeActivated();
  CHECK(a && a->first == 0 && a->second == 2);
  CHECK(!menu.isOpen());
  CHECK(offer(menu, click(0, 9)));
  CHECK(menu.openSection() == 1);
  CHECK(offer(menu, click(0, 9)));
  CHECK(!menu.isOpen());
  CHECK(!offer(menu, key(cellui::Key::Escape)));
}

TEST(menubar_panel_stays_on_screen_and_is_opaque_without_a_border) {
  StyleProvider styles;
  styles.reduced_motion = true;
  CellBuffer b(4, 12);
  SurfacePlane root(b, styles);
  root.setBgColor(0x80, 0x80, 0x80);
  root.putstr(0, 0, std::string(12, ' '));
  auto plane = root.createChild();
  MenuBar menu(*plane);
  menu.setSections({{"File", 'f', {}}, {"Help", 'h', {{"About it"}}}});
  menu.layout(12);
  menu.open(1);
  root.refresh();
  CHECK(b.toPlainText() == "  File  Help\n   About it\n");
  // The panel is one column wider each side of the label and its colours
  // are its own, not an average with what is below.
  CHECK(b.at(1, 2).bg && b.at(1, 11).bg);
  CHECK(b.at(1, 0).text == " " && !b.at(1, 0).bg);
  CHECK(b.at(0, 0).bg && b.at(0, 0).bg->getRed() == MenuBar::Colors().header_bg.getRed());
}

TEST(menubar_open_section_floats_over_the_planes_below) {
  StyleProvider styles;
  styles.reduced_motion = true;
  CellBuffer b(8, 30);
  SurfacePlane root(b, styles);
  auto plane = root.createChild();
  MenuBar menu(*plane);
  menu.setSections(sections());
  menu.layout(30);
  // A plane created after the bar, at the base, doesn't cover the section.
  auto later = root.createChild();
  later->resize(8, 30);
  later->move(1, 0);
  later->putstr(0, 0, std::string(30, 'x'));
  menu.open(0);
  root.refresh();
  CHECK(b.toPlainText().find("xx Open") != std::string::npos);
  auto areas = root.takeElevations();
  CHECK(areas.size() == 1 && areas[0].name == "menu-section" && areas[0].elevation > 0);
  CHECK(areas[0].row == 1 && areas[0].rows == 4);
  menu.close();
  root.refresh();
  CHECK(root.takeElevations().empty());
}

TEST(menubar_describes_its_sections_and_acts_on_them_by_id) {
  StyleProvider styles;
  styles.reduced_motion = true;
  CellBuffer b(8, 30);
  SurfacePlane root(b, styles);
  auto plane = root.createChild();
  MenuBar menu(*plane);
  menu.setSections(sections());
  menu.layout(30);
  auto parts = menu.semanticParts();
  CHECK(parts.size() == 2);
  CHECK(parts[0].role == Role::Menu && parts[0].name == "File");
  CHECK(!parts[0].state.expanded.value_or(true));
  CHECK(parts[0].children.size() == 2);  // the separator is not an item
  CHECK(menu.performPart(parts[0].id, ActionRequest{Action::Expand}) == ActionResult::Applied);
  CHECK(menu.isOpen() && menu.openSection() == 0);
  CHECK(menu.semanticParts()[0].state.expanded.value_or(false));
  const std::string quit = menu.semanticParts()[0].children[1].id;
  CHECK(menu.performPart(quit, ActionRequest{Action::Select}) == ActionResult::Applied);
  CHECK(menu.semanticParts()[0].children[1].state.selected);
  CHECK(menu.performPart(quit, ActionRequest{Action::Press}) == ActionResult::Applied);
  CHECK(!menu.isOpen());
  CHECK(menu.takeActivated() == std::optional(std::pair(0, 2)));
  CHECK(menu.performPart("s9", ActionRequest{Action::Expand}) == ActionResult::Unavailable);
}

TEST(menubar_wheel_leaves_the_highlight_and_scrolls_only_an_overflowing_section) {
  StyleProvider styles;
  styles.reduced_motion = true;
  for (const int screen_rows : {8, 4}) {
    CellBuffer b(screen_rows, 30);
    SurfacePlane root(b, styles);
    auto plane = root.createChild();
    MenuBar menu(*plane);
    menu.setSections({{"File", 'f', {{"One"}, {"Two"}, {"Three"}, {"Four"}, {"Five"}}}});
    menu.layout(30);
    menu.open(0);
    offer(menu, key(cellui::Key::Down));
    CHECK(menu.wheel(false));
    CHECK(menu.selectedItem() == 0);
    root.refresh();
    const bool scrolled = b.toPlainText().find("One") == std::string::npos;
    CHECK(scrolled == (screen_rows == 4));
  }
}

TEST(menubar_section_grows_out_of_its_name_and_shrinks_back_into_it) {
  StyleProvider styles;
  CellBuffer b(8, 30);
  SurfacePlane root(b, styles);
  auto plane = root.createChild();
  MenuBar menu(*plane);
  menu.setSections(sections());
  menu.layout(30);
  const auto start = std::chrono::steady_clock::now();
  CHECK(offer(menu, key('f', true)));
  CHECK(menu.animating());
  root.refresh();
  // Begun: only the header and a sliver of the panel under the name.
  CHECK(b.toPlainText().find("Open") == std::string::npos);
  menu.tick(start + std::chrono::milliseconds(80));
  root.refresh();
  CHECK(menu.animating());
  menu.tick(start + std::chrono::seconds(1));
  root.refresh();
  CHECK(!menu.animating());
  CHECK(b.toPlainText() == "  File  Help\n   Open\n   ────\n   Quit\n");
  // Closing keeps the panel on the way down and then removes it; the section reads as closed at once.
  const auto closing = std::chrono::steady_clock::now();
  offer(menu, key(cellui::Key::Escape));
  CHECK(!menu.isOpen() && menu.animating());
  menu.tick(closing + std::chrono::seconds(1));
  root.refresh();
  CHECK(!menu.animating());
  CHECK(b.toPlainText() == "  File  Help\n");
  // Moving to the next section does not animate.
  offer(menu, key('f', true));
  menu.tick(std::chrono::steady_clock::now() + std::chrono::seconds(1));
  offer(menu, key(cellui::Key::Right));
  CHECK(!menu.animating());
}

TEST(menubar_does_not_activate_clipped_items_and_uses_the_ui_clock) {
  StyleProvider styles;
  CellBuffer buffer(8, 30);
  SurfacePlane root(buffer, styles);
  auto clock = std::make_shared<ManualClock>();
  root.uiContext()->setClock(clock);
  auto plane = root.createChild();
  MenuBar menu(*plane);
  menu.setSections(sections());
  menu.layout(30);
  menu.open(0);
  CHECK(menu.animating());
  CHECK(!menu.mouseUp(1, menu.sectionColumn(0)));
  CHECK(!menu.takeActivated());
  clock->advance(std::chrono::milliseconds(80));
  menu.tick();
  CHECK(menu.animating());
  styles.reduced_motion = true;
  menu.tick();
  CHECK(!menu.animating() && menu.isOpen());
  menu.close();
  CHECK(!menu.animating());
}

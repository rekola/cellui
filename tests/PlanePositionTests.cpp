#include <cellui/term/CellCharts.h>
#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/Button.h>
#include <cellui/CardView.h>
#include <cellui/Input.h>
#include <cellui/TagBar.h>
#include <cellui/TreeView.h>

#include <optional>
#include <sstream>

using namespace cellui;

// What a widget does with a pointer position and where it puts its planes must not depend on how the plane tree is
// built, so each of these runs inside a container that is not at the origin.

namespace {

constexpr int kPanelRow = 5, kPanelCol = 10;

struct Screen {
  StyleProvider styles;
  CellBuffer buffer{24, 80};
  SurfacePlane root{buffer, styles};
  std::unique_ptr<Plane> panel;
  Screen() {
    panel = root.createChild();
    panel->resize(12, 50);
    root.placeChild(*panel, kPanelRow, kPanelCol);
  }
  // Where `text` is on the screen, in cells.
  std::optional<std::pair<int, int>> find(const std::string & text) {
    root.refresh();
    std::istringstream in(buffer.toPlainText());
    int row = 0;
    for (std::string line; std::getline(in, line); row++) {
      auto at = line.find(text);
      if (at == std::string::npos) continue;
      int col = 0;
      for (size_t i = 0; i < at; i++) col += (static_cast<unsigned char>(line[i]) & 0xC0) != 0x80;
      return std::pair(row, col);
    }
    return std::nullopt;
  }
};

}  // namespace

TEST(a_plane_made_from_another_is_placed_in_its_cells_whatever_the_tree) {
  {
    Screen s;
    auto child = s.panel->createChild();
    child->resize(1, 4);
    s.panel->placeChild(*child, 2, 3);
    CHECK(child->screenPosition() == std::pair(kPanelRow + 2, kPanelCol + 3));
    child->putstr(0, 0, "abcd");
    auto at = s.find("abcd");
    CHECK(at && *at == std::pair(kPanelRow + 2, kPanelCol + 3));
  }
}

TEST(a_tree_view_maps_the_pointer_and_places_its_rows_in_its_parents_cells) {
  {
    Screen s;
    TreeView tree(*s.panel);
    tree.setRows({{0, "Song", true}, {1, "Piano", false}, {1, "Organ", false}});
    tree.setArea(1, 2, 6, 30);
    tree.render(s.styles, true);
    auto organ = s.find("Organ");
    CHECK(organ.has_value());
    if (!organ) return;
    CHECK(organ->first == kPanelRow + 1 + 2);
    CHECK(tree.rowAt(organ->first, organ->second) == 2);
    CHECK(tree.rowAt(organ->first, kPanelCol) == -1);  // left of the area
    CHECK(tree.rowAt(2, 2) == -1);
  }
}

TEST(a_card_view_maps_the_pointer_and_places_its_cards_in_its_parents_cells) {
  {
    Screen s;
    auto charts = cellui::term::cellCharts();
    CardView view(*s.panel, *charts);
    CardContent card;
    card.title = "Alpha";
    card.value = "4.23";
    card.change = "+1.00 %";
    card.trace = {1, 2, 3};
    card.light = {0.2f, 0.2f, 0.2f};
    view.setSections({{"1 day", "", {card}}});
    view.setArea(1, 2, 10, 40);
    view.render(s.styles, true);
    auto alpha = s.find("Alpha");
    CHECK(alpha.has_value());
    if (!alpha) return;
    auto hit = view.cardAt(alpha->first, alpha->second);
    CHECK(hit.has_value());
    CHECK(!view.cardAt(2, 2).has_value());
  }
}

TEST(a_button_and_a_tag_bar_take_the_pointer_where_they_are_on_the_screen) {
  {
    Screen s;
    Button button(*s.panel, ButtonFace{});
    button.resize(1, 6);
    button.placeIn(*s.panel, 2, 3);
    CHECK(button.screenPosition() == std::pair(kPanelRow + 2, kPanelCol + 3));
    int clicks = 0;
    auto connection = button.clicked.connect([&] { clicks++; });
    auto click = [&](int row, int col) {
      MouseDown down;
      down.row = row;
      down.col = col;
      button.post(down);
      MouseUp up;
      up.row = row;
      up.col = col;
      button.post(up);
    };
    click(kPanelRow + 2, kPanelCol + 8);  // its last cell
    CHECK(clicks == 1);
    click(kPanelRow + 2, kPanelCol + 9);  // one past it
    click(2, 3);                          // where it would be if its position were the screen's
    CHECK(clicks == 1);

    TagBar bar(*s.panel);
    bar.resize(1, 30);
    bar.placeIn(*s.panel, 4, 5);
    bar.setTags({"ab", "cd"});
    bar.render();
    MouseDown away;
    away.row = 4;
    away.col = 5;
    bar.post(away);
    CHECK(bar.selected() == -1);
    MouseDown on;
    on.row = kPanelRow + 4;
    on.col = kPanelCol + 5;
    bar.post(on);
    CHECK(bar.selected() == 0);
  }
}

TEST(local_cell_turns_a_screen_position_into_the_widgets_own_cells_whatever_the_tree) {
  Screen s;
  Button button(*s.panel, ButtonFace{});
  button.resize(1, 6);
  button.placeIn(*s.panel, 2, 3);
  CHECK(button.localCell(kPanelRow + 2, kPanelCol + 3) == std::pair(0, 0));
  CHECK(button.localCell(kPanelRow + 2, kPanelCol + 5) == std::pair(0, 2));
  // Not the position in the parent: that would give the same answer here only at the panel's own origin.
  CHECK(button.localCell(2, 3) != std::pair(0, 0));
}

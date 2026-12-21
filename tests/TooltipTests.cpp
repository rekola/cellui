#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/Tooltip.h>

#include <cmath>

using namespace cellui;

namespace {
std::unique_ptr<TooltipContent> table(TooltipTable::Cells cells, int heading_rows = 0, std::vector<TextAlign> align = {}, std::vector<TooltipInk> ink = {}) {
  return std::make_unique<TooltipTable>(std::move(cells), heading_rows, std::move(align), std::move(ink));
}

// Content that is not a table: a block of one character, to show a tooltip holds any content.
struct Block : TooltipContent {
  char ch;
  int height, width;
  Block(char ch_, int height_, int width_) : ch(ch_), height(height_), width(width_) {}
  std::pair<int, int> size(const Plane &) const override { return {height, width}; }
  void paint(Plane & plane, int row, int col, int rows, int cols) const override {
    for (int i = 0; i < rows; i++) plane.putstr(row + i, col, std::string(static_cast<size_t>(cols), ch));
  }
  bool sameAs(const TooltipContent & other) const override {
    const auto * o = dynamic_cast<const Block *>(&other);
    return o && o->ch == ch && o->height == height && o->width == width;
  }
};

struct Fixture {
  StyleProvider styles;
  CellBuffer buffer{10, 40};
  SurfacePlane root{buffer, styles};
  Tooltip tip{root};
  std::string text() {
    root.refresh();
    return buffer.toPlainText();
  }
};
}  // namespace

TEST(a_tooltip_opens_under_a_cell_and_hides) {
  Fixture f;
  CHECK(!f.tip.visible());
  f.tip.show(2, 5, table({{"Name", "Price"}, {"Nokia", "4.20"}}, 1, {TextAlign::LEFT, TextAlign::RIGHT}));
  CHECK(f.tip.visible() && f.tip.place().row == 3 && f.tip.place().col == 5 && f.tip.place().height == 2);
  CHECK(f.text().find("Nokia") != std::string::npos && f.text().find("4.20") != std::string::npos);
  f.tip.hide();
  CHECK(!f.tip.visible() && f.text().find("Nokia") == std::string::npos);
}

TEST(a_tooltip_goes_over_the_cell_where_there_is_no_room_under_and_stays_on_the_screen) {
  Fixture f;
  f.tip.show(9, 38, table({{"a long line of text"}, {"b"}}));
  CHECK(f.tip.place().row == 7);  // over the cell
  CHECK(f.tip.place().col + f.tip.place().width <= 40);
}

TEST(a_tooltip_shown_again_as_it_is_is_not_made_again_and_no_lines_hides_it) {
  Fixture f;
  f.tip.show(1, 1, table({{"x"}}));
  const Tooltip::Place before = f.tip.place();
  f.tip.show(1, 1, table({{"x"}}));
  CHECK(f.tip.place().row == before.row && f.tip.visible());
  f.tip.show(1, 1, nullptr);
  CHECK(!f.tip.visible());
}

TEST(a_tooltips_heading_is_bold_and_quiet_and_its_columns_line_up_by_their_alignment) {
  Fixture f;
  f.tip.show(1, 2, table({{"Name", "Price"}, {"Nokia", "4.20"}, {"Fortum", "15.50"}}, 1, {TextAlign::LEFT, TextAlign::RIGHT}));
  f.root.refresh();
  const Tooltip::Place p = f.tip.place();
  CHECK(p.height == 3);
  const auto & heading = f.buffer.at(p.row, p.col + 2);
  const auto & data = f.buffer.at(p.row + 1, p.col + 2);
  CHECK(heading.bold() && !data.bold());
  // The prices are set against the right edge of their column: both end in the same cell.
  const std::string text = f.text();
  auto end_of = [&](const char * needle, int line) {
    std::string row;
    int n = 0;
    for (size_t i = 0, start = 0; i <= text.size(); i++)
      if (i == text.size() || text[i] == '\n') {
        if (n++ == line) row = text.substr(start, i - start);
        start = i + 1;
      }
    return row.find(needle) + std::string(needle).size();
  };
  CHECK(end_of("4.20", p.row + 1) == end_of("15.50", p.row + 2));
}

TEST(a_tooltip_holds_any_content_and_a_table_row_can_have_an_ink_of_its_own) {
  Fixture f;
  f.tip.show(1, 1, std::make_unique<Block>('#', 2, 6));
  CHECK(f.tip.place().height == 2 && f.tip.place().width == 6 + 4);
  CHECK(f.text().find("######") != std::string::npos);
  f.tip.show(1, 1, table({{"used"}, {"left out"}, {"plain"}}, 0, {}, {TooltipInk::Emphasis, TooltipInk::Quiet}));
  f.root.refresh();
  const Tooltip::Place p = f.tip.place();
  const auto & used = f.buffer.at(p.row, p.col + 2);
  const auto & left = f.buffer.at(p.row + 1, p.col + 2);
  const auto & plain = f.buffer.at(p.row + 2, p.col + 2);
  CHECK(used.fg && *used.fg == f.styles.tooltip_emphasis_color);
  CHECK(left.fg && *left.fg == f.styles.tooltip_fg_color.blend(kQuietInk, f.styles.tooltip_bg_color));
  CHECK(plain.fg && *plain.fg == f.styles.tooltip_fg_color);
}

TEST(a_tooltip_is_drawn_on_its_own_background) {
  Fixture f;
  f.tip.show(2, 5, table({{"Nokia"}}));
  f.root.refresh();
  CHECK(f.buffer.at(f.tip.place().row, f.tip.place().col + 1).bg == f.styles.tooltip_bg_color);
}

TEST(a_tooltip_is_glass_mostly_of_its_own_colour_where_popups_are_glass) {
  Fixture f;
  f.root.setFrostedPopups(true);
  f.tip.show(2, 5, table({{"Nokia"}}));
  f.root.refresh();
  auto layers = f.root.takeBackdropLayers();
  CHECK(layers.size() == 1);
  if (layers.empty()) return;
  CHECK(layers[0].backdrop.tint && *layers[0].backdrop.tint == f.styles.tooltip_bg_color);
  CHECK(layers[0].backdrop.dim > Plane::kFrostedDim);
}

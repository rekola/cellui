#include "TestFramework.h"

#include <cellui/BufferPlane.h>
#include <cellui/Tooltip.h>

using namespace cellui;

namespace {
struct Fixture {
  StyleProvider styles;
  CellBuffer buffer{10, 40};
  BufferPlane root{buffer, styles};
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
  f.tip.show(2, 5, {{"Name", "Price"}, {"Nokia", "4.20"}}, 1, {TextAlign::LEFT, TextAlign::RIGHT});
  CHECK(f.tip.visible() && f.tip.place().row == 3 && f.tip.place().col == 5 && f.tip.place().height == 2);
  CHECK(f.text().find("Nokia") != std::string::npos && f.text().find("4.20") != std::string::npos);
  f.tip.hide();
  CHECK(!f.tip.visible() && f.text().find("Nokia") == std::string::npos);
}

TEST(a_tooltip_goes_over_the_cell_where_there_is_no_room_under_and_stays_on_the_screen) {
  Fixture f;
  f.tip.show(9, 38, {{"a long line of text"}, {"b"}});
  CHECK(f.tip.place().row == 7);  // over the cell
  CHECK(f.tip.place().col + f.tip.place().width <= 40);
}

TEST(a_tooltip_shown_again_as_it_is_is_not_made_again_and_no_lines_hides_it) {
  Fixture f;
  f.tip.show(1, 1, {{"x"}});
  const Tooltip::Place before = f.tip.place();
  f.tip.show(1, 1, {{"x"}});
  CHECK(f.tip.place().row == before.row && f.tip.visible());
  f.tip.show(1, 1, {});
  CHECK(!f.tip.visible());
}

TEST(a_tooltips_heading_is_bold_and_quiet_and_its_columns_line_up_by_their_alignment) {
  Fixture f;
  f.tip.show(1, 2, {{"Name", "Price"}, {"Nokia", "4.20"}, {"Fortum", "15.50"}}, 1, {TextAlign::LEFT, TextAlign::RIGHT});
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

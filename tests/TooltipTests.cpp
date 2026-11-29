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
  f.tip.show(2, 5, {"Name  Price", "Nokia  4.20"}, 1);
  CHECK(f.tip.visible() && f.tip.place().row == 3 && f.tip.place().col == 5 && f.tip.place().height == 2);
  CHECK(f.text().find("Nokia  4.20") != std::string::npos);
  f.tip.hide();
  CHECK(!f.tip.visible() && f.text().find("Nokia") == std::string::npos);
}

TEST(a_tooltip_goes_over_the_cell_where_there_is_no_room_under_and_stays_on_the_screen) {
  Fixture f;
  f.tip.show(9, 38, {"a long line of text", "b"});
  CHECK(f.tip.place().row == 7);  // over the cell
  CHECK(f.tip.place().col + f.tip.place().width <= 40);
}

TEST(a_tooltip_shown_again_as_it_is_is_not_made_again_and_no_lines_hides_it) {
  Fixture f;
  f.tip.show(1, 1, {"x"});
  const Tooltip::Place before = f.tip.place();
  f.tip.show(1, 1, {"x"});
  CHECK(f.tip.place().row == before.row && f.tip.visible());
  f.tip.show(1, 1, {});
  CHECK(!f.tip.visible());
}

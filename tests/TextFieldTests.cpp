#include "TestFramework.h"

#include <cellui/TextField.h>

using namespace cellui;

TEST(text_field_paste_is_one_line_inserted_at_the_cursor) {
  TextField f;
  f.setText("ac");
  f.key(KeyDown{Key::Left, {}, "", false, false, {}});
  f.paste("b");
  CHECK(f.text() == "abc");
  f.paste("1\r\n2\n3\t4");
  CHECK(f.text() == "ab1 2 3 4c");
}

TEST(text_field_cell_under_the_cursor_is_a_space_past_the_end) {
  TextField::Drawn d{"ab", 2};
  CHECK(TextField::cellUnder(d) == " ");
  d.cursor_column = 1;
  CHECK(TextField::cellUnder(d) == "b");
}

#include <cellui/SurfacePlane.h>
#include <cellui/LineSyntax.h>

TEST(text_field_highlighted_spans_are_drawn_where_they_fall_in_the_scrolled_text) {
  StyleProvider styles;
  CellBuffer b(1, 8);
  SurfacePlane root(b, styles);
  TextField f;
  f.setHighlighter([](std::string_view, size_t) { return std::vector<LineSpan>{{0, 1, LineRole::COMMAND}, {6, 7, LineRole::STRING}}; });
  f.setText("abcdefgh");  // the cursor at the end: a field of 5 scrolls to "efgh"
  const TextField::Ink base{Color("#112233"), std::nullopt};
  root.setFgColor(base.fg);
  const auto drawn = f.draw(root, 0, 0, 5, &base);
  root.refresh();
  CHECK(drawn.text == "efgh");
  // 'a' is scrolled out; 'g' (byte 6) is the third shown cell and is in the string's colour.
  CHECK(b.at(0, 0).fg == base.fg);
  CHECK(b.at(0, 2).fg == styles.emphasis_color);
  CHECK(b.at(0, 3).fg == base.fg);
}

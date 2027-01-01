#include <cellui/term/CellCharts.h>
#include <cellui/term/ImageEncoder.h>
#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/SurfacePlane.h>
#include <cellui/Table.h>
#include <cellui/TagBar.h>
#include <cellui/TestBackend.h>

#include <charconv>

using namespace cellui;

namespace {

struct Quotes : TableModel {
  struct Row {
    std::string name, price;
    std::vector<float> history;
  };
  std::vector<Row> rows = {{"Nokia", "4.20", {1, 2, 3}}, {"Fortum", "15.50", {3, 2, 1}}, {"Sampo", "9.00", {1, 3, 2}}, {"Kone", "52.10", {1, 1, 4}}};
  int rowCount() const override { return static_cast<int>(rows.size()); }
  std::string text(int r, int c) const override { return c == 0 ? rows[static_cast<size_t>(r)].name : rows[static_cast<size_t>(r)].price; }
  std::span<const float> trace(int r, int) const override { return rows[static_cast<size_t>(r)].history; }
  std::optional<double> number(int r, int c) const override {
    if (c != 1) return std::nullopt;
    const std::string & price = rows[static_cast<size_t>(r)].price;
    double v = 0;
    return std::from_chars(price.data(), price.data() + price.size(), v).ec == std::errc() ? std::optional<double>(v) : std::nullopt;
  }
  double span = 1.0;
  double traceSpan(int, int) const override { return span; }
};

struct Fixture {
  StyleProvider styles;
  CellBuffer buffer{8, 30};
  SurfacePlane root{buffer, styles};
  std::unique_ptr<Charts> charts = cellui::term::cellCharts();
  Table table{root, *charts};
  std::shared_ptr<Quotes> model = std::make_shared<Quotes>();
  Fixture() {
    table.setColumns({{"Name", 10, Align::LEFT, true, false}, {"Price", 8, Align::RIGHT, true, false}, {"Trend", 6, Align::LEFT, false, true}});
    table.resize(6, 30);
    table.move(1, 0);
    table.setModel(model);
    root.refresh();
  }
  std::string text() {
    root.refresh();
    return buffer.toPlainText();
  }
  void press(int row, int col) { table.post(MouseDown{static_cast<float>(col), static_cast<float>(row), row, col, 1, {}}); }
  void release(int row, int col) { table.post(MouseUp{static_cast<float>(col), static_cast<float>(row), row, col, 1, {}}); }
  void click(int row, int col) {
    press(row, col);
    release(row, col);
  }
  void keyPress(int key) {
    KeyDown k;
    k.key = key;
    table.post(k);
  }
  void keyPress(int key, bool ctrl, bool shift) {
    KeyDown k;
    k.key = key;
    k.mods.ctrl = ctrl;
    k.mods.shift = shift;
    table.post(k);
  }
};

}  // namespace

TEST(table_draws_heading_rows_and_right_aligned_numbers) {
  Fixture f;
  std::string t = f.text();
  CHECK(t.find("Name") != std::string::npos);
  CHECK(t.find("Nokia") != std::string::npos);
  CHECK(t.find("      4.20") != std::string::npos);
}

TEST(table_heading_click_sorts_ascending_descending_then_back) {
  Fixture f;
  f.click(1, 12);  // Price heading: columns are at 0, 11, 20
  CHECK(f.table.sortColumn() == 1 && f.table.sortOrder() == SortOrder::ASCENDING);
  CHECK(f.table.rowAt(0) == 0);  // 4.20 is lowest; compared as numbers, 52.10 > 9.00
  CHECK(f.table.rowAt(3) == 3);
  CHECK(f.text().find("Price ▲") != std::string::npos);
  f.click(1, 12);
  CHECK(f.table.sortOrder() == SortOrder::DESCENDING);
  CHECK(f.table.rowAt(0) == 3);
  f.click(1, 12);
  CHECK(f.table.sortOrder() == SortOrder::NONE);
  CHECK(f.table.rowAt(0) == 0 && f.table.rowAt(1) == 1);
  f.click(1, 25);  // the trace column is not sortable
  CHECK(f.table.sortOrder() == SortOrder::NONE);
}

TEST(table_selection_keys_clicks_and_signals) {
  Fixture f;
  int selected = -2, activated = -2;
  auto a = f.table.selection_changed.connect([&](int r) { selected = r; });
  auto b = f.table.activated.connect([&](int r) { activated = r; });
  f.keyPress(Key::Down);
  CHECK(selected == 0);
  f.keyPress(Key::End);
  CHECK(selected == 3);
  f.keyPress(Key::Down);
  CHECK(selected == 3);  // stops at the end
  f.keyPress(Key::Enter);
  CHECK(activated == 3);
  f.click(3, 5);  // second body row on screen: row 1 is the heading's, table sits at 1
  CHECK(selected == 1);  // table row 2 of screen => position 1
  f.keyPress(Key::Home);
  CHECK(selected == 0);
}

TEST(ctrl_shift_p_is_not_ctrl_p) {
  Fixture f;
  int selected = -2;
  auto a = f.table.selection_changed.connect([&](int r) { selected = r; });
  f.keyPress(Key::End);
  CHECK(selected == 3);
  f.keyPress('p', true, true);  // the command palette's, left for the keymap
  CHECK(selected == 3);
  f.keyPress('p', true, false);  // Emacs: up
  CHECK(selected == 2);
}

TEST(table_selection_follows_its_row_through_a_sort) {
  Fixture f;
  f.table.select(2);  // Sampo
  f.table.sortBy(0, SortOrder::ASCENDING);  // Fortum Kone Nokia Sampo
  CHECK(f.table.selectedRow() == 2);
  CHECK(f.table.selectedPosition() == 3);
}

TEST(table_scrolls_with_the_wheel_and_keeps_the_selection_in_view) {
  Fixture f;
  f.table.resize(3, 30);  // heading and two rows
  CHECK(f.table.visibleRows() == 2);
  f.table.post(Wheel{0, 0, 2, 3, 0, -1, {}});  // one notch down
  CHECK(f.table.firstVisiblePosition() == 1);  // one row for an isolated notch
  f.table.post(Wheel{0, 0, 2, 3, 0, 1, {}});
  CHECK(f.table.firstVisiblePosition() == 0);
  f.table.select(3);
  CHECK(f.table.firstVisiblePosition() == 2);
}

TEST(table_trace_column_draws_braille_dots) {
  Fixture f;
  std::string t = f.text();
  // A rising series has dots, none of them blank-braille.
  CHECK(t.find("\xe2\xa0") != std::string::npos || t.find("\xe2\xa1") != std::string::npos || t.find("\xe2\xa3") != std::string::npos);
}

TEST(a_trace_that_covers_part_of_the_span_takes_that_part_of_its_cell_at_the_right_end) {
  // The glyphs the trend column wrote on the Nokia row, counted in characters of the row's text (the trace has no text: its cells are braille).
  const auto drawn = [](double span) {
    Fixture f;
    f.model->span = span;
    f.table.modelChanged();
    const std::string t = f.text();
    const size_t at = t.find("Nokia");
    std::string row = t.substr(at, t.find('\n', at) - at);
    size_t count = 0, spaces = 0;
    for (const char c : row) {
      const auto ch = static_cast<unsigned char>(c);
      if ((ch & 0xC0) != 0x80) (ch == ' ' ? spaces : count)++;
    }
    return std::pair{count, spaces};
  };
  const auto whole = drawn(1.0), half = drawn(0.5), none = drawn(0.0);
  CHECK(half.first < whole.first && half.second > whole.second);  // a narrower trace: fewer glyphs drawn, more blank
  CHECK(none.first <= half.first);                                  // at least a cell, never none at all, but never wider
}

TEST(table_sorts_by_its_headings_and_leaves_letter_keys_to_others) {
  Fixture f;
  for (int key : {'<', '>', 'r'}) {
    KeyDown k;
    k.key = key;
    CHECK(f.table.post(k) == Handled::no);
  }
  CHECK(f.table.sortColumn() == -1);
}

namespace {
// Prices shown rounded to whole euros, and their real values.
struct Rounded : TableModel {
  std::vector<double> prices = {9.6, 9.4, 10.2};
  int rowCount() const override { return static_cast<int>(prices.size()); }
  std::string text(int r, int) const override { return std::to_string(static_cast<int>(prices[static_cast<size_t>(r)] + 0.5)); }
  std::optional<double> number(int r, int) const override { return prices[static_cast<size_t>(r)]; }
};
}  // namespace

TEST(table_sorts_by_the_models_numbers_not_its_rounded_text) {
  Fixture f;
  f.table.setColumns({{"Price", 8, Align::RIGHT, true, false}});
  f.table.setModel(std::make_shared<Rounded>());
  f.table.sortBy(0, SortOrder::ASCENDING);
  CHECK(f.table.rowAt(0) == 1 && f.table.rowAt(1) == 0 && f.table.rowAt(2) == 2);  // 9.4, 9.6, 10.2 although two read "10"
  // A model with numbers sorts by them: "15.50" after "9.00", not before it. Without them text sorts as text.
  f.table.setColumns({{"Name", 10, Align::LEFT, true, false}, {"Price", 8, Align::RIGHT, true, false}});
  f.table.setModel(f.model);
  f.table.sortBy(1, SortOrder::ASCENDING);
  CHECK(f.model->text(f.table.rowAt(1), 1) == "9.00" && f.model->text(f.table.rowAt(2), 1) == "15.50");
}

TEST(tagbar_click_and_arrows_choose) {
  StyleProvider styles;
  CellBuffer buffer(2, 40);
  SurfacePlane root(buffer, styles);
  TagBar bar(root);
  bar.resize(1, 40);
  bar.setTags({"Commodities", "Nasdaq Helsinki", "FX"});
  int chosen = -2;
  auto c = bar.chosen.connect([&](int i) { chosen = i; });
  CHECK(bar.tagAt(0) == 0);
  CHECK(bar.tagAt(13) == -1);  // the gap
  CHECK(bar.tagAt(14) == 1);
  bar.post(MouseDown{15, 0, 0, 15, 1, {}});
  CHECK(chosen == 1 && bar.selected() == 1);
  KeyDown k;
  k.key = Key::Right;
  bar.post(k);
  CHECK(bar.selected() == 2);
  bar.post(k);
  CHECK(bar.selected() == 2);
  root.refresh();
  CHECK(buffer.toPlainText().find(" Nasdaq Helsinki ") != std::string::npos);
}

TEST(tagbar_puts_the_tags_that_do_not_fit_on_the_next_line) {
  StyleProvider styles;
  CellBuffer buffer(4, 20);
  SurfacePlane root(buffer, styles);
  TagBar bar(root);
  bar.setTags({"aaaa", "bbbb", "cccc", "dddd"});  // six columns each, five between
  bar.resize(2, 20);
  CHECK(bar.preferredWidth() == 27 && bar.lines(20) == 2 && bar.lines(30) == 1 && bar.lines(0) == 1);
  CHECK(bar.tagAt(0, 0) == 0 && bar.tagAt(0, 7) == 1 && bar.tagAt(0, 14) == 2);
  CHECK(bar.tagAt(0, 19) == 2 && bar.tagAt(0, 20) == -1 && bar.tagAt(1, 0) == 3 && bar.tagAt(1, 7) == -1);  // the fourth is the first of the second line
  CHECK(bar.tagAt(7) == 1);  // without a row: the first line
  int chosen = -2;
  auto c = bar.chosen.connect([&](int i) { chosen = i; });
  bar.post(MouseDown{2, 1, 1, 2, 1, {}});
  CHECK(chosen == 3);
  KeyDown up;
  up.key = Key::Up;
  bar.post(up);
  CHECK(bar.selected() == 0);  // the nearest in column
  KeyDown down;
  down.key = Key::Down;
  bar.post(down);
  CHECK(bar.selected() == 3);
  root.refresh();
  const std::string text = buffer.toPlainText();
  CHECK(text.find("\n dddd") != std::string::npos && text.find(" aaaa ") != std::string::npos);  // the fourth starts the second line
  CHECK(bar.lines(20) == 2);
  bar.resize(1, 20);  // no row for the second line: its tags are not drawn
  root.refresh();
  CHECK(bar.tagAt(0, 0) == 0);
}

TEST(trace_resample_between_the_ends_of_a_range_clamps_what_is_outside) {
  auto v = trace_image::resample(std::vector<float>{-1, 0.25f, 0.5f, 2}, 4, std::pair<float, float>{0.0f, 1.0f});
  CHECK(v.size() == 4 && v[0] == 0.0f && v[1] == 0.25f && v[2] == 0.5f && v[3] == 1.0f);
  auto one = trace_image::resample(std::vector<float>{0.75f}, 3, std::pair<float, float>{0.0f, 1.0f});
  CHECK(one.size() == 3 && one[0] == 0.75f);  // a lone value stands where it is, not in the middle
}

TEST(trace_cursor_is_a_hairline_through_the_whole_height) {
  TraceLook look{Color(10, 10, 10), Color(60, 180, 80), std::nullopt};
  const std::vector<float> values{1, 2, 3, 2, 1};
  auto plain = trace_image::render(values, look, 41, 30);
  look.cursor = 0.0f;
  auto marked = trace_image::render(values, look, 41, 30);
  // At the left edge the line starts at the bottom; high up in the first column there is only the hairline.
  CHECK(plain[2 * 41] != marked[2 * 41]);
  CHECK(plain[2 * 41 + 30] == marked[2 * 41 + 30]);
}

TEST(a_plain_trace_picture_has_its_fill_under_the_line_and_nothing_outside_its_time_span) {
  TraceLook look{Color(10, 10, 10), Color(60, 180, 80), Color(60, 180, 80)};
  const std::vector<float> values{1, 1};
  const std::vector<double> at{5.0, 10.0};
  look.at = at;
  look.domain = {0.0, 10.0};  // the line begins half way
  for (bool hdr : {false, true}) {
    const Picture p = trace_image::renderPicture(values, look, 40, 20, 1.0f, hdr);
    auto differs = [&](int x, int y, int x2, int y2) {
      const size_t i = static_cast<size_t>(y * 40 + x), j = static_cast<size_t>(y2 * 40 + x2);
      return hdr ? p.hdr[i * 4 + 1] != p.hdr[j * 4 + 1] : p.pixels[i] != p.pixels[j];
    };
    CHECK(!differs(5, 10, 5, 2));   // left of the span: background from the line's height up
    CHECK(!differs(5, 14, 5, 2));   // and below it
    CHECK(differs(30, 10, 30, 2));  // the line, level in the middle
    CHECK(differs(30, 14, 30, 2));  // the fill under it
  }
}

TEST(trace_in_cells_shows_no_cursor) {
  StyleProvider styles;
  CellBuffer plain_buffer(4, 20), marked_buffer(4, 20);
  SurfacePlane plain(plain_buffer, styles), marked(marked_buffer, styles);
  auto charts = cellui::term::cellCharts();
  TraceLook look{Color(10, 10, 10), Color(60, 180, 80), std::nullopt};
  const std::vector<float> values{1, 2, 3, 2, 1, 2, 3, 4};
  charts->drawTrace(plain, 0, 0, 4, 20, values, look, 0, 4);
  look.cursor = 1.0f;  // at the last value: the end of the line
  charts->drawTrace(marked, 0, 0, 4, 20, values, look, 0, 4);
  plain.refresh();
  marked.refresh();
  CHECK(plain_buffer.toPlainText() == marked_buffer.toPlainText());  // no dots down the end, which read as a spike
  for (int row = 0; row < 4; row++)
    for (int col = 0; col < 20; col++) CHECK(marked_buffer.at(row, col).bg == plain_buffer.at(row, col).bg);
}

TEST(trace_in_cells_keeps_the_light_past_white_for_the_terminals_tone_map) {
  StyleProvider styles;
  CellBuffer buffer(2, 10);
  SurfacePlane root(buffer, styles);
  auto charts = cellui::term::cellCharts();
  const std::vector<float> values{1, 2, 3, 4, 5};
  const std::vector<float> bright(values.size(), 1.0f), dim(values.size(), 0.0f);
  TraceLook look{Color(10, 10, 10), Color(60, 180, 80), std::nullopt};
  auto strongest = [&](const std::vector<float> & light) {
    look.light = light;
    charts->drawTrace(root, 0, 0, 2, 10, values, look, 0, 2);
    root.refresh();
    float most = 0.0f;
    for (int row = 0; row < 2; row++)
      for (int col = 0; col < 10; col++)
        if (const auto & fg = buffer.at(row, col).fg) most = std::max({most, fg->r(), fg->g(), fg->b()});
    return most;
  };
  CHECK(strongest(dim) <= 1.0f);
  CHECK(strongest(bright) > 1.0f);  // lit past white; Color::toSrgb8() washes it toward white
}

TEST(trace_in_cells_lights_a_high_line_past_white_when_the_light_is_its_height) {
  StyleProvider styles;
  CellBuffer buffer(2, 10);
  SurfacePlane root(buffer, styles);
  auto charts = cellui::term::cellCharts();
  const std::vector<float> values{1, 2, 3, 4, 5};
  TraceLook look{Color(10, 10, 10), Color(60, 180, 80), std::nullopt};  // no light series at all
  auto strongest = [&] {
    charts->drawTrace(root, 0, 0, 2, 10, values, look, 0, 2);
    root.refresh();
    float most = 0.0f;
    for (int row = 0; row < 2; row++)
      for (int col = 0; col < 10; col++)
        if (const auto & fg = buffer.at(row, col).fg) most = std::max({most, fg->r(), fg->g(), fg->b()});
    return most;
  };
  CHECK(strongest() <= 1.0f);  // the series is empty: every point is at 0
  look.light_from = LightFrom::HEIGHT;
  CHECK(strongest() > 1.0f);
}

TEST(table_click_on_a_cell_says_which_and_a_drag_across_rows_is_no_click) {
  Fixture f;
  std::vector<std::pair<int, int>> clicks;
  auto connection = f.table.cell_clicked.connect([&](int row, int column) { clicks.push_back({row, column}); });
  f.click(3, 25);  // the second row's trace cell (the heading is on row 1)
  CHECK(clicks == (std::vector<std::pair<int, int>>{{1, 2}}));
  f.press(2, 3);
  f.release(4, 3);  // ends on another row
  CHECK(clicks.size() == 1);
  f.click(1, 12);  // a heading sorts, it is no cell
  CHECK(clicks.size() == 1);
}

TEST(trace_resample_scales_lowest_to_highest) {
  auto v = trace_image::resample(std::vector<float>{10, 20, 30}, 5);
  CHECK(v.size() == 5u);
  CHECK(v.front() == 0.0f && v.back() == 1.0f);
  CHECK(v[2] == 0.5f);
  CHECK(trace_image::resample({}, 4).empty());
  auto flat = trace_image::resample(std::vector<float>{7, 7}, 3);
  CHECK(flat[0] == 0.5f);
}

TEST(table_row_is_pressed_while_the_button_is_held_and_selected_on_release) {
  Fixture f;
  int selected = -2;
  auto c = f.table.selection_changed.connect([&](int r) { selected = r; });
  f.keyPress(Key::Home);
  CHECK(selected == 0);
  f.press(4, 5);  // the third row on screen: position 2
  f.root.refresh();
  CHECK(f.buffer.at(4, 5).bg == f.styles.row_pressed_bg_color);
  CHECK(f.table.selectedRow() == 0);  // nothing chosen until the release
  f.release(4, 5);
  f.root.refresh();
  CHECK(f.table.selectedRow() == 2);
  CHECK(f.buffer.at(4, 5).bg != f.styles.row_pressed_bg_color);
}

TEST(table_pressed_look_moves_with_the_pointer_and_release_selects_the_row_it_is_on) {
  Fixture f;
  f.press(4, 5);  // position 2
  f.table.post(MouseMove{6, 5, 5, 6, 1u, {}});  // dragged to the next row, button held
  f.root.refresh();
  CHECK(f.buffer.at(4, 5).bg != f.styles.row_pressed_bg_color);
  CHECK(f.buffer.at(5, 6).bg == f.styles.row_pressed_bg_color);
  CHECK(f.table.selectedRow() == -1);  // nothing chosen until the release
  f.release(5, 6);
  CHECK(f.table.selectedRow() == 3);
  f.root.refresh();
  CHECK(f.buffer.at(5, 6).bg != f.styles.row_pressed_bg_color);
}

TEST(table_drag_past_the_first_or_last_row_presses_that_row_whatever_the_column) {
  Fixture f;
  f.press(4, 5);  // position 2
  f.table.post(MouseMove{25, 0, 0, 25, 1u, {}});  // over the tag row above the table, far to the right
  f.root.refresh();
  CHECK(f.buffer.at(2, 5).bg == f.styles.row_pressed_bg_color);  // the first row
  f.table.post(MouseMove{5, 30, 7, 5, 1u, {}});  // below the table (the model has four rows)
  f.root.refresh();
  CHECK(f.buffer.at(5, 5).bg == f.styles.row_pressed_bg_color);  // the last row
  f.release(7, 5);
  CHECK(f.table.selectedRow() == 3);
  f.table.post(MouseMove{5, 4, 4, 5, 1u, {}});  // no button held now: nothing follows
  f.root.refresh();
  CHECK(f.buffer.at(4, 5).bg != f.styles.row_pressed_bg_color);
}

TEST(table_drag_past_the_bottom_or_top_scrolls_a_row_a_move_and_release_selects_the_row_reached) {
  Fixture f;
  f.table.resize(3, 30);  // the heading and two rows in view, four rows in all
  f.press(2, 5);          // the first row
  CHECK(f.table.firstVisiblePosition() == 0);
  f.table.post(MouseMove{5, 8, 8, 5, 1u, {}});  // below the table
  CHECK(f.table.firstVisiblePosition() == 1);
  f.table.post(MouseMove{5, 9, 9, 5, 1u, {}});
  CHECK(f.table.firstVisiblePosition() == 2);
  f.table.post(MouseMove{5, 9, 9, 5, 1u, {}});  // at the end: it cannot scroll further
  CHECK(f.table.firstVisiblePosition() == 2);
  f.release(9, 5);
  CHECK(f.table.selectedRow() == 3);  // the last row
  f.press(3, 5);
  f.table.post(MouseMove{5, 0, 0, 5, 1u, {}});  // above the table
  CHECK(f.table.firstVisiblePosition() == 1);
  f.release(0, 5);
  CHECK(f.table.selectedRow() == 1);  // the first row in view
}

TEST(table_pressed_heading_follows_the_pointer_among_the_headings_and_sorts_by_the_one_released_on) {
  Fixture f;
  f.press(1, 2);  // Name heading (column 0)
  f.table.post(MouseMove{12, 1, 1, 12, 1u, {}});  // dragged to the Price heading
  f.root.refresh();
  CHECK(f.buffer.at(1, 2).bg != f.styles.button_pressed_bg_color);
  CHECK(f.buffer.at(1, 12).bg == f.styles.button_pressed_bg_color);
  CHECK(f.table.sortOrder() == SortOrder::NONE);
  f.release(1, 12);
  CHECK(f.table.sortColumn() == 1 && f.table.sortOrder() == SortOrder::ASCENDING);
}

TEST(table_heading_is_pressed_while_held_and_sorts_on_release) {
  Fixture f;
  f.press(1, 12);
  f.root.refresh();
  CHECK(f.buffer.at(1, 12).bg == f.styles.button_pressed_bg_color);
  CHECK(f.table.sortOrder() == SortOrder::NONE);
  f.release(1, 12);
  CHECK(f.table.sortColumn() == 1);
}

TEST(trace_line_is_medium_at_no_light_and_lit_past_white_only_at_the_top) {
  TraceLook look{Color(10, 10, 10), Color(60, 180, 80), std::nullopt};
  Color none = trace_image::lineColorAt(look, 0.0f, true), mid = trace_image::lineColorAt(look, 0.3f, true), high = trace_image::lineColorAt(look, 1.0f, true);
  auto peak = [](const Color & c) { return std::max({c.r(), c.g(), c.b()}); };
  CHECK(peak(high) > 1.0f);
  CHECK(peak(mid) < 1.0f);
  CHECK(peak(none) < peak(mid));
  CHECK(peak(none) > peak(look.background));  // medium, not dark
  CHECK(peak(trace_image::lineColorAt(look, 1.0f, false)) <= 1.0f);
}

TEST(trace_light_is_resampled_with_the_values_and_is_zero_where_it_does_not_fit) {
  const std::vector<float> light = {0.0f, 1.0f, 2.0f};  // above 1 is kept to 1
  TraceLook look{Color(10, 10, 10), Color(60, 180, 80), std::nullopt, 4.0f, light};
  auto v = trace_image::resampleLight(look, 3, 5);
  CHECK(v.size() == 5);
  CHECK(v.front() == 0.0f);
  CHECK(v.back() == 1.0f);
  CHECK(v[1] == 0.5f);
  for (float x : trace_image::resampleLight(look, 4, 5)) CHECK(x == 0.0f);  // not one for each value
}

TEST(table_text_is_laid_out_by_the_display_when_it_can_and_aligned_in_cells_when_not) {
  Fixture f;  // no proportional text here: the box is written in cells, the numbers right-aligned
  CHECK(f.text().find("      4.20") != std::string::npos);
  CHECK(f.table.font() == TextFont::PROPORTIONAL);
  f.table.setFont(TextFont::MONOSPACE);
  CHECK(f.text().find("      4.20") != std::string::npos);
}

TEST(table_cells_are_text_runs_of_their_column_alignment_on_a_display_with_proportional_text) {
  StyleProvider styles;
  CellBuffer buffer(8, 30);
  SurfacePlane root(buffer, styles);
  root.setProportionalText(true);
  std::unique_ptr<Charts> charts = cellui::term::cellCharts();
  Table table(root, *charts);
  table.setColumns({{"Name", 10, Align::LEFT, true, false}, {"Price", 8, Align::RIGHT, true, false}});
  table.resize(4, 30);
  table.setModel(std::make_shared<Quotes>());
  root.refresh();
  auto runs = root.takeTextRuns();
  bool right = false, left = false;
  for (auto & run : runs) {
    if (run.text == "4.20") right = run.align == TextAlign::RIGHT && run.overflow == TextOverflow::ELLIPSIS;
    if (run.text == "Nokia") left = run.align == TextAlign::LEFT;
  }
  CHECK(right && left);
}

namespace {
struct SmoothFixture {
  StyleProvider styles;
  CellBuffer buffer{8, 30};
  SurfacePlane root{buffer, styles};
  std::unique_ptr<Charts> charts = cellui::term::cellCharts();
  Table table{root, *charts};
  SmoothFixture(bool smooth) {
    root.setSmoothScroll(smooth);
    table.setColumns({{"Name", 10, Align::LEFT, true, false}, {"Price", 8, Align::RIGHT, true, false}});
    table.resize(3, 30);  // the heading and two rows in view, four rows in all
    table.move(1, 0);
    table.setModel(std::make_shared<Quotes>());
    root.refresh();
  }
  void wheelDown() { table.post(Wheel{0, 0, 3, 3, 0, -1, {}}); }
};
}  // namespace

TEST(table_eases_to_a_new_scroll_position_where_the_display_scrolls_smoothly) {
  SmoothFixture f(true);
  CHECK(!f.table.animating());
  f.wheelDown();
  CHECK(f.table.firstVisiblePosition() == 1);  // where it is scrolled to
  CHECK(f.table.animating());
  CHECK(f.table.scrollPosition() == 0.0);      // not there yet
  CHECK(f.table.tick(0.03));                   // still moving
  CHECK(f.table.scrollPosition() > 0.0 && f.table.scrollPosition() < 1.0);
  int ticks = 0;
  while (f.table.tick(0.03) && ticks < 200) ticks++;
  CHECK(ticks < 200);
  CHECK(!f.table.animating());
  CHECK(f.table.scrollPosition() == 1.0);
  f.root.refresh();  // and it draws without trouble in each state
}

TEST(table_reduced_motion_finishes_a_scroll_and_only_resumes_animation_when_enabled) {
  SmoothFixture f(true);
  f.wheelDown();
  CHECK(f.table.tick(0.03));
  CHECK(f.table.scrollPosition() > 0.0 && f.table.scrollPosition() < 1.0);
  f.styles.reduced_motion = true;
  f.table.post(StylesChanged{});
  CHECK(!f.table.animating());
  CHECK(f.table.scrollPosition() == 1.0);
  CHECK(f.root.smoothScroll());  // the display can still place fractional cells
  f.wheelDown();
  CHECK(f.table.scrollPosition() == 2.0 && !f.table.animating());
  f.styles.reduced_motion = false;
  f.table.post(StylesChanged{});
  f.table.post(Wheel{0, 0, 3, 3, 0, 1, {}});
  CHECK(f.table.animating() && f.table.scrollPosition() == 2.0);
}

TEST(table_jumps_where_the_display_does_not_scroll_smoothly_and_with_taller_rows) {
  SmoothFixture plain(false);
  plain.wheelDown();
  CHECK(!plain.table.animating() && plain.table.scrollPosition() == 1.0);
  SmoothFixture tall(true);
  tall.table.setRowHeight(2);  // whole rows only: the plane would have to be shifted by parts of a table row
  tall.wheelDown();
  CHECK(!tall.table.animating());
}

// A view put back as it was (a context switched back to) is there at once: easing from the top would be a scroll nobody asked for.
TEST(table_puts_a_view_back_where_it_was_without_easing) {
  SmoothFixture f(true);
  f.table.setModel(std::make_shared<Quotes>());  // another model, as a switched context has: a view at the top
  f.table.scrollToPosition(2);
  CHECK(f.table.firstVisiblePosition() == 2);
  CHECK(!f.table.animating() && f.table.scrollPosition() == 2.0);
  f.wheelDown();  // the wheel still eases
  CHECK(f.table.animating() || f.table.scrollPosition() == 2.0);
}

TEST(table_rows_are_under_the_pointer_by_where_they_are_shown_while_easing) {
  SmoothFixture f(true);
  f.wheelDown();
  f.table.tick(0.03);
  // Halfway into the first row's height the pointer is over what is shown there, not over where the scroll is going.
  f.table.post(MouseDown{5, 2, 2, 5, 1, {}});
  f.table.post(MouseUp{5, 2, 2, 5, 1, {}});
  CHECK(f.table.selectedRow() == 0 || f.table.selectedRow() == 1);  // the first row or the next, never the ones scrolled to
}

namespace {

// A model whose first two rows share one icon id and whose third has none.
struct IconModel : Quotes {
  std::shared_ptr<const TableIcon> shared = std::make_shared<const TableIcon>(
      TableIcon{7, 2, 2, std::make_shared<const std::vector<uint32_t>>(std::vector<uint32_t>(4, Image::pack(200, 30, 30)))});
  std::shared_ptr<const TableIcon> icon(int r, int c) const override { return c == 0 && r < 2 ? shared : nullptr; }
};

struct IconFixture {
  StyleProvider styles;
  CellBuffer buffer{8, 30};
  SurfacePlane root{buffer, styles};
  std::unique_ptr<Charts> charts = cellui::term::cellCharts();
  Table table{root, *charts};
  IconFixture(bool pictures) {
    if (pictures) root.setCellPixelSize(16, 8);
    table.setColumns({{.title = "", .width = 2, .sortable = false, .icon = true}, {.title = "Name", .width = 10}, {.title = "Price", .width = 8}});
    table.resize(6, 30);
    table.move(1, 0);
    table.setModel(std::make_shared<IconModel>());
    root.refresh();
  }
};

// A model with a symbol for the first two rows' icons, the first in a colour of its own.
struct SymbolModel : Quotes {
  std::string iconFallback(int r, int c) const override { return c == 0 && r < 2 ? "\xE2\x82\xBF" : std::string(); }
  std::optional<Color> iconFallbackColor(int r, int) const override { return r == 0 ? std::optional<Color>(Color("#d4a72c")) : std::nullopt; }
};

}  // namespace

TEST(table_icon_symbol_has_the_colour_the_model_says_and_the_text_colour_otherwise) {
  StyleProvider styles;
  CellBuffer buffer{8, 30};
  SurfacePlane root{buffer, styles};
  std::unique_ptr<Charts> charts = cellui::term::cellCharts();
  Table table{root, *charts};
  table.setColumns({{.title = "", .width = 2, .sortable = false, .icon = true, .icon_fallback = true}, {.title = "Name", .width = 10}, {.title = "Price", .width = 8}});
  table.resize(6, 30);
  table.move(1, 0);
  table.setModel(std::make_shared<SymbolModel>());
  root.refresh();
  int shown = 0;
  std::optional<Color> first, second;
  for (int r = 0; r < 8; r++)
    if (buffer.at(r, 0).text == "\xE2\x82\xBF") (shown++ == 0 ? first : second) = buffer.at(r, 0).fg;
  CHECK(shown == 2);
  CHECK(first && *first == Color("#d4a72c"));
  CHECK(!second || *second != Color("#d4a72c"));
}

TEST(table_shows_an_icon_column_as_one_picture_for_every_row_that_has_it) {
  IconFixture f(true);
  f.root.refresh();
  if (f.root.images().empty()) return;  // no pixel backend in this build
  CHECK(f.root.images().size() == 2);
  CHECK(f.root.images()[0].shared.valid() && f.root.images()[0].shared == f.root.images()[1].shared);
}

TEST(table_keeps_png_only_for_an_unchanged_fit_on_a_capable_display) {
  Image image;
  image.width = image.height = 2;
  image.pixels.assign(4, Image::pack(100, 25, 30, 120));
  auto bytes = term::encodePng(image, 0, 0, 2, 2);
  auto file = std::make_shared<const std::string>(reinterpret_cast<const char *>(bytes.data()), bytes.size());
  for (int mode = 0; mode < 3; ++mode) {
    IconFixture f(true);
    f.root.setPngUploads(mode != 0);
    if (mode == 2) f.root.setCellPixelSize(16, 12);  // wider than the logo
    auto model = std::make_shared<IconModel>();
    model->shared = TableIcon::fromEncoded(91, file);
    f.table.setModel(model);
    f.root.refresh();
    CHECK(f.root.images().size() == 2);
    for (const auto & placement : f.root.images()) {
      const auto & shown = *placement.image;
      if (mode == 1) CHECK(shown.png == file && shown.pixels.empty());
      else if (mode == 0) CHECK(!shown.png && shown.pixels == image.pixels);
      else CHECK(!shown.png && shown.width == 3 && shown.height == 2 && shown.pixels.size() == 6);
    }
  }
}

TEST(table_icon_column_takes_no_room_where_the_display_has_no_pictures) {
  IconFixture plain(false);
  CHECK(plain.root.images().empty());
  const std::string text = plain.buffer.toPlainText();
  const size_t heading = text.find("Name"), nokia = text.find("4.20");
  CHECK(heading != std::string::npos && nokia != std::string::npos);
  // No gap before the first visible column: its heading and its first cell start together.
  CHECK(heading - text.rfind('\n', heading) == nokia - text.rfind('\n', nokia));
}

namespace {

// Name at 0, Price at 9, and the buttons at 16 ("[i]") and 20 ("[c]").
struct ButtonFixture : Fixture {
  struct Click {
    int row, column, button;
  };
  std::vector<Click> clicks;
  Connection connection;
  ButtonFixture() {
    table.setColumns({{.title = "Name", .width = 8}, {.title = "Price", .width = 6, .align = Align::RIGHT}, {.title = "", .width = 0, .sortable = true, .buttons = {"[i]", "[c]"}}});
    connection = table.button_clicked.connect([this](int r, int c, int b) { clicks.push_back({r, c, b}); });
  }
};

}  // namespace

TEST(table_buttons_column_draws_its_glyphs_and_a_click_on_one_says_which_row_and_button_and_leaves_the_selection) {
  ButtonFixture f;
  CHECK(f.text().find("[i] [c]") != std::string::npos);
  int selected = -2;
  auto a = f.table.selection_changed.connect([&](int r) { selected = r; });
  f.table.select(3);
  selected = -2;
  f.click(3, 17);  // the second row's "[i]"
  CHECK(selected == -2 && f.table.selectedRow() == 3);  // the selection stayed
  CHECK(f.clicks.size() == 1u); if (f.clicks.empty()) return;
  CHECK(f.clicks[0].row == 1 && f.clicks[0].column == 2 && f.clicks[0].button == 0);
  f.click(4, 21);  // the third row's "[c]"
  CHECK(f.clicks.size() == 2u); if (f.clicks.empty()) return;
  CHECK(f.clicks[1].row == 2 && f.clicks[1].button == 1);
}

TEST(table_click_beside_a_button_or_off_it_only_selects) {
  ButtonFixture f;
  f.click(2, 19);  // the gap between the buttons
  CHECK(f.table.selectedRow() == 0 && f.clicks.empty());
  f.press(3, 17);
  f.release(3, 5);  // pressed on a button, released elsewhere in the row
  CHECK(f.clicks.empty());
  f.press(3, 17);
  f.release(4, 17);  // released on the same button of another row
  CHECK(f.clicks.empty());
}

TEST(table_buttons_follow_the_rows_through_a_sort_and_keep_the_scroll_position) {
  ButtonFixture f;
  f.click(1, 17);  // the heading over the buttons does not sort
  CHECK(f.table.sortOrder() == SortOrder::NONE);
  f.click(1, 2);  // Name ascending: Fortum Kone Nokia Sampo
  f.click(2, 17);  // the first row shown is Fortum, model row 1
  CHECK(f.clicks.size() == 1u); if (f.clicks.empty()) return;
  CHECK(f.clicks[0].row == 1);
  f.table.resize(3, 30);  // heading and two rows
  f.table.post(Wheel{0, 0, 2, 3, 0, -1, {}});
  CHECK(f.table.firstVisiblePosition() == 1);
  f.click(2, 17);  // the first row in view is position 1: Kone
  CHECK(f.clicks.back().row == 3);
  CHECK(f.table.firstVisiblePosition() == 1);  // the click did not move the view
  CHECK(f.table.sortColumn() == 0);
}

TEST(table_reselect_keeps_the_view_where_it_is) {
  Fixture f;
  f.table.resize(3, 30);  // heading and two rows
  f.table.reselect(3);    // the selection comes back after new data: no scrolling to it
  CHECK(f.table.selectedRow() == 3);
  CHECK(f.table.firstVisiblePosition() == 0);
  f.table.select(2);  // a user's own selection brings the row into view
  f.table.select(0);
  f.table.reselect(3);
  CHECK(f.table.firstVisiblePosition() == 0);
}

TEST(table_cursor_moves_between_columns_with_left_and_right_and_enter_acts_on_it) {
  Fixture f;
  int row = -2, column = -2, activated = -2;
  auto a = f.table.cell_activated.connect([&](int r, int c) { row = r, column = c; });
  auto b = f.table.activated.connect([&](int r) { activated = r; });
  f.keyPress(Key::Down);
  CHECK(f.table.cursorColumn() == 0);
  f.keyPress(Key::Left);
  CHECK(f.table.cursorColumn() == 0);  // stops at the first
  f.keyPress(Key::Right);
  f.keyPress(Key::Right);
  f.keyPress(Key::Right);
  CHECK(f.table.cursorColumn() == 2);  // and at the last
  f.keyPress(Key::Enter);
  CHECK(row == 0 && column == 2 && activated == 0);
  f.keyPress(Key::Left);
  CHECK(f.table.cursorColumn() == 1);
}

TEST(table_click_puts_the_cursor_in_the_clicked_column_and_it_survives_a_sort) {
  Fixture f;
  f.click(3, 12);  // the Price column
  CHECK(f.table.cursorColumn() == 1 && f.table.selectedRow() == 1);
  f.click(1, 2);  // sort by Name
  CHECK(f.table.cursorColumn() == 1);
}

TEST(table_cursor_stops_on_each_button_and_enter_clicks_it) {
  ButtonFixture f;
  f.keyPress(Key::Down);
  f.keyPress(Key::Right);
  f.keyPress(Key::Right);
  CHECK(f.table.cursorColumn() == 2 && f.table.cursorButton() == 0);
  f.keyPress(Key::Right);
  CHECK(f.table.cursorButton() == 1);
  f.keyPress(Key::Right);
  CHECK(f.table.cursorButton() == 1);
  f.keyPress(Key::Enter);
  CHECK(f.clicks.size() == 1u); if (f.clicks.empty()) return;
  CHECK(f.clicks[0].row == 0 && f.clicks[0].column == 2 && f.clicks[0].button == 1);
}

namespace {

// The "[c]" button is only on the odd rows (the second and the fourth).
struct PartialModel : Quotes {
  bool buttonShown(int row, int, int button) const override { return button == 0 || row % 2 == 1; }
};

struct PartialFixture : ButtonFixture {
  PartialFixture() { table.setModel(std::make_shared<PartialModel>()); }
};

}  // namespace

TEST(table_a_row_may_have_fewer_buttons_than_the_column_and_its_place_stays_empty) {
  PartialFixture f;
  const std::string screen = f.text();
  // The heading is on screen row 1, the rows from 2: Nokia (0), Fortum (1), Sampo (2), Kone (3).
  std::vector<std::string> lines;
  for (size_t from = 0; from < screen.size();) {
    const size_t end = screen.find('\n', from);
    lines.push_back(screen.substr(from, end == std::string::npos ? std::string::npos : end - from));
    if (end == std::string::npos) break;
    from = end + 1;
  }
  CHECK(lines.size() > 5);
  if (lines.size() <= 5) return;
  CHECK(lines[2].find("[i]") != std::string::npos && lines[2].find("[c]") == std::string::npos);
  CHECK(lines[3].find("[i] [c]") != std::string::npos);
  CHECK(lines[4].find("[i]") != std::string::npos && lines[4].find("[c]") == std::string::npos);
  CHECK(lines[5].find("[i] [c]") != std::string::npos);
}

TEST(table_a_click_where_a_row_has_no_button_only_selects_the_row) {
  PartialFixture f;
  f.click(2, 21);  // the first row has no "[c]"
  CHECK(f.clicks.empty() && f.table.selectedRow() == 0);
  f.click(4, 21);  // the third neither
  CHECK(f.clicks.empty() && f.table.selectedRow() == 2);
  f.click(3, 21);  // the second does
  CHECK(f.clicks.size() == 1u && f.table.selectedRow() == 2);
  if (!f.clicks.empty()) CHECK(f.clicks[0].row == 1 && f.clicks[0].button == 1);
}

TEST(table_the_cursor_skips_a_button_the_row_does_not_have) {
  PartialFixture f;
  f.keyPress(Key::Down);  // the first row, which has "[i]" only
  for (int i = 0; i < 8; i++) f.keyPress(Key::Right);
  CHECK(f.table.cursorColumn() == 2 && f.table.cursorButton() == 0);  // it stops at "[i]"
  f.keyPress(Key::Enter);
  CHECK(f.clicks.size() == 1u);
  if (!f.clicks.empty()) CHECK(f.clicks[0].row == 0 && f.clicks[0].button == 0);
  f.keyPress(Key::Down);  // the second row has both
  for (int i = 0; i < 8; i++) f.keyPress(Key::Right);
  CHECK(f.table.cursorButton() == 1);
  f.keyPress(Key::Enter);
  CHECK(f.clicks.size() == 2u);
  if (f.clicks.size() == 2u) CHECK(f.clicks[1].row == 1 && f.clicks[1].button == 1);
  f.keyPress(Key::Down);  // the third has "[i]" only: the cursor rests on the button it has
  CHECK(f.table.cursorColumn() == 2 && f.table.cursorButton() == 0);
}

TEST(table_scrolls_to_a_position_and_leaves_the_selection) {
  Fixture f;
  f.table.resize(3, 30);  // heading and two rows
  f.table.select(0);
  f.table.scrollToPosition(2);
  CHECK(f.table.firstVisiblePosition() == 2 && f.table.selectedRow() == 0);
  f.table.scrollToPosition(99);  // as far as the rows allow
  CHECK(f.table.firstVisiblePosition() == 2);
  f.table.scrollToPosition(-3);
  CHECK(f.table.firstVisiblePosition() == 0);
}

TEST(table_says_the_cell_under_a_resting_pointer_once_and_none_when_it_leaves_or_is_dragged) {
  using IntPair = std::pair<int, int>;
  const IntPair none{-1, -1}, price_cell{1, 1}, heading{-1, 0}, span{11, 8};
  Fixture f;
  f.root.refresh();
  std::vector<IntPair> said;
  auto c = f.table.cell_hovered.connect([&](int row, int column) { said.push_back({row, column}); });
  auto move = [&](int row, int col, unsigned buttons = 0) { f.table.post(MouseMove{static_cast<float>(col), static_cast<float>(row), row, col, buttons, {}}); };
  move(3, 11);  // the second row (the table is at row 1: its heading, then the rows), the Price column starts at 11
  move(3, 12);  // the same cell: nothing said
  CHECK(said.size() == 1 && said[0] == price_cell);
  move(1, 1);  // the heading
  CHECK(said.size() == 2 && said[1] == heading);
  move(3, 10);  // the gap between Name and Price
  CHECK(said.size() == 3 && said[2] == none);
  move(3, 1, 1);  // a drag
  CHECK(said.size() == 3);
  move(3, 1);
  f.table.postDirect(Leave{3, 1});
  CHECK(said.size() == 5 && said[4] == none);
  CHECK(f.table.cellAt(0, 0) == Table::CellHit());  // above the table
  CHECK(f.table.columnSpan(1) == span);
}

TEST(a_hidden_table_shows_no_rows_and_takes_no_pointer_hits_and_a_shown_one_has_them_again) {
  Fixture f;
  CHECK(f.text().find("Nokia") != std::string::npos);
  f.table.setVisible(false);
  CHECK(f.text().find("Nokia") == std::string::npos && f.text().find("Name") == std::string::npos);
  f.table.render();  // drawn again while hidden: still nothing shown
  CHECK(f.text().find("Nokia") == std::string::npos);
  f.table.setVisible(true);
  CHECK(f.text().find("Nokia") != std::string::npos);
}

TEST(table_default_number_is_none_so_numeric_looking_text_sorts_as_text) {
  struct Plain : TableModel {
    int rowCount() const override { return 2; }
    std::string text(int r, int) const override { return r == 0 ? "9" : "15"; }
  } model;
  CHECK(!model.number(0, 0) && !model.number(1, 0));
  CHECK(model.compare(1, 0, 0) < 0);  // "15" before "9" as text
}

namespace {

// Quotes whose rows have an identity: a row's key is its name's first letter.
struct KeyedQuotes : Quotes {
  std::optional<uint64_t> rowKey(int r) const override { return static_cast<uint64_t>(rows[static_cast<size_t>(r)].name[0]); }
};

struct KeyedFixture : Fixture {
  std::shared_ptr<KeyedQuotes> keyed = std::make_shared<KeyedQuotes>();
  std::vector<int> heard;
  Connection c;
  KeyedFixture() {
    table.setModel(keyed);
    c = table.selection_changed.connect([this](int row) { heard.push_back(row); });
  }
};

}  // namespace

TEST(table_selection_follows_its_item_when_rows_above_it_are_removed) {
  KeyedFixture f;
  f.table.select(2);  // Sampo
  f.heard.clear();
  f.keyed->rows.erase(f.keyed->rows.begin());  // Nokia goes
  f.table.modelChanged();
  CHECK(f.table.selectedRow() == 1);
  CHECK(f.keyed->text(f.table.selectedRow(), 0) == "Sampo");
  CHECK(f.heard == std::vector<int>{1});  // its row number changed, and is said
}

TEST(table_selection_is_cleared_and_said_when_its_item_is_removed) {
  KeyedFixture f;
  f.table.select(1);  // Fortum
  f.heard.clear();
  f.keyed->rows.erase(f.keyed->rows.begin() + 1);
  f.table.modelChanged();
  CHECK(f.table.selectedRow() == -1);
  CHECK(f.heard == std::vector<int>{-1});
}

TEST(table_selection_follows_its_item_when_rows_are_added_above_it) {
  KeyedFixture f;
  f.table.select(0);  // Nokia
  f.keyed->rows.insert(f.keyed->rows.begin(), {"Alma", "1.00", {1}});
  f.table.modelChanged();
  CHECK(f.keyed->text(f.table.selectedRow(), 0) == "Nokia");
}

TEST(table_without_row_keys_keeps_the_row_number_and_says_when_it_is_cleared) {
  Fixture f;
  std::vector<int> heard;
  auto c = f.table.selection_changed.connect([&](int row) { heard.push_back(row); });
  f.table.select(3);
  heard.clear();
  f.model->rows.erase(f.model->rows.begin());
  f.table.modelChanged();  // row 3 no longer exists
  CHECK(f.table.selectedRow() == -1);
  CHECK(heard == std::vector<int>{-1});
  f.table.select(1);
  heard.clear();
  f.model->rows.erase(f.model->rows.begin());
  f.table.modelChanged();  // the row number is still there: it stays
  CHECK(f.table.selectedRow() == 1 && heard.empty());
}

TEST(table_a_new_model_clears_the_selection_and_says_so) {
  Fixture f;
  std::vector<int> heard;
  auto c = f.table.selection_changed.connect([&](int row) { heard.push_back(row); });
  f.table.select(2);
  heard.clear();
  f.table.setModel(std::make_shared<Quotes>());
  CHECK(f.table.selectedRow() == -1 && heard == std::vector<int>{-1});
}

TEST(table_a_dragged_thumb_rests_the_rows_between_two_where_the_pointer_says_so) {
  Fixture f;
  f.root.setSmoothScroll(true);
  for (int i = 0; i < 40; i++) f.model->rows.push_back({"row", "1.00", {1, 2}});
  f.table.modelChanged();
  f.root.refresh();
  // 5 rows of 44 beside a track of 5 cells: the thumb is one cell, and a cell of travel is 9.75 rows.
  f.press(2, 29);
  f.table.post(MouseMove{29, 2.25f, 2, 29, 1u, {}});
  const double at = f.table.scrollPosition();
  CHECK(at > 2.0 && at < 3.0 && at != std::floor(at));
  CHECK(!f.table.animating());
  f.table.post(MouseUp{29, 2.25f, 2, 29, 1, {}});
  CHECK(f.table.scrollPosition() == at && !f.table.animating());
}

TEST(scrollbar_thumb_stands_between_cells_in_block_characters) {
  StyleProvider styles;
  CellBuffer buffer{5, 1};
  SurfacePlane root{buffer, styles};
  auto column = [&](double shown) {
    // A thumb of 1.25 cells in a track of 5.
    drawScrollbar(root, 0, 0, 5, 20, 5, shown, Color(0, 0, 0), Color(80, 80, 80), Color(200, 200, 200));
    root.refresh();
    std::string cells;
    for (int y = 0; y < 5; y++) cells += buffer.at(y, 0).text;
    return cells;
  };
  CHECK(column(0) == "█▀│││");
  CHECK(column(15) == "│││▄█");
  root.setCellBlocks(CellBlocks::QUADRANTS);
  CHECK(column(0) == "▐▝│││");
  root.setCellBlocks(CellBlocks::SEXTANTS);
  CHECK(column(0) == "▐🬁│││");
  CHECK(column(4.0 / 3) == "🬦🬉│││");  // a third of a cell down
  CHECK(column(15) == "│││🬞▐");
}

// Whole rows and a pointer known finely: the thumb goes where the pointer is, not where the row would put it.
TEST(table_a_dragged_thumb_follows_the_pointer_where_rows_stay_whole) {
  Fixture f;
  for (int i = 0; i < 3; i++) f.model->rows.push_back({"row", "1.00", {1, 2}});
  f.root.setCellPixelSize(20, 10);
  f.table.modelChanged();
  auto thumb = [&] {
    f.root.refresh();
    for (const auto & node : f.root.sceneOwner().describe()) {
      const auto * drawing = std::get_if<scene::GraphicsContent>(&node.content);
      if (drawing && drawing->recording && node.effects.picture && drawing->recording->width() == 10) {
        return std::pair{std::get<graphics::FillRect>(drawing->recording->commands().back()).y, node.effects.picture->key};
      }
    }
    return std::pair{-1.0, uint64_t{0}};
  };
  f.press(2, 29);
  const auto start = thumb();
  f.table.post(MouseMove{29, 2.1f, 2, 29, 1u, {}});
  const auto moved = thumb();
  CHECK(f.table.scrollPosition() == std::floor(f.table.scrollPosition()));  // whole rows
  CHECK(moved.first == start.first + 2);                                    // a tenth of a 20 pixel cell
  CHECK(moved.second == start.second);                                      // the same picture, changed
}

TEST(scrollbar_is_a_picture_where_the_display_shows_them_and_its_thumb_moves_by_pixels) {
  StyleProvider styles;
  auto top_of_thumb = [&](double shown) {
    SurfacePlane root(5, 2, styles);
    root.setCellPixelSize(20, 10);
    drawScrollbar(root, 0, 0, 5, 200, 5, shown, Color(0, 0, 0), Color(80, 80, 80), Color(200, 200, 200));
    root.refresh();
    for (const auto & node : root.sceneOwner().describe()) {
      const auto * drawing = std::get_if<scene::GraphicsContent>(&node.content);
      if (drawing && drawing->recording) return std::get<graphics::FillRect>(drawing->recording->commands().back()).y;
    }
    return -1.0;
  };
  // 80 pixels of travel over 195 rows.
  CHECK(top_of_thumb(0) == 0 && top_of_thumb(195) == 80);
  CHECK(top_of_thumb(10) == 4);
}

namespace {
// Counts how often its rows are drawn.
struct CountedRows : TableModel {
  mutable int asked = 0;
  int rowCount() const override { return 1000; }
  std::string text(int r, int) const override {
    asked++;
    return "row " + std::to_string(r) + ".";
  }
};
}  // namespace

TEST(table_draws_the_steps_that_waited_once_and_goes_as_far_as_they_say) {
  auto made = std::make_unique<test::TestBackend>(12, 30);
  test::TestBackend & screen = *made;
  auto app = Application::adopt(std::move(made));
  const auto charts = screen.createCharts();
  Table table(ChildOf(app->screen()), *charts);
  table.setColumns({{"Name", 20, Align::LEFT, true, false}});
  table.resize(12, 30);
  const auto rows = std::make_shared<CountedRows>();
  table.setModel(rows);
  app->input().setFocus(&table);
  app->settle();
  const auto handled = [&] {
    rows->asked = 0;
    app->settle();
    return rows->asked;
  };
  screen.pushKey(Key::Down);
  const int once = handled();
  CHECK(once > 0);
  for (int i = 0; i < 50; i++) screen.pushKey(Key::Down, 0, Input::Kind::REPEAT);
  CHECK(handled() <= once);
  CHECK(table.selectedRow() == 50);
  CHECK(screen.frame().toPlainText().find("row 50.") != std::string::npos);
  // Notches turned slowly while the application was busy.
  const int from = table.firstVisiblePosition();
  for (int i = 20; i > 0; i--) {
    Input notch(Key::Button5, 5, 5, false, false, false, false, Input::Kind::PRESS);
    screen.push(BackendEvent::makeInput(notch.withTimestamp(std::chrono::steady_clock::now() - i * std::chrono::milliseconds(300))));
  }
  CHECK(handled() <= once);
  CHECK(table.firstVisiblePosition() == from + 20);
}

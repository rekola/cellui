#include <cellui/term/CellCharts.h>
#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/TestBackend.h>
#include <cellui/Cards.h>
#include <cellui/SurfacePlane.h>
#include <cellui/CardView.h>
#include <cellui/Input.h>

#include <sstream>

using namespace cellui;

namespace {

CardContent card(const std::string & title, const std::string & change = "+1.00 %") {
  CardContent c;
  c.title = title;
  c.subtitle = "SYM · XHEL";
  c.value = "4.23 €";
  c.change = change;
  c.accent = Color(0x3f, 0xb9, 0x50);
  c.trace = {1, 2, 3, 2, 4, 5};
  c.light = {0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f};
  return c;
}

std::vector<CardSection> sample() {
  return {{"1 day", "", {card("Alpha"), card("Beta"), card("Gamma"), card("Delta")}},
          {"1 month", "median of 3", {card("Epsilon"), card("Zeta")}}};
}

struct Fixture {
  StyleProvider styles;
  CellBuffer buffer{40, 80};
  SurfacePlane root{buffer, styles};
  std::unique_ptr<Charts> charts = cellui::term::cellCharts();
  CardView view{root, *charts};
  Fixture(int rows = 40, int cols = 80) : buffer(rows, cols), root(buffer, styles) {
    view.setSections(sample());
    view.setArea(0, 0, rows, cols);
  }
  std::vector<std::string> lines() {
    view.render(styles, true);
    root.refresh();
    std::vector<std::string> out;
    std::istringstream in(buffer.toPlainText());
    for (std::string line; std::getline(in, line);) out.push_back(line);
    return out;
  }
  bool key(int k) {
    KeyDown e;
    e.key = k;
    return view.keyDown(e);
  }
};

bool contains(const std::vector<std::string> & lines, int row, const std::string & text) {
  return row >= 0 && row < static_cast<int>(lines.size()) && lines[static_cast<size_t>(row)].find(text) != std::string::npos;
}

}  // namespace

TEST(card_view_puts_as_many_cards_in_a_row_as_the_width_holds) {
  Fixture f;
  CHECK(f.view.columns() == 3);  // 79 usable columns of 24 and a gap of 1
  auto lines = f.lines();
  CHECK(contains(lines, 0, "1 day"));
  CHECK(contains(lines, 2, "Alpha"));
  CHECK(contains(lines, 2, "Beta"));
  CHECK(contains(lines, 2, "Gamma"));
  CHECK(!contains(lines, 2, "Delta"));
  CHECK(contains(lines, 3, "SYM · XHEL"));
  // The price and the change are on the card's last row, the second row of cards below the first (a gap row between them).
  CHECK(contains(lines, 6, "4.23 €"));
  CHECK(contains(lines, 6, "+1.00 %"));
  CHECK(contains(lines, 8, "Delta"));
  // The next section follows the first one's last row of cards and a blank row.
  CHECK(contains(lines, 14, "1 month"));
  CHECK(contains(lines, 14, "median of 3"));
  CHECK(contains(lines, 16, "Epsilon"));
}

TEST(card_view_a_narrow_page_has_one_column) {
  Fixture f(40, 30);
  CHECK(f.view.columns() == 1);
  auto lines = f.lines();
  CHECK(contains(lines, 2, "Alpha"));
  CHECK(contains(lines, 8, "Beta"));
}

TEST(card_view_arrows_move_the_cursor_across_rows_and_sections) {
  Fixture f;
  CHECK(!f.view.cursor().valid());
  f.key(Key::Right);  // the first key shows where the cursor starts
  CHECK(f.view.cursor() == (CardPos{0, 0}));
  f.key(Key::Right);
  f.key(Key::Right);
  CHECK(f.view.cursor() == (CardPos{0, 2}));
  f.key(Key::Right);  // the next row
  CHECK(f.view.cursor() == (CardPos{0, 3}));
  f.key(Key::Right);  // the next section
  CHECK(f.view.cursor() == (CardPos{1, 0}));
  f.key(Key::Left);
  CHECK(f.view.cursor() == (CardPos{0, 3}));
  f.key(Key::Up);
  CHECK(f.view.cursor() == (CardPos{0, 0}));
  f.key(Key::Down);
  f.key(Key::Down);  // the last row of the section: on to the next one's first
  CHECK(f.view.cursor() == (CardPos{1, 0}));
  f.key(Key::Up);
  CHECK(f.view.cursor() == (CardPos{0, 3}));  // the last row of the one before, in the column it came from
  f.key(Key::End);
  CHECK(f.view.cursor() == (CardPos{1, 1}));
  f.key(Key::Home);
  CHECK(f.view.cursor() == (CardPos{0, 0}));
}

TEST(card_view_enter_and_a_click_say_activated) {
  Fixture f;
  std::vector<std::pair<int, int>> said;
  auto connection = f.view.activated.connect([&](int section, int index) { said.push_back({section, index}); });
  f.key(Key::Down);
  f.key(Key::Right);
  f.key(Key::Enter);
  CHECK(said.size() == 1);
  CHECK(said[0] == (std::pair<int, int>{0, 1}));
  f.lines();
  // The Gamma card: first row of cards, third column.
  auto at = f.view.cardAt(3, 60);
  CHECK(at.has_value());
  CHECK(*at == (CardPos{0, 2}));
  f.view.click(*at);
  CHECK(said.size() == 2);
  CHECK(said[1] == (std::pair<int, int>{0, 2}));
  CHECK(f.view.cursor() == (CardPos{0, 2}));
  CHECK(!f.view.cardAt(0, 5).has_value());   // the heading
  CHECK(!f.view.cardAt(7, 5).has_value());   // the gap between two rows of cards
  CHECK(!f.view.cardAt(2, 79).has_value());  // the scrollbar's column
}

TEST(card_view_scrolls_to_a_card_below_the_view_and_the_wheel_does_not_move_the_cursor) {
  Fixture f(12, 80);  // two rows of cards do not fit with the next section
  f.view.setCursor({1, 1});
  CHECK(f.view.cursor() == (CardPos{1, 1}));
  auto lines = f.lines();
  // The view is slid just far enough that the card's last row is the view's last (row 11): its heading is at row 6.
  CHECK(contains(lines, 5, "1 month"));
  CHECK(contains(lines, 7, "Zeta"));
  CHECK(!contains(lines, 0, "1 day"));
  CHECK(!contains(lines, 2, "Alpha"));
  Wheel w;
  w.dy = 1;
  f.view.wheel(w);
  CHECK(f.view.cursor() == (CardPos{1, 1}));
}

TEST(card_view_reduced_motion_reveals_the_selected_card_without_easing) {
  Fixture f(12, 80);
  f.root.setSmoothScroll(true);
  f.lines();
  f.view.setCursor({1, 1});
  CHECK(f.view.animating());
  f.styles.reduced_motion = true;
  auto lines = f.lines();
  CHECK(!f.view.animating());
  CHECK(f.view.cursor() == (CardPos{1, 1}));
  CHECK(contains(lines, 7, "Zeta"));
  f.styles.reduced_motion = false;
  f.lines();
  f.view.setCursor({0, 0});
  CHECK(f.view.animating());
}

TEST(card_view_set_sections_says_whether_anything_changed_and_keeps_the_cursor_on_a_card) {
  Fixture f;
  CHECK(!f.view.setSections(sample()));
  f.view.setCursor({1, 1});
  auto fewer = sample();
  fewer[1].cards.pop_back();
  fewer[1].cards.pop_back();
  CHECK(f.view.setSections(fewer));
  CHECK(f.view.cursor() == (CardPos{0, 3}));  // the section has no cards now: the nearest one
  CHECK(f.view.setSections({}));
  CHECK(!f.view.cursor().valid());
}

TEST(card_view_a_press_on_the_scrollbar_drags_the_page) {
  Fixture f(12, 80);
  f.lines();
  CHECK(f.view.press(0, 79));
  CHECK(f.view.drag(11, 79));
  CHECK(f.view.release(11, 79));
  auto lines = f.lines();
  CHECK(!contains(lines, 0, "1 day"));  // dragged to the end: the first section has gone off the top
  CHECK(!f.view.press(0, 10));
}

TEST(card_view_columns_for_a_width_is_what_the_page_has_at_that_width) {
  for (int cols : {10, 30, 50, 80, 120, 200}) {
    Fixture f(40, cols);
    CHECK(f.view.columns() == CardView::columnsFor(cols));
  }
  CHECK(CardView::columnsFor(80) == 3);
  CHECK(CardView::columnsFor(0) == 1);
}

TEST(card_view_a_section_with_a_break_starts_its_second_block_on_a_row_of_its_own) {
  Fixture f;
  auto sections = sample();
  sections[0].cards = {card("Alpha"), card("Beta"), card("Loss1"), card("Loss2")};
  sections[0].break_at = 2;  // two winners, then two losers, though three fit in a row
  f.view.setSections(sections);
  auto lines = f.lines();
  CHECK(contains(lines, 2, "Alpha"));
  CHECK(contains(lines, 2, "Beta"));
  CHECK(!contains(lines, 2, "Loss1"));
  CHECK(contains(lines, 8, "Loss1"));
  CHECK(contains(lines, 8, "Loss2"));
  f.key(Key::Right);  // the cursor appears on Alpha
  f.key(Key::Down);
  CHECK(f.view.cursor() == (CardPos{0, 2}));
  f.key(Key::Right);
  f.key(Key::Down);  // the last row of the section: on to the next one's first card
  CHECK(f.view.cursor() == (CardPos{1, 1}));
  f.key(Key::Up);
  CHECK(f.view.cursor() == (CardPos{0, 3}));
  f.key(Key::Up);
  CHECK(f.view.cursor() == (CardPos{0, 1}));
  auto at = f.view.cardAt(8, 30);
  CHECK(at.has_value() && *at == (CardPos{0, 3}));
}

TEST(card_view_a_heading_is_dark_on_a_bright_row_with_an_empty_row_under_it) {
  Fixture f;
  f.lines();
  const CellBuffer::Cell heading = f.buffer.at(0, 70);  // far from the text: the whole row is the bar
  CHECK(heading.bg == f.styles.window_fg_color);
  CHECK(!contains(f.lines(), 1, "Alpha"));
}

TEST(cards_draw_the_steps_that_waited_once_at_the_next_frame) {
  auto made = std::make_unique<test::TestBackend>(20, 40);
  test::TestBackend & screen = *made;
  auto app = Application::adopt(std::move(made));
  const auto charts = screen.createCharts();
  Cards cards(ChildOf(app->screen()), *charts);
  cards.resize(20, 40);
  CardSection section;
  for (int i = 0; i < 100; i++) section.cards.push_back(card("card " + std::to_string(i) + "."));
  cards.setSections({section});
  app->input().setFocus(&cards);
  cards.setCursor({0, 0});
  app->settle();
  KeyDown right;
  right.key = Key::Right;
  CHECK(cards.keyDown(right));
  CHECK(cards.view().render(app->styles(), true));  // it was not drawn yet
  for (int i = 0; i < 50; i++) screen.pushKey(Key::Right, 0, Input::Kind::REPEAT);
  app->settle();
  CHECK(cards.cursor() == (CardPos{0, 51}));
  CHECK(screen.frame().toPlainText().find("card 51.") != std::string::npos);
  CHECK(!cards.view().render(app->styles(), true));
  Wheel notch;
  notch.dy = -1;
  CHECK(cards.wheel(notch));
  CHECK(cards.view().render(app->styles(), true));
}

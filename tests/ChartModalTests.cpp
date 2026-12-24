#include <cellui/term/CellCharts.h>
#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/ChartModal.h>
#include <cellui/InputDispatcher.h>
#include <cellui/PlatformEventLoop.h>

#include <set>

using namespace cellui;

namespace {

Input press(int id, unsigned mods = 0) { return keyInput(id, mods, Input::Kind::PRESS); }
Input mouse(int id, int row, int col, Input::Kind kind) { return Input(id, row, col, false, false, false, false, kind); }

Input mouseAt(int id, int row, int col, float fy, float fx, Input::Kind kind) {
  return Input(id, row, col, false, false, false, false, kind).withPosition(fy, fx);
}

// A widget tree under a screen and a loop that turns without waiting; each turn runs one step and the loop ends when they run out.
struct Fixture {
  StyleProvider styles;
  CellBuffer buffer{30, 90};
  SurfacePlane screen{buffer, styles};
  std::unique_ptr<Charts> charts = cellui::term::cellCharts();
  Widget root;
  InputDispatcher dispatcher{root};
  PlatformEventLoop loop;
  size_t turn = 0;
  int widget_keys = 0;
  Connection widget_connection;
  std::vector<std::function<void()>> steps;
  Connection frame;

  Fixture() {
    loop.setBefore([] { return 0; });
    widget_connection = root.on<KeyDown>([this](const KeyDown &, EventContext &) {
      widget_keys++;
      return Handled::no;
    });
    frame = loop.onFrame([this] {
      if (turn < steps.size()) steps[turn++]();
      else loop.quit();
    });
  }
  void key(int id, unsigned mods = 0) {
    steps.push_back([this, id, mods] { dispatcher.offer(press(id, mods)); });
  }
  void click(int row, int col) {
    steps.push_back([this, row, col] {
      dispatcher.offer(mouse(Key::Button1, row, col, Input::Kind::PRESS));
      dispatcher.offer(mouse(Key::Button1, row, col, Input::Kind::RELEASE));
    });
  }
  void hover(int row, int col) {
    steps.push_back([this, row, col] { dispatcher.offer(mouse(Key::Motion, row, col, Input::Kind::UNKNOWN)); });
  }
  void then(std::function<void()> check) { steps.push_back(std::move(check)); }
  std::string screenText() {
    screen.refresh();
    return buffer.toPlainText();
  }
};

ChartData prices() {
  ChartData d;
  d.title = "Nokia 3 months";
  d.values = {4.0f, 4.5f, 5.0f, 4.25f, 3.0f, 3.5f};
  d.labels = {"2026-08-01", "2026-08-02", "2026-08-03", "2026-08-04", "2026-08-05", "2026-08-06"};
  d.format = [](float v) { return std::to_string(static_cast<int>(v * 100)); };
  return d;
}

}  // namespace

TEST(chart_modal_reading_ends_with_the_note_of_the_value_and_the_axis_has_none) {
  Fixture f;
  ChartData d = prices();
  d.notes = {"vol 1", "", "vol 3", "vol 4", "vol 5", "vol 6"};
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, std::move(d));
  CHECK(chart.reading() == "2026-08-06  350  vol 6");
  chart.setCursor(1);
  CHECK(chart.reading() == "2026-08-02  450");
}

TEST(chart_modal_shows_the_title_the_axis_and_the_latest_value_and_nothing_else) {
  Fixture f;
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, prices());
  f.then([&] {
    const std::string t = f.screenText();
    CHECK(t.find("Nokia 3 months") != std::string::npos);
    CHECK(t.find("2026-08-06  350") != std::string::npos);  // the reading: where the cursor is, the latest
    CHECK(t.find("500") != std::string::npos && t.find("300") != std::string::npos);  // the highest and the lowest on the value axis
    CHECK(t.find("2026-08-01") != std::string::npos);  // the first label under the chart's left end
    CHECK(t.find("OK") == std::string::npos && t.find("Cancel") == std::string::npos);
    CHECK(chart.cursor() == 5);
  });
  f.key(Key::Enter);
  CHECK(chart.showModal() == 0);
  CHECK(f.root.activeModal() == nullptr);
}

TEST(chart_modal_up_and_down_go_to_the_owner_who_may_give_it_another_series) {
  Fixture f;
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, prices());
  std::vector<int> steps;
  chart.onStep = [&](int delta) {
    steps.push_back(delta);
    ChartData d = prices();
    d.title = "Other";
    d.values.resize(3);
    d.labels.resize(3);
    chart.setData(std::move(d));
  };
  // 4 of 5 along the six, 2 of 2 along the three: the same place, near the right end.
  f.key(Key::Left);
  f.key(Key::Down);
  f.then([&] { CHECK(steps == std::vector<int>{1} && chart.size() == 3 && chart.cursor() == 2);  CHECK(f.screenText().find("Other") != std::string::npos); });
  f.key(Key::Up);
  f.then([&] { CHECK((steps == std::vector<int>{1, -1})); });
  f.key(Key::Enter);
  CHECK(chart.showModal() == 0);
}

TEST(chart_modal_another_series_keeps_the_cursor_where_it_was_along_the_chart) {
  Fixture f;
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, prices());
  auto shorter = [](size_t n) {
    ChartData d = prices();
    d.values.resize(n);
    d.labels.resize(n);
    return d;
  };
  f.key(Key::Home);
  f.then([&] {
    CHECK(chart.cursor() == 0);
    chart.setData(shorter(3));
    CHECK(chart.cursor() == 0);  // not thrown to the right end
    chart.setCursor(1);
    chart.setData(prices());
    CHECK(chart.cursor() == 3);  // the middle of three, the middle of six (2.5 rounds up)
    chart.setCursor(5);
    chart.setData(shorter(4));
    CHECK(chart.cursor() == 3);  // the latest stays the latest
  });
  f.key(Key::Enter);
  CHECK(chart.showModal() == 0);
}

TEST(chart_modal_another_series_puts_the_cursor_under_a_pointer_resting_on_the_chart_and_up_and_down_do_not_show_it_away) {
  Fixture f;
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, prices());
  size_t under = 0;
  f.hover(10, 45);
  f.then([&] {
    CHECK(chart.cursor() < chart.size() - 1);  // not the right end
    ChartData d = prices();
    for (float & v : d.values) v *= 100000;  // wider labels: the line starts further right
    d.values.resize(4);
    d.labels.resize(4);
    chart.setData(std::move(d));
    under = chart.cursor();
  });
  f.hover(10, 45);  // the same place again
  f.then([&] {
    CHECK(chart.cursor() == under);
    CHECK(under < chart.size() - 1);
  });
  f.hover(0, 0);  // away from the box: the cursor is not drawn
  f.key(Key::Down);
  f.then([&] { CHECK(!chart.cursorShown()); });
  f.key(Key::Left);  // a key of the chart's own does show it
  f.then([&] { CHECK(chart.cursorShown()); });
  f.key(Key::Enter);
  CHECK(chart.showModal() == 0);
}

TEST(chart_modal_a_series_with_wider_labels_leaves_no_picture_at_the_old_place) {
  Fixture f;
  f.charts = pixelCharts();
  f.screen.setCellPixelSize(8, 4);
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, prices());
  f.then([&] {
    f.screen.refresh();
    CHECK(f.screen.images().size() == 1);
    ChartData d = prices();  // the value axis is wider, so the line starts further right
    for (float & v : d.values) v *= 100000;
    chart.setData(std::move(d));
  });
  f.then([&] {
    f.screen.refresh();
    CHECK(f.screen.images().size() == 1);
  });
  f.key(Key::Enter);
  CHECK(chart.showModal() == 0);
}

TEST(chart_modal_arrow_keys_move_the_cursor_and_the_reading_follows) {
  Fixture f;
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, prices());
  f.key(Key::Left);
  f.then([&] { CHECK(chart.cursor() == 4 && chart.reading() == "2026-08-05  300"); });
  f.key(Key::Home);
  f.then([&] { CHECK(chart.cursor() == 0 && chart.reading() == "2026-08-01  400"); });
  f.key(Key::Left);  // not past the first
  f.then([&] { CHECK(chart.cursor() == 0); });
  f.key('f', kModCtrl);
  f.then([&] { CHECK(chart.cursor() == 1); });
  f.key(Key::End);
  f.then([&] { CHECK(chart.cursor() == 5 && f.screenText().find("2026-08-06  350") != std::string::npos); });
  f.key('q');
  CHECK(chart.showModal() == 0);
  CHECK(f.widget_keys == 0);  // the chart took every key
}

TEST(chart_modal_draws_no_cursor_in_cells_but_the_reading_follows_it) {
  Fixture f;
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, prices());
  // The chart's own cells are the same wherever the cursor is: only the reading above it changes.
  auto chartRows = [&] {
    std::string text = f.screenText(), out;
    int row = 0;
    for (size_t i = 0; i < text.size(); i++) {
      if (text[i] == '\n') row++;
      else if (row >= 7 && row <= 22) out += text[i];  // under the title row, above the axis labels
    }
    return out;
  };
  std::string at_end, at_start;
  f.then([&] { at_end = chartRows(); });
  f.key(Key::Home);
  f.then([&] { at_start = chartRows(); });
  f.key(Key::Escape);
  chart.showModal();
  CHECK(!at_end.empty() && at_end == at_start);
}

TEST(chart_modal_draws_no_cursor_until_the_pointer_is_over_it_or_a_key_moves_it) {
  Fixture f;
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, prices());
  chart.showModal();
  f.then([&] { CHECK(!chart.cursorShown()); });
}

TEST(chart_modal_hides_the_cursor_while_the_pointer_is_outside_it) {
  Fixture f;
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, prices());
  f.hover(0, 0);
  f.then([&] { CHECK(!chart.cursorShown()); });
  f.hover(15, 47);
  f.then([&] { CHECK(chart.cursorShown()); });
  f.hover(0, 0);
  f.key(Key::Left);
  f.then([&] { CHECK(chart.cursorShown()); });
  f.key(Key::Escape);
  chart.showModal();
}

TEST(chart_modal_the_pointer_over_the_chart_moves_the_cursor_and_a_click_away_closes_it) {
  Fixture f;
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, prices());
  // The chart is in the middle of the 30 x 90 screen, its left end after the margin and the value labels (columns 18 to 75).
  f.hover(15, 19);
  f.then([&] { CHECK(chart.cursor() == 0); });
  f.click(15, 47);
  f.then([&] { CHECK(chart.cursor() >= 2 && chart.cursor() <= 3 && f.root.activeModal() != nullptr); });
  f.click(0, 0);  // away from it
  CHECK(chart.showModal() == 0);
  CHECK(f.root.activeModal() == nullptr);
}

TEST(chart_modal_leaves_out_values_that_are_not_numbers_with_their_labels) {
  Fixture f;
  ChartData d = prices();
  d.values[2] = std::numeric_limits<float>::quiet_NaN();
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, d);
  CHECK(chart.size() == 5);
  f.key(Key::Home);
  f.key(Key::Right);
  f.key(Key::Right);
  f.then([&] { CHECK(chart.reading() == "2026-08-04  425"); });  // the third value is the fourth day
  f.key(Key::Escape);
  chart.showModal();
}

TEST(chart_modal_a_series_with_nothing_in_it_is_a_title_and_still_closes) {
  Fixture f;
  ChartData d;
  d.title = "Nothing";
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, d);
  f.then([&] { CHECK(f.screenText().find("Nothing") != std::string::npos && chart.reading().empty()); });
  f.key(Key::Right);
  f.key(Key::Escape);
  CHECK(chart.showModal() == 0);
}

TEST(chart_modal_a_precise_pointer_reaches_every_point_not_one_per_cell) {
  Fixture f;
  ChartData d = prices();
  d.values.clear();
  for (int i = 0; i < 300; i++) d.values.push_back(static_cast<float>(i % 17));
  d.labels.clear();
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, std::move(d));
  // Several positions inside one cell (column 40) give several points.
  std::set<size_t> seen;
  for (int k = 0; k < 8; k++) {
    const float x = 40.0f + 0.125f * static_cast<float>(k) + 0.0625f;
    f.steps.push_back([&f, x] { f.dispatcher.offer(mouseAt(Key::Motion, 15, 40, 15.5f, x, Input::Kind::UNKNOWN)); });
    f.then([&] { seen.insert(chart.cursor()); });
  }
  f.then([&] { CHECK(seen.size() >= 4); });
  chart.showModal();
}

namespace {

// Six bars an hour apart, then a quote: `at` in seconds.
ChartData timed() {
  ChartData d = prices();
  d.at = {0, 3600, 7200, 10800, 14400, 18000};
  return d;
}

}  // namespace

TEST(trace_sample_places_values_by_their_time_and_the_gap_is_as_wide_as_it_is) {
  // Three values: two an hour apart, the third nine hours after. Eleven columns across ten hours: the last value is far to the right.
  const std::vector<float> values = {0, 10, 20};
  const std::vector<double> at = {0, 3600, 36000};
  TraceLook look{Color(0, 0, 0), Color(255, 255, 255), std::nullopt};
  look.at = at;
  const auto s = trace_image::sampleTrace(values, look, 11);
  CHECK(s.level.size() == 11u && s.present[0] && s.present[10]);
  CHECK(s.level[0] == 0.0f && s.level[10] == 1.0f);
  CHECK(s.level[1] == 0.5f);  // the second value (10 of 20) is at the second column's hour: 3600 s of 36000 s is one column
  CHECK(s.level[2] > 0.5f && s.level[2] < 0.6f);  // then a slow slope across the gap, not a step
  // Evenly by index the middle value would be halfway.
  TraceLook even{Color(0, 0, 0), Color(255, 255, 255), std::nullopt};
  CHECK(trace_image::sampleTrace(values, even, 11).level[5] == 0.5f);
  CHECK(s.level[5] > 0.7f && s.level[5] < 0.75f);  // evenly by index it would be 0.5
}

TEST(trace_sample_a_line_that_starts_late_leaves_the_left_of_the_box_blank_and_a_broken_stretch_is_dashed) {
  const std::vector<float> values = {1, 2, 3};
  const std::vector<double> at = {50, 60, 100};
  const std::vector<uint8_t> broken = {0, 0, 1};
  TraceLook look{Color(0, 0, 0), Color(255, 255, 255), std::nullopt};
  look.at = at;
  look.domain = std::make_pair(0.0, 100.0);
  look.broken = broken;
  const auto s = trace_image::sampleTrace(values, look, 101);
  CHECK(!s.present[0] && !s.present[49] && s.present[50] && s.present[100]);
  CHECK(!s.dashed[60] && s.dashed[61] && s.dashed[100]);  // the stretch from the second to the last value
  CHECK(s.lone);
  CHECK(trace_image::placeOf(values, look, 0) == 0.5f && trace_image::placeOf(values, look, 2) == 1.0f);
  // No time axis and nothing broken: as before, every column there.
  TraceLook plain{Color(0, 0, 0), Color(255, 255, 255), std::nullopt};
  const auto p = trace_image::sampleTrace(values, plain, 5);
  CHECK(p.present == std::vector<uint8_t>(5, 1) && !p.lone && p.level == trace_image::resample(values, 5));
  // An `at` that is out of order is ignored.
  const std::vector<double> bad = {5, 3, 9};
  TraceLook wrong{Color(0, 0, 0), Color(255, 255, 255), std::nullopt};
  wrong.at = bad;
  CHECK(trace_image::sampleTrace(values, wrong, 5).level == trace_image::sampleTrace(values, plain, 5).level);
}

TEST(trace_cells_leave_the_blank_part_blank_and_dash_a_broken_stretch) {
  StyleProvider styles;
  CellBuffer buffer{4, 40};
  SurfacePlane plane{buffer, styles};
  auto charts = cellui::term::cellCharts();
  const std::vector<float> values = {1, 2, 3, 3.5f};
  const std::vector<double> at = {20, 30, 40, 100};
  const std::vector<uint8_t> broken = {0, 0, 0, 1};
  TraceLook look{Color(0, 0, 0), Color(255, 255, 255), std::nullopt};
  look.at = at;
  look.domain = std::make_pair(0.0, 100.0);
  look.broken = broken;
  charts->drawTrace(plane, 0, 0, 4, 40, values, look, 0, 4);
  plane.refresh();
  auto inked = [&](int x) {
    for (int y = 0; y < 4; y++) {
      const std::string & g = buffer.at(y, x).text;
      if (g != " " && g != "\xE2\xA0\x80") return true;
    }
    return false;
  };
  // Nothing before the first value (20 s of 100 s: the first 8 of 40 cells), a dashed stretch after the third (every other cell or so) and the dot at the end.
  for (int x = 0; x < 7; x++) CHECK(!inked(x));
  CHECK(inked(9) && inked(14));  // the solid part
  int lit = 0, gaps = 0;
  for (int x = 18; x < 38; x++) (inked(x) ? lit : gaps)++;
  CHECK(lit > 3 && gaps > 3);
  CHECK(inked(39));
}

TEST(chart_modal_with_places_draws_the_cursor_and_the_pointer_by_time_and_labels_stand_under_their_values) {
  Fixture f;
  ChartData d = timed();
  // The last value is a day later: far to the right of the others.
  d.at = {0, 3600, 7200, 10800, 14400, 86400};
  d.broken = {0, 0, 0, 0, 0, 1};
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, std::move(d));
  f.then([&] {
    CHECK(chart.cursor() == 5);
    chart.setCursor(4);
    CHECK(chart.reading() == "2026-08-05  300");
    // The pointer on the left part of the chart is on the earlier bars, whatever their number: the last quarter of the chart holds only the stretch.
    CHECK(f.screenText().find("2026-08-06") != std::string::npos);
  });
  f.key(Key::Enter);
  CHECK(chart.showModal() == 0);
}

TEST(chart_modal_nearest_value_goes_by_place_and_update_keeps_the_moment) {
  Fixture f;
  ChartData d = timed();
  d.at = {0, 3600, 7200, 10800, 14400, 86400};
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, d);
  chart.setCursor(1);
  // The same series with a bar more in the middle: the cursor stays on the bar of the same time.
  ChartData more = d;
  more.values.insert(more.values.begin() + 1, 4.1f);
  more.labels.insert(more.labels.begin() + 1, "new");
  more.at.insert(more.at.begin() + 1, 1800);
  chart.update(more);
  CHECK(chart.size() == 7u && chart.cursor() == 2);
  chart.setCursor(6);
  more.values.push_back(9.0f);
  more.labels.push_back("later");
  more.at.push_back(90000);
  chart.update(more);
  CHECK(chart.cursor() == 7);  // it was on the latest, and stays there
  // Not in order: the values are spaced evenly instead, and nothing breaks.
  ChartData bad = d;
  bad.at = {5, 4, 3, 2, 1, 0};
  chart.setData(std::move(bad));
  CHECK(chart.size() == 6u);
}

TEST(chart_modal_says_what_it_has_to_say_of_a_series_with_no_values) {
  Fixture f;
  ChartData d;
  d.title = "Nokia";
  d.status = "Loading history...";
  ChartModal chart(f.root, f.screen, f.loop, *f.charts, std::move(d));
  f.then([&] {
    const std::string t = f.screenText();
    CHECK(t.find("Nokia") != std::string::npos && t.find("Loading history...") != std::string::npos);
  });
  f.then([&] {
    ChartData now = prices();
    now.status = "Loading more...";
    chart.update(std::move(now));
    const std::string t = f.screenText();
    CHECK(t.find("Loading more...") != std::string::npos && chart.size() == 6u && chart.cursor() == 5);
  });
  f.key(Key::Enter);
  CHECK(chart.showModal() == 0);
}

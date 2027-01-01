#include "TestFramework.h"

#include "StallingBackend.h"

#include <cellui/Application.h>
#include <cellui/ChoiceDialog.h>
#include <cellui/PlaneScroll.h>
#include <cellui/SurfacePlane.h>
#include <cellui/Table.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <string>
#include <thread>
#include <vector>

// Scrolling that the render worker moves: it goes on without the application, and a click is matched with what was on the
// screen when it was made.

using namespace cellui;
using namespace std::chrono;

namespace {

DisplayInfo smoothDisplay() {
  DisplayInfo display;
  display.smooth_scroll = true;
  return display;
}

// The number in a row's text ("row 12"), -1 for none.
int numberIn(const CellBuffer & cells, int row) {
  std::string digits;
  for (int c = 0; row < cells.rows() && c < cells.cols(); c++) {
    const std::string & text = cells.at(row, c).text;
    if (text.size() == 1 && text[0] >= '0' && text[0] <= '9') digits += text;
    else if (!digits.empty()) break;
  }
  return digits.empty() ? -1 : std::atoi(digits.c_str());
}

// Keeps what each frame showed at the top of the table and when it was handed over.
class ScrollRecorder : public test::StallingBackend {
 public:
  struct Frame {
    steady_clock::time_point at;
    double top = 0;
    size_t layer_rows = 0;
  };
  using StallingBackend::StallingBackend;
  void present(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & images, const FrameInfo * info) override {
    StallingBackend::present(frame, cursor, images, info);
    Frame shown{steady_clock::now(), static_cast<double>(numberIn(frame, 1)), 0};
    for (const BackdropLayer & layer : info->backdrops) {
      if (layer.scroll) shown = {shown.at, numberIn(layer.scroll->cells, 0) + layer.scroll->shift_rows, static_cast<size_t>(layer.scroll->cells.rows())};
    }
    std::lock_guard<std::mutex> lock(mutex_);
    frames_.push_back(shown);
  }
  std::vector<Frame> recorded() {
    std::lock_guard<std::mutex> lock(mutex_);
    return frames_;
  }

 private:
  std::mutex mutex_;
  std::vector<Frame> frames_;
};

class Rows : public TableModel {
 public:
  explicit Rows(int count) : items(static_cast<size_t>(count)) { std::iota(items.begin(), items.end(), 0); }
  int rowCount() const override { return static_cast<int>(items.size()); }
  std::string text(int row, int) const override { return "row " + std::to_string(items[static_cast<size_t>(row)]); }
  std::optional<uint64_t> rowKey(int row) const override { return static_cast<uint64_t>(items[static_cast<size_t>(row)]); }
  std::vector<int> items;
};

struct Scrolled {
  ScrollRecorder * backend;
  std::unique_ptr<Application> app;
  std::shared_ptr<Rows> model;
  std::unique_ptr<Table> table;
  Connection ticks;
  explicit Scrolled(int count = 2000, int rows = 11) : model(std::make_shared<Rows>(count)) {
    auto owned = std::make_unique<ScrollRecorder>(rows, 30, smoothDisplay());
    owned->setMinFrameInterval(milliseconds(5));
    backend = owned.get();
    app = Application::adopt(std::move(owned));
    table = std::make_unique<Table>(app->root(), app->charts());
    table->resize(rows, 30);
    TableColumn column;
    column.title = "name";
    column.width = 12;
    table->setColumns({column});
    table->setModel(model);
    app->setRootWidget(*table);
    ticks = app->frame_started.connect([this](double seconds) {
      if (table->tick(seconds)) app->requestFrame();
    });
    app->present();
    (void)backend->waitFrames(1);
  }
  ~Scrolled() {
    backend->release();
    table.reset();
  }
  // Turns of the application for a while.
  void run(milliseconds time) {
    const auto end = steady_clock::now() + time;
    while (steady_clock::now() < end) {
      app->step();
      std::this_thread::sleep_for(milliseconds(1));
    }
  }
  void wheelDown(int notches) {
    for (int i = 0; i < notches; i++) backend->pushMouse(5, 5, Key::Button5);
    app->step();
    app->present();
  }
  void send(Input input, steady_clock::time_point at) {
    backend->push(BackendEvent::makeInput(input.withTimestamp(at)));
    app->step();
  }
};

Input mouse(int key, Input::Kind kind, int row) { return Input(key, row, 5, false, false, false, false, kind); }

}  // namespace

TEST(a_scroll_goes_on_while_the_application_is_busy) {
  Scrolled f;
  f.wheelDown(1);
  const double target = f.table->firstVisiblePosition();
  CHECK(target >= 1);
  const size_t before = f.backend->recorded().size();
  std::this_thread::sleep_for(milliseconds(500));  // the application does something else
  const auto frames = f.backend->recorded();
  CHECK(frames.size() > before + 5);
  CHECK(frames.back().top == target);
  for (size_t i = 1; i < frames.size(); i++) CHECK(frames[i].top >= frames[i - 1].top);
  CHECK(std::any_of(frames.begin(), frames.end(), [&](const auto & s) { return s.top != std::floor(s.top); }));
  // And then it rests.
  std::this_thread::sleep_for(milliseconds(50));
  CHECK(f.backend->recorded().size() == frames.size());
  f.run(milliseconds(50));
  CHECK(f.backend->recorded().back().top == target);
}

TEST(a_long_scroll_waits_at_the_last_row_there_is_for_a_busy_application) {
  Scrolled f;
  f.table->select(1500);
  f.app->present();
  std::this_thread::sleep_for(milliseconds(500));
  const double waited_at = f.backend->recorded().back().top;
  CHECK(waited_at > 0 && waited_at < 100);
  f.run(milliseconds(900));
  const auto frames = f.backend->recorded();
  CHECK(frames.back().top == f.table->firstVisiblePosition());
  for (size_t i = 1; i < frames.size(); i++) CHECK(frames[i].top >= frames[i - 1].top);
}

TEST(a_scroll_sent_the_other_way_turns_where_it_is) {
  Scrolled f;
  f.table->scrollToPosition(500);
  f.app->present();
  f.run(milliseconds(50));
  f.wheelDown(3);
  std::this_thread::sleep_for(milliseconds(30));
  const double turned_at = f.backend->recorded().back().top;
  for (int i = 0; i < 6; i++) f.backend->pushMouse(5, 5, Key::Button4);
  const size_t before = f.backend->recorded().size();
  f.run(milliseconds(600));
  const auto frames = f.backend->recorded();
  CHECK(frames.back().top == f.table->firstVisiblePosition());
  CHECK(frames.back().top < turned_at);
  // It moves through the rows between: none of its steps is as long as the whole way.
  for (size_t i = before + 1; i < frames.size(); i++) CHECK(std::abs(frames[i].top - frames[i - 1].top) < 0.8 * (turned_at - frames.back().top) + 2);
}

// The busy application: the person points at a row, the view moves on, and only then is the event taken.
TEST(a_pointer_event_is_about_the_row_that_was_on_the_screen_when_it_was_made) {
  Scrolled f;
  std::optional<int> hovered;
  auto connection = f.table->cell_hovered.connect([&](int row, int) { hovered = row; });
  f.run(milliseconds(60));
  const auto still = steady_clock::now();
  std::this_thread::sleep_for(milliseconds(40));
  f.wheelDown(2);
  std::this_thread::sleep_for(milliseconds(600));
  const auto frames = f.backend->recorded();
  const int line = 4;
  int named = 0, moved_since = 0, in_doubt = 0;
  const auto point = [&](steady_clock::time_point at) {
    hovered.reset();
    f.send(mouse(Key::Motion, Input::Kind::RELEASE, 0), at);  // off the rows, so that the next is news
    hovered.reset();
    f.send(mouse(Key::Motion, Input::Kind::RELEASE, line + 1), at);
    return hovered.value_or(-1);
  };
  CHECK(point(still) == line);
  for (size_t i = 1; i + 1 < frames.size(); i++) {
    const auto at = frames[i].at + (frames[i + 1].at - frames[i].at) / 2;
    if (at < still) continue;
    const int there = static_cast<int>(std::floor(frames[i].top + line + 0.5));
    const int got = point(at);
    if (got < 0) {
      in_doubt++;
      continue;
    }
    CHECK(got == there);
    named++;
    if (there != static_cast<int>(frames.back().top) + line) moved_since++;
  }
  CHECK(named > 0);
  CHECK(in_doubt > 0);
  CHECK(moved_since > 0);  // what the frame at the time of taking them would have got wrong
}

TEST(a_press_on_moving_rows_stops_them_and_activates_nothing) {
  Scrolled f;
  int clicks = 0;
  auto connection = f.table->cell_clicked.connect([&](int, int) { clicks++; });
  f.run(milliseconds(60));
  f.wheelDown(8);
  const int target = f.table->firstVisiblePosition();
  std::this_thread::sleep_for(milliseconds(25));
  f.send(mouse(Key::Button1, Input::Kind::PRESS, 5), steady_clock::now());
  f.send(mouse(Key::Button1, Input::Kind::RELEASE, 5), steady_clock::now());
  CHECK(clicks == 0 && f.table->selectedRow() == -1);
  CHECK(f.table->firstVisiblePosition() < target);
  f.run(milliseconds(500));
  CHECK(f.backend->recorded().back().top == f.table->firstVisiblePosition());
  f.send(mouse(Key::Button1, Input::Kind::PRESS, 5), steady_clock::now());
  f.send(mouse(Key::Button1, Input::Kind::RELEASE, 5), steady_clock::now());
  CHECK(clicks == 1 && f.table->selectedRow() == f.table->firstVisiblePosition() + 4);
}

TEST(a_click_finds_its_row_after_the_rows_were_sorted_or_others_came_before_it) {
  Scrolled f(10);
  std::vector<int> clicked;
  auto connection = f.table->cell_clicked.connect([&](int row, int) { clicked.push_back(f.model->items[static_cast<size_t>(row)]); });
  f.run(milliseconds(100));
  const auto at = steady_clock::now();
  f.backend->hold();
  std::reverse(f.model->items.begin(), f.model->items.end());
  f.table->modelChanged();
  f.app->present();
  CHECK(f.backend->waitInFrame());  // until then there is only one frame it can have been
  f.send(mouse(Key::Button1, Input::Kind::PRESS, 3), at);
  f.send(mouse(Key::Button1, Input::Kind::RELEASE, 3), at);
  CHECK(clicked.size() == 1 && clicked.at(0) == 2);
  // The renderer is held, so this is still what is on the screen.
  f.model->items.insert(f.model->items.begin(), 77);
  f.table->modelChanged();
  f.app->present();
  f.send(mouse(Key::Button1, Input::Kind::PRESS, 9), steady_clock::now());
  f.send(mouse(Key::Button1, Input::Kind::RELEASE, 9), steady_clock::now());
  // Row 8 of the first frame, or of the one that is held and may be there by now: nobody knows.
  CHECK(clicked.size() == 1);
}

// What the compositor makes of a movement is what drawing each position would have made.
TEST(a_moved_plane_looks_like_one_drawn_at_each_position) {
  StyleProvider styles;
  auto clock = std::make_shared<ManualClock>();
  const auto draw = [](Plane & plane, PlaneScroll & scroll, ScrollAxis & axis, double seconds) {
    axis.setSmooth(plane.smoothScroll());
    axis.setExtent(100, 5);
    scroll.advance(plane, axis, seconds);
    plane.resize(5, 12);
    const auto drawn = scroll.place(plane, axis);
    plane.erase();
    for (int i = 0; i < drawn.count; i++) plane.putText(i, 0, 12, "row " + std::to_string(drawn.first + i), TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace});
  };
  struct Side {
    Side(const StyleProvider & styles, const std::shared_ptr<UiClock> & clock, bool glides) : cells(8, 12), root(cells, styles) {
      root.uiContext()->setClock(clock);
      root.setSmoothScroll(true);
      root.setProportionalText(true);
      root.setGlides(glides);
      plane = root.createChild();
      plane->move(1, 0);
    }
    CellBuffer cells;
    SurfacePlane root;
    std::unique_ptr<Plane> plane;
    PlaneScroll scroll;
    ScrollAxis axis;
  };
  Side by_frame(styles, clock, false), by_time(styles, clock, true);
  draw(*by_frame.plane, by_frame.scroll, by_frame.axis, 0);
  draw(*by_time.plane, by_time.scroll, by_time.axis, 0);
  int shifted = 0;
  for (const int target : {3, 40, 0, 7}) {
    by_frame.axis.scrollTo(target);
    by_time.axis.scrollTo(target);
    draw(*by_time.plane, by_time.scroll, by_time.axis, 0);
    for (int step = 0; step < 60; step++) {
      clock->advance(milliseconds(10));
      draw(*by_frame.plane, by_frame.scroll, by_frame.axis, 0.01);
      // Drawn only now and then, and every time where the way is longer than the rows that are drawn ahead.
      if (step % 5 == 0 || std::abs(by_time.axis.shown() - target) > 4) draw(*by_time.plane, by_time.scroll, by_time.axis, 0);
      by_frame.root.refresh();
      by_time.root.refresh();
      const auto a = by_frame.root.takeBackdropLayers(), b = by_time.root.takeBackdropLayers();
      const auto texts_a = by_frame.root.takeTextRuns(), texts_b = by_time.root.takeTextRuns();
      CHECK(a.size() == b.size());
      if (a.size() != b.size()) return;
      const auto top = [](const std::vector<TextRun> & texts, const CellBuffer & cells) { return texts.at(static_cast<size_t>(cells.at(0, 0).text_run - 1)); };
      if (a.empty()) {
        CHECK(top(texts_a, [&] { CellBuffer c(1, 1); c.put(0, 0, by_frame.cells.at(1, 0)); return c; }()).text ==
              top(texts_b, [&] { CellBuffer c(1, 1); c.put(0, 0, by_time.cells.at(1, 0)); return c; }()).text);
        continue;
      }
      shifted++;
      CHECK_NEAR(a[0].scroll->shift_rows, b[0].scroll->shift_rows, 1e-6);
      CHECK(a[0].scroll->cells.rows() == b[0].scroll->cells.rows());
      CHECK(top(texts_a, a[0].scroll->cells).text == top(texts_b, b[0].scroll->cells).text);
      CHECK(top(texts_b, b[0].scroll->cells).box_row == 0);
    }
  }
  CHECK(shifted > 20);
}

TEST(the_cursor_band_of_a_list_moves_without_the_application) {
  auto owned = std::make_unique<test::StallingBackend>(20, 40, smoothDisplay());
  owned->setMinFrameInterval(milliseconds(5));
  auto * backend = owned.get();
  auto app = Application::adopt(std::move(owned));
  ChoiceDialog dialog;
  std::vector<std::string> labels;
  for (int i = 0; i < 6; i++) labels.push_back("entry " + std::to_string(i));
  dialog.open("Pick", labels, 0);
  dialog.show(app->root(), 20, 40);
  app->present();
  CHECK(backend->waitFrames(1));
  KeyDown down{};
  down.key = Key::Down;
  dialog.key(down);
  dialog.show(app->root(), 20, 40);
  app->present();
  std::this_thread::sleep_for(milliseconds(400));
  const size_t frames = backend->shownFrames();
  CHECK(frames > 5);
  std::this_thread::sleep_for(milliseconds(50));
  CHECK(backend->shownFrames() == frames);
  app.reset();
}

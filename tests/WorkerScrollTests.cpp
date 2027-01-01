#include "TestFramework.h"

#include "StallingBackend.h"

#include <cellui/Application.h>
#include <cellui/CardView.h>
#include <cellui/ChoiceDialog.h>
#include <cellui/Graph.h>
#include <cellui/PlaneScroll.h>
#include <cellui/SurfacePlane.h>
#include <cellui/Table.h>
#include <cellui/TreeView.h>

#include <algorithm>
#include <atomic>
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
    Frame shown{{}, static_cast<double>(numberIn(frame, 1)), 0};
    for (const BackdropLayer & layer : info->backdrops) {
      if (layer.scroll) shown = {{}, numberIn(layer.scroll->cells, 0) + layer.scroll->shift_rows, static_cast<size_t>(layer.scroll->cells.rows())};
    }
    bool stop = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stop = hold_when_moved_ && !frames_.empty() && std::abs(shown.top - frames_.back().top) >= 1;
      if (stop) hold_when_moved_ = false;
    }
    if (stop) {
      hold();
      held_moved_ = true;
    }
    StallingBackend::present(frame, cursor, images, info);
    shown.at = steady_clock::now();
    std::lock_guard<std::mutex> lock(mutex_);
    frames_.push_back(shown);
  }
  // Holds the first frame that shows other rows than the one before it: a press made then may be on either, however long
  // the machine takes to get to it.
  void holdWhenMoved() {
    std::lock_guard<std::mutex> lock(mutex_);
    hold_when_moved_ = true;
  }
  bool waitHeldMoved() const {
    const auto end = steady_clock::now() + seconds(10);
    while (!held_moved_ && steady_clock::now() < end) std::this_thread::sleep_for(milliseconds(1));
    return held_moved_;
  }
  std::vector<Frame> recorded() {
    std::lock_guard<std::mutex> lock(mutex_);
    return frames_;
  }

 private:
  std::mutex mutex_;
  std::vector<Frame> frames_;
  bool hold_when_moved_ = false;
  std::atomic<bool> held_moved_{false};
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
  f.backend->holdWhenMoved();
  f.wheelDown(8);
  const int target = f.table->firstVisiblePosition();
  CHECK(f.backend->waitHeldMoved());
  f.send(mouse(Key::Button1, Input::Kind::PRESS, 5), steady_clock::now());
  f.send(mouse(Key::Button1, Input::Kind::RELEASE, 5), steady_clock::now());
  CHECK(clicks == 0 && f.table->selectedRow() == -1);
  CHECK(f.table->firstVisiblePosition() < target);
  f.backend->release();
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

// The same sideways and both ways at once, of cells that say where they are.
TEST(a_plane_moved_both_ways_looks_like_one_drawn_at_each_position) {
  StyleProvider styles;
  auto clock = std::make_shared<ManualClock>();
  struct Side {
    Side(const StyleProvider & styles, const std::shared_ptr<UiClock> & clock, bool glides) : cells(8, 12), root(cells, styles) {
      root.uiContext()->setClock(clock);
      root.setSmoothScroll(true);
      root.setGlides(glides);
      plane = root.createChild();
      plane->move(1, 2);
    }
    void draw(double seconds) {
      view.setSmooth(true);
      view.setExtent(100, 100, 5, 9);
      scroll.advance(*plane, view.rows, seconds);
      scroll.advance(*plane, view.cols, seconds);
      plane->resize(5, 9);
      const auto drawn = scroll.place(*plane, view);
      plane->erase();
      for (int r = 0; r < drawn.rows.count; r++) {
        for (int c = 0; c < drawn.cols; c++) plane->putstr(r, c, std::string(1, static_cast<char>('0' + ((drawn.rows.first + r) * 7 + drawn.first_col + c) % 64)));
      }
      root.refresh();
      layers = root.takeBackdropLayers();
    }
    CellBuffer cells;
    SurfacePlane root;
    std::unique_ptr<Plane> plane;
    PlaneScroll scroll;
    Viewport view;
    std::vector<BackdropLayer> layers;
  };
  Side by_frame(styles, clock, false), by_time(styles, clock, true);
  by_frame.draw(0);
  by_time.draw(0);
  int shifted = 0;
  for (const auto & [row, col] : {std::pair{0, 5}, {6, 40}, {6, 0}, {0, 3}}) {
    for (Side * side : {&by_frame, &by_time}) {
      side->view.rows.scrollTo(row);
      side->view.cols.scrollTo(col);
      side->draw(0);
    }
    for (int step = 0; step < 50; step++) {
      clock->advance(milliseconds(10));
      by_frame.draw(0.01);
      if (step % 5 == 0 || std::abs(by_time.view.cols.shown() - col) > 4) by_time.draw(0);
      else by_time.root.refresh(), by_time.layers = by_time.root.takeBackdropLayers();
      CHECK(by_frame.layers.size() == by_time.layers.size());
      if (by_frame.layers.size() != by_time.layers.size()) return;
      if (by_frame.layers.empty()) {
        CHECK(by_frame.cells.toPlainText() == by_time.cells.toPlainText());
        continue;
      }
      shifted++;
      const ScrollContent & a = *by_frame.layers[0].scroll, & b = *by_time.layers[0].scroll;
      CHECK_NEAR(a.shift_rows, b.shift_rows, 1e-6);
      CHECK_NEAR(a.shift_cols, b.shift_cols, 1e-6);
      CHECK(a.cells.toPlainText() == b.cells.toPlainText());
    }
  }
  CHECK(shifted > 20);
}

namespace {

// Keeps the column a tree's or a graph's layer starts with in each frame: that of its first 'x'.
class SideRecorder : public test::StallingBackend {
 public:
  using StallingBackend::StallingBackend;
  void present(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & images, const FrameInfo * info) override {
    StallingBackend::present(frame, cursor, images, info);
    std::optional<double> at = find(frame);
    for (const BackdropLayer & layer : info->backdrops) {
      if (!layer.scroll) continue;
      if (const auto there = find(layer.scroll->cells)) at = *there - layer.scroll->shift_cols;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    frames_.push_back({steady_clock::now(), at});
  }
  struct Frame {
    steady_clock::time_point at;
    std::optional<double> x;
  };
  std::vector<Frame> recorded() {
    std::lock_guard<std::mutex> lock(mutex_);
    return frames_;
  }

 private:
  static std::optional<double> find(const CellBuffer & cells) {
    for (int r = 0; r < cells.rows(); r++) {
      for (int c = 0; c < cells.cols(); c++) {
        if (cells.at(r, c).text == "x") return c;
      }
    }
    return std::nullopt;
  }
  std::mutex mutex_;
  std::vector<Frame> frames_;
};

}  // namespace

TEST(a_tree_goes_on_sideways_while_the_application_is_busy) {
  auto owned = std::make_unique<SideRecorder>(8, 20, smoothDisplay());
  owned->setMinFrameInterval(milliseconds(5));
  auto * backend = owned.get();
  auto app = Application::adopt(std::move(owned));
  {
    TreeView tree(app->root());
    tree.setRows({{0, "a name that is as wide as two x views of it", false}});
    tree.setArea(0, 0, 8, 20);
    tree.render(app->styles(), true);
    app->present();
    CHECK(backend->waitText("a name"));
    CHECK(!backend->recorded().back().x.has_value());  // past the edge
    std::this_thread::sleep_for(milliseconds(30));  // the next frame is due
    Wheel wheel{};
    wheel.dx = 15;
    tree.wheel(wheel);
    tree.render(app->styles(), true);
    app->present();
    std::this_thread::sleep_for(milliseconds(500));
    const auto frames = backend->recorded();
    const double end = frames.back().x.value_or(-1);
    CHECK(end >= 0 && end == std::floor(end));
    int between = 0;
    std::optional<double> before;
    for (const auto & frame : frames) {
      if (!frame.x) continue;
      if (before) CHECK(*frame.x <= *before);
      if (*frame.x > end) between++;
      before = frame.x;
    }
    CHECK(between > 3);
  }
  app.reset();
}

namespace {

// A row of nodes, the middle one with a label to be found by.
class Row : public GraphModel {
 public:
  std::shared_ptr<const GraphTopology> topology() const override { return graph; }
  std::string label(uint32_t node) const override { return node == 2 ? "x" : "-"; }
  std::shared_ptr<const GraphTopology> graph = GraphTopology::make(5, {{0, 1}, {1, 2}, {2, 3}, {3, 4}});
};
class RowLayout : public GraphLayout {
 public:
  void start(std::shared_ptr<const GraphTopology> topology, std::span<GraphPoint>) override { count_ = topology->nodeCount(); }
  bool step(std::span<GraphPoint> positions, const std::atomic<bool> &) override {
    for (uint32_t i = 0; i < count_; i++) positions[i] = {static_cast<float>(i), 0};
    return false;
  }

 private:
  uint32_t count_ = 0;
};

}  // namespace

// It goes on without the application, and the pointer is on what was there when the event was made.
TEST(a_graph_goes_on_while_the_application_is_busy_and_is_hit_where_it_was) {
  DisplayInfo display = smoothDisplay();
  display.pictures = true;
  display.cell_px_width = 10;
  display.cell_px_height = 20;
  auto owned = std::make_unique<SideRecorder>(10, 60, display);
  owned->setMinFrameInterval(milliseconds(5));
  auto * backend = owned.get();
  auto app = Application::adopt(std::move(owned));
  app->styles().reduced_motion = false;
  {
    Graph graph(app->screen(), app->charts());
    graph.setLayout(std::make_unique<RowLayout>());
    graph.resize(10, 60);
    graph.setModel(std::make_shared<Row>());
    const auto turns = [&](milliseconds time) {
      for (const auto end = steady_clock::now() + time; steady_clock::now() < end; std::this_thread::sleep_for(milliseconds(1))) app->step();
    };
    turns(milliseconds(150));
    const auto rest = backend->recorded().back().x;
    CHECK(rest.has_value());
    const auto cell = graph.cellOf(2);
    CHECK(cell.has_value());
    if (!rest || !cell) return;
    std::vector<std::optional<uint32_t>> hovered;
    auto connection = graph.node_hovered.connect([&](std::optional<uint32_t> node) { hovered.push_back(node); });
    const auto still = steady_clock::now();
    std::this_thread::sleep_for(milliseconds(50));
    const size_t before = backend->recorded().size();
    backend->pushMouse(cell->first, cell->second, Key::Button5, kModShift);
    app->step();
    app->present();
    std::this_thread::sleep_for(milliseconds(500));
    const auto frames = backend->recorded();
    CHECK(frames.size() > before + 5);
    const double end = frames.back().x.value_or(-1);
    CHECK(end >= 0 && end < *rest - 1);
    for (size_t i = before + 1; i < frames.size(); i++) CHECK(*frames[i].x <= *frames[i - 1].x);
    // The application hears only now that the pointer was on the node before all that.
    const auto point = [&](double x, steady_clock::time_point at) {
      hovered.clear();
      for (const int col : {0, static_cast<int>(std::floor(x))}) {
        backend->push(BackendEvent::makeInput(Input(Key::Motion, col == 0 ? 0 : cell->first, col, false, false, false, false, Input::Kind::RELEASE).withTimestamp(at)));
        app->step();
      }
      return hovered.empty() ? std::nullopt : hovered.back();
    };
    CHECK(point(cell->second, still) == 2u);
    CHECK(point(cell->second + end - *rest, still) != 2u);
    CHECK(point(cell->second, steady_clock::now()) != 2u);
    CHECK(point(cell->second + end - *rest, steady_clock::now()) == 2u);
  }
  app.reset();
}

// One drawing after the wheel is enough: what the widget shows has not moved by then, but the display has to be told.
TEST(a_page_of_cards_goes_on_after_one_drawing) {
  auto owned = std::make_unique<test::StallingBackend>(8, 30, smoothDisplay());
  owned->setMinFrameInterval(milliseconds(5));
  auto * backend = owned.get();
  auto app = Application::adopt(std::move(owned));
  {
    CardView page(app->root(), app->charts());
    std::vector<CardSection> sections(12);
    for (size_t i = 0; i < sections.size(); i++) sections[i].heading = "part " + std::to_string(i);
    page.setSections(sections);
    page.setArea(0, 0, 8, 30);
    page.render(app->styles(), true);
    app->present();
    CHECK(backend->waitText("part 0"));
    std::this_thread::sleep_for(milliseconds(30));
    const size_t before = backend->shownFrames();
    Wheel wheel{};
    wheel.dy = -4;
    page.wheel(wheel);
    page.render(app->styles(), true);
    app->present();
    std::this_thread::sleep_for(milliseconds(400));
    CHECK(backend->shownFrames() > before + 3);
    CHECK(backend->shownText().find("part 0") == std::string::npos);
  }
  app.reset();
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

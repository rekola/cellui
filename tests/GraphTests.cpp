#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/Graph.h>
#include <cellui/ModalDialog.h>
#include <cellui/SurfacePlane.h>
#include <cellui/TestBackend.h>
#include <cellui/term/ImageEncoder.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <tuple>

using namespace cellui;

namespace {

const std::atomic<bool> kGoOn{false};

std::vector<GraphPoint> laidOut(const std::shared_ptr<const GraphTopology> & graph, int rounds = 1000) {
  std::vector<GraphPoint> at(graph->nodeCount());
  SpringLayout layout;
  layout.start(graph, at);
  while (rounds-- > 0 && layout.step(at, kGoOn)) {
  }
  return at;
}

float apart(const GraphPoint & a, const GraphPoint & b) { return std::hypot(a.x - b.x, a.y - b.y); }

// A square of side x side nodes, each joined to the next in its row and column.
std::shared_ptr<const GraphTopology> mesh(uint32_t side) {
  std::vector<GraphEdge> edges;
  for (uint32_t y = 0; y < side; y++) {
    for (uint32_t x = 0; x < side; x++) {
      if (x + 1 < side) edges.push_back({y * side + x, y * side + x + 1});
      if (y + 1 < side) edges.push_back({y * side + x, (y + 1) * side + x});
    }
  }
  return GraphTopology::make(side * side, std::move(edges));
}

// How much a pixel differs, of 255, where the rasteriser finds one sample of its 15 rows more in it.
constexpr int kCoverageStep = 17;

int apart(uint32_t a, uint32_t b) {
  int most = 0;
  for (int shift : {0, 8, 16}) most = std::max(most, std::abs(static_cast<int>(a >> shift & 255) - static_cast<int>(b >> shift & 255)));
  return most;
}

bool allPlaced(const std::vector<GraphPoint> & at) {
  return std::all_of(at.begin(), at.end(), [](const GraphPoint & p) { return p.placed(); });
}

double joinedLength(const GraphTopology & graph, const std::vector<GraphPoint> & at) {
  double sum = 0;
  for (const GraphEdge & e : graph.edges()) sum += static_cast<double>(apart(at[e.from], at[e.to]));
  return sum / static_cast<double>(graph.edges().size());
}

double strideLength(const std::vector<GraphPoint> & at) {
  double sum = 0;
  for (size_t i = 0; i < at.size(); i++) sum += static_cast<double>(apart(at[i], at[(i * 7919 + 13) % at.size()]));
  return sum / static_cast<double>(at.size());
}

// Nodes at given places, for the tests of the control.
class FixedLayout : public GraphLayout {
 public:
  explicit FixedLayout(std::vector<GraphPoint> at) : at_(std::move(at)) { }
  void start(std::shared_ptr<const GraphTopology>, std::span<GraphPoint> positions) override {
    for (size_t i = 0; i < positions.size(); i++) positions[i] = at_[i % at_.size()];
  }
  bool step(std::span<GraphPoint>, const std::atomic<bool> &) override { return false; }

 private:
  std::vector<GraphPoint> at_;
};

struct Model : GraphModel {
  std::shared_ptr<const GraphTopology> graph;
  std::vector<std::string> labels;
  std::vector<uint64_t> keys;
  std::vector<StyledLine> styled;
  mutable size_t asked = 0;
  std::shared_ptr<const GraphTopology> topology() const override { return graph; }
  std::string label(uint32_t node) const override {
    asked++;
    return node < labels.size() ? labels[node] : "node" + std::to_string(node);
  }
  StyledLine styledLabel(uint32_t node) const override { return node < styled.size() ? styled[node] : StyledLine(); }
  std::optional<uint64_t> nodeKey(uint32_t node) const override { return node < keys.size() ? std::optional(keys[node]) : std::nullopt; }
};

// A cross: hub 0 in the middle, west 1, east 2, north 3, south 4, and 5 further east, joined to the hub only.
struct Fixture {
  test::TestBackend * backend;
  std::unique_ptr<Application> app;
  std::shared_ptr<Model> model = std::make_shared<Model>();
  std::unique_ptr<Graph> graph;
  explicit Fixture(const DisplayInfo & display = {}) {
    auto owned = std::make_unique<test::TestBackend>(20, 60, display);
    backend = owned.get();
    app = Application::adopt(std::move(owned));
    model->graph = GraphTopology::make(6, {{0, 1}, {0, 2}, {0, 3}, {0, 4}, {0, 5}});
    model->labels = {"hub", "west", "east", "north", "south", "far"};
    graph = std::make_unique<Graph>(app->screen(), app->charts());
    graph->setLayout(std::make_unique<FixedLayout>(std::vector<GraphPoint>{{0, 0}, {-2, 0}, {2, 0}, {0, -2}, {0, 2}, {4, 0}}));
    graph->resize(20, 60);
    graph->setModel(model);
    app->input().focusNext();
    app->settle();
  }
  void key(int id, unsigned mods = 0) {
    backend->pushKey(id, mods);
    app->settle();
  }
  void click(std::pair<int, int> cell) {
    backend->pushMouse(cell.first, cell.second, Key::Button1);
    backend->pushMouse(cell.first, cell.second, Key::Button1, 0, Input::Kind::RELEASE);
    app->settle();
  }
  bool shows(const std::string & text) { return backend->text().find(text) != std::string::npos; }
};

// The picture shown from a cell, and whether pictures cover every cell of the screen.
const ImagePlacement * pictureFrom(const test::TestBackend & backend, int row, int col) {
  for (const ImagePlacement & placed : backend.images()) {
    if (placed.row == row && placed.col == col && !placed.image->pixels.empty()) return &placed;
  }
  return nullptr;
}
bool picturesCover(const test::TestBackend & backend) {
  for (int row = 0; row < backend.frame().rows(); row++) {
    for (int col = 0; col < backend.frame().cols(); col++) {
      const bool covered = std::any_of(backend.images().begin(), backend.images().end(), [&](const ImagePlacement & placed) {
        return row >= placed.row && (row - placed.row + 1) * 20 <= placed.image->height && col >= placed.col && (col - placed.col + 1) * 10 <= placed.image->width;
      });
      if (!covered) return false;
    }
  }
  return true;
}

}  // namespace

// --- The topology and the layout.

// The mark of a node without a place is a number: a program built with -ffast-math takes a NaN or an infinity not to occur.
TEST(graph_point_without_a_place_is_finite) {
  const GraphPoint nowhere;
  CHECK(!nowhere.placed());
  CHECK(std::isfinite(nowhere.x) && std::isfinite(nowhere.y));
  CHECK((GraphPoint{0.0f, -3.0f}.placed()));
}

TEST(graph_topology_lists_each_nodes_edges_and_refuses_what_is_not_a_graph) {
  auto graph = GraphTopology::make(4, {{0, 1}, {2, 0}, {3, 3}}, {0.5f, 1.0f, 0.0f});
  CHECK(graph != nullptr);
  CHECK(graph->degree(0) == 2);
  CHECK(graph->neighbours(0)[0].node == 1);
  CHECK(graph->neighbours(0)[1].node == 2);
  CHECK(graph->neighbours(0)[1].edge == 1);
  CHECK(graph->degree(3) == 1);
  CHECK_NEAR(graph->weight(0), 0.5f, 1e-6f);
  CHECK(GraphTopology::make(2, {{0, 2}}) == nullptr);
  CHECK(GraphTopology::make(2, {{0, 1}}, {0.5f, 0.5f}) == nullptr);
  CHECK(GraphTopology::make(2, {{0, 1}}, {1.5f}) == nullptr);
  CHECK(GraphTopology::make(0, {}) != nullptr);
}

TEST(spring_layout_puts_joined_nodes_nearer_than_others_and_always_the_same) {
  // One graph of each of the two ways nodes push each other.
  for (uint32_t side : {8u, 40u}) {
    auto graph = mesh(side);
    const auto at = laidOut(graph);
    CHECK(allPlaced(at));
    CHECK(joinedLength(*graph, at) < 0.5 * strideLength(at));
    const auto again = laidOut(graph);
    bool same = true;
    for (size_t i = 0; i < at.size(); i++) same = same && at[i].x == again[i].x && at[i].y == again[i].y;
    CHECK(same);
  }
}

TEST(spring_layout_ends_by_itself) {
  auto graph = mesh(6);
  std::vector<GraphPoint> at(graph->nodeCount());
  SpringLayout layout;
  layout.start(graph, at);
  int rounds = 0;
  while (rounds < 10000 && layout.step(at, kGoOn)) rounds++;
  CHECK(rounds < 1000);
}

TEST(spring_layout_draws_a_stronger_edge_shorter) {
  auto graph = GraphTopology::make(3, {{0, 1}, {0, 2}}, {1.0f, 0.2f});
  const auto at = laidOut(graph);
  CHECK(apart(at[0], at[1]) < apart(at[0], at[2]));
}

TEST(spring_layout_parts_nodes_that_start_in_one_place) {
  auto graph = GraphTopology::make(3, {{0, 1}, {1, 2}, {2, 2}});
  std::vector<GraphPoint> at(3, GraphPoint{1.0f, 1.0f});
  SpringLayout layout;
  layout.start(graph, at);
  for (int i = 0; i < 1000 && layout.step(at, kGoOn); i++) {
  }
  CHECK(allPlaced(at));
  CHECK(apart(at[0], at[1]) > 0.1f);
  CHECK(apart(at[1], at[2]) > 0.1f);
}

TEST(spring_layout_starts_from_the_places_nodes_have_and_puts_a_new_one_by_its_neighbour) {
  auto graph = GraphTopology::make(3, {{0, 1}, {1, 2}});
  std::vector<GraphPoint> at = {{10, 10}, {11, 10}, {}};
  SpringLayout layout;
  layout.start(graph, at);
  CHECK(at[0].x == 10 && at[1].x == 11);
  CHECK(apart(at[1], at[2]) < 2.0f);
}

TEST(spring_layout_returns_at_once_when_cancelled) {
  for (uint32_t side : {8u, 40u}) {
    auto graph = mesh(side);
    std::vector<GraphPoint> at(graph->nodeCount());
    SpringLayout layout;
    layout.start(graph, at);
    const auto before = at;
    const std::atomic<bool> cancelled{true};
    layout.step(at, cancelled);
    CHECK(allPlaced(at));
    CHECK(at[1].x == before[1].x && at[1].y == before[1].y);
  }
}

TEST(spring_layout_of_nothing_and_of_one_node_is_done) {
  for (uint32_t n : {0u, 1u}) {
    std::vector<GraphPoint> at(n);
    SpringLayout layout;
    layout.start(GraphTopology::make(n, {}), at);
    CHECK(!layout.step(at, kGoOn));
    CHECK(allPlaced(at));
  }
}

// --- The drawings.

TEST(graph_clip_line_keeps_the_part_inside) {
  float x0 = -10, y0 = 5, x1 = 30, y1 = 5;
  CHECK(graph_image::clipLine(x0, y0, x1, y1, 20, 10));
  CHECK_NEAR(x0, 0.0f, 1e-4f);
  CHECK_NEAR(x1, 20.0f, 1e-4f);
  x0 = -10, y0 = 5, x1 = 5, y1 = 30;
  CHECK(!graph_image::clipLine(x0, y0, x1, y1, 20, 10));
  x0 = std::nanf(""), y0 = 0, x1 = 5, y1 = 5;
  CHECK(!graph_image::clipLine(x0, y0, x1, y1, 20, 10));
}

TEST(graph_picture_shows_nodes_edges_and_weights) {
  auto graph = GraphTopology::make(4, {{0, 1}, {2, 3}}, {1.0f, 0.0f});
  const std::vector<GraphPoint> at = {{2.5f, 1.5f}, {17.5f, 1.5f}, {2.5f, 5.5f}, {17.5f, 5.5f}};
  const std::vector<Color> colors(4, Color(255, 0, 0));
  GraphLook look{Color(0, 0, 0), Color(255, 255, 255), Color(0, 0, 255), Color(0, 255, 0)};
  const Picture picture = graph_image::renderPicture({graph.get(), at, colors, std::nullopt}, look, 20, 7, 10, 20, 1.0f);
  if (picture.pixels.empty()) return;  // no canvas backend for pictures
  CHECK(picture.width == 200 && picture.height == 140);
  auto channel = [&](int x, int y, int c) {
    return static_cast<int>(reinterpret_cast<const uint8_t *>(&picture.pixels[static_cast<size_t>(y * picture.width + x)])[c]);
  };
  CHECK(channel(25, 30, 0) > 200 && channel(25, 30, 1) < 60);  // a node's own colour
  auto light = [&](int y) {
    int sum = 0;
    for (int dy = -4; dy <= 4; dy++) sum += channel(100, y + dy, 1);
    return sum;
  };
  CHECK(light(110) > 0);
  CHECK(light(30) > 2 * light(110));  // the stronger edge has more ink
  CHECK(channel(100, 70, 1) == 0);    // between them nothing
}

// Drawn in parts, a graph is what it is drawn whole, but for one step of a pixel's coverage where a line is rounded otherwise.
TEST(graph_pictures_of_parts_join_as_one) {
  const auto graph = mesh(6);
  std::vector<GraphPoint> at;
  for (uint32_t i = 0; i < 36; i++) at.push_back({1.3f + static_cast<float>(i % 6) * 5.37f, 0.8f + static_cast<float>(i / 6) * 2.61f + static_cast<float>(i % 6) * 0.23f});
  const std::vector<Color> colors(36, Color(200, 120, 40));
  GraphLook look;
  look.edge = look.cursor_edge = look.cursor = look.hovered = Color(255, 255, 255);
  const GraphDrawing drawing{graph.get(), at, colors, 8u, 15u};
  const Picture whole = graph_image::renderPicture(drawing, look, 32, 16, 10, 20, 1.0f);
  int most = 0;
  for (int row = 0; row < 16; row += 8) {
    for (int col = 0; col < 32; col += 16) {
      const Picture part = graph_image::renderPicture(drawing, look, 16, 8, 10, 20, 1.0f, row, col);
      CHECK(part.width == 160 && part.height == 160);
      for (int y = 0; y < part.height; y++) {
        for (int x = 0; x < part.width; x++) {
          const uint32_t a = part.pixels[static_cast<size_t>(y * part.width + x)], b = whole.pixels[static_cast<size_t>((row * 20 + y) * whole.width + col * 10 + x)];
          most = std::max(most, apart(a, b));
        }
      }
    }
  }
  CHECK(most <= kCoverageStep);
}

TEST(graph_picture_over_glass_has_a_hole_wherever_nothing_is_drawn) {
  auto graph = GraphTopology::make(3, {{0, 1}});
  // The third node lies on the edge between the others.
  const std::vector<GraphPoint> at = {{2.5f, 1.5f}, {17.5f, 1.5f}, {10.0f, 1.5f}};
  const std::vector<Color> colors(3, Color(255, 0, 0));
  GraphLook look{Color(0, 0, 0), Color(255, 255, 255), Color(0, 0, 255), Color(0, 255, 0)};
  look.transparent = true;
  const Picture picture = graph_image::renderPicture({graph.get(), at, colors, std::nullopt}, look, 20, 4, 10, 20, 1.0f);
  if (picture.pixels.empty()) return;  // no canvas backend for pictures
  auto pixel = [&](int x, int y) { return picture.pixels[static_cast<size_t>(y * picture.width + x)]; };
  CHECK(Image::alpha(pixel(100, 70)) == 0);
  CHECK(Image::alpha(pixel(60, 30)) == 255);                                      // the edge
  CHECK(Image::alpha(pixel(100, 30)) == 255 && (pixel(100, 30) & 0xffu) > 200u);  // a node, in its colour
  // Between the edge and the node on it there is a gap.
  uint32_t least = 255;
  for (int x = 60; x < 100; x++) least = std::min(least, static_cast<uint32_t>(Image::alpha(pixel(x, 30))));
  CHECK(least < 128);
}

// --- The control.

TEST(graph_shows_its_nodes_and_labels) {
  Fixture f;
  for (const char * label : {"hub", "west", "east", "north", "south", "far"}) CHECK(f.shows(label));
  CHECK(!f.graph->cursor());
  CHECK(f.graph->semanticParts().empty());
}

TEST(graph_on_a_display_with_pictures_is_a_picture_with_its_labels_over_it) {
  DisplayInfo display;
  display.pictures = true;
  display.cell_px_width = 10;
  display.cell_px_height = 20;
  auto owned = std::make_unique<test::TestBackend>(20, 60, display);
  auto * backend = owned.get();
  auto app = Application::adopt(std::move(owned));
  auto model = std::make_shared<Model>();
  model->graph = GraphTopology::make(2, {{0, 1}});
  model->labels = {"left", "right"};
  Graph graph(app->screen(), app->charts());
  graph.setLayout(std::make_unique<FixedLayout>(std::vector<GraphPoint>{{0, 0}, {1, 0}}));
  graph.resize(20, 60);
  graph.setModel(model);
  app->settle();
  CHECK(picturesCover(*backend));
  CHECK(backend->text().find("left") != std::string::npos);
  CHECK(backend->text().find("right") != std::string::npos);
  // A node's cell is the picture's still: no label covers it.
  for (uint32_t node : {0u, 1u}) {
    const auto cell = graph.cellOf(node);
    CHECK(cell && backend->frame().at(cell->first, cell->second).image > 0);
  }
}

// On a dialog's box the graph has no background of its own where the box is glass, else the box's colour.
TEST(graph_over_glass_shows_the_box_it_is_on) {
  for (bool frosted : {true, false}) {
    DisplayInfo display;
    display.pictures = true;
    display.cell_px_width = 10;
    display.cell_px_height = 20;
    display.frosted_popups = frosted;
    auto owned = std::make_unique<test::TestBackend>(20, 60, display);
    auto * backend = owned.get();
    auto app = Application::adopt(std::move(owned));
    app->styles().picker_bg_color = Color(10, 20, 30);
    auto model = std::make_shared<Model>();
    model->graph = GraphTopology::make(2, {{0, 1}});
    Graph graph(app->screen(), app->charts());
    graph.setLayout(std::make_unique<FixedLayout>(std::vector<GraphPoint>{{0, 0}, {1, 0}}));
    graph.resize(20, 60);
    graph.setOverGlass(true);
    graph.setModel(model);
    app->settle();
    CHECK(picturesCover(*backend));
    const ImagePlacement * first = pictureFrom(*backend, 0, 0);
    CHECK(first != nullptr);
    if (!first) continue;
    const uint32_t corner = first->image->pixels[0];
    CHECK(frosted ? Image::alpha(corner) == 0 : corner == Image::pack(10, 20, 30));
  }
}

TEST(graph_the_arrows_go_to_the_nearest_node_that_way) {
  Fixture f;
  f.graph->setCursor(0u);
  f.key(Key::Right);
  CHECK(f.graph->cursor() == 2u);
  f.key(Key::Right);
  CHECK(f.graph->cursor() == 5u);
  f.key(Key::Right);  // nothing further
  CHECK(f.graph->cursor() == 5u);
  f.graph->setCursor(0u);
  f.key(Key::Left);
  CHECK(f.graph->cursor() == 1u);
  f.graph->setCursor(0u);
  f.key(Key::Up);
  CHECK(f.graph->cursor() == 3u);
  f.graph->setCursor(0u);
  f.key(Key::Down);
  CHECK(f.graph->cursor() == 4u);
}

TEST(graph_the_first_arrow_puts_the_cursor_in_the_view) {
  Fixture f;
  f.key(Key::Left);
  CHECK(f.graph->cursor().has_value());
}

TEST(graph_with_shift_the_arrows_follow_edges) {
  Fixture f;
  f.graph->setCursor(5u);
  f.key(Key::Left, kModShift);  // past east, which it is not joined to
  CHECK(f.graph->cursor() == 0u);
}

TEST(graph_every_node_is_reached_in_the_models_order) {
  Fixture f;
  std::vector<uint32_t> visited;
  auto c = f.graph->selection_changed.connect([&](std::optional<uint32_t> node) { visited.push_back(*node); });
  f.key(Key::Home);
  for (int i = 0; i < 6; i++) f.key(Key::PageDown);
  CHECK((visited == std::vector<uint32_t>{0, 1, 2, 3, 4, 5}));
  f.key(Key::PageUp);
  CHECK(f.graph->cursor() == 4u);
  f.key(Key::End);
  CHECK(f.graph->cursor() == 5u);
}

TEST(graph_enter_activates_the_cursors_node) {
  Fixture f;
  std::vector<uint32_t> activated;
  auto c = f.graph->activated.connect([&](uint32_t node) { activated.push_back(node); });
  f.key(Key::Enter);  // no cursor yet
  CHECK(activated.empty());
  f.graph->setCursor(2u);
  f.key(Key::Enter);
  CHECK((activated == std::vector<uint32_t>{2}));
}

TEST(graph_a_click_on_a_node_or_its_label_puts_the_cursor_there) {
  Fixture f;
  const auto east = f.graph->cellOf(2);
  CHECK(east.has_value());
  if (!east) return;
  f.click(*east);
  CHECK(f.graph->cursor() == 2u);
  const auto north = f.graph->cellOf(3);
  f.click({north->first, north->second + 3});  // in its label
  CHECK(f.graph->cursor() == 3u);
  f.click({0, 0});  // on nothing: it stays
  CHECK(f.graph->cursor() == 3u);
}

TEST(graph_where_nodes_share_a_cell_the_one_with_most_edges_is_taken) {
  Fixture f;
  f.graph->setLayout(std::make_unique<FixedLayout>(std::vector<GraphPoint>{{0, 0}, {0, 0}, {5, 0}, {5, 2}, {0, 2}, {0, 3}}));
  f.app->settle();
  const auto cell = f.graph->cellOf(1);
  CHECK(cell == f.graph->cellOf(0));
  CHECK(cell && f.graph->nodeAt(cell->first, cell->second) == 0u);
}

TEST(graph_a_drag_pans_and_selects_nothing) {
  Fixture f;
  const auto before = *f.graph->cellOf(0);
  f.backend->pushMouse(before.first, before.second, Key::Button1);
  f.backend->pushMotion(before.first + 3, before.second - 5);
  f.backend->pushMouse(before.first + 3, before.second - 5, Key::Button1, 0, Input::Kind::RELEASE);
  f.app->settle();
  CHECK((f.graph->cellOf(0) == std::pair{before.first + 3, before.second - 5}));
  CHECK(!f.graph->cursor());
}

TEST(graph_zoom_spreads_the_nodes_and_fit_brings_them_all_back) {
  Fixture f;
  const auto hub = *f.graph->cellOf(0), west = *f.graph->cellOf(1);
  f.key('+');
  const auto hub_in = *f.graph->cellOf(0);
  const auto west_in = f.graph->cellOf(1);
  CHECK(!west_in || hub_in.second - west_in->second > hub.second - west.second);
  for (int i = 0; i < 10; i++) f.key('+');
  CHECK(!f.graph->cellOf(1));
  f.key('0');
  for (uint32_t i = 0; i < 6; i++) CHECK(f.graph->cellOf(i).has_value());
  CHECK((f.graph->cellOf(0) == std::optional(hub)));
}

TEST(graph_zooms_whether_or_not_the_layout_needs_shift_for_the_character) {
  for (unsigned mods : {0u, static_cast<unsigned>(kModShift)}) {
    Fixture f;
    const auto before = *f.graph->cellOf(1);
    f.key('+', mods);
    CHECK(f.graph->cellOf(1) != std::optional(before));
    f.key('0', mods);
    CHECK(f.graph->cellOf(1) == std::optional(before));
    f.key('-', mods);
    CHECK(f.graph->cellOf(1) != std::optional(before));
  }
}

TEST(graph_ctrl_wheel_zooms_about_the_pointer_and_the_wheel_pans) {
  Fixture f;
  const auto east = *f.graph->cellOf(2), hub = *f.graph->cellOf(0);
  f.backend->pushMouse(east.first, east.second, Key::Button4, kModCtrl);
  f.app->settle();
  const auto zoomed = f.graph->cellOf(2);
  CHECK(zoomed && std::abs(zoomed->first - east.first) <= 1 && std::abs(zoomed->second - east.second) <= 1);
  CHECK(!f.graph->cellOf(0) || f.graph->cellOf(0)->second < hub.second);
  f.key('0');
  f.backend->pushMouse(1, 1, Key::Button5);
  f.app->settle();
  CHECK(f.graph->cellOf(0) && f.graph->cellOf(0)->first < hub.first);
}

TEST(graph_putting_the_cursor_on_a_node_out_of_view_brings_it_in) {
  Fixture f;
  for (int i = 0; i < 10; i++) f.key('+');
  CHECK(!f.graph->cellOf(1));
  f.graph->setCursor(1u);
  CHECK(f.graph->cellOf(1).has_value());
}

TEST(graph_keeps_the_places_and_the_cursor_of_items_that_stay) {
  Fixture f;
  f.graph->setLayout(std::make_unique<SpringLayout>());
  f.model->keys = {10, 11, 12, 13, 14, 15};
  f.model->graph = GraphTopology::make(6, {{0, 1}, {0, 2}, {0, 3}, {0, 4}, {0, 5}});
  f.graph->modelChanged();
  f.app->settle();
  f.graph->setCursor(2u);
  std::vector<std::optional<uint32_t>> changes;
  auto c = f.graph->selection_changed.connect([&](std::optional<uint32_t> node) { changes.push_back(node); });
  // Item 11 goes, and 12 is now node 1.
  f.model->keys = {10, 12, 13, 14, 15};
  f.model->labels = {"hub", "east", "north", "south", "far"};
  f.model->graph = GraphTopology::make(5, {{0, 1}, {0, 2}, {0, 3}, {0, 4}});
  f.graph->modelChanged();
  CHECK(f.graph->cursor() == 1u);
  CHECK(changes.empty());
  CHECK(f.graph->semanticParts().at(0).id == "k12");
  // The cursor's own item goes.
  f.model->keys = {10, 13, 14, 15};
  f.model->graph = GraphTopology::make(4, {{0, 1}, {0, 2}, {0, 3}});
  f.graph->modelChanged();
  CHECK(!f.graph->cursor());
  CHECK(changes.size() == 1);
}

// A part of a label has its own colour, but for the label the focused cursor marks.
TEST(graph_a_label_has_parts_in_colours_of_their_own) {
  Fixture f;
  const Color ink(10, 200, 30);
  f.model->styled.resize(4);
  f.model->styled[3] = StyledLine("n").add("o", TextRole::PLAIN, ink).add("rth");
  f.graph->modelChanged();
  f.app->settle();
  // The colour of a letter of the label drawn beside a node.
  const auto colorOf = [&](uint32_t node, const std::string & letter) -> std::optional<Color> {
    const auto at = f.graph->cellOf(node);
    CHECK(at.has_value());
    for (int c = at ? at->second + 1 : 60; c < 60; c++) {
      if (f.backend->frame().at(at->first, c).text == letter) return f.backend->frame().at(at->first, c).fg;
    }
    return std::nullopt;
  };
  CHECK(colorOf(3, "o") == ink);
  CHECK(colorOf(3, "n").has_value() && colorOf(3, "n") != ink && colorOf(3, "r") == colorOf(3, "n"));
  f.graph->setCursor(3u);
  f.app->settle();
  CHECK(colorOf(3, "o").has_value() && colorOf(3, "o") == colorOf(3, "n"));
}

TEST(graph_a_change_of_labels_moves_nothing) {
  Fixture f;
  int settled = 0;
  auto c = f.graph->layout_settled.connect([&] { settled++; });
  f.model->labels[0] = "centre";
  const auto before = f.graph->cellOf(0);
  f.graph->modelChanged();
  f.app->settle();
  CHECK(f.shows("centre"));
  CHECK(!f.shows("hub"));
  CHECK(f.graph->cellOf(0) == before);
  CHECK(settled == 0);
}

TEST(graph_the_layout_runs_by_itself_until_it_settles_and_can_be_stopped) {
  Fixture f;
  int settled = 0;
  auto c = f.graph->layout_settled.connect([&] { settled++; });
  f.graph->setLayout(nullptr);  // the default one
  CHECK(f.graph->layoutRunning());
  f.graph->stopLayout();
  f.app->settle();
  CHECK(settled == 0);
  f.graph->resumeLayout();
  f.app->settle();
  CHECK(settled == 1);
  CHECK(!f.graph->layoutRunning());
}

TEST(graph_with_no_model_or_no_nodes_takes_every_key) {
  Fixture f;
  auto empty = std::make_shared<Model>();
  empty->graph = GraphTopology::make(0, {});
  for (const auto & model : {std::shared_ptr<Model>(), empty}) {
    f.graph->setModel(model);
    for (int k : {Key::Left, Key::Home, Key::End, Key::PageDown, Key::Enter}) f.key(k);
    for (int k : {'+', '-', '0'}) f.key(k);
    CHECK(!f.graph->cursor());
  }
}

TEST(graph_is_one_part_in_the_semantics_and_takes_any_nodes_id) {
  Fixture f;
  uint32_t activated = 99;
  auto c = f.graph->activated.connect([&](uint32_t node) { activated = node; });
  CHECK(f.graph->semantics().role == Role::Graph);
  CHECK(f.graph->performPart("n2", {Action::Select, {}}) == ActionResult::Applied);
  const auto parts = f.graph->semanticParts();
  CHECK(parts.size() == 1);
  CHECK(parts.at(0).name == "east" && parts.at(0).role == Role::GraphNode && parts.at(0).state.selected);
  CHECK(f.graph->performPart("n3", {Action::Press, {}}) == ActionResult::Applied);
  CHECK(activated == 3);
  for (const char * id : {"n6", "n", "k2", "n2x", ""}) CHECK(f.graph->performPart(id, {Action::Select, {}}) == ActionResult::Unavailable);
  CHECK(f.graph->cursor() == 3u);
}

TEST(graph_says_which_node_the_pointer_rests_on) {
  Fixture f;
  std::vector<std::optional<uint32_t>> hovered;
  auto c = f.graph->node_hovered.connect([&](std::optional<uint32_t> node) { hovered.push_back(node); });
  const auto east = *f.graph->cellOf(2);
  f.backend->pushMotion(east.first, east.second);
  f.backend->pushMotion(0, 0);
  f.app->settle();
  CHECK((hovered == std::vector<std::optional<uint32_t>>{2u, std::nullopt}));
}

TEST(graph_of_many_nodes_asks_for_few_labels_and_lists_one_part) {
  Fixture f;
  constexpr uint32_t side = 320;  // 102,400 nodes
  auto many = std::make_shared<Model>();
  many->graph = mesh(side);
  std::vector<GraphPoint> at(side * side);
  for (uint32_t i = 0; i < at.size(); i++) at[i] = {static_cast<float>(i % side), static_cast<float>(i / side)};
  f.graph->setLayout(std::make_unique<FixedLayout>(at));
  many->asked = 0;
  f.graph->setModel(many);
  CHECK(many->asked <= 80);  // four for each row of the view
  many->asked = 0;
  f.graph->setCursor(51360u);
  CHECK(many->asked <= 80);
  CHECK(f.graph->semanticParts().size() == 1);
  CHECK(std::get<int64_t>(f.graph->semantics().value) == int64_t{side} * side);
}

TEST(graph_says_a_click_on_a_node_each_time_and_a_drag_never) {
  Fixture f;
  std::vector<uint32_t> clicked;
  auto c = f.graph->clicked.connect([&](uint32_t node) {
    CHECK(f.graph->cursor() == node);
    clicked.push_back(node);
  });
  const auto east = *f.graph->cellOf(2);
  f.click(east);
  f.click(east);  // the cursor is there already
  CHECK((clicked == std::vector<uint32_t>{2, 2}));
  f.click({0, 0});
  // Away and back to the same cell is a drag.
  f.backend->pushMouse(east.first, east.second, Key::Button1);
  f.app->settle();
  f.backend->pushMotion(east.first, east.second + 3);
  f.app->settle();  // moves in one turn are one move
  f.backend->pushMotion(east.first, east.second);
  f.backend->pushMouse(east.first, east.second, Key::Button1, 0, Input::Kind::RELEASE);
  f.app->settle();
  CHECK(clicked.size() == 2);
}

// What answers a press at once hears it before the button comes up, and hears its end once, however it ends.
TEST(graph_says_a_press_when_the_button_goes_down_and_its_end_once) {
  Fixture f;
  std::vector<uint32_t> pressed;
  int released = 0;
  auto p = f.graph->pressed.connect([&](uint32_t node) { pressed.push_back(node); });
  auto r = f.graph->released.connect([&] { released++; });
  const auto east = *f.graph->cellOf(2);
  auto button = [&](std::pair<int, int> at, Input::Kind kind = Input::Kind::PRESS) {
    f.backend->pushMouse(at.first, at.second, Key::Button1, 0, kind);
    f.app->settle();
  };
  button(east);
  CHECK((pressed == std::vector<uint32_t>{2}) && released == 0);
  button(east, Input::Kind::RELEASE);
  CHECK(released == 1);
  button({0, 0});  // on nothing
  button({0, 0}, Input::Kind::RELEASE);
  CHECK(pressed.size() == 1 && released == 1);
  button(east);
  f.backend->pushMotion(east.first, east.second + 4);  // now a drag
  f.app->settle();
  CHECK(pressed.size() == 2 && released == 2);
  button({east.first, east.second + 4}, Input::Kind::RELEASE);
  CHECK(released == 2);
  button(*f.graph->cellOf(2));
  auto other = std::make_shared<Model>();
  other->graph = GraphTopology::make(1, {});
  f.graph->setModel(other);
  CHECK(pressed.size() == 3 && released == 3);
}

// The node under the pointer and the one held down are drawn unlike the others, and as they were once that is over.
TEST(graph_marks_the_node_under_the_pointer_and_the_one_held_down) {
  Fixture f;
  const auto east = *f.graph->cellOf(2);
  auto drawn = [&] { return std::pair{f.backend->frame().at(east.first, east.second).text, f.backend->frame().at(east.first, east.second).fg}; };
  const auto plain = drawn();
  f.backend->pushMotion(east.first, east.second);
  f.app->settle();
  const auto hovered = drawn();
  CHECK(hovered != plain);
  f.backend->pushMouse(east.first, east.second, Key::Button1);
  f.app->settle();
  const auto held = drawn();
  CHECK(held != plain && held != hovered);
  f.backend->pushMotion(east.first, east.second + 4);  // a drag lets it go
  f.backend->pushMouse(east.first, east.second + 4, Key::Button1, 0, Input::Kind::RELEASE);
  f.backend->pushMotion(0, 0);
  f.app->settle();
  f.graph->fitView();
  f.app->settle();
  CHECK(drawn() == plain);
}

TEST(graph_a_node_with_no_room_for_its_label_shows_it_under_the_pointer) {
  Fixture f;
  // North lies between two others a few columns away.
  f.graph->setLayout(std::make_unique<FixedLayout>(std::vector<GraphPoint>{{0, 0}, {-1, 2}, {1, 2}, {0, 2}, {-9, 0}, {9, 0}}));
  f.app->settle();
  CHECK(!f.shows("north"));
  const auto cell = *f.graph->cellOf(3);
  f.backend->pushMotion(cell.first, cell.second);
  f.app->settle();
  CHECK(f.shows("north"));
  f.backend->pushMotion(0, 0);
  f.app->settle();
  CHECK(!f.shows("north"));
}

TEST(graph_a_click_that_moves_the_view_is_still_on_the_node_pressed) {
  Fixture f;
  f.graph->zoomBy(1.6);
  std::vector<uint32_t> clicked;
  auto c = f.graph->clicked.connect([&](uint32_t node) { clicked.push_back(node); });
  int clicks = 0;
  for (int row = 0; row < 20; row++) {
    for (int col = 0; col < 60; col++) {
      const auto node = f.graph->nodeAt(row, col);
      if (!node) continue;
      f.click({row, col});
      clicks++;
      CHECK(!clicked.empty() && clicked.back() == *node && f.graph->cursor() == node);
    }
  }
  CHECK(clicks > 0 && clicked.size() == static_cast<size_t>(clicks));
}

namespace {

// Spreads the nodes a little more in each frame.
class GrowingLayout : public GraphLayout {
 public:
  void start(std::shared_ptr<const GraphTopology>, std::span<GraphPoint> positions) override {
    rounds_ = 0;
    for (size_t i = 0; i < positions.size(); i++) positions[i] = {static_cast<float>(i) + 5.0f, 5.0f};
  }
  bool step(std::span<GraphPoint> positions, const std::atomic<bool> &) override {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(5); // longer than a frame's share
    while (std::chrono::steady_clock::now() < until) {
    }
    for (GraphPoint & p : positions) p.x *= 1.5f, p.y *= 1.5f;
    return ++rounds_ < 8;
  }

 private:
  int rounds_ = 0;
};

size_t inView(const Graph & graph, uint32_t nodes) {
  size_t count = 0;
  for (uint32_t i = 0; i < nodes; i++) count += graph.cellOf(i) ? size_t{1} : size_t{0};
  return count;
}

}  // namespace

TEST(graph_a_key_while_the_layout_runs_leaves_the_view_fitted_whether_or_not_motion_is_shown) {
  for (bool reduced : {false, true}) {
    Fixture f;
    f.app->styles().reduced_motion = reduced;
    f.graph->setLayout(std::make_unique<GrowingLayout>());
    for (int i = 0; i < 3; i++) f.app->step();
    CHECK(f.graph->layoutRunning());
    f.graph->setCursor(5u);
    f.app->settle();
    CHECK(!f.graph->layoutRunning());
    CHECK(inView(*f.graph, 6) == 6);
  }
}

TEST(graph_another_graph_is_in_view_though_the_last_one_was_panned_away) {
  Fixture f;
  for (int i = 0; i < 20; i++) f.backend->pushMouse(10, 30, Key::Button5);
  f.app->settle();
  CHECK(inView(*f.graph, 6) == 0);
  auto other = std::make_shared<Model>();
  other->graph = GraphTopology::make(6, {{0, 1}, {1, 2}});
  f.graph->setModel(other);
  f.app->settle();
  CHECK(inView(*f.graph, 6) == 6);
}

TEST(graph_has_emacs_movement_keys_on_the_terminal_keymap_only) {
  Fixture f;
  struct Move {
    int key;
    unsigned mods;
    uint32_t to;
  };
  for (const Move & move : {Move{'b', kModCtrl, 1}, Move{'f', kModCtrl, 2}, Move{'p', kModCtrl, 3}, Move{'n', kModCtrl, 4}, Move{'v', kModCtrl, 1}, Move{'>', kModAlt, 5}}) {
    for (auto profile : {KeymapProfile::TERMINAL, KeymapProfile::DESKTOP}) {
      f.app->setKeymapProfile(profile);
      f.graph->setCursor(0u);
      f.key(move.key, move.mods);
      CHECK(f.graph->cursor() == (profile == KeymapProfile::TERMINAL ? move.to : 0u));
    }
  }
  f.app->setKeymapProfile(KeymapProfile::TERMINAL);
  f.graph->setCursor(4u);
  f.key('v', kModAlt);
  CHECK(f.graph->cursor() == 3u);
  f.key('<', kModAlt);
  CHECK(f.graph->cursor() == 0u);
}

TEST(graph_in_a_dialog_is_operated_while_that_dialog_has_the_input) {
  Fixture f;
  struct Dialog : ModalDialog {
    explicit Dialog(Fixture & on) : ModalDialog(on.app->widgets(), on.app->root(), on.backend->eventLoop()), f(on) { }
    void layout(Plane &, int, int) override { }
    void close() override { }
    void keyDown(const KeyDown &) override {
      const ActionRequest select{Action::Select, {}};
      outside = f.graph->performPart("n2", select);
      f.graph->setDialog(this);
      inside = f.graph->performPart("n2", select);
      done(0);
    }
    Fixture & f;
    ActionResult outside = ActionResult::Applied, inside = ActionResult::Unavailable;
  } dialog(f);
  f.backend->pushKey('x');
  dialog.showModal();
  CHECK(dialog.outside == ActionResult::Unavailable);
  CHECK(dialog.inside == ActionResult::Applied);
  CHECK(f.graph->cursor() == 2u);
  // The dialog is away, and the graph a part of it still.
  CHECK(f.graph->performPart("n3", {Action::Select, {}}) == ActionResult::Unavailable);
  f.graph->setDialog(nullptr);
  CHECK(f.graph->performPart("n3", {Action::Select, {}}) == ActionResult::Applied);
}

TEST(graph_a_label_takes_the_room_the_display_gives_its_text) {
  StyleProvider styles;
  CellBuffer buffer(5, 60);
  SurfacePlane root(buffer, styles);
  root.setProportionalText(true);
  root.setTextMeasure([](const std::string & text, const TextStyle &, const TextEmphasis &, double) { return static_cast<double>(text.size()) / 2; });
  test::TestBackend display(5, 60);
  const auto charts = display.createCharts();
  Graph graph(root, *charts);
  graph.setLayout(std::make_unique<FixedLayout>(std::vector<GraphPoint>{{0, 0}}));
  graph.resize(5, 60);
  auto model = std::make_shared<Model>();
  model->graph = GraphTopology::make(1, {});
  model->labels = {"a label of twenty-six chars"};
  graph.setModel(model);
  const auto at = graph.cellOf(0);
  CHECK(at.has_value());
  const int cols = (static_cast<int>(model->labels[0].size()) + 1) / 2;
  CHECK(graph.nodeAt(at->first, at->second + 2 + cols - 1) == 0u);
  CHECK(!graph.nodeAt(at->first, at->second + 2 + cols).has_value());
}

// --- Scrolling, labels and what the pointer is on.

namespace {

struct WindowFixture : Fixture {
  std::shared_ptr<ManualClock> clock = std::make_shared<ManualClock>();
  static DisplayInfo window(bool smooth) {
    DisplayInfo display;
    display.pictures = display.precise_mouse = true;
    display.smooth_scroll = smooth;
    display.cell_px_width = 10;
    display.cell_px_height = 20;
    return display;
  }
  explicit WindowFixture(bool smooth) : WindowFixture(window(smooth)) { }
  explicit WindowFixture(const DisplayInfo & display) : Fixture(display) {
    app->setClock(clock);
    app->styles().reduced_motion = false;
  }
  void pointer(int id, float x, float y, Input::Kind kind) {
    Input input(id, static_cast<int>(y), static_cast<int>(x), false, false, false, false, kind);
    backend->push(BackendEvent::makeInput(input.withPosition(y, x)));
    app->settle();
  }
  void press(float x, float y) { pointer(Key::Button1, x, y, Input::Kind::PRESS); }
  void motion(float x, float y) { pointer(Key::Motion, x, y, Input::Kind::RELEASE); }
  void release(float x, float y) { pointer(Key::Button1, x, y, Input::Kind::RELEASE); }
  // How far the display shifts what scrolls, and that all of it is shifted alike.
  std::pair<double, double> shift() const {
    std::optional<std::pair<double, double>> found;
    for (const auto & layer : backend->info().backdrops) {
      if (!layer.scroll) continue;
      const std::pair by{layer.scroll->shift_rows, layer.scroll->shift_cols};
      CHECK(!found || *found == by);
      found = by;
    }
    return found.value_or(std::pair{0.0, 0.0});
  }
  // Where a label starts, wherever it is drawn, in the cells of what it is drawn on; and by how much that is shifted.
  struct Label {
    std::pair<int, int> cell;
    double shift_rows, shift_cols;
  };
  std::optional<Label> findLabel(const std::string & text) const {
    auto in = [&](const CellBuffer & cells) -> std::optional<std::pair<int, int>> {
      for (int r = 0; r < cells.rows(); r++) {
        std::string row;
        for (int c = 0; c < cells.cols(); c++) row += cells.at(r, c).text.size() == 1 ? cells.at(r, c).text : " ";
        if (const auto at = row.find(text); at != std::string::npos) return std::pair{r, static_cast<int>(at)};
      }
      return std::nullopt;
    };
    for (const auto & layer : backend->info().backdrops) {
      if (!layer.scroll) continue;
      if (const auto at = in(layer.scroll->cells)) return Label{*at, layer.scroll->shift_rows, layer.scroll->shift_cols};
    }
    if (const auto at = in(backend->frame())) return Label{*at, 0.0, 0.0};
    return std::nullopt;
  }
  std::optional<std::pair<int, int>> labelAt(const std::string & text) const {
    const auto found = findLabel(text);
    return found ? std::optional(found->cell) : std::nullopt;
  }
};

}  // namespace

TEST(graph_a_drag_scrolls_marks_and_labels_together_by_parts_of_a_cell) {
  WindowFixture f(true);
  const auto label = f.labelAt("west");
  CHECK(label.has_value());
  const auto version = f.backend->images().at(0).image->version;
  f.model->asked = 0;
  f.press(30.5f, 3.5f);
  f.motion(29.75f, 3.25f);
  CHECK(f.shift() == (std::pair{0.25, 0.75}));
  CHECK(f.labelAt("west") == label);
  f.motion(27.25f, 1.25f);
  CHECK(f.shift() == (std::pair{0.25, 0.25}));
  CHECK(f.labelAt("west") == std::optional(std::pair{label->first - 2, label->second - 3}));
  // One picture reaching past the view does for the steps after it.
  const auto drawn = f.backend->images().empty() ? version : f.backend->images()[0].image->version;
  f.motion(26.0f, 1.0f);
  CHECK(f.labelAt("west") == std::optional(std::pair{label->first - 2, label->second - 4}));
  CHECK(f.backend->images().empty() || f.backend->images()[0].image->version == drawn);
  CHECK(f.model->asked == 0);
}

TEST(graph_a_drag_let_go_settles_on_a_whole_cell) {
  WindowFixture f(true);
  const auto before = *f.graph->cellOf(1);
  f.press(30.5f, 3.5f);
  f.motion(28.75f, 4.75f);
  f.release(28.75f, 4.75f);
  CHECK(f.shift() != (std::pair{0.0, 0.0}));
  for (int i = 0; i < 100; i++) {
    f.clock->advance(std::chrono::milliseconds(16));
    f.app->step();
  }
  CHECK(f.shift() == (std::pair{0.0, 0.0}));
  CHECK(f.graph->cellOf(1) == std::optional(std::pair{before.first + 1, before.second - 2}));
}

TEST(graph_scrolls_by_whole_cells_where_the_display_does) {
  WindowFixture f(false);
  const auto label = f.labelAt("west");
  const auto hub = *f.graph->cellOf(0);
  f.press(30.5f, 3.5f);
  for (float x = 30.0f; x >= 24.0f; x -= 0.3f) {
    f.motion(x, 3.5f);
    CHECK(f.shift() == (std::pair{0.0, 0.0}));
    const auto now = f.labelAt("west"), mark = f.graph->cellOf(0);
    CHECK(now && mark && label->second - now->second == hub.second - mark->second);
  }
}

// Every label stays at its node wherever the view goes: the edge only cuts it.
TEST(graph_labels_are_cut_at_the_edge_of_a_scrolled_view) {
  for (int way : {-1, 1}) {
    Fixture f;
    const std::string text = way < 0 ? "west" : "far";
    auto cellAt = [&](int row, int col) { return f.backend->frame().at(row, col).text; };
    int row = -1, col = -1;
    for (int r = 0; r < 20; r++) {
      for (int c = 0; c + static_cast<int>(text.size()) <= 60; c++) {
        bool all = true;
        for (size_t i = 0; i < text.size(); i++) all = all && cellAt(r, c + static_cast<int>(i)) == std::string(1, text[i]);
        if (all) row = r, col = c;
      }
    }
    CHECK(row >= 0);
    int x = way < 0 ? 58 : 1;
    f.backend->pushMouse(1, x, Key::Button1);
    int cut = 0;
    for (int step = 1; step < 55; step++) {
      x += way;
      f.backend->pushMotion(1, x);
      f.app->settle();
      int shown = 0;
      for (size_t i = 0; i < text.size(); i++) {
        const int at = col + way * step + static_cast<int>(i);
        if (at < 0 || at >= 60) continue;
        shown++;
        CHECK(cellAt(row, at) == std::string(1, text[i]));
      }
      if (shown > 0 && shown < static_cast<int>(text.size())) cut++;
    }
    CHECK(cut == static_cast<int>(text.size()) - 1);
  }
}

TEST(graph_a_fitted_view_keeps_its_labels_inside) {
  Fixture f;
  auto pair = std::make_shared<Model>();
  pair->graph = GraphTopology::make(2, {{0, 1}});
  pair->labels = {"on the left edge", "on the right edge"};
  f.graph->setLayout(std::make_unique<FixedLayout>(std::vector<GraphPoint>{{0, 0}, {4, 1}}));
  f.graph->setModel(pair);
  f.app->settle();
  CHECK(f.shows("on the left edge"));
  CHECK(f.shows("on the right edge"));
}

TEST(graph_a_node_is_hit_all_over_its_disc_and_nowhere_else) {
  WindowFixture f(true);
  // Its place among the cells is not known from outside: found from where the pointer is on it.
  const auto cell = *f.graph->cellOf(3);
  float left = 1e9f, right = -1e9f, top = 1e9f, bottom = -1e9f;
  size_t on = 0;
  for (int py = -40; py < 60; py++) {
    for (int px = -40; px < 15; px++) {
      const float x = static_cast<float>(cell.second) + (static_cast<float>(px) + 0.5f) / 10.0f, y = static_cast<float>(cell.first) + (static_cast<float>(py) + 0.5f) / 20.0f;
      if (f.graph->nodeAtPoint(x, y) != 3u) continue;
      left = std::min(left, x * 10), right = std::max(right, x * 10), top = std::min(top, y * 20), bottom = std::max(bottom, y * 20);
      on++;
    }
  }
  // As wide as high in pixels, and round: about pi/4 of the box round it.
  CHECK(on > 0 && std::fabs((right - left) - (bottom - top)) <= 2.0f);
  const float area = (right - left + 1) * (bottom - top + 1);
  CHECK(std::fabs(static_cast<float>(on) / area - 0.785f) < 0.08f);
  // Its middle is the node's cell.
  CHECK(static_cast<int>((left + right) / 20) == cell.second && static_cast<int>((top + bottom) / 40) == cell.first);
}

// What lies over the labels and under them is transparent, at rest and shifted: over glass nothing is the window's own colour.
TEST(graph_over_glass_the_cursors_label_is_marked_and_the_glass_shows_while_it_scrolls) {
  DisplayInfo display = WindowFixture::window(true);
  display.frosted_popups = true;
  WindowFixture f(display);
  f.graph->setOverGlass(true);
  f.graph->setCursor(1u);
  f.app->settle();
  const auto at = *f.labelAt("west");
  CHECK(f.backend->frame().at(at.first, at.second).bg == std::optional(f.app->styles().highlight_bg_color));
  f.press(30.5f, 3.5f);
  f.motion(29.75f, 3.25f);
  size_t pictures = 0;
  for (const auto & layer : f.backend->info().backdrops) {
    if (!layer.scroll) continue;
    for (int r = 0; r < layer.scroll->cells.rows(); r++) {
      for (int c = 0; c < layer.scroll->cells.cols(); c++) {
        if (layer.scroll->cells.at(r, c).image <= 0) continue;
        pictures++;
        CHECK(layer.scroll->cells.at(r, c).see_through);
      }
    }
  }
  CHECK(pictures > 0);
}

namespace {

// What is on the screen at a point, in cells with fractions: the picture's pixel there, as shifted as it is shown.
std::optional<uint32_t> pictureAt(const CellBuffer & frame, const std::vector<BackdropLayer> & layers, const std::vector<ImagePlacement> & images, double x, double y) {
  const CellBuffer * cells = &frame;
  for (const auto & layer : layers) {
    if (!layer.scroll) continue;
    const ScrollContent & content = *layer.scroll;
    if (y < content.row || y >= content.row + content.rows || x < content.col || x >= content.col + content.cols) continue;
    const double row = y - content.row + content.shift_rows, col = x - content.col + content.shift_cols;
    if (content.cells.at(static_cast<int>(row), static_cast<int>(col)).image <= 0) continue;
    cells = &content.cells, x = col, y = row;
    break;
  }
  if (x < 0 || y < 0 || x >= cells->cols() || y >= cells->rows()) return std::nullopt;
  const int index = cells->at(static_cast<int>(y), static_cast<int>(x)).image;
  if (index <= 0) return std::nullopt;
  const ImagePlacement & placed = images.at(static_cast<size_t>(index - 1));
  const int px = static_cast<int>(std::floor((x - placed.col) * 10)), py = static_cast<int>(std::floor((y - placed.row) * 20));
  if (px < 0 || py < 0 || px >= placed.image->width || py >= placed.image->height) return std::nullopt;
  return placed.image->pixels[static_cast<size_t>(py) * static_cast<size_t>(placed.image->width) + static_cast<size_t>(px)];
}

std::optional<uint32_t> pictureAt(const WindowFixture & f, double x, double y) { return pictureAt(f.backend->frame(), f.backend->info().backdrops, f.backend->images(), x, y); }

// The middle of a node's mark, from where the pointer is on it.
std::pair<double, double> middleOf(const Graph & graph, uint32_t node) {
  const auto cell = *graph.cellOf(node);
  double left = 1e9, right = -1e9, top = 1e9, bottom = -1e9;
  for (int py = -20; py < 40; py++) {
    for (int px = -10; px < 15; px++) {
      const float x = static_cast<float>(cell.second) + (static_cast<float>(px) + 0.5f) / 10.0f, y = static_cast<float>(cell.first) + (static_cast<float>(py) + 0.5f) / 20.0f;
      if (graph.nodeAtPoint(x, y) != node) continue;
      left = std::min(left, static_cast<double>(x)), right = std::max(right, static_cast<double>(x));
      top = std::min(top, static_cast<double>(y)), bottom = std::max(bottom, static_cast<double>(y));
    }
  }
  // The middle of a pixel: a point on the line between two is in the one or the other by rounding.
  return {std::floor((left + right) * 5 + 0.01) / 10 + 0.05, std::floor((top + bottom) * 10 + 0.01) / 20 + 0.025};
}

// The pixels round a point, in the pattern the marks and the edges make there.
std::vector<std::optional<uint32_t>> patch(const WindowFixture & f, double x, double y) {
  std::vector<std::optional<uint32_t>> pixels;
  for (int py = -12; py <= 12; py++) {
    for (int px = -12; px <= 12; px++) pixels.push_back(pictureAt(f, x + px / 10.0, y + py / 20.0));
  }
  return pixels;
}

// Where a label is shown, with the part of a cell it is shifted by.
std::pair<double, double> labelPlace(const WindowFixture & f, const std::string & text) {
  const auto at = f.findLabel(text);
  CHECK(at.has_value());
  if (!at) return {0, 0};
  return {at->cell.second - at->shift_cols, at->cell.first - at->shift_rows};
}

// Every pixel of the screen.
std::vector<std::optional<uint32_t>> screenOf(const WindowFixture & f) {
  std::vector<std::optional<uint32_t>> pixels;
  for (int y = 0; y < 400; y++) {
    for (int x = 0; x < 600; x++) pixels.push_back(pictureAt(f, (x + 0.5) / 10.0, (y + 0.5) / 20.0));
  }
  return pixels;
}

bool near(double a, double b) { return std::fabs(a - b) < 1e-3; }

void settle(WindowFixture & f) {
  for (int i = 0; i < 100; i++) {
    f.clock->advance(std::chrono::milliseconds(16));
    f.app->step();
  }
}

}  // namespace

// Back and forth, further than what is drawn at a time: the marks, the edges and the labels stay one picture under the pointer
// that drags it, and the pointer finds the nodes where they are shown.
TEST(graph_marks_edges_labels_and_hits_stay_together_all_through_a_drag) {
  WindowFixture f(true);
  const auto [hub_x, hub_y] = middleOf(*f.graph, 0);
  const auto hub = patch(f, hub_x, hub_y);
  const auto [label_x, label_y] = labelPlace(f, "hub");
  CHECK(std::count(hub.begin(), hub.end(), std::nullopt) == 0);
  float x = 30.5f, y = 3.5f;
  f.press(x, y);
  size_t versions = 0;
  uint64_t version = 0;
  // Pixels of the pointer's way in each step.
  const std::vector<std::array<int, 3>> ways = {{-7, 3, 32}, {11, -3, 36}, {-13, 1, 18}, {9, -1, 8}};
  int way_x = 0, way_y = 0;
  for (const auto & [dx, dy, steps] : ways) {
    for (int i = 0; i < steps; i++) {
      way_x += dx, way_y += dy;
      f.motion(x + static_cast<float>(way_x) / 10.0f, y + static_cast<float>(way_y) / 20.0f);
      const double by_x = way_x / 10.0, by_y = way_y / 20.0;
      if (const auto & images = f.backend->images(); !images.empty() && images[0].image->version != version) version = images[0].image->version, versions++;
      const double at_x = hub_x + by_x, at_y = hub_y + by_y;
      if (at_x > 2 && at_x < 57 && at_y > 1 && at_y < 18) {
        CHECK(patch(f, at_x, at_y) == hub);
        CHECK(f.graph->nodeAtPoint(static_cast<float>(at_x) + 0.001f, static_cast<float>(at_y) + 0.001f) == 0u);
        CHECK(!f.graph->nodeAtPoint(static_cast<float>(at_x) + 0.001f, static_cast<float>(at_y) + 0.76f).has_value());
      }
      if (label_x + by_x > 1 && label_x + by_x < 56 && label_y + by_y > 1 && label_y + by_y < 18) {
        const auto now = labelPlace(f, "hub");
        CHECK(near(now.first, label_x + by_x) && near(now.second, label_y + by_y));
      }
    }
  }
  // It was drawn again on the way, and not in every step.
  CHECK(versions >= 2 && versions <= 12);
}

// What the display makes of a movement by itself is what drawing each step makes.
TEST(graph_moved_by_the_display_is_as_when_each_step_is_drawn) {
  const WindowFixture charts(true);
  struct Side {
    Side(const WindowFixture & f, const std::shared_ptr<UiClock> & clock, bool glides) : root(cells, styles) {
      styles.reduced_motion = false;
      root.uiContext()->setClock(clock);
      root.setSmoothScroll(true);
      root.setCellPixelSize(20, 10);
      root.setGlides(glides);
      graph = std::make_unique<Graph>(root, f.app->charts());
      graph->setLayout(std::make_unique<FixedLayout>(std::vector<GraphPoint>{{0, 0}, {-2, 0}, {2, 0}, {0, -2}, {0, 2}, {4, 0}}));
      graph->resize(20, 60);
      graph->setModel(f.model);
    }
    void frame(double seconds) {
      graph->post(FrameStarted{seconds});
      show();
    }
    void show() {
      root.refresh();
      layers = root.takeBackdropLayers();
    }
    void wheel(int dx, int dy) { graph->post(Wheel{30.5f, 9.5f, 9, 30, dx, dy, {}}); }
    StyleProvider styles;
    CellBuffer cells{20, 60};
    SurfacePlane root;
    std::unique_ptr<Graph> graph;
    std::vector<BackdropLayer> layers;
  };
  auto clock = std::make_shared<ManualClock>();
  Side drawn(charts, clock, false), moved(charts, clock, true);
  const auto both = [&](auto && fn) { fn(drawn), fn(moved); };
  both([](Side & side) { side.frame(0); });
  int moving = 0;
  const auto compare = [&](int frames, int every = 1) {
    both([](Side & side) { side.frame(0); });  // both begin at the same time
    for (int i = 0; i < frames; i++) {
      clock->advance(std::chrono::milliseconds(16));
      drawn.frame(0.016);
      // The one the display moves need not be drawn for that.
      if (i % every == every - 1) moved.frame(0.016);
      else moved.show();
      const auto shift = [&](const Side & side) { return side.layers.empty() || !side.layers[0].scroll ? std::pair(0.0, 0.0) : std::pair(side.layers[0].scroll->shift_rows, side.layers[0].scroll->shift_cols); };
      const auto a = shift(drawn), b = shift(moved);
      if (a != std::pair(0.0, 0.0)) moving++;
      CHECK(near(a.first, b.first) && near(a.second, b.second));
      int apart = 0;
      for (int y = 0; y < 200; y++) {
        for (int x = 0; x < 300; x++) {
          const double at_x = (2 * x + 0.5) / 10.0, at_y = (2 * y + 0.5) / 20.0;
          if (pictureAt(drawn.cells, drawn.layers, drawn.root.images(), at_x, at_y) != pictureAt(moved.cells, moved.layers, moved.root.images(), at_x, at_y)) apart++;
        }
      }
      CHECK(apart == 0);
    }
  };
  both([](Side & side) { side.wheel(0, -1); });
  compare(6, 3);
  // Sideways and down at once, and turned back on the way.
  both([](Side & side) { side.wheel(2, 0); });
  compare(4, 2);
  both([](Side & side) { side.wheel(-3, 2); });
  compare(20, 4);
  // A hand takes it while it moves, and lets go between two cells.
  both([](Side & side) { side.wheel(0, -1); });
  compare(2);
  both([](Side & side) { side.graph->post(MouseDown{30.5f, 3.5f, 3, 30, 1, {}}); });
  for (int i = 1; i < 6; i++) {
    const float x = 30.5f - 0.7f * static_cast<float>(i), y = 3.5f + 0.35f * static_cast<float>(i);
    both([&](Side & side) { side.graph->post(MouseMove{x, y, static_cast<int>(y), static_cast<int>(x), 1, {}}); });
    compare(1);
  }
  both([](Side & side) { side.graph->post(MouseUp{27.0f, 5.25f, 5, 27, 1, {}}); });
  compare(20, 4);
  // Zoomed while it moves, then sent further than is drawn ahead.
  both([](Side & side) { side.wheel(0, -1); });
  compare(2);
  both([](Side & side) { side.graph->zoomBy(3); });
  compare(3);
  both([](Side & side) { side.graph->setCursor(5u); });
  compare(20);
  both([](Side & side) { side.graph->fitView(); });
  compare(3, 3);
  CHECK(moving > 10);
}

TEST(graph_scrolling_taken_up_again_or_turned_back_goes_on_from_where_it_is) {
  WindowFixture f(true);
  const auto start = labelPlace(f, "hub");
  f.press(30.5f, 3.5f);
  f.motion(28.8f, 5.75f);
  f.release(28.8f, 5.75f);
  f.clock->advance(std::chrono::milliseconds(16));
  f.app->step();
  // It is caught on its way to a whole cell.
  const auto caught = labelPlace(f, "hub");
  CHECK(!near(caught.first, start.first - 1.7) && f.shift() != (std::pair{0.0, 0.0}));
  f.press(20.0f, 6.0f);
  CHECK(labelPlace(f, "hub") == caught);
  f.motion(21.5f, 6.5f);
  const auto moved = labelPlace(f, "hub");
  CHECK(near(moved.first, caught.first + 1.5) && near(moved.second, caught.second + 0.5));
  f.release(21.5f, 6.5f);
  settle(f);
  const auto rest = labelPlace(f, "hub");
  CHECK(f.shift() == (std::pair{0.0, 0.0}));
  CHECK(std::fabs(rest.first - moved.first) <= 0.501 && std::fabs(rest.second - moved.second) <= 0.501);
  // The wheel one way and, before that is done, back.
  f.backend->pushMouse(10, 30, Key::Button5);
  f.app->settle();
  f.clock->advance(std::chrono::milliseconds(16));
  f.app->step();
  CHECK(f.shift() != (std::pair{0.0, 0.0}));
  f.backend->pushMouse(10, 30, Key::Button4);
  f.app->settle();
  settle(f);
  CHECK(labelPlace(f, "hub") == rest);
}

TEST(graph_resized_or_zoomed_while_it_scrolls_stays_in_one_piece) {
  for (bool settling : {false, true}) {
    WindowFixture f(true);
    const auto mark = pictureAt(f, middleOf(*f.graph, 0).first, middleOf(*f.graph, 0).second);
    f.press(30.5f, 3.5f);
    f.motion(28.8f, 5.75f);
    if (settling) f.release(28.8f, 5.75f);
    // Of a node, the label's place and that of the mark tell the same.
    auto together = [&](int rows, int cols) {
      const auto [x, y] = middleOf(*f.graph, 0);
      const auto label = labelPlace(f, "hub");
      CHECK(label.first - x > 0.9 && label.first - x < 2.6 && std::fabs(label.second + 0.5 - y) <= 0.55);
      CHECK(pictureAt(f, x, y) == mark);
      CHECK(f.graph->nodeAtPoint(static_cast<float>(x), static_cast<float>(y)) == 0u);
      // The picture covers all of the view.
      for (double px : {0.05, cols - 0.05}) {
        for (double py : {0.05, rows - 0.05}) CHECK(pictureAt(f, px, py).has_value());
      }
    };
    together(20, 60);
    f.graph->resize(16, 52);
    f.app->settle();
    together(16, 52);
    // The place under the pointer stays under it.
    const auto [x, y] = middleOf(*f.graph, 0);
    Input wheel(Key::Button4, static_cast<int>(y), static_cast<int>(x), false, true, false, false, Input::Kind::PRESS);
    f.backend->push(BackendEvent::makeInput(wheel));
    f.app->settle();
    const auto after = middleOf(*f.graph, 0);
    CHECK(std::fabs(after.first - x) < 0.35 && std::fabs(after.second - y) < 0.35);
    together(16, 52);
    settle(f);
    CHECK(f.shift() == (std::pair{0.0, 0.0}));
    together(16, 52);
  }
}

// Nothing moves by itself, whether the person or a low quality asks for that; what is dragged follows the pointer as ever.
TEST(graph_with_reduced_motion_follows_a_drag_and_never_eases) {
  for (bool low_quality : {false, true}) {
    WindowFixture f(true);
    if (low_quality) {
      f.backend->setQualityPin(QualityLevel::LOW);
      f.app->requestFrame();
      f.app->settle();
    } else {
      f.app->styles().reduced_motion = true;
    }
    CHECK(f.app->styles().reducedMotion());
    const auto label = labelPlace(f, "hub");
    const auto [hub_x, hub_y] = middleOf(*f.graph, 0);
    f.press(30.5f, 3.5f);
    for (int i = 1; i <= 51; i++) {
      const double by_x = -0.3 * i, by_y = 0.1 * i;
      f.motion(static_cast<float>(30.5 + by_x), static_cast<float>(3.5 + by_y));
      if (i == 1) continue;  // not far enough for a drag
      const auto now = labelPlace(f, "hub");
      CHECK(near(now.first, label.first + by_x) && near(now.second, label.second + by_y));
      CHECK(f.graph->nodeAtPoint(static_cast<float>(hub_x + by_x), static_cast<float>(hub_y + by_y)) == 0u);
    }
    // It rests where it is let go, and a click there moves nothing.
    f.release(static_cast<float>(30.5 - 0.3 * 51), static_cast<float>(3.5 + 0.1 * 51));
    const auto rest = labelPlace(f, "hub");
    const auto shift = f.shift();
    CHECK(shift != (std::pair{0.0, 0.0}));
    settle(f);
    CHECK(labelPlace(f, "hub") == rest);
    const auto [x, y] = middleOf(*f.graph, 0);
    f.press(static_cast<float>(x), static_cast<float>(y));
    f.release(static_cast<float>(x), static_cast<float>(y));
    CHECK(f.graph->cursor() == 0u && f.shift() == shift);
    // The wheel and the keys go to a whole cell at once.
    f.backend->pushMouse(10, 30, Key::Button4);
    f.app->settle();
    const auto after = labelPlace(f, "hub");
    CHECK(after.second > rest.second && near(after.second, std::round(after.second)));
  }
}

TEST(graph_is_operated_alike_at_every_quality) {
  std::vector<std::optional<uint32_t>> full;
  for (auto level : {QualityLevel::FULL, QualityLevel::ECONOMY, QualityLevel::REDUCED, QualityLevel::LOW, QualityLevel::MINIMAL}) {
    WindowFixture f(true);
    f.backend->setQualityPin(level);
    f.app->requestFrame();
    f.app->settle();
    const auto [x, y] = middleOf(*f.graph, 0);
    std::optional<uint32_t> hovered;
    size_t clicks = 0;
    const auto hover = f.graph->node_hovered.connect([&](std::optional<uint32_t> node) { hovered = node; });
    const auto click = f.graph->clicked.connect([&](uint32_t) { clicks++; });
    f.motion(static_cast<float>(x), static_cast<float>(y));
    CHECK(hovered == 0u);
    f.press(static_cast<float>(x), static_cast<float>(y));
    f.release(static_cast<float>(x), static_cast<float>(y));
    CHECK(clicks == 1 && f.graph->cursor() == 0u);
    f.key(Key::Right);
    CHECK(f.graph->cursor() == 2u);
    const auto before = *f.graph->cellOf(0);
    f.backend->pushMouse(10, 30, Key::Button5);
    f.app->settle();
    settle(f);
    CHECK(f.graph->cellOf(0)->first < before.first);
    CHECK(f.graph->executeCommand("graph-fit"));
    f.app->settle();
    CHECK(f.graph->cellOf(0) == std::optional(before));
    // The picture is as fine as at any other.
    const auto shown = screenOf(f);
    if (full.empty()) full = shown;
    CHECK(shown.size() == 600u * 400u && shown == full);
  }
}

// A terminal is sent the picture again only where the scroll comes to the end of it.
TEST(graph_a_drag_sends_a_terminal_few_pictures) {
  WindowFixture f(false);
  term::ImageEncoder::Profile profile;
  profile.protocol = term::PixelProtocol::KITTY;
  profile.cell_px_width = 10;
  profile.cell_px_height = 20;
  term::ImageEncoder encoder(profile);
  encoder.encode(f.backend->frame(), f.backend->images(), true);
  const size_t whole = encoder.lastSizes().upload;
  f.press(50.5f, 3.5f);
  size_t sent = 0, moves = 0;
  for (int i = 1; i <= 30; i++) {
    f.motion(50.5f - static_cast<float>(i), 3.5f);
    encoder.encode(f.backend->frame(), f.backend->images(), false);
    if (encoder.lastSizes().upload > 0) sent++;
    if (encoder.lastSizes().placement > 0) moves++;
  }
  CHECK(whole > 0);
  CHECK(moves == 30);
  CHECK(sent >= 1 && sent <= 3);
}

// --- Drawing only what changed, once a frame.

namespace {

// A mesh of 12 x 12 nodes without labels, wide enough that its edges cross many tiles.
void showMesh(WindowFixture & f) {
  auto model = std::make_shared<Model>();
  model->graph = mesh(12);
  model->labels.assign(144, "");
  std::vector<GraphPoint> at;
  for (uint32_t i = 0; i < 144; i++) at.push_back({static_cast<float>(i % 12) * 1.7f + static_cast<float>(i / 12) * 0.31f, static_cast<float>(i / 12) * 1.13f - static_cast<float>(i % 12) * 0.17f});
  f.graph->setLayout(std::make_unique<FixedLayout>(at));
  f.graph->setModel(model);
  f.app->settle();
}

// What is drawn in the cells, wherever they are composed.
std::vector<std::pair<std::string, std::optional<Color>>> cellsOf(const WindowFixture & f) {
  std::vector<std::pair<std::string, std::optional<Color>>> cells;
  for (int r = 0; r < f.backend->frame().rows(); r++) {
    for (int c = 0; c < f.backend->frame().cols(); c++) cells.push_back({f.backend->frame().at(r, c).text, f.backend->frame().at(r, c).fg});
  }
  return cells;
}

}  // namespace

// However it came to be, tile by tile, the screen is what drawing all of it makes.
TEST(graph_drawn_only_where_it_changed_is_as_when_all_of_it_is_drawn) {
  DisplayInfo plain;
  plain.precise_mouse = true;
  for (const DisplayInfo & display : {WindowFixture::window(true), WindowFixture::window(false), plain}) {
    WindowFixture f(display);
    showMesh(f);
    auto check = [&] {
      const auto pixels = screenOf(f);
      const auto cells = cellsOf(f);
      f.graph->modelChanged();
      f.app->settle();
      if (!display.pictures) {
        CHECK(cellsOf(f) == cells);
        return;
      }
      const auto now = screenOf(f);
      size_t others = 0;
      for (size_t i = 0; i < now.size(); i++) {
        if (now[i] == pixels[i]) continue;
        others++;
        CHECK(now[i] && pixels[i] && apart(*now[i], *pixels[i]) <= kCoverageStep);
      }
      CHECK(others <= 10);
    };
    auto at = [&](uint32_t node) {
      const auto cell = f.graph->cellOf(node);
      return cell ? std::pair{static_cast<float>(cell->second) + 0.5f, static_cast<float>(cell->first) + 0.5f} : std::pair{1.5f, 1.5f};
    };
    for (uint32_t node : {0u, 13u, 40u, 41u, 143u}) {
      const auto [x, y] = at(node);
      f.motion(x, y);
      check();
    }
    for (uint32_t node : {66u, 67u, 79u, 5u}) {
      f.graph->setCursor(node);
      f.app->settle();
      check();
    }
    f.graph->zoomBy(1.8);
    f.app->settle();
    f.app->input().setFocus(nullptr);
    f.app->settle();
    check();
    float x = 40.5f, y = 10.5f;
    for (const auto & [dx, dy, steps] : std::vector<std::tuple<float, float, int>>{{-1.3f, 0.4f, 14}, {2.1f, -0.7f, 20}, {-0.9f, 1.2f, 9}}) {
      f.press(x, y);
      for (int i = 0; i < steps; i++) {
        x += dx, y += dy;
        f.motion(x, y);
        if (i % 5 == 4) check();
      }
      f.release(x, y);
      settle(f);
      check();
      x = std::clamp(x, 5.0f, 55.0f), y = std::clamp(y, 3.0f, 17.0f);
    }
    const auto [px, py] = at(66);
    f.press(px, py);
    check();
    f.release(px, py);
    check();
  }
}

TEST(graph_the_node_under_the_pointer_draws_the_pictures_it_is_in_and_no_other) {
  WindowFixture f(true);
  showMesh(f);
  std::map<uint64_t, uint64_t> before;
  for (const ImagePlacement & placed : f.backend->images()) before[placed.key] = placed.image->version;
  CHECK(before.size() >= 9);
  const auto cell = *f.graph->cellOf(66);
  f.motion(static_cast<float>(cell.second) + 0.5f, static_cast<float>(cell.first) + 0.5f);
  size_t changed = 0;
  for (const ImagePlacement & placed : f.backend->images()) changed += before.at(placed.key) != placed.image->version;
  CHECK(changed >= 1 && changed <= 4);
}

// While the layout runs all of it moves, and the view is one picture; done, it is in tiles and nothing of that one is left.
TEST(graph_is_one_picture_while_its_layout_runs) {
  WindowFixture f(true);
  auto model = std::make_shared<Model>();
  model->graph = mesh(12);
  model->labels.assign(144, "");
  f.graph->setLayout(std::make_unique<GrowingLayout>());
  f.graph->setModel(model);
  f.app->step();
  f.app->step();
  CHECK(f.backend->images().size() == 1);
  showMesh(f);
  CHECK(f.backend->images().size() >= 9);
  const auto shown = screenOf(f);
  f.graph->modelChanged();
  f.app->settle();
  CHECK(screenOf(f) == shown);
}

// Every picture made takes a version.
TEST(graph_draws_once_in_a_frame_however_many_events_came) {
  WindowFixture f(true);
  showMesh(f);
  auto sweep = [&] {
    for (int i = 0; i < 40; i++) {
      const auto cell = *f.graph->cellOf(static_cast<uint32_t>(i * 37 % 144));
      Input input(Key::Motion, cell.first, cell.second, false, false, false, false, Input::Kind::RELEASE);
      f.backend->push(BackendEvent::makeInput(input.withPosition(static_cast<float>(cell.first) + 0.5f, static_cast<float>(cell.second) + 0.5f)));
    }
  };
  const uint64_t first = nextImageVersion();
  sweep();
  f.app->settle();
  CHECK(nextImageVersion() - first <= 9);
  // Nor is what is out of view drawn, and then drawn again with more round it.
  f.graph->zoomBy(6.0);
  f.app->settle();
  const size_t in_view = f.backend->images().size();
  f.graph->fitView();
  f.graph->zoomBy(6.0);
  f.graph->zoomBy(1.1);
  const uint64_t second = nextImageVersion();
  f.app->step();
  CHECK(nextImageVersion() - second <= in_view + 1);
}

// A step of a scroll draws what comes into view and a little ahead of it, never all of the view.
TEST(graph_no_step_of_a_scroll_draws_the_whole_view) {
  WindowFixture f(true);
  showMesh(f);
  f.graph->zoomBy(3.0);
  f.app->settle();
  const size_t in_view = f.backend->images().size();
  float x = 30.5f;
  Input press(Key::Button1, 10, 30, false, false, false, false, Input::Kind::PRESS);
  f.backend->push(BackendEvent::makeInput(press.withPosition(10.5f, x)));
  f.app->step();
  uint64_t most = 0;
  for (int i = 0; i < 80; i++) {
    x -= 1.0f;
    Input input(Key::Motion, 10, static_cast<int>(x), false, false, false, false, Input::Kind::RELEASE);
    f.backend->push(BackendEvent::makeInput(input.withPosition(10.5f, x)));
    const uint64_t before = nextImageVersion();
    f.app->step();
    most = std::max(most, nextImageVersion() - before - 1);
    const auto shown = screenOf(f);
    CHECK(std::count(shown.begin(), shown.end(), std::nullopt) == 0);
  }
  CHECK(in_view >= 12);
  CHECK(most >= 1 && most <= 5);
}

// --- A handler may destroy the graph that called it. (AddressSanitizer says when it is used after that.)

namespace {

// Runs `act` with a handler on `signal` that destroys the graph, and checks that it was called.
template <class... Args>
void destroyedBy(Signal<Args...> Graph::*signal, const std::function<void(WindowFixture &)> & prepare, const std::function<void(WindowFixture &)> & act) {
  WindowFixture f(true);
  if (prepare) prepare(f);
  int calls = 0;
  const auto connection = (f.graph.get()->*signal).connect([&](Args...) {
    calls++;
    f.graph.reset();
  });
  act(f);
  f.app->settle();
  CHECK(calls == 1);
  CHECK(!f.graph);
}

// Another model, with none of the items of the first.
std::shared_ptr<Model> otherModel() {
  auto other = std::make_shared<Model>();
  other->graph = GraphTopology::make(2, {{0, 1}});
  return other;
}

// A point on node 3's mark.
std::pair<float, float> onMark(const WindowFixture & f) {
  const auto cell = *f.graph->cellOf(3);
  return {static_cast<float>(cell.second) + 0.5f, static_cast<float>(cell.first) + 0.5f};
}

void pressMark(WindowFixture & f) {
  const auto [x, y] = onMark(f);
  f.press(x, y);
}
void hoverMark(WindowFixture & f) {
  const auto [x, y] = onMark(f);
  f.motion(x, y);
}

}  // namespace

TEST(graph_may_be_destroyed_by_pressed) { destroyedBy(&Graph::pressed, nullptr, pressMark); }

TEST(graph_may_be_destroyed_by_released_as_a_drag_begins) {
  destroyedBy(&Graph::released, pressMark, [](WindowFixture & f) { f.motion(40.5f, 12.5f); });
}

TEST(graph_may_be_destroyed_by_released_as_the_button_comes_up) {
  std::pair<float, float> at;
  destroyedBy(&Graph::released, [&](WindowFixture & f) { at = onMark(f); hoverMark(f); pressMark(f); }, [&](WindowFixture & f) { f.release(at.first, at.second); });
}

TEST(graph_may_be_destroyed_by_released_as_the_model_changes) {
  destroyedBy(&Graph::released, [](WindowFixture & f) { f.graph->setCursor(1u); pressMark(f); }, [](WindowFixture & f) { f.graph->setModel(otherModel()); });
}

TEST(graph_may_be_destroyed_by_node_hovered) {
  destroyedBy(&Graph::node_hovered, nullptr, hoverMark);
  destroyedBy(&Graph::node_hovered, hoverMark, [](WindowFixture & f) { f.motion(1.5f, 1.5f); });
}

TEST(graph_may_be_destroyed_by_node_hovered_as_the_model_changes) {
  destroyedBy(&Graph::node_hovered, [](WindowFixture & f) { f.graph->setCursor(1u); hoverMark(f); pressMark(f); }, [](WindowFixture & f) { f.graph->setModel(otherModel()); });
}

TEST(graph_may_be_destroyed_by_node_hovered_after_a_drag) {
  destroyedBy(&Graph::node_hovered, [](WindowFixture & f) { hoverMark(f); pressMark(f); f.motion(45.5f, 12.5f); }, [](WindowFixture & f) { f.release(1.5f, 1.5f); });
}

TEST(graph_may_be_destroyed_by_selection_changed) {
  destroyedBy(&Graph::selection_changed, nullptr, [](WindowFixture & f) { f.graph->setCursor(1u); });
  destroyedBy(&Graph::selection_changed, nullptr, [](WindowFixture & f) { f.key(Key::Right); });
  destroyedBy(&Graph::selection_changed, nullptr, [](WindowFixture & f) { f.key(Key::End); });
  destroyedBy(&Graph::selection_changed, [](WindowFixture & f) { f.graph->setCursor(1u); }, [](WindowFixture & f) { f.graph->setModel(otherModel()); });
}

TEST(graph_may_be_destroyed_by_selection_changed_in_a_click) {
  std::pair<float, float> at;
  destroyedBy(&Graph::selection_changed, [&](WindowFixture & f) { at = onMark(f); pressMark(f); }, [&](WindowFixture & f) { f.release(at.first, at.second); });
}

TEST(graph_may_be_destroyed_by_selection_changed_in_a_part_pressed) {
  destroyedBy(&Graph::selection_changed, nullptr, [](WindowFixture & f) { CHECK(f.graph->performPart("n1", ActionRequest{Action::Press, {}}) == ActionResult::Applied); });
}

TEST(graph_may_be_destroyed_by_clicked) {
  std::pair<float, float> at;
  destroyedBy(&Graph::clicked, [&](WindowFixture & f) { at = onMark(f); pressMark(f); }, [&](WindowFixture & f) { f.release(at.first, at.second); });
}

TEST(graph_may_be_destroyed_by_activated) {
  destroyedBy(&Graph::activated, [](WindowFixture & f) { f.graph->setCursor(1u); }, [](WindowFixture & f) { f.key(Key::Enter); });
  destroyedBy(&Graph::activated, nullptr, [](WindowFixture & f) { CHECK(f.graph->performPart("n1", ActionRequest{Action::Press, {}}) == ActionResult::Applied); });
}

TEST(graph_may_be_destroyed_by_layout_settled) {
  destroyedBy(&Graph::layout_settled, nullptr, [](WindowFixture & f) { f.graph->setModel(otherModel()); });
}

// The notice that something was drawn reaches handlers too, from the middle of what the graph does.
TEST(graph_may_be_destroyed_by_the_notice_that_it_drew) {
  const std::vector<std::function<void(WindowFixture &)>> acts = {
    [](WindowFixture & f) { f.graph->setCursor(1u); },
    [](WindowFixture & f) { f.graph->setModel(otherModel()); },
    [](WindowFixture & f) { f.graph->modelChanged(); },
    [](WindowFixture & f) { f.graph->setLayout(nullptr); },
    [](WindowFixture & f) { f.graph->zoomBy(2.0); },
    [](WindowFixture & f) { f.graph->fitView(); },
    [](WindowFixture & f) { f.graph->setOverGlass(true); },
    [](WindowFixture & f) { f.graph->setBorder({.px = 0}); },
    [](WindowFixture & f) { f.graph->resize(10, 30); },
    hoverMark,
    pressMark,
    [](WindowFixture & f) { f.press(1.5f, 1.5f); f.motion(3.25f, 3.25f); },
    [](WindowFixture & f) { f.key(Key::Right); },
    [](WindowFixture & f) { f.backend->pushMouse(10, 30, Key::Button5); f.app->settle(); },
  };
  for (const auto & act : acts) {
    WindowFixture f(true);
    int calls = 0;
    const auto connection = f.app->widgets().on<Invalidated>([&](const Invalidated &, EventContext &) {
      calls++;
      f.graph.reset();
      return Handled::no;
    });
    act(f);
    f.app->settle();
    CHECK(calls >= 1);
    CHECK(!f.graph);
  }
}

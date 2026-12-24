#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/Graph.h>
#include <cellui/TestBackend.h>

#include <algorithm>
#include <cmath>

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
  mutable size_t asked = 0;
  std::shared_ptr<const GraphTopology> topology() const override { return graph; }
  std::string label(uint32_t node) const override {
    asked++;
    return node < labels.size() ? labels[node] : "node" + std::to_string(node);
  }
  std::optional<uint64_t> nodeKey(uint32_t node) const override { return node < keys.size() ? std::optional(keys[node]) : std::nullopt; }
};

// A cross: hub 0 in the middle, west 1, east 2, north 3, south 4, and 5 further east, joined to the hub only.
struct Fixture {
  test::TestBackend * backend;
  std::unique_ptr<Application> app;
  std::shared_ptr<Model> model = std::make_shared<Model>();
  std::unique_ptr<Graph> graph;
  Fixture() {
    auto owned = std::make_unique<test::TestBackend>(20, 60);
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
  CHECK(backend->images().size() == 1);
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
    CHECK(backend->images().size() == 1);
    if (backend->images().empty() || backend->images()[0].image->pixels.empty()) continue;
    const uint32_t corner = backend->images()[0].image->pixels[0];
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

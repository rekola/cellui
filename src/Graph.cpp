#include <cellui/Graph.h>

#include <cellui/GraphImage.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <unordered_map>

namespace cellui {

namespace {

constexpr std::chrono::milliseconds kLayoutTimePerFrame{4};
constexpr double kZoomStep = 1.25;
constexpr double kMinZoom = 1e-6, kMaxZoom = 1e6;
constexpr int kWheelRows = 2, kWheelCols = 4;
constexpr int kMarginCols = 3, kMarginRows = 1;  // between the outermost nodes and the edge of a fitted view
constexpr int kLabelGap = 2;                     // columns from a node to the start of its label
constexpr int kLabelReach = 40;                  // columns past what is drawn, for the labels that reach into it
// The marks are drawn in tiles of the graph's cells, so that a change draws only the ones it is in: small enough that one costs little,
// large enough that a terminal, which is told of each one's place in every step, has few.
constexpr int kTileRows = 8, kTileCols = 16;
constexpr size_t kTilesAhead = 2;                // drawn in a frame before they come into view
constexpr float kDragRows = 0.25f, kDragCols = 0.5f;  // how far a press goes before it is a drag
constexpr double kMaxFittedCols = 24;            // between two joined nodes: a graph of two is not stretched over the screen

const char * const kWays[] = {"left", "right", "up", "down"};
const char * const kArrows[] = {"Left", "Right", "Up", "Down"};
const char * const kEmacsWays[] = {"C-b", "C-f", "C-p", "C-n"};

uint64_t cellId(int row, int col) { return static_cast<uint64_t>(static_cast<uint32_t>(row)) << 32 | static_cast<uint32_t>(col); }
int floorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
// Near enough that its cell is a number.
bool near(const GraphPoint & at) { return std::fabs(at.x) < 1e6f && std::fabs(at.y) < 1e6f; }

}  // namespace

Graph::Graph(Plane & parent, const Charts & charts) : Widget(parent), charts_(charts) { init(); }
Graph::Graph(ChildOf parent, const Charts & charts) : Widget(parent), charts_(charts) { init(); }

void Graph::init() {
  layout_ = std::make_unique<SpringLayout>();
  if (hasPlane()) {
    marks_ = getPlane().createChild();
    labels_ = getPlane().createChild();
    // The border stands still over what scrolls.
    frame_ = getPlane().createChild();
    // Each shows what lies below it where it draws nothing.
    for (Plane * plane : {marks_.get(), labels_.get(), frame_.get()}) plane->makeTransparent();
  }
  setFocusable(true);
  defineCommands();
  handle<FrameStarted>([this](const FrameStarted & e, EventContext &) {
    if (viewport_.animating() && !panning_) {
      followStyles();
      advance(e.seconds);
      changed_ = true;
    }
    auto alive = life();
    runLayout();
    if (alive.expired()) return Handled::no;
    draw();
    if (tiles_missing_ || (viewport_.animating() && !panning_)) invalidate();
    return Handled::no;
  });
  handle<StylesChanged>([this](const StylesChanged &, EventContext &) {
    placesChanged();
    return Handled::no;
  });
  handle<FocusIn>([this](const FocusIn &, EventContext &) {
    focused_ = true;
    show();
    return Handled::no;
  });
  handle<FocusOut>([this](const FocusOut &, EventContext &) {
    focused_ = false;
    show();
    return Handled::no;
  });
  handle<KeyDown>([this](const KeyDown & e, EventContext &) { return dispatchCommand(e.key, e.mods) ? Handled::yes : Handled::no; });
  handle<Wheel>([this](const Wheel & e, EventContext &) {
    if (e.mods.ctrl) {
      const auto [row, col] = localCell(e.row, e.col);
      zoomAt(std::pow(kZoomStep, e.dy), row + 0.5, col + 0.5);
      return Handled::yes;
    }
    const int dx = e.mods.shift ? e.dx - e.dy : e.dx, dy = e.mods.shift ? 0 : e.dy;
    const int step = wheel_acceleration_.step(1, e, uiNow());
    fitted_ = false;
    followStyles();
    viewport_.rows.scrollBy(-dy * step * kWheelRows);
    viewport_.cols.scrollBy(dx * step * kWheelCols);
    show();
    return Handled::yes;
  });
  handle<MouseDown>([this](const MouseDown & e, EventContext &) {
    if (e.button != 1) return Handled::no;
    pressing_ = true;
    panning_ = false;
    pressed_ = nodeAtPoint(e.x, e.y);
    drag_x_ = e.x;
    drag_y_ = e.y;
    if (pressed_) {
      auto alive = life();
      pressed.emit(uint32_t{*pressed_});
      if (!alive.expired()) show();
    }
    return Handled::yes;
  });
  handle<MouseMove>([this](const MouseMove & e, EventContext &) {
    if (!pressing_ || !(e.buttons & 1u)) {
      if (!e.buttons) hover(nodeAtPoint(e.x, e.y));
      return Handled::no;
    }
    // A press that has hardly moved may still be a click.
    if (!panning_ && std::fabs(e.x - drag_x_) < kDragCols && std::fabs(e.y - drag_y_) < kDragRows) return Handled::yes;
    const bool begins = !panning_;
    if (begins) {
      panning_ = true;
      if (!endPress()) return Handled::yes;
    }
    // Where the view goes by whole cells, what is left of the way stays for the next move.
    fitted_ = false;
    followStyles();
    if (begins) advance(0);
    drag_y_ -= static_cast<float>(viewport_.rows.dragBy(static_cast<double>(drag_y_ - e.y)));
    drag_x_ -= static_cast<float>(viewport_.cols.dragBy(static_cast<double>(drag_x_ - e.x)));
    show();
    return Handled::yes;
  });
  handle<MouseUp>([this](const MouseUp & e, EventContext &) {
    if (e.button != 1 || !pressing_) return Handled::no;
    // The node is the one pressed: what lies under the pointer may have moved since, if the layout runs. A pointer that
    // moved without saying so (not every terminal reports a drag) has to be on it still.
    const bool stayed = std::fabs(e.x - drag_x_) < 1.0f && std::fabs(e.y - drag_y_) < 1.0f;
    const auto node = !panning_ && pressed_ && (stayed || nodeAtPoint(e.x, e.y) == pressed_) ? pressed_ : std::nullopt;
    pressing_ = panning_ = false;
    if (!endPress()) return Handled::yes;
    if (hovered_ && !hover(nodeAtPoint(e.x, e.y))) return Handled::yes;  // a drag did not follow the pointer
    if (node) {
      auto alive = life();
      setCursor(node);
      if (!alive.expired()) clicked.emit(*node);
    } else if (viewport_.animating()) {
      invalidate();  // it settles on a whole cell
    }
    return Handled::yes;
  });
  handle<Leave>([this](const Leave &, EventContext &) {
    hover(std::nullopt);
    return Handled::no;
  });
  onResize();
}

void Graph::defineCommands() {
  auto define = [this](const std::string & name, const std::string & description, std::initializer_list<const char *> keys, std::function<void()> fn, const char * emacs = nullptr) {
    commands_.define(Command{name}, description, std::move(fn));
    for (const char * key : keys) keymap_.bind(key, Command{name});
    if (emacs) keymap_.bind(KeymapProfile::TERMINAL, emacs, Command{name});
  };
  for (int i = 0; i < 4; i++) {
    const Way way = static_cast<Way>(i);
    const std::string name = kWays[i], shifted = std::string("Shift+") + kArrows[i];
    const std::string toward = i < 2 ? "to the " + name : name;
    define("graph-" + name, "Move " + toward + " to the nearest node of the graph", {kArrows[i]}, [this, way] { moveCursor(way, false); }, kEmacsWays[i]);
    define("graph-follow-" + name, "Follow an edge of the graph " + toward, {shifted.c_str()}, [this, way] { moveCursor(way, true); });
  }
  define("graph-previous", "Move to the previous node of the graph, in its own order", {"PageUp"}, [this] { stepCursor(-1); }, "M-v");
  define("graph-next", "Move to the next node of the graph, in its own order", {"PageDown"}, [this] { stepCursor(1); }, "C-v");
  define("graph-first", "Move to the first node of the graph", {"Home"}, [this] { if (nodeCount()) setCursor(0u); }, "M-<");
  define("graph-last", "Move to the last node of the graph", {"End"}, [this] { if (nodeCount()) setCursor(nodeCount() - 1); }, "M->");
  // '=' is '+' without Shift on many keyboards. A character typed with Shift comes with it held where the display says so,
  // and which of the three need it is the keyboard layout's.
  define("graph-zoom-in", "Show less of the graph, larger", {"+", "=", "Shift++", "Shift+="}, [this] { zoomBy(kZoomStep); });
  define("graph-zoom-out", "Show more of the graph", {"-", "Shift+-"}, [this] { zoomBy(1.0 / kZoomStep); });
  define("graph-fit", "Show the whole graph", {"0", "Shift+0"}, [this] { fitView(); });
  define("graph-activate", "Activate the node under the cursor", {"Enter"}, [this] { activate(); });
  assertCommandBindingsValid();
}

// --- The model and the layout.

void Graph::setModel(std::shared_ptr<const GraphModel> model) {
  model_ = std::move(model);
  adopt();
}

void Graph::modelChanged() { adopt(); }

void Graph::adopt() {
  auto topology = model_ ? model_->topology() : nullptr;
  if (topology == topology_) {
    semanticsChanged(SemanticChange::Model);
    placesChanged();
    return;
  }
  const uint32_t n = topology ? topology->nodeCount() : 0;
  std::vector<uint64_t> keys;
  if (n > 0 && model_->nodeKey(0)) {
    keys.reserve(n);
    for (uint32_t i = 0; i < n; i++) keys.push_back(model_->nodeKey(i).value_or(0));
  }
  std::vector<GraphPoint> positions(n);
  std::optional<uint32_t> cursor;
  if (!keys.empty() && !keys_.empty()) {
    std::unordered_map<uint64_t, uint32_t> before;
    before.reserve(keys_.size());
    for (uint32_t i = 0; i < keys_.size(); i++) before.emplace(keys_[i], i);
    for (uint32_t i = 0; i < n; i++) {
      const auto found = before.find(keys[i]);
      if (found == before.end()) continue;
      positions[i] = positions_[found->second];
      if (cursor_ == found->second) cursor = i;
    }
  }
  const bool had_cursor = cursor_.has_value();
  places_revision_++;
  topology_ = std::move(topology);
  keys_ = std::move(keys);
  positions_ = std::move(positions);
  by_degree_.resize(n);
  std::iota(by_degree_.begin(), by_degree_.end(), 0u);
  std::stable_sort(by_degree_.begin(), by_degree_.end(), [this](uint32_t a, uint32_t b) { return topology_->degree(a) > topology_->degree(b); });
  // The indices are new ones: what named a node of the old graph is forgotten without a word, the cursor's item apart.
  cursor_ = cursor;
  // With nothing left of what the view was moved to, it would show an arbitrary part of the new graph, or none of it.
  if (std::none_of(positions_.begin(), positions_.end(), [](const GraphPoint & p) { return p.placed(); })) fitted_ = true;
  const bool held = pressed_.has_value();
  pressed_.reset();
  const bool hovered = hovered_.has_value();
  hovered_.reset();
  if (hovered && hasPlane()) getPlane().setMouseCursor(MouseCursor::INHERIT);
  semanticsChanged(SemanticChange::Model);
  auto alive = life();
  startLayout();
  if (hovered && !alive.expired()) node_hovered.emit(std::nullopt);
  if (held && !alive.expired()) released.emit();
  if (had_cursor && !alive.expired() && !cursor_) selection_changed.emit(std::nullopt);
}

void Graph::setLayout(std::unique_ptr<GraphLayout> layout) {
  layout_ = layout ? std::move(layout) : std::make_unique<SpringLayout>();
  startLayout();
}

void Graph::startLayout() {
  running_ = nodeCount() > 0;
  if (running_) layout_->start(topology_, positions_);
  placesChanged();
}

void Graph::stopLayout() {
  if (!running_) return;
  running_ = false;
  placesChanged(); // with reduced motion the places it got to are not shown yet
}

void Graph::resumeLayout() {
  if (running_ || nodeCount() == 0) return;
  running_ = true;
  invalidate();
}

// As many rounds as fit in the frame's share, one at least. How they are spread over frames changes nothing in the result.
void Graph::runLayout() {
  if (!running_) return;
  const auto end = std::chrono::steady_clock::now() + kLayoutTimePerFrame;
  bool more = true;
  do {
    more = layout_->step(positions_, cancelled_);
  } while (more && std::chrono::steady_clock::now() < end);
  running_ = more;
  auto alive = life();
  // Where motion is to be spared only the result is shown.
  if (more && hasPlane() && getPlane().getStyles().reducedMotion()) invalidate();
  else placesChanged();
  if (!more && !alive.expired()) layout_settled.emit();
}

// --- The view.

double Graph::rowsPerCol() const {
  int cell_h = 0, cell_w = 0;
  if (hasPlane() && getPlane().cellPixelSize(cell_h, cell_w) && cell_h > 0 && cell_w > 0) return static_cast<double>(cell_w) / cell_h;
  return 0.5;
}

GraphPoint Graph::toCells(const GraphPoint & at) const {
  const GraphPoint place = toGraphCells(at);
  return {static_cast<float>(static_cast<double>(place.x) - viewport_.cols.shown()), static_cast<float>(static_cast<double>(place.y) - viewport_.rows.shown())};
}

GraphPoint Graph::toGraphCells(const GraphPoint & at) const {
  const auto [rows, cols] = getDim();
  // In 1024ths of a cell: floats that stay exact when moved by whole cells, so that a part drawn from another corner is the same.
  auto exact = [](double cells) { return static_cast<float>(std::round(cells * 1024.0) / 1024.0); };
  return {exact((static_cast<double>(at.x) - middle_x_) * zoom_ + cols / 2.0), exact((static_cast<double>(at.y) - middle_y_) * zoom_ * rowsPerCol() + rows / 2.0)};
}

void Graph::fitNow() {
  const auto [rows, cols] = getDim();
  constexpr double kMost = std::numeric_limits<double>::max(); // not infinity, which -ffast-math takes not to occur
  double left = kMost, right = -kMost, top = kMost, bottom = -kMost;
  for (const GraphPoint & p : positions_) {
    if (!p.placed()) continue;
    left = std::min(left, static_cast<double>(p.x));
    right = std::max(right, static_cast<double>(p.x));
    top = std::min(top, static_cast<double>(p.y));
    bottom = std::max(bottom, static_cast<double>(p.y));
  }
  if (left > right || rows <= 0 || cols <= 0) return;
  middle_x_ = (left + right) / 2;
  middle_y_ = (top + bottom) / 2;
  viewport_.rows.jumpTo(0);
  viewport_.cols.jumpTo(0);
  // The nodes' own length sets the most a graph is enlarged, whatever units the layout has.
  double zoom = kMost;
  if (right > left) zoom = std::min(zoom, std::max(1, cols - 1 - 2 * kMarginCols) / (right - left));
  if (bottom > top) zoom = std::min(zoom, std::max(1, rows - 1 - 2 * kMarginRows) / ((bottom - top) * rowsPerCol()));
  double lengths = 0;
  for (const GraphEdge & e : topology_->edges()) {
    lengths += std::hypot(static_cast<double>(positions_[e.from].x - positions_[e.to].x), static_cast<double>(positions_[e.from].y - positions_[e.to].y));
  }
  if (lengths > 0 && lengths < kMost) zoom = std::min(zoom, kMaxFittedCols * static_cast<double>(topology_->edges().size()) / lengths);
  if (zoom < kMost) zoom_ = std::clamp(zoom, kMinZoom, kMaxZoom);
}

void Graph::fitView() {
  fitted_ = true;
  places_revision_++;
  placesChanged();
}

void Graph::zoomBy(double factor) {
  const auto [rows, cols] = getDim();
  zoomAt(factor, rows / 2.0, cols / 2.0);
}

// The place under (row, col) stays there.
void Graph::zoomAt(double factor, double row, double col) {
  if (!(factor > 0 && factor < std::numeric_limits<double>::max())) return;
  foldScroll();
  const auto [rows, cols] = getDim();
  const double zoom = std::clamp(zoom_ * factor, kMinZoom, kMaxZoom);
  const double aspect = rowsPerCol();
  middle_x_ += (col - cols / 2.0) * (1 / zoom_ - 1 / zoom);
  middle_y_ += (row - rows / 2.0) / aspect * (1 / zoom_ - 1 / zoom);
  zoom_ = zoom;
  fitted_ = false;
  placesChanged();
}

// What was scrolled becomes part of the view's own place.
void Graph::foldScroll() {
  if (!panning_) advance(0);
  places_revision_++;
  middle_x_ += viewport_.cols.shown() / zoom_;
  middle_y_ += viewport_.rows.shown() / (zoom_ * rowsPerCol());
  viewport_.rows.jumpTo(0);
  viewport_.cols.jumpTo(0);
}

// Moves the view as little as brings the node inside its margins. A fitted view has them all, once it is fitted to where the
// nodes are now.
void Graph::reveal(uint32_t node) {
  if (fitted_ || !positions_[node].placed()) return;
  followStyles();
  const GraphPoint at = toGraphCells(positions_[node]);
  viewport_.rows.reveal(static_cast<int>(std::floor(at.y)), kMarginRows);
  viewport_.cols.reveal(static_cast<int>(std::floor(at.x)), kMarginCols);
}

// By parts of a cell where the display can. Where motion is to be spared nothing eases, and a drag still follows the pointer.
void Graph::followStyles() { viewport_.setSmooth(hasPlane() && getPlane().smoothScroll(), hasPlane() && !getPlane().getStyles().reducedMotion()); }

void Graph::advance(double seconds) {
  if (!hasPlane()) return;
  for (ScrollAxis * axis : {&viewport_.rows, &viewport_.cols}) {
    axis->setTimed(getPlane().glides() && axis->smooth());
    axis->advance(uiNow(), seconds);
  }
}

std::optional<std::pair<int, int>> Graph::cellOf(uint32_t node) const {
  if (node >= positions_.size() || !positions_[node].placed()) return std::nullopt;
  const GraphPoint at = toCells(positions_[node]);
  const auto [rows, cols] = getDim();
  if (!(at.x >= 0 && at.x < static_cast<float>(cols) && at.y >= 0 && at.y < static_cast<float>(rows))) return std::nullopt;
  const auto [top, left] = screenPosition();
  return std::pair{top + static_cast<int>(at.y), left + static_cast<int>(at.x)};
}

std::optional<uint32_t> Graph::nodeAt(int screen_row, int screen_col) const {
  return nodeAtPoint(static_cast<float>(screen_col), static_cast<float>(screen_row));
}

std::optional<uint32_t> Graph::nodeAtPoint(float x, float y) const {
  const auto [top, left] = screenPosition();
  const auto [rows, cols] = getDim();
  double row = static_cast<double>(y) - top, col = static_cast<double>(x) - left;
  if (row < 0 || row >= rows || col < 0 || col >= cols) return std::nullopt;
  const bool whole_cell = std::floor(x) == x && std::floor(y) == y;
  if (whole_cell) row += 0.5, col += 0.5;  // somewhere in it
  const auto shown = marks_ ? marks_->shownScrolls() : std::nullopt;
  if (!shown) return nodeUnder(row + viewport_.rows.shown(), col + viewport_.cols.shown(), whole_cell);
  // Of the frames that may have been on the screen, all have to say the same.
  std::optional<uint32_t> node;
  for (const ShownScroll & frame : *shown) {
    const auto there = frame.revision == places_revision_ ? nodeUnder(row + frame.row, col + frame.col, whole_cell) : std::nullopt;
    if (!there || (node && node != there)) return std::nullopt;
    node = there;
  }
  return node;
}

// The node whose mark or label is at a point of the graph's cells.
std::optional<uint32_t> Graph::nodeUnder(double row, double col, bool whole_cell) const {
  if (const auto node = markAt(row, col, whole_cell)) return node;
  const int in_row = static_cast<int>(std::floor(row)), in_col = static_cast<int>(std::floor(col));
  auto on = [&](const LabelBox & box) { return box.row == in_row && in_col >= box.col && in_col < box.col + box.cols; };
  if (cursor_) {
    if (const auto box = labelOver(*cursor_); box && on(*box)) return cursor_;
  }
  for (const LabelBox & box : label_boxes_) {
    if (on(box)) return box.node;
  }
  return std::nullopt;
}

std::optional<uint32_t> Graph::markAt(double row, double col, bool whole_cell) const {
  int cell_h = 0, cell_w = 0;
  std::optional<uint32_t> found;
  double best = std::numeric_limits<double>::max();
  if (pictures(cell_h, cell_w)) {
    // The nearest disc the point is on, its ring included; of a whole cell, any that reaches into it.
    const double reach = static_cast<double>(graph_image::markReach(cell_w, cell_h, static_cast<float>(getPlane().displayScale())));
    const double half_w = whole_cell ? cell_w / 2.0 : 0.0, half_h = whole_cell ? cell_h / 2.0 : 0.0;
    for (uint32_t node : by_degree_) {
      if (node >= places_.size() || !positions_[node].placed()) continue;
      const double dx = std::fabs(static_cast<double>(places_[node].x) - col) * cell_w, dy = std::fabs(static_cast<double>(places_[node].y) - row) * cell_h;
      if (std::hypot(std::max(0.0, dx - half_w), std::max(0.0, dy - half_h)) > reach) continue;
      if (const double distance = std::hypot(dx, dy); distance < best) best = distance, found = node;
    }
    return found;
  }
  // A glyph is all of its cell; a cell beside it is taken too, a glyph being a small thing to hit.
  for (uint32_t node : by_degree_) {
    if (node >= places_.size() || !positions_[node].placed() || std::floor(static_cast<double>(places_[node].y)) != std::floor(row)) continue;
    const double apart = std::fabs(std::floor(static_cast<double>(places_[node].x)) - std::floor(col));
    if (apart <= 1.0 && apart < best) best = apart, found = node;
  }
  if (found && best == 1.0) {
    const int in_row = static_cast<int>(std::floor(row)), in_col = static_cast<int>(std::floor(col));
    if (label_cells_.contains(cellId(in_row, in_col))) return std::nullopt;
  }
  return found;
}

// --- The cursor.

void Graph::setCursor(std::optional<uint32_t> node) {
  if (node && *node >= nodeCount()) node.reset();
  const bool changed = node != cursor_;
  cursor_ = node;
  if (node) reveal(*node);
  if (changed) semanticsChanged(SemanticChange::State);
  auto alive = life();
  show();
  if (changed && !alive.expired()) selection_changed.emit(node);
}

void Graph::stepCursor(int64_t by) {
  if (nodeCount() == 0) return;
  setCursor(cursor_ ? static_cast<uint32_t>(std::clamp<int64_t>(int64_t{*cursor_} + by, 0, int64_t{nodeCount()} - 1)) : 0u);
}

void Graph::moveCursor(Way way, bool along_edges) {
  if (nodeCount() == 0) return;
  // Lengths as they are on the screen, in columns.
  const double rows_per_col = rowsPerCol();
  if (!cursor_) {
    // The first press puts the cursor on the node nearest the middle of the view.
    std::optional<uint32_t> nearest;
    double best = std::numeric_limits<double>::max();
    const auto [rows, cols] = getDim();
    for (uint32_t i = 0; i < nodeCount(); i++) {
      const GraphPoint at = toCells(positions_[i]);
      const double distance = std::hypot(static_cast<double>(at.x) - cols / 2.0, (static_cast<double>(at.y) - rows / 2.0) / rows_per_col);
      if (distance < best) best = distance, nearest = i;
    }
    setCursor(nearest ? nearest : std::optional<uint32_t>(0u));
    return;
  }
  const GraphPoint from = toCells(positions_[*cursor_]);
  std::optional<uint32_t> found;
  double best = std::numeric_limits<double>::max();
  auto consider = [&](uint32_t node) {
    if (node == *cursor_ || !positions_[node].placed()) return;
    const GraphPoint at = toCells(positions_[node]);
    const double dx = static_cast<double>(at.x - from.x), dy = static_cast<double>(at.y - from.y);
    // Nodes that share the cursor's cell are not a step the eye could follow. Along an edge they are still ends of it.
    if (!along_edges && std::max(std::fabs(dx), std::fabs(dy)) < 1.0) return;
    const double x = dx, y = dy / rows_per_col;
    const double along = way == Way::LEFT ? -x : way == Way::RIGHT ? x : way == Way::UP ? -y : y;
    const double across = std::fabs(way == Way::LEFT || way == Way::RIGHT ? y : x);
    if (!(along > 0)) return;
    // Within 45 degrees of the way pressed before anything further off it, then the nearest, those straight ahead preferred.
    const double cost = along + 2 * across + (across > along ? 1e9 : 0.0);
    if (cost < best) best = cost, found = node;
  };
  if (along_edges) {
    for (const auto & neighbour : topology_->neighbours(*cursor_)) consider(neighbour.node);
  } else {
    for (uint32_t i = 0; i < nodeCount(); i++) consider(i);
  }
  if (found) setCursor(found);
}

void Graph::activate() {
  if (cursor_) activated.emit(*cursor_);
}

bool Graph::hover(std::optional<uint32_t> node) {
  if (node == hovered_) return true;
  hovered_ = node;
  if (hasPlane()) getPlane().setMouseCursor(node ? MouseCursor::POINTER : MouseCursor::INHERIT);
  auto alive = life();
  show();
  if (!alive.expired()) node_hovered.emit(node);
  return !alive.expired();
}

bool Graph::endPress() {
  if (!pressed_) return true;
  pressed_.reset();
  auto alive = life();
  show();
  if (!alive.expired()) released.emit();
  return !alive.expired();
}

// --- Drawing.

void Graph::onResize() {
  const auto [rows, cols] = getDim();
  if (frame_) frame_->resize(rows, cols);
  viewport_.rows.setUnbounded(rows);
  viewport_.cols.setUnbounded(cols);
  foldScroll();
  placesChanged();
}

void Graph::setOverGlass(bool on) {
  if (over_glass_ == on) return;
  over_glass_ = on;
  render();
}

void Graph::setBorder(const BorderStyle & border) {
  if (border_ == border) return;
  border_ = border;
  render();
}

Color Graph::background() const {
  const StyleProvider & styles = getPlane().getStyles();
  return over_glass_ ? styles.picker_bg_color : styles.window_bg_color;
}

bool Graph::pictures(int & cell_height, int & cell_width) const {
  return hasPlane() && getPlane().cellPixelSize(cell_height, cell_width) && cell_height > 0 && cell_width > 0;
}

namespace {

// The id of a tile's picture, never 0.
uint64_t tileId(const std::pair<int, int> & tile) { return cellId(tile.first, tile.second) | uint64_t{1} << 63; }

}  // namespace

Graph::Area Graph::tileArea(const std::pair<int, int> & tile) { return {tile.first * kTileRows, tile.second * kTileCols, kTileRows, kTileCols}; }

// How far a node's mark reaches from its middle, in cells: a disc and its ring in a picture, no further than its own cell as a glyph.
std::pair<float, float> Graph::markReach() const {
  if (metrics_.cell_height <= 0 || metrics_.cell_width <= 0) return {0.0f, 0.0f};
  const float reach = graph_image::markReach(metrics_.cell_width, metrics_.cell_height, metrics_.scale) + 1.0f;
  return {reach / static_cast<float>(metrics_.cell_height), reach / static_cast<float>(metrics_.cell_width)};
}

void Graph::placesChanged() {
  findPlaces();
  render();
}

void Graph::findPlaces() {
  if (!hasPlane()) return;
  all_changed_ = true;
  metrics_ = metrics();
  if (fitted_) fitNow();
  places_.clear();
  places_.reserve(positions_.size());
  for (const GraphPoint & p : positions_) places_.push_back(p.placed() ? toGraphCells(p) : p);
  label_boxes_.clear();
  label_cells_.clear();
  label_states_.assign(positions_.size(), LabelState::UNTRIED);
  // A label hides what is under it, so it keeps off every cell a node's mark reaches: a disc in a picture, one glyph in cells.
  int cell_h = 0, cell_w = 0;
  const bool discs = pictures(cell_h, cell_w);
  const float radius = discs ? graph_image::nodeRadius(cell_w, cell_h) : 0.0f;
  const float reach_x = discs ? radius / static_cast<float>(cell_w) : 0.0f, reach_y = discs ? radius / static_cast<float>(cell_h) : 0.0f;
  mark_cells_.clear();
  for (uint32_t i = 0; i < places_.size(); i++) {
    const GraphPoint & at = places_[i];
    // One far away is on no cell that can be shown before the places are made again.
    if (!positions_[i].placed() || !near(at)) continue;
    for (int r = static_cast<int>(std::floor(at.y - reach_y)); r <= static_cast<int>(std::floor(at.y + reach_y)); r++) {
      for (int c = static_cast<int>(std::floor(at.x - reach_x)); c <= static_cast<int>(std::floor(at.x + reach_x)); c++) mark_cells_.insert(cellId(r, c));
    }
  }
}

void Graph::render() {
  all_changed_ = true;
  show();
}

void Graph::show() {
  if (!hasPlane()) return;
  changed_ = true;
  // One in no tree hears of no frames.
  if (!parent()) draw();
  invalidate();
}

Graph::Metrics Graph::metrics() const {
  Metrics now;
  if (pictures(now.cell_height, now.cell_width)) now.scale = static_cast<float>(getPlane().displayScale());
  else now = {};
  return now;
}

Graph::Area Graph::view() const {
  const auto [rows, cols] = getDim();
  // One row and one column more than fit, for the planes to shift into view.
  return {viewport_.rows.firstShown(), viewport_.cols.firstShown(), rows + (viewport_.rows.fraction() > 0 ? 1 : 0), cols + (viewport_.cols.fraction() > 0 ? 1 : 0)};
}

// What changed since the last frame, drawn once however much of it there was: the tiles in view that are missing or are not what
// they were, a few of those round it, and the labels. Moving what is drawn needs none of that.
void Graph::draw() {
  if (!hasPlane()) return;
  if (metrics() != metrics_) findPlaces();
  if (!changed_ && !all_changed_ && !tiles_missing_) return;
  followStyles();
  if (gliding_ != (getPlane().glides() && viewport_.rows.smooth())) all_changed_ = true, gliding_ = !gliding_;
  if (!panning_ || viewport_.rows.timed() != gliding_) advance(0);
  // While the layout runs every frame has other places, so there is nothing to keep, and tiles would draw the lines that cross
  // several of them that many times.
  if (whole_ != running_) all_changed_ = true;
  whole_ = running_;
  const Marks marks{cursor_, hovered_, pressed_, focused_};
  bool labels_changed = all_changed_ || marks != marks_drawn_;
  if (all_changed_) {
    tiles_.clear();
    findColors();
    frame_->setCornerRadius(border_.radius);
    frame_->setBorder(getPlane().getStyles().*border_.color, border_.px, border_.alpha);
  } else {
    dropTiles(marks);
  }
  marks_drawn_ = marks;
  // Once it scrolls, the planes reach past the view on every side, so that few steps need others.
  const Area shown = passing(view());
  const bool scrolled = viewport_.rows.shown() != 0.0 || viewport_.cols.shown() != 0.0 || viewport_.animating();
  const bool redrawn = all_changed_ || whole_ || !drawn_.contains(scrolled ? shown.grown(kTileRows, kTileCols) : shown);
  if (redrawn) setDrawn(scrolled ? shown.grown(std::max(2 * kTileRows, shown.rows / 4), std::max(2 * kTileCols, shown.cols / 4)) : shown);
  labels_changed |= redrawn;
  placePlanes(shown);
  if (redrawn) takeTiles();
  changed_ = all_changed_ = false;
  if (whole_) drawPart(shown, 1, std::nullopt, std::nullopt);
  else drawTiles(shown, scrolled);
  if (labels_changed) {
    labels_->erase();
    layOutLabels(drawn_);
    paintLabels(drawn_);
  }
}

// Where the display moves the view by itself, all it shows until kPassing has gone by is to be drawn: the view as it is, grown to where
// it will be then, but by no more than a view.
Graph::Area Graph::passing(const Area & shown) {
  if (!gliding_ || whole_ || panning_) return shown;
  constexpr std::chrono::milliseconds kPassing{100};
  const auto from = [&](const ScrollAxis & axis, int first, int count) {
    const double at = axis.glide().at(uiNow() + kPassing);
    const int ahead = std::max(axis.view(), kTileRows);
    const int low = std::clamp(static_cast<int>(std::floor(at)), first - ahead, first);
    const int high = std::clamp(static_cast<int>(std::ceil(at)) + axis.view(), first + count, first + count + ahead);
    return std::pair{low, high - low};
  };
  const auto [row, rows] = from(viewport_.rows, shown.row, shown.rows);
  const auto [col, cols] = from(viewport_.cols, shown.col, shown.cols);
  return {row, col, rows, cols};
}

// Shows the part of the planes that is in view; `shown` is how much of them is or will be drawn.
void Graph::placePlanes(const Area & shown) {
  const auto [view_rows, view_cols] = getDim();
  if (!gliding_) {
    const Area now = view();
    for (Plane * plane : {marks_.get(), labels_.get()}) {
      if (plane->getDim() != std::pair(drawn_.rows, drawn_.cols)) plane->resize(drawn_.rows, drawn_.cols);
      plane->move(drawn_.row - now.row, drawn_.col - now.col);
      plane->setScrollOffset(viewport_.rows.fraction(), viewport_.cols.fraction());
    }
    return;
  }
  const auto moved = [&](ScrollAxis & axis, int origin, int first, int count) {
    // A picture of the whole view is of where it is now and no more.
    const Glide glide = whole_ ? Glide::rest(axis.shown()) : axis.glide();
    const double low = whole_ ? axis.shown() : first, high = whole_ ? axis.shown() : first + count - axis.view();
    axis.setReach(low, high);
    return ScrollGlide::Axis{glide, origin, low, high};
  };
  const ScrollGlide glide{moved(viewport_.rows, drawn_.row, shown.row, shown.rows), moved(viewport_.cols, drawn_.col, shown.col, shown.cols), places_revision_};
  for (Plane * plane : {marks_.get(), labels_.get()}) {
    if (plane->getDim() != std::pair(view_rows, view_cols)) plane->resize(view_rows, view_cols);
    plane->move(0, 0);
    plane->setScrollGlide(glide, drawn_.rows, drawn_.cols);
  }
}

void Graph::findColors() {
  const StyleProvider & styles = getPlane().getStyles();
  colors_.assign(positions_.size(), styles.window_fg_color);
  if (!model_) return;
  const auto indices = model_->nodeColors();
  const auto palette = model_->palette();
  for (size_t i = 0; indices && i < std::min(indices->size(), colors_.size()); i++) {
    if ((*indices)[i] >= palette.size()) continue;
    const GraphModel::Paint & paint = palette[(*indices)[i]];
    const auto * role = std::get_if<Color StyleProvider::*>(&paint);
    colors_[i] = role ? styles.**role : std::get<Color>(paint);
  }
}

// The marks and the labels are to be of the tiles that `area` touches.
void Graph::setDrawn(const Area & area) {
  const int top = floorDiv(area.row, kTileRows), left = floorDiv(area.col, kTileCols);
  drawn_ = {top * kTileRows, left * kTileCols, 0, 0};
  if (area.rows > 0 && area.cols > 0) {
    drawn_.rows = (floorDiv(area.row + area.rows - 1, kTileRows) + 1 - top) * kTileRows;
    drawn_.cols = (floorDiv(area.col + area.cols - 1, kTileCols) + 1 - left) * kTileCols;
  }
  for (Plane * plane : {marks_.get(), labels_.get()}) plane->erase();
  drawn_places_ = places_;
  for (GraphPoint & p : drawn_places_) {
    p.x -= static_cast<float>(drawn_.col);
    p.y -= static_cast<float>(drawn_.row);
  }
}

// Keeps the pictures of the tiles that were drawn and still are to be.
void Graph::takeTiles() {
  std::erase_if(tiles_, [&](const auto & tile) {
    const Area at = tileArea(tile);
    return !drawn_.contains(at) || !marks_->showErasedImageAt(at.row - drawn_.row, at.col - drawn_.col, tileId(tile));
  });
}

// Forgets the tiles where a mark, or an edge of the cursor's, is drawn otherwise than it was.
void Graph::dropTiles(const Marks & now) {
  const Marks & was = marks_drawn_;
  if (now == was) return;
  const auto reach = markReach();
  const float reach_y = reach.first, reach_x = reach.second;
  auto drop = [&](std::optional<uint32_t> node, bool edges) {
    if (!node || !positions_[*node].placed()) return;
    const GraphPoint & at = places_[*node];
    std::erase_if(tiles_, [&](const auto & tile) {
      const Area area = tileArea(tile);
      const float left = static_cast<float>(area.col) - reach_x, top = static_cast<float>(area.row) - reach_y;
      const float width = static_cast<float>(area.cols) + 2 * reach_x, height = static_cast<float>(area.rows) + 2 * reach_y;
      if (at.x >= left && at.x <= left + width && at.y >= top && at.y <= top + height) return true;
      if (!edges) return false;
      const auto neighbours = topology_->neighbours(*node);
      return std::any_of(neighbours.begin(), neighbours.end(), [&](const auto & neighbour) {
        const GraphPoint & to = places_[neighbour.node];
        float x0 = at.x - left, y0 = at.y - top, x1 = to.x - left, y1 = to.y - top;
        return positions_[neighbour.node].placed() && graph_image::clipLine(x0, y0, x1, y1, width, height);
      });
    });
  };
  const bool moved = now.cursor != was.cursor, held = now.pressed != was.pressed;
  if (moved || now.focused != was.focused) drop(was.cursor, moved), drop(now.cursor, moved);
  if (held) drop(was.pressed, false), drop(now.pressed, false);
  // Neither shows its hovered mark while one is held down.
  if (held || now.hovered != was.hovered) drop(was.hovered, false), drop(now.hovered, false);
}

// Draws the tiles in view that are missing and, with `ahead`, a few of the others, the nearest first.
void Graph::drawTiles(const Area & shown, bool ahead) {
  std::vector<std::pair<int, std::pair<int, int>>> missing;  // by how far from the view
  for (int row = drawn_.row / kTileRows; row * kTileRows < drawn_.row + drawn_.rows; row++) {
    for (int col = drawn_.col / kTileCols; col * kTileCols < drawn_.col + drawn_.cols; col++) {
      if (tiles_.contains({row, col})) continue;
      const Area at = tileArea({row, col});
      const int rows = std::max({0, shown.row - (at.row + at.rows - 1), at.row - (shown.row + shown.rows - 1)});
      const int cols = std::max({0, shown.col - (at.col + at.cols - 1), at.col - (shown.col + shown.cols - 1)});
      missing.push_back({std::max(2 * rows, cols), {row, col}});
    }
  }
  std::stable_sort(missing.begin(), missing.end(), [](const auto & a, const auto & b) { return a.first < b.first; });
  const auto in_view = static_cast<size_t>(std::count_if(missing.begin(), missing.end(), [](const auto & tile) { return tile.first == 0; }));
  const size_t count = std::min(missing.size(), in_view + (ahead ? kTilesAhead : 0));
  tiles_missing_ = ahead && count < missing.size();
  if (count == 0) return;

  // What may be in each, found in one look at the graph.
  struct Tile {
    std::vector<uint32_t> nodes, edges;
  };
  std::map<std::pair<int, int>, Tile> tiles;
  int first_row = missing[0].second.first, last_row = first_row, first_col = missing[0].second.second, last_col = first_col;
  for (size_t i = 0; i < count; i++) {
    const auto [row, col] = missing[i].second;
    tiles[{row, col}];
    first_row = std::min(first_row, row), last_row = std::max(last_row, row);
    first_col = std::min(first_col, col), last_col = std::max(last_col, col);
  }
  const auto reach = markReach();
  const float reach_y = reach.first, reach_x = reach.second;
  // The tiles from one place to another, reach included.
  auto within = [&](float left, float top, float right, float bottom, auto && add) {
    if (!(right + reach_x >= static_cast<float>(first_col * kTileCols) && left - reach_x <= static_cast<float>((last_col + 1) * kTileCols) &&
          bottom + reach_y >= static_cast<float>(first_row * kTileRows) && top - reach_y <= static_cast<float>((last_row + 1) * kTileRows))) return;
    auto tile = [](float at, int size, int low, int high) {
      return static_cast<int>(std::clamp(std::floor(at / static_cast<float>(size)), static_cast<float>(low), static_cast<float>(high)));
    };
    for (int row = tile(top - reach_y, kTileRows, first_row, last_row); row <= tile(bottom + reach_y, kTileRows, first_row, last_row); row++) {
      for (int col = tile(left - reach_x, kTileCols, first_col, last_col); col <= tile(right + reach_x, kTileCols, first_col, last_col); col++) {
        if (const auto found = tiles.find({row, col}); found != tiles.end()) add(tileArea(found->first), found->second);
      }
    }
  };
  for (uint32_t node = 0; node < nodeCount(); node++) {
    const GraphPoint & at = places_[node];
    if (positions_[node].placed()) within(at.x, at.y, at.x, at.y, [&](const Area &, Tile & tile) { tile.nodes.push_back(node); });
  }
  const auto edges = topology_ ? topology_->edges() : std::span<const GraphEdge>();
  for (uint32_t edge = 0; edge < edges.size(); edge++) {
    const GraphPoint & a = places_[edges[edge].from];
    const GraphPoint & b = places_[edges[edge].to];
    if (!positions_[edges[edge].from].placed() || !positions_[edges[edge].to].placed()) continue;
    within(std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y), [&](const Area & area, Tile & tile) {
      const float left = static_cast<float>(area.col) - reach_x, top = static_cast<float>(area.row) - reach_y;
      float x0 = a.x - left, y0 = a.y - top, x1 = b.x - left, y1 = b.y - top;
      if (graph_image::clipLine(x0, y0, x1, y1, static_cast<float>(area.cols) + 2 * reach_x, static_cast<float>(area.rows) + 2 * reach_y)) tile.edges.push_back(edge);
    });
  }

  for (const auto & [at, tile] : tiles) {
    drawPart(tileArea(at), tileId(at), tile.nodes, tile.edges);
    tiles_.insert(at);
  }
}

// Draws a part of the graph's cells, of which `nodes` and `edges` are all there may be in it (none: of all of them).
void Graph::drawPart(const Area & area, uint64_t id, std::optional<std::span<const uint32_t>> nodes, std::optional<std::span<const uint32_t>> edges) {
  const StyleProvider & styles = getPlane().getStyles();
  GraphLook look;
  look.background = background();
  look.transparent = over_glass_ && getPlane().frostedPopups();
  look.edge = styles.window_fg_color.blend(0.35f, look.background);
  look.cursor_edge = styles.line_high_color;
  look.cursor = focused_ ? styles.highlight_bg_color : styles.window_accent_fg_color;
  look.hovered = styles.window_fg_color;
  look.pressed = styles.button_pressed_bg_color;
  charts_.drawGraph(*marks_, area.row - drawn_.row, area.col - drawn_.col, area.rows, area.cols,
                    GraphDrawing{topology_.get(), drawn_places_, colors_, cursor_, hovered_, pressed_, nodes, edges}, look, id);
}

// Labels for the nodes in view that have none yet, those with the most edges first, then for all whose label may reach into
// `drawn`, so that they are there before they come into view. One that is placed stays; one that would cover a node or another label is left
// out. A label is asked of the model only where there is room for one, and only so many at a time as the view has rows for.
void Graph::layOutLabels(const Area & drawn) {
  if (!model_ || !topology_) return;
  const Area view = this->view();
  if (labels_inside_ != fitted_) {
    // The edge of the view is no limit any more, or is one again.
    labels_inside_ = fitted_;
    std::replace(label_states_.begin(), label_states_.end(), LabelState::NO_ROOM, LabelState::UNTRIED);
  }
  const int widest = std::max(1, view.cols / 2), most = 4 * drawn.rows;
  int asked = 0;
  // Free columns from `col` on, to the right or to the left.
  auto room = [&](int row, int col, int step) {
    int free = 0;
    for (int c = col; free < widest && (!fitted_ || (c >= view.col && c < view.col + view.cols)); c += step, free++) {
      const uint64_t cell = cellId(row, c);
      if (mark_cells_.contains(cell) || label_cells_.contains(cell)) break;
    }
    return free;
  };
  auto layOut = [&](const Area & area) {
    for (uint32_t node : by_degree_) {
      if (asked >= most) return;
      const GraphPoint & at = places_[node];
      if (label_states_[node] != LabelState::UNTRIED || !positions_[node].placed()) continue;
      if (!(at.x >= static_cast<float>(area.col) && at.x < static_cast<float>(area.col + area.cols) && at.y >= static_cast<float>(area.row) && at.y < static_cast<float>(area.row + area.rows))) continue;
      const int row = static_cast<int>(std::floor(at.y)), col = static_cast<int>(std::floor(at.x));
      const int right = room(row, col + kLabelGap, 1), left = room(row, col - kLabelGap, -1);
      label_states_[node] = LabelState::NO_ROOM;
      if (std::max(right, left) < 1) continue;
      asked++;
      std::string text = model_->label(node);
      const int width = static_cast<int>(std::ceil(labels_->textWidth(text, kPlainFace)));
      if (width <= 0 || width > std::max(right, left)) continue;
      const bool to_right = right >= width;
      const int start = to_right ? col + kLabelGap : col - kLabelGap - width + 1;
      // The columns beside it too, so that two labels never read as one.
      for (int c = start - 1; c <= start + width; c++) label_cells_.insert(cellId(row, c));
      label_states_[node] = LabelState::PLACED;
      label_boxes_.push_back({row, start, width, node, to_right, std::move(text)});
    }
  };
  layOut(view);
  if (!fitted_) layOut(drawn.grown(0, kLabelReach));
}

// The label of a node that had no room for one, to be shown over what is in the way; none for a node that has its label.
std::optional<Graph::LabelBox> Graph::labelOver(uint32_t node) const {
  if (!model_ || node >= label_states_.size() || label_states_[node] == LabelState::PLACED || !positions_[node].placed()) return std::nullopt;
  std::string text = model_->label(node);
  int width = static_cast<int>(std::ceil(labels_->textWidth(text, kPlainFace)));
  const int row = static_cast<int>(std::floor(places_[node].y)), col = static_cast<int>(std::floor(places_[node].x));
  bool to_right = true;
  if (fitted_) {
    const int right = getDim().second - col - kLabelGap, left = col - kLabelGap + 1;
    to_right = right >= width || right >= left;
    width = std::min(width, std::max(right, left));
  }
  if (width <= 0) return std::nullopt;
  return LabelBox{row, to_right ? col + kLabelGap : col - kLabelGap - width + 1, width, node, to_right, std::move(text)};
}

void Graph::paintLabels(const Area & area) {
  if (!model_ || !topology_) return;
  const StyleProvider & styles = getPlane().getStyles();
  int cell_h = 0, cell_w = 0;
  const bool discs = pictures(cell_h, cell_w);
  auto paint = [&](const LabelBox & box) {
    const int row = box.row - area.row, col = box.col - area.col;
    if (row < 0 || row >= area.rows || col > area.cols || col + box.cols < 0) return;
    if (over_glass_) {
      labels_->setInkOverGlass(colors_[box.node], background());
    } else {
      labels_->clearFrosted();
      labels_->setFgColor(colors_[box.node]);
      labels_->setBgColor(background());
    }
    // In cells the edges stop a column short of it on either side, or their dots read as part of the text.
    for (int c : {col - 1, col + box.cols}) {
      if (!discs && !mark_cells_.contains(cellId(box.row, c + area.col))) labels_->putstr(row, c, " ");
    }
    const bool held = pressed_ == box.node, on_cursor = cursor_ == box.node;
    TextEmphasis emphasis = emphasisOf(model_->styledLabel(box.node), styles);
    if (on_cursor || held || hovered_ == box.node) {
      const bool cursor_ink = on_cursor && focused_ && !held;
      if (cursor_ink || held) emphasis.ranges.clear();
      labels_->clearFrosted();
      labels_->setFgColor(cursor_ink ? styles.highlight_fg_color : held ? styles.window_fg_color : styles.window_accent_fg_color);
      labels_->setBgColor(held ? styles.row_pressed_bg_color : cursor_ink ? styles.highlight_bg_color : styles.highlight_unfocused_bg_color);
    }
    labels_->putEmphasisedText(row, col, box.cols, box.text, TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, box.to_right ? TextAlign::LEFT : TextAlign::RIGHT}, emphasis);
  };
  for (const LabelBox & box : label_boxes_) paint(box);
  // Those of the cursor's node and of the one under the pointer show whether or not there was room.
  for (const auto & node : {cursor_, hovered_}) {
    if (!node) continue;
    if (const auto box = labelOver(*node)) paint(*box);
  }
}

// --- Semantics.

std::string Graph::partId(uint32_t node) const { return keys_.empty() ? "n" + std::to_string(node) : "k" + std::to_string(keys_[node]); }

std::optional<uint32_t> Graph::nodeOf(const std::string & id) const {
  if (id.size() < 2 || id[0] != (keys_.empty() ? 'n' : 'k')) return std::nullopt;
  uint64_t number = 0;
  const auto [end, error] = std::from_chars(id.data() + 1, id.data() + id.size(), number);
  if (error != std::errc() || end != id.data() + id.size()) return std::nullopt;
  if (keys_.empty()) return number < nodeCount() ? std::optional(static_cast<uint32_t>(number)) : std::nullopt;
  const auto found = std::find(keys_.begin(), keys_.end(), number);
  return found != keys_.end() ? std::optional(static_cast<uint32_t>(found - keys_.begin())) : std::nullopt;
}

SemanticInfo Graph::semantics() const {
  auto info = semanticInfo(Role::Graph);
  info.value = static_cast<int64_t>(nodeCount());
  return info;
}

std::vector<SemanticPart> Graph::semanticParts() const {
  if (!cursor_) return {};
  SemanticPart part;
  part.id = partId(*cursor_);
  part.role = Role::GraphNode;
  part.name = model_->label(*cursor_);
  part.value = static_cast<int64_t>(topology_->degree(*cursor_));
  part.state.selected = true;
  part.actions = {Action::Select, Action::Press};
  return {part};
}

ActionResult Graph::performPart(const std::string & id, const ActionRequest & request) {
  if (!semanticActionAvailable()) return ActionResult::Unavailable;
  const auto node = nodeOf(id);
  if (!node) return ActionResult::Unavailable;
  if (request.action != Action::Select && request.action != Action::Press) return ActionResult::Unsupported;
  auto alive = life();
  setCursor(node);
  if (request.action == Action::Press && !alive.expired()) activate();
  return ActionResult::Applied;
}

}  // namespace cellui

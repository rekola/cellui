#include <cellui/Graph.h>

#include <cellui/GraphImage.h>
#include <cellui/Viewport.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <limits>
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
constexpr int kLabelReachCols = 40, kLabelReachRows = 2;  // round the view, where labels are laid out before they come into it
constexpr size_t kMaxLabels = 4096;              // kept; with more they are laid out again
constexpr double kMaxScroll = 4096;              // cells, before the places take it in: they are floats
constexpr float kDragRows = 0.25f, kDragCols = 0.5f;  // how far a press goes before it is a drag
constexpr double kCornerRadius = 6;              // the border's, in 96-dpi pixels
constexpr double kMaxFittedCols = 24;            // between two joined nodes: a graph of two is not stretched over the screen

const char * const kWays[] = {"left", "right", "up", "down"};
const char * const kArrows[] = {"Left", "Right", "Up", "Down"};
const char * const kEmacsWays[] = {"C-b", "C-f", "C-p", "C-n"};

uint64_t cellId(int row, int col) { return static_cast<uint64_t>(static_cast<uint32_t>(row)) << 32 | static_cast<uint32_t>(col); }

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
    settleScroll(e.seconds);
    runLayout();
    return Handled::no;
  });
  handle<StylesChanged>([this](const StylesChanged &, EventContext &) {
    placesChanged();
    return Handled::no;
  });
  handle<FocusIn>([this](const FocusIn &, EventContext &) {
    focused_ = true;
    render();
    return Handled::no;
  });
  handle<FocusOut>([this](const FocusOut &, EventContext &) {
    focused_ = false;
    render();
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
    const int step = wheel_acceleration_.step(1, uiNow());
    panBy(-dy * step * kWheelRows, dx * step * kWheelCols);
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
      const uint32_t node = *pressed_;
      pressed.emit(node);
      render();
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
    if (!panning_) {
      panning_ = true;
      endPress();
    }
    scrollTo(scroll_rows_ + static_cast<double>(drag_y_ - e.y), scroll_cols_ + static_cast<double>(drag_x_ - e.x));
    drag_x_ = e.x;
    drag_y_ = e.y;
    return Handled::yes;
  });
  handle<MouseUp>([this](const MouseUp & e, EventContext &) {
    if (e.button != 1 || !pressing_) return Handled::no;
    // The node is the one pressed: what lies under the pointer may have moved since, if the layout runs. A pointer that
    // moved without saying so (not every terminal reports a drag) has to be on it still.
    const bool stayed = std::fabs(e.x - drag_x_) < 1.0f && std::fabs(e.y - drag_y_) < 1.0f;
    const auto node = !panning_ && pressed_ && (stayed || nodeAtPoint(e.x, e.y) == pressed_) ? pressed_ : std::nullopt;
    if (panning_) panBy(0, 0);
    pressing_ = panning_ = false;
    endPress();
    if (hovered_) hover(nodeAtPoint(e.x, e.y));  // a drag did not follow the pointer
    if (node) {
      setCursor(node);
      clicked.emit(*node);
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
  if (hovered_) {
    hovered_.reset();
    if (hasPlane()) getPlane().setMouseCursor(MouseCursor::INHERIT);
    node_hovered.emit(std::nullopt);
  }
  startLayout();
  semanticsChanged(SemanticChange::Model);
  if (held) released.emit();
  if (had_cursor && !cursor_) selection_changed.emit(std::nullopt);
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
  // Where motion is to be spared only the result is shown.
  if (more && hasPlane() && getPlane().getStyles().reducedMotion()) invalidate();
  else placesChanged();
  if (!more) layout_settled.emit();
}

// --- The view.

double Graph::rowsPerCol() const {
  int cell_h = 0, cell_w = 0;
  if (hasPlane() && getPlane().cellPixelSize(cell_h, cell_w) && cell_h > 0 && cell_w > 0) return static_cast<double>(cell_w) / cell_h;
  return 0.5;
}

GraphPoint Graph::toCells(const GraphPoint & at) const {
  const GraphPoint place = toGraphCells(at);
  const auto [rows, cols] = shownScroll();
  return {static_cast<float>(static_cast<double>(place.x) - cols), static_cast<float>(static_cast<double>(place.y) - rows)};
}

GraphPoint Graph::toGraphCells(const GraphPoint & at) const {
  const auto [rows, cols] = getDim();
  return {static_cast<float>((static_cast<double>(at.x) - middle_x_) * zoom_ + cols / 2.0),
          static_cast<float>((static_cast<double>(at.y) - middle_y_) * zoom_ * rowsPerCol() + rows / 2.0)};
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
  scroll_rows_ = scroll_cols_ = scroll_to_rows_ = scroll_to_cols_ = 0;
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
  placesChanged();
}

void Graph::zoomBy(double factor) {
  const auto [rows, cols] = getDim();
  zoomAt(factor, rows / 2.0, cols / 2.0);
}

// The place under (row, col) stays there.
void Graph::zoomAt(double factor, double row, double col) {
  if (!(factor > 0 && factor < std::numeric_limits<double>::max())) return;
  foldScroll(false);
  const auto [rows, cols] = getDim();
  const double zoom = std::clamp(zoom_ * factor, kMinZoom, kMaxZoom);
  const double aspect = rowsPerCol();
  middle_x_ += (col - cols / 2.0) * (1 / zoom_ - 1 / zoom);
  middle_y_ += (row - rows / 2.0) / aspect * (1 / zoom_ - 1 / zoom);
  zoom_ = zoom;
  fitted_ = false;
  placesChanged();
}

void Graph::foldScroll(bool whole_cells) {
  const auto [shown_rows, shown_cols] = shownScroll();
  const double rows = whole_cells ? std::floor(shown_rows) : shown_rows, cols = whole_cells ? std::floor(shown_cols) : shown_cols;
  middle_x_ += cols / zoom_;
  middle_y_ += rows / (zoom_ * rowsPerCol());
  scroll_rows_ -= rows, scroll_cols_ -= cols;
  scroll_to_rows_ -= rows, scroll_to_cols_ -= cols;
  if (!whole_cells) scroll_rows_ = scroll_cols_ = scroll_to_rows_ = scroll_to_cols_ = 0;
}

bool Graph::smooth() const { return marks_ && marks_->smoothScroll(); }

std::pair<double, double> Graph::shownScroll() const {
  if (smooth()) return {scroll_rows_, scroll_cols_};
  return {std::round(scroll_rows_), std::round(scroll_cols_)};
}

// There at once: what follows the pointer does not lag behind it.
void Graph::scrollTo(double rows, double cols) {
  scroll_rows_ = scroll_to_rows_ = rows;
  scroll_cols_ = scroll_to_cols_ = cols;
  fitted_ = false;
  if (std::max(std::fabs(rows), std::fabs(cols)) > kMaxScroll) {
    foldScroll(true);
    placesChanged();
    return;
  }
  showView(false);
}

// Closes the distance exponentially, as every scrolled view does (ScrollAxis).
void Graph::settleScroll(double seconds) {
  if (panning_ || (scroll_rows_ == scroll_to_rows_ && scroll_cols_ == scroll_to_cols_)) return;
  const double rows = scroll_to_rows_, cols = scroll_to_cols_;
  const double part = 1.0 - std::exp(-std::max(0.0, seconds) / ScrollAxis::kSettleSeconds);
  double at_row = scroll_rows_ + (rows - scroll_rows_) * part, at_col = scroll_cols_ + (cols - scroll_cols_) * part;
  if (std::fabs(rows - at_row) < ScrollAxis::kSnap && std::fabs(cols - at_col) < ScrollAxis::kSnap) at_row = rows, at_col = cols;
  scrollTo(at_row, at_col);
  if (at_row == rows && at_col == cols) return;
  // scrollTo() may have taken whole cells into the places.
  scroll_to_rows_ = scroll_rows_ + (rows - at_row);
  scroll_to_cols_ = scroll_cols_ + (cols - at_col);
}

// The view comes to rest on a whole cell, where text is sharpest and the marks and the labels need no layer of their own.
void Graph::panBy(double rows, double cols) {
  const double to_rows = std::round(scroll_to_rows_ + rows), to_cols = std::round(scroll_to_cols_ + cols);
  if (!smooth() || getPlane().getStyles().reducedMotion()) return scrollTo(to_rows, to_cols);
  fitted_ = false;
  scroll_to_rows_ = to_rows;
  scroll_to_cols_ = to_cols;
  if (scroll_rows_ != to_rows || scroll_cols_ != to_cols) invalidate();
}

// Moves the view as little as brings the node inside its margins.
void Graph::reveal(uint32_t node) {
  // A fitted view has them all, once it is fitted to where the nodes are now.
  if (fitted_) return;
  const auto [rows, cols] = getDim();
  if (rows <= 0 || cols <= 0 || !positions_[node].placed()) return;
  const GraphPoint at = toGraphCells(positions_[node]);
  auto past = [](double value, int size, int margin) {
    const double room = std::min<double>(margin, (size - 1) / 2.0), low = room, high = size - 1 - room;
    return value < low ? value - low : value > high ? value - high : 0.0;
  };
  const double by_cols = past(std::floor(static_cast<double>(at.x) - scroll_to_cols_), cols, kMarginCols);
  const double by_rows = past(std::floor(static_cast<double>(at.y) - scroll_to_rows_), rows, kMarginRows);
  if (by_cols != 0 || by_rows != 0) panBy(by_rows, by_cols);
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
  const auto [scrolled_rows, scrolled_cols] = shownScroll();
  row += scrolled_rows, col += scrolled_cols;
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
    const double reach = static_cast<double>(graph_image::nodeRadius(cell_w, cell_h) + graph_image::kRingReach * std::max(1.0f, static_cast<float>(getPlane().displayScale())));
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
  if (node) reveal(*node);
  const bool changed = node != cursor_;
  cursor_ = node;
  render();
  if (!changed) return;
  semanticsChanged(SemanticChange::State);
  selection_changed.emit(node);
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

void Graph::hover(std::optional<uint32_t> node) {
  if (node == hovered_) return;
  hovered_ = node;
  if (hasPlane()) getPlane().setMouseCursor(node ? MouseCursor::POINTER : MouseCursor::INHERIT);
  render();
  node_hovered.emit(node);
}

void Graph::endPress() {
  if (!pressed_) return;
  pressed_.reset();
  render();
  released.emit();
}

// --- Drawing.

void Graph::onResize() {
  const auto [rows, cols] = getDim();
  for (Plane * plane : {marks_.get(), labels_.get(), frame_.get()}) {
    if (plane) plane->resize(rows, cols);
  }
  foldScroll(false);
  placesChanged();
}

void Graph::setOverGlass(bool on) {
  if (over_glass_ == on) return;
  over_glass_ = on;
  render();
}

Color Graph::background() const {
  const StyleProvider & styles = getPlane().getStyles();
  return over_glass_ ? styles.picker_bg_color : styles.window_bg_color;
}

bool Graph::pictures(int & cell_height, int & cell_width) const {
  return hasPlane() && getPlane().cellPixelSize(cell_height, cell_width) && cell_height > 0 && cell_width > 0;
}

void Graph::placesChanged() {
  places_changed_ = true;
  render();
}

void Graph::render() {
  if (!hasPlane()) return;
  const StyleProvider & styles = getPlane().getStyles();
  if (places_changed_) {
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
      if (!positions_[i].placed() || !(std::fabs(at.x) < 1e6f && std::fabs(at.y) < 1e6f)) continue;
      for (int r = static_cast<int>(std::floor(at.y - reach_y)); r <= static_cast<int>(std::floor(at.y + reach_y)); r++) {
        for (int c = static_cast<int>(std::floor(at.x - reach_x)); c <= static_cast<int>(std::floor(at.x + reach_x)); c++) mark_cells_.insert(cellId(r, c));
      }
    }
    places_changed_ = false;
  }
  colors_.assign(positions_.size(), styles.window_fg_color);
  if (model_) {
    const auto indices = model_->nodeColors();
    const auto palette = model_->palette();
    for (size_t i = 0; indices && i < std::min(indices->size(), colors_.size()); i++) {
      if ((*indices)[i] >= palette.size()) continue;
      const GraphModel::Paint & paint = palette[(*indices)[i]];
      const auto * role = std::get_if<Color StyleProvider::*>(&paint);
      colors_[i] = role ? styles.**role : std::get<Color>(paint);
    }
  }
  frame_->setCornerRadius(kCornerRadius);
  frame_->setPanelBorder();
  showView(true);
}

// The part of the graph the view is scrolled to. Unless the graph itself is to be drawn again, a picture that reaches as far is
// only moved; one drawn while scrolling reaches further than the view, so that few steps need another.
void Graph::showView(bool redraw) {
  if (!hasPlane()) return;
  const auto [rows, cols] = getDim();
  if (rows <= 0 || cols <= 0) return;
  const auto [scrolled_rows, scrolled_cols] = shownScroll();
  const int first_row = static_cast<int>(std::floor(scrolled_rows)), first_col = static_cast<int>(std::floor(scrolled_cols));
  const double part_row = scrolled_rows - first_row, part_col = scrolled_cols - first_col;
  // One row and one column more than fit, for the planes to shift into view.
  const Area view{first_row, first_col, rows + (part_row > 0 ? 1 : 0), cols + (part_col > 0 ? 1 : 0)};
  for (Plane * plane : {marks_.get(), labels_.get()}) plane->setScrollOffset(part_row, part_col);

  int cell_h = 0, cell_w = 0;
  if (!pictures(cell_h, cell_w) || redraw) {
    drawPicture(view, first_row, first_col);
  } else if (!drawn_.contains(view)) {
    const int more_rows = std::max(1, rows / 4), more_cols = std::max(1, cols / 4);
    drawPicture(Area{view.row - more_rows, view.col - more_cols, view.rows + 2 * more_rows, view.cols + 2 * more_cols}, first_row, first_col);
  } else {
    marks_->moveImages(first_row_ - first_row, first_col_ - first_col);
  }
  if (redraw || first_row != first_row_ || first_col != first_col_ || labels_inside_ != fitted_ || label_boxes_.empty()) {
    layOutLabels(view);
    paintLabels(first_row, first_col);
  }
  first_row_ = first_row;
  first_col_ = first_col;
  invalidate();
}

void Graph::drawPicture(const Area & area, int first_row, int first_col) {
  const StyleProvider & styles = getPlane().getStyles();
  GraphLook look;
  look.background = background();
  look.transparent = over_glass_ && getPlane().frostedPopups();
  look.edge = styles.window_fg_color.blend(0.35f, look.background);
  look.cursor_edge = styles.line_high_color;
  look.cursor = focused_ ? styles.highlight_bg_color : styles.window_accent_fg_color;
  look.hovered = styles.window_fg_color;
  look.pressed = styles.button_pressed_bg_color;
  std::vector<GraphPoint> cells = places_;
  for (GraphPoint & p : cells) {
    p.x -= static_cast<float>(first_col);
    p.y -= static_cast<float>(first_row);
  }
  GraphDrawing drawing{topology_.get(), cells, colors_, cursor_, hovered_, pressed_};
  drawing.row = area.row - first_row;
  drawing.col = area.col - first_col;
  drawing.rows = area.rows;
  drawing.cols = area.cols;
  marks_->erase();
  charts_.drawGraph(*marks_, drawing, look);
  drawn_ = area;
}

// Labels for the nodes in the view that have none yet, those with the most edges first, then for the nodes round it, so that
// they are there before they come into view. One that is placed stays; one that would cover a node or another label is left
// out. A label is asked of the model only where there is room for one, and only so many at a time as the view has rows for.
void Graph::layOutLabels(const Area & view) {
  if (!model_ || !topology_) return;
  if (label_boxes_.size() > kMaxLabels) {
    label_boxes_.clear();
    label_cells_.clear();
    label_states_.assign(positions_.size(), LabelState::UNTRIED);
  }
  if (labels_inside_ != fitted_) {
    // The edge of the view is no limit any more, or is one again.
    labels_inside_ = fitted_;
    std::replace(label_states_.begin(), label_states_.end(), LabelState::NO_ROOM, LabelState::UNTRIED);
  }
  const int widest = std::max(1, view.cols / 2), most = 4 * view.rows;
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
  if (!fitted_) layOut(Area{view.row - kLabelReachRows, view.col - kLabelReachCols, view.rows + 2 * kLabelReachRows, view.cols + 2 * kLabelReachCols});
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

void Graph::paintLabels(int first_row, int first_col) {
  labels_->erase();
  if (!model_ || !topology_) return;
  const auto [rows, cols] = getDim();
  const StyleProvider & styles = getPlane().getStyles();
  int cell_h = 0, cell_w = 0;
  const bool discs = pictures(cell_h, cell_w);
  auto paint = [&](const LabelBox & box) {
    const int row = box.row - first_row, col = box.col - first_col;
    // The row and the column past the edge may be shifted into view.
    if (row < 0 || row > rows || col > cols || col + box.cols < 0) return;
    if (over_glass_) {
      labels_->setInkOverGlass(colors_[box.node], background());
    } else {
      labels_->clearFrosted();
      labels_->setFgColor(colors_[box.node]);
      labels_->setBgColor(background());
    }
    // In cells the edges stop a column short of it on either side, or their dots read as part of the text.
    for (int c : {col - 1, col + box.cols}) {
      if (!discs && !mark_cells_.contains(cellId(box.row, c + first_col))) labels_->putstr(row, c, " ");
    }
    const bool held = pressed_ == box.node, on_cursor = cursor_ == box.node;
    if (on_cursor || held || hovered_ == box.node) {
      const bool cursor_ink = on_cursor && focused_ && !held;
      labels_->clearFrosted();
      labels_->setFgColor(cursor_ink ? styles.highlight_fg_color : held ? styles.window_fg_color : styles.window_accent_fg_color);
      labels_->setBgColor(held ? styles.row_pressed_bg_color : cursor_ink ? styles.highlight_bg_color : styles.highlight_unfocused_bg_color);
    }
    labels_->putText(row, col, box.cols, box.text, TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, box.to_right ? TextAlign::LEFT : TextAlign::RIGHT});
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
  setCursor(node);
  if (request.action == Action::Press) activate();
  return ActionResult::Applied;
}

}  // namespace cellui

#include <cellui/Graph.h>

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
constexpr double kCornerRadius = 6;              // the border's, in 96-dpi pixels
constexpr double kMaxFittedCols = 24;            // between two joined nodes: a graph of two is not stretched over the screen

const char * const kWays[] = {"left", "right", "up", "down"};
const char * const kArrows[] = {"Left", "Right", "Up", "Down"};
const char * const kEmacsWays[] = {"C-b", "C-f", "C-p", "C-n"};

}  // namespace

Graph::Graph(Plane & parent, const Charts & charts) : Widget(parent), charts_(charts) { init(); }
Graph::Graph(ChildOf parent, const Charts & charts) : Widget(parent), charts_(charts) { init(); }

void Graph::init() {
  layout_ = std::make_unique<SpringLayout>();
  if (hasPlane()) labels_ = getPlane().createChild();
  setFocusable(true);
  defineCommands();
  handle<FrameStarted>([this](const FrameStarted &, EventContext &) {
    runLayout();
    return Handled::no;
  });
  handle<StylesChanged>([this](const StylesChanged &, EventContext &) {
    render();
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
    pressed_ = nodeAt(e.row, e.col);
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
      if (!e.buttons) hover(nodeAt(e.row, e.col));
      return Handled::no;
    }
    // A press that has not left its cell yet may still be a click.
    if (!panning_ && std::fabs(e.x - drag_x_) < 1.0f && std::fabs(e.y - drag_y_) < 1.0f) return Handled::yes;
    panning_ = true;
    endPress();
    panBy(static_cast<double>(drag_y_ - e.y), static_cast<double>(drag_x_ - e.x));
    drag_x_ = e.x;
    drag_y_ = e.y;
    return Handled::yes;
  });
  handle<MouseUp>([this](const MouseUp & e, EventContext &) {
    if (e.button != 1 || !pressing_) return Handled::no;
    // The node is the one pressed: what lies under the pointer may have moved since, if the layout runs. A pointer that
    // moved without saying so (not every terminal reports a drag) has to be on it still.
    const bool stayed = std::fabs(e.x - drag_x_) < 1.0f && std::fabs(e.y - drag_y_) < 1.0f;
    const auto node = !panning_ && pressed_ && (stayed || nodeAt(e.row, e.col) == pressed_) ? pressed_ : std::nullopt;
    pressing_ = panning_ = false;
    endPress();
    if (hovered_) hover(nodeAt(e.row, e.col));  // a drag did not follow the pointer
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
    render();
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
  label_boxes_.clear();
  hover(std::nullopt);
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
  render();
}

void Graph::stopLayout() {
  if (!running_) return;
  running_ = false;
  render(); // with reduced motion the places it got to are not shown yet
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
  else render();
  if (!more) layout_settled.emit();
}

// --- The view.

double Graph::rowsPerCol() const {
  int cell_h = 0, cell_w = 0;
  if (hasPlane() && getPlane().cellPixelSize(cell_h, cell_w) && cell_h > 0 && cell_w > 0) return static_cast<double>(cell_w) / cell_h;
  return 0.5;
}

GraphPoint Graph::toCells(const GraphPoint & at) const {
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
  render();
}

void Graph::zoomBy(double factor) {
  const auto [rows, cols] = getDim();
  zoomAt(factor, rows / 2.0, cols / 2.0);
}

// The place under (row, col) stays there.
void Graph::zoomAt(double factor, double row, double col) {
  if (!(factor > 0 && factor < std::numeric_limits<double>::max())) return;
  const auto [rows, cols] = getDim();
  const double zoom = std::clamp(zoom_ * factor, kMinZoom, kMaxZoom);
  const double aspect = rowsPerCol();
  middle_x_ += (col - cols / 2.0) * (1 / zoom_ - 1 / zoom);
  middle_y_ += (row - rows / 2.0) / aspect * (1 / zoom_ - 1 / zoom);
  zoom_ = zoom;
  fitted_ = false;
  render();
}

void Graph::panBy(double rows, double cols) {
  middle_x_ += cols / zoom_;
  middle_y_ += rows / (zoom_ * rowsPerCol());
  fitted_ = false;
  render();
}

// Moves the view as little as brings the node inside its margins.
void Graph::reveal(uint32_t node) {
  // A fitted view has them all, once it is fitted to where the nodes are now.
  if (fitted_) return;
  const auto [rows, cols] = getDim();
  if (rows <= 0 || cols <= 0 || !positions_[node].placed()) return;
  const GraphPoint at = toCells(positions_[node]);
  auto past = [](double value, int size, int margin) {
    const double room = std::min<double>(margin, (size - 1) / 2.0), low = room, high = size - 1 - room;
    return value < low ? value - low : value > high ? value - high : 0.0;
  };
  const double by_cols = past(std::floor(static_cast<double>(at.x)), cols, kMarginCols);
  const double by_rows = past(std::floor(static_cast<double>(at.y)), rows, kMarginRows);
  if (by_cols == 0 && by_rows == 0) return;
  middle_x_ += by_cols / zoom_;
  middle_y_ += by_rows / (zoom_ * rowsPerCol());
  fitted_ = false;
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
  const auto [row, col] = localCell(screen_row, screen_col);
  const auto [rows, cols] = getDim();
  if (row < 0 || row >= rows || col < 0 || col >= cols) return std::nullopt;
  // In the cell itself, else in one beside it: a mark is a little larger than a cell in a picture.
  std::optional<uint32_t> beside;
  for (uint32_t node : by_degree_) {
    if (!positions_[node].placed()) continue;
    const GraphPoint at = toCells(positions_[node]);
    if (std::floor(at.y) != static_cast<float>(row)) continue;
    const float apart = std::fabs(std::floor(at.x) - static_cast<float>(col));
    if (apart == 0.0f) return node;
    if (apart == 1.0f && !beside) beside = node;
  }
  for (const LabelBox & box : label_boxes_) {
    if (box.row == row && col >= box.col && col < box.col + box.cols) return box.node;
  }
  return beside;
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
    for (uint32_t i = 0; i < nodeCount(); i++) {
      const double distance = std::hypot(static_cast<double>(positions_[i].x) - middle_x_, static_cast<double>(positions_[i].y) - middle_y_);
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
  if (labels_) {
    const auto [rows, cols] = getDim();
    labels_->resize(rows, cols);
  }
  render();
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

void Graph::render() {
  if (!hasPlane()) return;
  const auto [rows, cols] = getDim();
  if (rows <= 0 || cols <= 0) return;
  if (fitted_) fitNow();
  const StyleProvider & styles = getPlane().getStyles();

  std::vector<GraphPoint> cells;
  cells.reserve(positions_.size());
  for (const GraphPoint & p : positions_) cells.push_back(toCells(p));
  std::vector<Color> colors(positions_.size(), styles.window_fg_color);
  if (model_) {
    const auto indices = model_->nodeColors();
    const auto palette = model_->palette();
    for (size_t i = 0; indices && i < std::min(indices->size(), colors.size()); i++) {
      if ((*indices)[i] >= palette.size()) continue;
      const GraphModel::Paint & paint = palette[(*indices)[i]];
      const auto * role = std::get_if<Color StyleProvider::*>(&paint);
      colors[i] = role ? styles.**role : std::get<Color>(paint);
    }
  }
  GraphLook look;
  look.background = background();
  look.transparent = over_glass_ && getPlane().frostedPopups();
  look.edge = styles.window_fg_color.blend(0.35f, look.background);
  look.cursor_edge = styles.line_high_color;
  look.cursor = focused_ ? styles.highlight_bg_color : styles.window_accent_fg_color;
  look.hovered = styles.window_fg_color;
  look.pressed = styles.button_pressed_bg_color;
  erase();
  getPlane().setCornerRadius(kCornerRadius);
  getPlane().setPanelBorder();
  charts_.drawGraph(getPlane(), GraphDrawing{topology_.get(), cells, colors, cursor_, hovered_, pressed_}, look);
  drawLabels(cells, colors);
  invalidate();
}

// The cursor's label, then its neighbours', the strongest edges first, then those of the nodes with the most edges; one
// that would cover a node or another label is left out, until the pointer is on its node. A label is asked of the model only where there is room for one,
// and only so many times as the view has rows for.
void Graph::drawLabels(const std::vector<GraphPoint> & cells, const std::vector<Color> & colors) {
  label_boxes_.clear();
  labels_->erase();
  if (!model_ || !topology_) return;
  const auto dim = getDim();
  const int rows = dim.first, cols = dim.second;
  const StyleProvider & styles = getPlane().getStyles();
  std::vector<bool> taken(static_cast<size_t>(rows) * static_cast<size_t>(cols), false);
  auto index = [cols](int row, int col) { return static_cast<size_t>(row) * static_cast<size_t>(cols) + static_cast<size_t>(col); };
  auto inView = [&](uint32_t node) {
    const GraphPoint & at = cells[node];
    return at.x >= 0 && at.x < static_cast<float>(cols) && at.y >= 0 && at.y < static_cast<float>(rows);
  };
  // A label hides what is under it, so it keeps off every cell a node's mark reaches: a disc in a picture, one glyph in cells.
  int cell_h = 0, cell_w = 0;
  const bool pictures = getPlane().cellPixelSize(cell_h, cell_w) && cell_h > 0 && cell_w > 0;
  const float radius = pictures ? graph_image::nodeRadius(cell_w, cell_h) : 0.0f;
  const float reach_x = pictures ? radius / static_cast<float>(cell_w) : 0.0f, reach_y = pictures ? radius / static_cast<float>(cell_h) : 0.0f;
  for (uint32_t i = 0; i < cells.size(); i++) {
    if (!inView(i)) continue;
    const GraphPoint & at = cells[i];
    for (int r = std::max(0, static_cast<int>(at.y - reach_y)); r <= std::min(rows - 1, static_cast<int>(at.y + reach_y)); r++) {
      for (int c = std::max(0, static_cast<int>(at.x - reach_x)); c <= std::min(cols - 1, static_cast<int>(at.x + reach_x)); c++) taken[index(r, c)] = true;
    }
  }
  auto ink = [&](const Color & color) {
    if (over_glass_) return labels_->setInkOverGlass(color, background());
    labels_->clearFrosted();
    labels_->setFgColor(color);
    labels_->setBgColor(background());
  };
  // Free columns from `col` on, to the right or to the left.
  auto room = [&](int row, int col, int step) {
    int free = 0;
    for (int c = col; c >= 0 && c < cols && free < cols / 2 && !taken[index(row, c)]; c += step) free++;
    return free;
  };
  int asked = 0;
  const int most = 4 * rows;
  std::vector<bool> tried(cells.size(), false);
  auto place = [&](uint32_t node) {
    if (tried[node] || asked >= most || !inView(node)) return;
    tried[node] = true;
    const bool on_cursor = cursor_ == node;
    const int row = static_cast<int>(cells[node].y), col = static_cast<int>(cells[node].x);
    const int right = room(row, col + kLabelGap, 1), left = room(row, col - kLabelGap, -1);
    if (std::max(right, left) < 1) return;
    asked++;
    const std::string label = model_->label(node);
    int width = static_cast<int>(std::ceil(labels_->textWidth(label, kPlainFace)));
    if (width <= 0) return;
    // Only the cursor's label is cut short: any other that does not fit is left out.
    if (width > std::max(right, left)) {
      if (!on_cursor) return;
      width = std::max(right, left);
    }
    const bool to_right = right >= width;
    const int start = to_right ? col + kLabelGap : col - kLabelGap - width + 1;
    // In cells the edges stop a column short of it on either side, or their dots read as part of the text.
    ink(colors[node]);
    for (int c : {start - 1, start + width}) {
      if (!pictures && c >= 0 && c < cols && !taken[index(row, c)]) labels_->putstr(row, c, " ");
    }
    const bool held = pressed_ == node;
    if (on_cursor || held || hovered_ == node) {
      const bool cursor_ink = on_cursor && focused_ && !held;
      labels_->clearFrosted();
      labels_->setFgColor(cursor_ink ? styles.highlight_fg_color : held ? styles.window_fg_color : styles.window_accent_fg_color);
      labels_->setBgColor(held ? styles.row_pressed_bg_color : cursor_ink ? styles.highlight_bg_color : styles.highlight_unfocused_bg_color);
    }
    TextStyle style{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, to_right ? TextAlign::LEFT : TextAlign::RIGHT};
    labels_->putText(row, start, width, label, style);
    // The columns beside it too, so that two labels never read as one.
    for (int c = std::max(0, start - 1); c < std::min(cols, start + width + 1); c++) taken[index(row, c)] = true;
    label_boxes_.push_back({row, start, width, node});
  };
  if (cursor_) {
    place(*cursor_);
    const auto around = topology_->neighbours(*cursor_);
    std::vector<GraphTopology::Neighbour> strongest(around.begin(), around.end());
    std::stable_sort(strongest.begin(), strongest.end(), [this](const auto & a, const auto & b) { return topology_->weight(a.edge) > topology_->weight(b.edge); });
    for (const auto & neighbour : strongest) place(neighbour.node);
  }
  for (uint32_t node : by_degree_) {
    if (asked >= most) break;
    place(node);
  }
  // A node under the pointer that had no room for its label shows it over what is in the way, for as long as it is there.
  if (!hovered_ || !inView(*hovered_) || std::any_of(label_boxes_.begin(), label_boxes_.end(), [&](const LabelBox & box) { return box.node == *hovered_; })) return;
  const std::string label = model_->label(*hovered_);
  const int row = static_cast<int>(cells[*hovered_].y), col = static_cast<int>(cells[*hovered_].x);
  const int right = cols - col - kLabelGap, left = col - kLabelGap + 1;
  const int width = std::min(static_cast<int>(std::ceil(labels_->textWidth(label, kPlainFace))), std::max(right, left));
  if (width <= 0) return;
  labels_->clearFrosted();
  labels_->setFgColor(pressed_ == hovered_ ? styles.window_fg_color : styles.window_accent_fg_color);
  labels_->setBgColor(pressed_ == hovered_ ? styles.row_pressed_bg_color : styles.highlight_unfocused_bg_color);
  labels_->putText(row, right >= width ? col + kLabelGap : col - kLabelGap - width + 1, width, label,
                   TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, right >= width ? TextAlign::LEFT : TextAlign::RIGHT});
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

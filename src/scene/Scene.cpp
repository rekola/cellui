#include "SceneCore.h"

#include "CellGridSize.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <unordered_set>

namespace cellui::scene {

using detail::Core;
using detail::NodeState;
using detail::TreeNode;

namespace {

thread_local bool g_strict = false;

constexpr uint64_t kRootId = 1;
constexpr int kPlaceLimit = 1 << 20;
constexpr int kSizeLimit = 20000;

int clamp(int value, int lo, int hi) { return std::max(lo, std::min(value, hi)); }

std::string whereOf(const std::source_location & where) {
#ifndef NDEBUG
  return std::string(where.file_name()) + ":" + std::to_string(where.line());
#else
  (void) where;
  return {};
#endif
}

}  // namespace

const char * dropName(Drop reason) {
  switch (reason) {
    case Drop::DEAD_NODE: return "the node is gone";
    case Drop::NOT_CREATED: return "the node's create has not been applied";
    case Drop::ROOT: return "not allowed on the root";
    case Drop::CYCLE: return "reparenting would make a cycle";
    case Drop::PARENT_DEAD: return "the parent is gone";
    case Drop::NODE_LIMIT: return "the scene is at its node limit";
    case Drop::FOREIGN: return "the node belongs to another scene";
    case Drop::COUNT: break;
  }
  return "?";
}

// CellGrid.

std::shared_ptr<const CellGrid> CellGrid::make(int rows, int cols, std::vector<CellBuffer::Cell> cells, std::vector<TextRun> runs) {
  const size_t want = cellui::detail::checkedCellCount(rows, cols);
  std::shared_ptr<CellGrid> grid(new CellGrid);
  grid->rows_ = std::max(rows, 0);
  grid->cols_ = std::max(cols, 0);
  cells.resize(want);
  for (CellBuffer::Cell & cell : cells) {
    if (cell.text_run < 0 || static_cast<size_t>(cell.text_run) > runs.size()) cell.text_run = 0;
  }
  grid->cells_ = std::move(cells);
  grid->runs_ = std::move(runs);
  return grid;
}

std::shared_ptr<const CellGrid> CellGrid::make(const CellBuffer & buffer, std::vector<TextRun> runs) {
  std::vector<CellBuffer::Cell> cells;
  const size_t count = cellui::detail::checkedCellCount(buffer.rows(), buffer.cols());
  cells.reserve(count);
  if (count != 0) {
    for (int r = 0; r < buffer.rows(); r++) {
      for (int c = 0; c < buffer.cols(); c++) cells.push_back(buffer.at(r, c));
    }
  }
  return make(buffer.rows(), buffer.cols(), std::move(cells), std::move(runs));
}

const CellGrid::Written & CellGrid::written() const {
  std::call_once(written_once_, [this] {
    written_.rows.resize(static_cast<size_t>(rows_));
    for (int r = 0; r < rows_; r++) {
      Written::Span & span = written_.rows[static_cast<size_t>(r)];
      for (int c = 0; c < cols_; c++) {
        const CellBuffer::Cell & cell = at(r, c);
        if (CellBuffer::isBlank(cell) && !(cell.lift > 0.0f)) continue;
        if (span.end == 0) span.begin = c;
        span.end = c + 1;
        written_.backdrop |= cell.backdrop.active();
        written_.lift |= cell.lift > 0.0f;
      }
    }
  });
  return written_;
}

// Handles.

bool Publisher::alive() const { return state_ && !state_->closed.load(std::memory_order_acquire); }

std::shared_ptr<const NodeSnapshot> Publisher::snapshot() const {
  if (!state_) return nullptr;
  std::lock_guard<std::mutex> lock(state_->mutex);
  return state_->snapshot;
}

bool Publisher::wanted() const {
  if (!state_) return false;
  const NodeState & s = *state_;
  return s.ready.load(std::memory_order_acquire) && !s.closed.load() && s.allowed.load() && !s.paused.load() && s.has_area.load() && !s.unconsumed.load();
}

bool Publisher::allowed() const { return state_ && state_->allowed.load(std::memory_order_acquire); }
bool Publisher::paused() const { return state_ && state_->paused.load(std::memory_order_acquire); }
bool Publisher::accepting() const {
  if (!state_) return false;
  const NodeState & s = *state_;
  return s.ready.load(std::memory_order_acquire) && !s.closed.load() && s.allowed.load() && !s.paused.load() && s.has_area.load();
}
bool Publisher::fresh() const { return state_ && state_->fresh.load(std::memory_order_acquire); }
uint64_t Publisher::published() const { return state_ ? state_->published.load() : 0; }
uint64_t Publisher::taken() const { return state_ ? state_->taken.load() : 0; }

bool Publisher::publish(Content content) {
  if (!state_) return false;
  NodeState & s = *state_;
  if (!s.ready.load(std::memory_order_acquire) || s.closed.load() || !s.allowed.load() || s.paused.load()) return false;
  std::shared_ptr<Core> core = s.core.lock();
  if (!core || !core->publish(state_, std::move(content))) return false;
  core->requestFrame();
  return true;
}

bool Node::alive() const { return state_ && !state_->closed.load(std::memory_order_acquire); }
std::shared_ptr<const NodeSnapshot> Node::snapshot() const { return publisher().snapshot(); }
uint64_t Node::id() const { return state_ ? state_->id : 0; }

Transaction Node::begin(std::source_location where) const {
  std::shared_ptr<Core> core = state_ ? state_->core.lock() : nullptr;
  return Transaction(std::move(core), g_strict, whereOf(where));
}

// Transaction.

Transaction::Transaction(std::shared_ptr<Core> core, bool strict, std::string where) : core_(std::move(core)) {
  commit_.strict = strict;
  commit_.where = std::move(where);
}

Transaction::Transaction(Transaction && other) noexcept
  : core_(std::move(other.core_)), commit_(std::move(other.commit_)), created_(std::move(other.created_)), compact_at_(other.compact_at_) {
  other.core_.reset();
  other.commit_.ops.clear();
  other.created_.clear();
}

Transaction & Transaction::operator=(Transaction && other) noexcept {
  if (this == &other) return *this;
  for (auto & state : created_) state->closed.store(true);
  core_ = std::move(other.core_);
  commit_ = std::move(other.commit_);
  created_ = std::move(other.created_);
  compact_at_ = other.compact_at_;
  other.core_.reset();
  other.commit_.ops.clear();
  other.created_.clear();
  return *this;
}

Transaction::~Transaction() {
  // Dropped uncommitted: the nodes it made never come to be.
  for (auto & state : created_) state->closed.store(true);
}

void Transaction::add(Op op) {
  commit_.ops.push_back(std::move(op));
  if (commit_.ops.size() < compact_at_) return;
  compact();
  compact_at_ = std::max(kCompactAt, commit_.ops.size() * 2);
}

void Transaction::compact() {
  std::vector<Op> & ops = commit_.ops;
  // What was made and destroyed within the transaction never comes to be. (Not where a node changed parents: one that
  // exists may have been put under a new one, and goes with it.)
  std::unordered_set<uint64_t> never;
  if (std::none_of(ops.begin(), ops.end(), [](const Op & op) { return op.kind == Op::Kind::REPARENT; })) {
    std::unordered_set<uint64_t> destroyed;
    for (const Op & op : ops) if (op.kind == Op::Kind::DESTROY) destroyed.insert(op.node);
    for (const Op & op : ops) {
      if (op.kind != Op::Kind::CREATE || !(destroyed.contains(op.node) || never.contains(op.parent))) continue;
      never.insert(op.node);
      op.state->closed.store(true);
    }
    std::erase_if(created_, [&](const std::shared_ptr<NodeState> & state) { return never.contains(state->id); });
  }
  // Of the values of one kind for one node the last counts.
  std::map<std::pair<uint64_t, Op::Kind>, size_t> last;
  std::vector<bool> keep(ops.size(), true);
  for (size_t i = ops.size(); i-- > 0;) {
    const Op & op = ops[i];
    if (never.contains(op.node)) {
      keep[i] = false;
      continue;
    }
    if (op.kind == Op::Kind::CREATE || op.kind == Op::Kind::DESTROY || op.kind == Op::Kind::REPARENT) continue;
    const auto [at, first] = last.try_emplace({ op.node, op.kind }, i);
    if (first) continue;
    keep[i] = false;
    if (op.kind == Op::Kind::SHOW && (!op.flag || op.renew)) ops[at->second].renew = true;
  }
  size_t out = 0;
  for (size_t i = 0; i < ops.size(); i++) {
    if (!keep[i]) continue;
    if (out != i) ops[out] = std::move(ops[i]);
    out++;
  }
  ops.erase(ops.begin() + static_cast<std::ptrdiff_t>(out), ops.end());
}

Node Transaction::create(const Node & parent) {
  auto state = std::make_shared<NodeState>(core_ ? core_->next_id.fetch_add(1) : 0, core_.get());
  if (!core_) {
    state->closed.store(true);
    return Node(state);
  }
  state->core = core_;
  created_.push_back(state);
  Op op;
  op.kind = Op::Kind::CREATE;
  op.node = state->id;
  op.parent = parent.id();
  op.state = state;
  op.parent_state = parent.state_;
  add(std::move(op));
  return Node(state);
}

namespace {
Op opOn(Op::Kind kind, const Node & node, const std::shared_ptr<NodeState> & state) {
  Op op;
  op.kind = kind;
  op.node = node.id();
  op.state = state;
  return op;
}
}  // namespace

#define SCENE_ON(KIND)                                  \
  if (!core_ || !node.state_) return;                   \
  Op op = opOn(Op::Kind::KIND, node, node.state_);

void Transaction::destroy(const Node & node) {
  SCENE_ON(DESTROY)
  add(std::move(op));
}
void Transaction::reparent(const Node & node, const Node & parent) {
  SCENE_ON(REPARENT)
  op.parent = parent.id();
  op.parent_state = parent.state_;
  add(std::move(op));
}
void Transaction::place(const Node & node, Position position) {
  SCENE_ON(PLACE)
  op.position = position;
  add(std::move(op));
}
void Transaction::resize(const Node & node, Size size) {
  SCENE_ON(RESIZE)
  op.size = size;
  add(std::move(op));
}
void Transaction::show(const Node & node, bool shown) {
  SCENE_ON(SHOW)
  op.flag = shown;
  add(std::move(op));
}
void Transaction::order(const Node & node, int order) {
  SCENE_ON(ORDER)
  op.order = order;
  add(std::move(op));
}
void Transaction::effects(const Node & node, const Effects & effects) {
  SCENE_ON(EFFECTS)
  op.effects = effects;
  add(std::move(op));
}
void Transaction::scroll(const Node & node, Scroll scroll) {
  SCENE_ON(SCROLL)
  op.scroll = scroll;
  add(std::move(op));
}
void Transaction::caret(const Node & node, std::optional<Caret> caret) {
  SCENE_ON(CARET)
  op.caret = caret;
  add(std::move(op));
}
void Transaction::tag(const Node & node, uint64_t tag) {
  SCENE_ON(TAG)
  op.tag = tag;
  add(std::move(op));
}
void Transaction::content(const Node & node, Content content) {
  SCENE_ON(CONTENT)
  op.content = std::move(content);
  add(std::move(op));
}
#undef SCENE_ON

void OwnerTransaction::display(const Display & display) {
  if (!core_) return;
  Op op;
  op.kind = Op::Kind::DISPLAY;
  op.display = display;
  add(std::move(op));
}

void OwnerTransaction::notes(std::shared_ptr<const FrameNotes> notes) {
  if (!core_) return;
  Op op;
  op.kind = Op::Kind::NOTES;
  op.notes = std::move(notes);
  add(std::move(op));
}

uint64_t Transaction::commit(bool ask_frame) {
  if (!core_ || commit_.ops.empty()) return 0;
  Commit commit = std::move(commit_);
  commit_ = Commit{};
  commit_.strict = commit.strict;
  commit_.where = commit.where;
  std::vector<std::shared_ptr<NodeState>> created = std::move(created_);
  created_.clear();
  compact_at_ = kCompactAt;
  const uint64_t sequence = core_->commit(std::move(commit));
  if (sequence == 0) {
    for (auto & state : created) state->closed.store(true);
    return 0;
  }
  if (ask_frame) core_->requestFrame();
  return sequence;
}

// StrictScope.

StrictScope::StrictScope() : previous_(g_strict) { g_strict = true; }
StrictScope::~StrictScope() { g_strict = previous_; }
bool StrictScope::active() { return g_strict; }

// Core.

void Core::requestFrame() {
  FrameRequester frame;
  {
    std::lock_guard<std::mutex> lock(frames_mutex);
    frame = frames;
  }
  frame.request();
}

Core::Core(SceneOptions options) : frames(std::move(options.frames)), max_nodes(std::max<uint64_t>(options.max_nodes, 1)) { }

uint64_t Core::commit(Commit commit) {
  Leftovers left;
  std::function<void(const Failure &)> handler;
  {
    std::lock_guard<std::mutex> lock(mutex);
    if (gone) return 0;
    commit.sequence = ++next_sequence;
    apply(commit, left);
    if (!left.failures.empty()) handler = failure;
  }
  report(commit);
  for (const Failure & f : left.failures) {
    if (handler) {
      handler(f);
      continue;
    }
    std::fprintf(stderr, "scene: dropped operation %zu of commit %llu on node %llu: %s (%s)\n", f.operation, static_cast<unsigned long long>(f.sequence),
                 static_cast<unsigned long long>(f.node), dropName(f.reason), f.where.c_str());
    std::abort();
  }
  return commit.sequence;
}

bool Core::publish(const std::shared_ptr<NodeState> & state, Content content) {
  Leftovers left;
  Commit logged;
  if (logging.load()) {
    Op op;
    op.kind = Op::Kind::CONTENT;
    op.node = state->id;
    op.state = state;
    op.content = content;
    logged.ops.push_back(std::move(op));
  }
  {
    std::lock_guard<std::mutex> lock(mutex);
    if (gone || state->closed.load() || !state->allowed.load() || state->paused.load()) return false;
    Drop why = Drop::DEAD_NODE;
    TreeNode * node = find(state, why);
    if (!node) return false;
    logged.sequence = ++next_sequence;
    setContent(*node, std::move(content), left);
    state->published.fetch_add(1);
    state->unconsumed.store(true);
    applied.fetch_add(1);
  }
  if (!logged.ops.empty()) report(logged);
  return true;
}

void Core::report(const Commit & commit) {
  if (!logging.load()) return;
  std::lock_guard<std::recursive_mutex> lock(log_mutex);
  if (log) log(commit);
}

void Core::setContent(TreeNode & node, Content content, Leftovers & left) {
  std::swap(node.content, content);
  left.contents.push_back(std::move(content));
  node.content_version++;
  node.state->fresh.store(true);
}

void Core::retire(NodeState & state) {
  std::lock_guard<std::mutex> lock(mutex);
  state.closed.store(true);
  state.allowed.store(false);
}

// Core: the tree.

TreeNode * Core::find(const std::shared_ptr<NodeState> & state, Drop & why) {
  if (!state) {
    why = Drop::NOT_CREATED;
    return nullptr;
  }
  if (state->owner != this) {
    why = Drop::FOREIGN;
    return nullptr;
  }
  auto it = table.find(state->id);
  if (it == table.end()) {
    why = state->closed.load() ? Drop::DEAD_NODE : Drop::NOT_CREATED;
    return nullptr;
  }
  return &it->second;
}

void Core::fail(const Commit & commit, size_t index, Drop reason, uint64_t node, Leftovers & left) {
  dropped[static_cast<size_t>(reason)].fetch_add(1);
  if (commit.strict) left.failures.push_back(Failure{ reason, node, commit.sequence, index, commit.where });
}

bool Core::isAncestorOrSelf(uint64_t candidate, uint64_t of) const {
  for (uint64_t at = of; at != 0;) {
    if (at == candidate) return true;
    auto it = table.find(at);
    if (it == table.end()) return false;
    at = it->second.parent;
  }
  return false;
}

void Core::refreshSnapshot(TreeNode & node, bool bump) {
  NodeState & s = *node.state;
  SlotGeometry geometry;
  geometry.cell_width = display.cell_width;
  geometry.cell_height = display.cell_height;
  geometry.width = node.size.cols * display.cell_width;
  geometry.height = node.size.rows * display.cell_height;
  geometry.scale = display.scale;
  geometry.hdr = display.hdr;
  std::shared_ptr<const NodeSnapshot> current;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    current = s.snapshot;
  }
  const bool same = current && current->size == node.size && current->geometry == geometry && current->style == display.style;
  s.has_area.store(!geometry.empty() || (node.effects.writer && node.size.rows > 0 && node.size.cols > 0));
  if (same && !bump) return;
  auto next = std::make_shared<NodeSnapshot>();
  next->generation = ++s.generation;
  next->size = node.size;
  next->geometry = geometry;
  next->style = display.style;
  std::lock_guard<std::mutex> lock(s.mutex);
  s.snapshot = std::move(next);
}

void Core::refreshAllowed(uint64_t id, bool parent_allowed) {
  auto it = table.find(id);
  if (it == table.end()) return;
  TreeNode & node = it->second;
  const bool allowed = parent_allowed && node.shown;
  const bool was = node.state->allowed.exchange(allowed);
  // A node that comes back to be drawn gets a new snapshot, so its writer redraws what it lost.
  if (allowed && !was) refreshSnapshot(node, true);
  const std::vector<uint64_t> children = node.children;
  for (uint64_t child : children) refreshAllowed(child, allowed);
}

void Core::show(uint64_t id, bool shown) {
  TreeNode & node = table.at(id);
  if (node.shown == shown) return;
  node.shown = shown;
  auto parent = table.find(node.parent);
  refreshAllowed(id, parent != table.end() && parent->second.state->allowed.load());
}

void Core::remove(uint64_t id, Leftovers & left) {
  auto it = table.find(id);
  if (it == table.end()) return;
  const std::vector<uint64_t> children = it->second.children;
  for (uint64_t child : children) remove(child, left);
  it = table.find(id);
  it->second.state->closed.store(true);
  it->second.state->allowed.store(false);
  left.nodes.push_back(std::move(it->second));
  table.erase(it);
}

void Core::apply(Commit & commit, Leftovers & left) {
  for (size_t index = 0; index < commit.ops.size(); index++) {
    Op & op = commit.ops[index];
    Drop why = Drop::DEAD_NODE;
    bool ok = true;
    switch (op.kind) {
      case Op::Kind::CREATE: {
        if (table.size() >= max_nodes) {
          op.state->closed.store(true);
          fail(commit, index, Drop::NODE_LIMIT, op.node, left);
          ok = false;
          break;
        }
        TreeNode * parent = find(op.parent_state, why);
        if (!parent) {
          op.state->closed.store(true);
          fail(commit, index, why == Drop::DEAD_NODE || why == Drop::NOT_CREATED ? Drop::PARENT_DEAD : why, op.node, left);
          ok = false;
          break;
        }
        const uint64_t parent_id = op.parent_state->id;
        const bool parent_allowed = parent->state->allowed.load();
        TreeNode node;
        node.state = op.state;
        node.parent = parent_id;
        parent->children.push_back(op.node);
        TreeNode & placed = table.emplace(op.node, std::move(node)).first->second;
        placed.state->allowed.store(parent_allowed);
        refreshSnapshot(placed, true);
        placed.state->ready.store(true, std::memory_order_release);
        break;
      }
      case Op::Kind::DESTROY: {
        TreeNode * node = find(op.state, why);
        if (!node) {
          // Gone already (its parent went first, say): nothing to do.
          if (why == Drop::DEAD_NODE) break;
          fail(commit, index, why, op.node, left);
          ok = false;
          break;
        }
        if (op.node == kRootId) {
          fail(commit, index, Drop::ROOT, op.node, left);
          ok = false;
          break;
        }
        auto parent = table.find(node->parent);
        if (parent != table.end()) {
          auto & siblings = parent->second.children;
          siblings.erase(std::remove(siblings.begin(), siblings.end(), op.node), siblings.end());
        }
        remove(op.node, left);
        break;
      }
      case Op::Kind::REPARENT: {
        TreeNode * node = find(op.state, why);
        if (!node) {
          fail(commit, index, why, op.node, left);
          ok = false;
          break;
        }
        if (op.node == kRootId) {
          fail(commit, index, Drop::ROOT, op.node, left);
          ok = false;
          break;
        }
        TreeNode * parent = find(op.parent_state, why);
        if (!parent) {
          fail(commit, index, why == Drop::DEAD_NODE || why == Drop::NOT_CREATED ? Drop::PARENT_DEAD : why, op.node, left);
          ok = false;
          break;
        }
        const uint64_t parent_id = op.parent_state->id;
        if (isAncestorOrSelf(op.node, parent_id)) {
          fail(commit, index, Drop::CYCLE, op.node, left);
          ok = false;
          break;
        }
        if (node->parent != parent_id) {
          auto old = table.find(node->parent);
          if (old != table.end()) {
            auto & siblings = old->second.children;
            siblings.erase(std::remove(siblings.begin(), siblings.end(), op.node), siblings.end());
          }
          node->parent = parent_id;
          parent->children.push_back(op.node);
          refreshAllowed(op.node, parent->state->allowed.load());
        }
        break;
      }
      case Op::Kind::PLACE:
      case Op::Kind::RESIZE:
      case Op::Kind::SHOW:
      case Op::Kind::ORDER: {
        TreeNode * node = find(op.state, why);
        if (!node) {
          fail(commit, index, why, op.node, left);
          ok = false;
          break;
        }
        if (op.node == kRootId) {
          fail(commit, index, Drop::ROOT, op.node, left);
          ok = false;
          break;
        }
        if (op.kind == Op::Kind::PLACE) {
          node->position = { clamp(op.position.row, -kPlaceLimit, kPlaceLimit), clamp(op.position.col, -kPlaceLimit, kPlaceLimit) };
        } else if (op.kind == Op::Kind::RESIZE) {
          node->size = { clamp(op.size.rows, 0, kSizeLimit), clamp(op.size.cols, 0, kSizeLimit) };
          refreshSnapshot(*node, false);
        } else if (op.kind == Op::Kind::SHOW) {
          if (op.renew) show(op.node, false);
          show(op.node, op.flag);
        } else {
          node->order = op.order;
        }
        break;
      }
      case Op::Kind::EFFECTS:
      case Op::Kind::SCROLL:
      case Op::Kind::CARET:
      case Op::Kind::TAG:
      case Op::Kind::CONTENT: {
        TreeNode * node = find(op.state, why);
        if (!node) {
          fail(commit, index, why, op.node, left);
          ok = false;
          break;
        }
        switch (op.kind) {
          case Op::Kind::EFFECTS:
            node->effects = op.effects;
            refreshSnapshot(*node, false);
            break;
          case Op::Kind::SCROLL: node->scroll = op.scroll; break;
          case Op::Kind::CARET: node->caret = op.caret; break;
          case Op::Kind::TAG: node->tag = op.tag; break;
          default:
            // What a writer published before is gone, so nothing waits for a frame. (The log shows the op, so it keeps its content.)
            setContent(*node, op.content, left);
            node->state->unconsumed.store(false);
            break;
        }
        break;
      }
      case Op::Kind::DISPLAY: {
        const bool same = display.size == op.display.size && display.cell_width == op.display.cell_width && display.cell_height == op.display.cell_height &&
                          display.scale == op.display.scale && display.hdr == op.display.hdr && display.style == op.display.style;
        left.styles.push_back(std::move(display.style));
        display = op.display;
        auto root_it = table.find(kRootId);
        if (root_it != table.end()) root_it->second.size = display.size;
        if (!same) {
          for (auto & [id, node] : table) refreshSnapshot(node, false);
        }
        break;
      }
      case Op::Kind::NOTES:
        left.notes.push_back(std::exchange(notes, op.notes));
        break;
    }
    if (ok) applied.fetch_add(1);
  }
}

void Core::shutdown() {
  std::unordered_map<uint64_t, TreeNode> nodes;
  std::lock_guard<std::mutex> lock(mutex);
  gone = true;
  for (auto & [id, node] : table) {
    node.state->closed.store(true);
    node.state->allowed.store(false);
  }
  nodes.swap(table);  // freed after the lock was let go
}

// Owner.

Owner makeScene(SceneOptions options) {
  auto core = std::make_shared<Core>(std::move(options));
  core->root = std::make_shared<NodeState>(kRootId, core.get());
  core->root->core = core;
  TreeNode root;
  root.state = core->root;
  core->table.emplace(kRootId, std::move(root));
  TreeNode & placed = core->table.at(kRootId);
  placed.state->allowed.store(true);
  core->refreshSnapshot(placed, true);
  placed.state->ready.store(true, std::memory_order_release);
  return Owner(std::move(core));
}

Owner::Owner(Owner &&) noexcept = default;
Owner & Owner::operator=(Owner && other) noexcept {
  if (this != &other) {
    if (core_) core_->shutdown();
    core_ = std::move(other.core_);
  }
  return *this;
}
Owner::~Owner() {
  if (core_) core_->shutdown();
}

Node Owner::root() const { return Node(core_->root); }

OwnerTransaction Owner::begin(std::source_location where) { return OwnerTransaction(core_, g_strict, whereOf(where)); }

void FrameSource::consume(const NodeInfo & shown) {
  std::lock_guard<std::mutex> lock(core_->mutex);
  auto it = core_->table.find(shown.id);
  if (it == core_->table.end()) return;
  NodeState & s = *it->second.state;
  const auto * image = std::get_if<std::shared_ptr<const Image>>(&shown.content);
  const auto * graphics = std::get_if<GraphicsContent>(&shown.content);
  if (((image && *image) || (graphics && graphics->recording)) && shown.content_version > s.taken_version) s.taken.fetch_add(1);
  s.taken_version = std::max(s.taken_version, shown.content_version);
  if (it->second.content_version != shown.content_version) return;  // more came after the frame's copy
  s.unconsumed.store(false);
  s.fresh.store(false);
}

void Owner::retire(const Node & node) {
  if (node.state_ && node.state_->owner == core_.get()) core_->retire(*node.state_);
}

void Owner::setFrameRequester(FrameRequester frames) {
  std::lock_guard<std::mutex> lock(core_->frames_mutex);
  core_->frames = std::move(frames);
}

void Owner::setPaused(const Node & node, bool paused) {
  if (!node.state_ || node.state_->owner != core_.get()) return;
  std::lock_guard<std::mutex> lock(core_->mutex);
  const bool was = node.state_->paused.exchange(paused);
  const auto it = core_->table.find(node.id());
  if (was && !paused && it != core_->table.end()) core_->refreshSnapshot(it->second, true);
}

void FrameSource::setPaused(const NodeInfo & node, bool paused) {
  std::lock_guard<std::mutex> lock(core_->mutex);
  const auto it = core_->table.find(node.id);
  if (it == core_->table.end()) return;
  if (it->second.state->paused.exchange(paused) && !paused) core_->refreshSnapshot(it->second, true);
}

void Owner::setPauseUnderBackdrop(const Node & node, bool on) {
  if (node.state_ && node.state_->owner == core_.get()) node.state_->pause_under_backdrop.store(on);
}

bool Owner::pausesUnderBackdrop(const Node & node) const {
  return node.state_ && node.state_->owner == core_.get() && node.state_->pause_under_backdrop.load();
}

Counters Owner::counters() const {
  Counters c;
  c.applied = core_->applied.load();
  for (size_t i = 0; i < static_cast<size_t>(Drop::COUNT); i++) c.dropped[i] = core_->dropped[i].load();
  return c;
}

Display Owner::display() const {
  std::lock_guard<std::mutex> lock(core_->mutex);
  return core_->display;
}

size_t Owner::nodeCount() const {
  std::lock_guard<std::mutex> lock(core_->mutex);
  return core_->table.size();
}

uint64_t FrameSource::sequence() const {
  std::lock_guard<std::mutex> lock(core_->mutex);
  return core_->next_sequence;
}

std::vector<NodeInfo> Owner::describe() const { return state().nodes; }

SceneState FrameSource::state() const {
  SceneState state;
  std::vector<NodeInfo> & out = state.nodes;
  std::unique_lock<std::mutex> lock(core_->mutex);
  state.sequence = core_->next_sequence;
  state.display = core_->display;
  state.notes = core_->notes;
  out.reserve(core_->table.size());
  for (const auto & [id, node] : core_->table) {
    NodeInfo info;
    info.id = id;
    info.parent = node.parent;
    info.children = node.children;
    info.position = node.position;
    info.size = node.size;
    info.shown = node.shown;
    info.allowed = node.state->allowed.load();
    info.order = node.order;
    info.tag = node.tag;
    info.effects = node.effects;
    info.scroll = node.scroll;
    info.caret = node.caret;
    info.content = node.content;
    info.content_version = node.content_version;
    info.pauses_under_backdrop = node.state->pause_under_backdrop.load();
    out.push_back(std::move(info));
  }
  lock.unlock();
  std::sort(out.begin(), out.end(), [](const NodeInfo & a, const NodeInfo & b) { return a.id < b.id; });
  return state;
}

void Owner::setLog(std::function<void(const Commit &)> log) {
  std::lock_guard<std::recursive_mutex> lock(core_->log_mutex);
  core_->logging.store(static_cast<bool>(log));
  core_->log = std::move(log);
}
void Owner::setFailureHandler(std::function<void(const Failure &)> handler) {
  std::lock_guard<std::mutex> lock(core_->mutex);
  core_->failure = std::move(handler);
}

}  // namespace cellui::scene

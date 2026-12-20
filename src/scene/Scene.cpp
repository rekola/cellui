#include "SceneCore.h"

#include "CellGridSize.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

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
  if (!core) return false;
  Commit commit;
  Op op;
  op.kind = Op::Kind::CONTENT;
  op.node = s.id;
  op.state = state_;
  op.content = std::move(content);
  commit.ops.push_back(std::move(op));
  if (core->append(std::move(commit)) == 0) return false;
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
  : core_(std::move(other.core_)), commit_(std::move(other.commit_)), created_(std::move(other.created_)) {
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
  other.core_.reset();
  other.commit_.ops.clear();
  other.created_.clear();
  return *this;
}

Transaction::~Transaction() {
  // Dropped uncommitted: the nodes it made never come to be.
  for (auto & state : created_) state->closed.store(true);
}

void Transaction::add(Op op) { commit_.ops.push_back(std::move(op)); }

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
  op.by_application = true;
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

uint64_t Transaction::commit(bool ask_frame) {
  if (!core_ || commit_.ops.empty()) return 0;
  Commit commit = std::move(commit_);
  commit_ = Commit{};
  commit_.strict = commit.strict;
  commit_.where = commit.where;
  std::vector<std::shared_ptr<NodeState>> created = std::move(created_);
  created_.clear();
  const uint64_t sequence = core_->append(std::move(commit));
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

// Core: the queue.

void Core::requestFrame() {
  FrameRequester frame;
  {
    std::lock_guard<std::mutex> lock(frames_mutex);
    frame = frames;
  }
  frame.request();
}

Core::Core(SceneOptions options) : frames(std::move(options.frames)), max_nodes(std::max<uint64_t>(options.max_nodes, 1)) { }

uint64_t Core::append(Commit commit) {
  std::lock_guard<std::mutex> lock(queue_mutex);
  if (gone) return 0;
  // Number publications in queue order, before the compositor can take them.
  if (commit.ops.size() == 1 && commit.ops[0].kind == Op::Kind::CONTENT && !commit.ops[0].by_application) {
    Op & op = commit.ops[0];
    NodeState & state = *op.state;
    op.publish = state.published.fetch_add(1) + 1;
    state.unconsumed.store(true);
    state.fresh.store(true);
  }
  const uint64_t sequence = ++next_sequence;
  commit.sequence = sequence;
  const bool pure_content = commit.ops.size() == 1 && commit.ops[0].kind == Op::Kind::CONTENT;
  if (pure_content) {
    auto touched = last_touch.find(commit.ops[0].node);
    if (touched != last_touch.end()) {
      auto old = std::lower_bound(queue.begin(), queue.end(), touched->second, [](const Commit & c, uint64_t seq) { return c.sequence < seq; });
      if (old != queue.end() && old->sequence == touched->second && old->ops.size() == 1 && old->ops[0].kind == Op::Kind::CONTENT &&
          old->ops[0].node == commit.ops[0].node) {
        // Superseded before it was applied: its content goes, and its place in the queue stays as an empty commit
        // until the queue is next compacted.
        // What it published still counts as applied, for what the writer is waiting on.
        commit.ops[0].publish = std::max(commit.ops[0].publish, old->ops[0].publish);
        old->ops.clear();
        tombstones++;
        coalesced.fetch_add(1);
      }
    }
  }
  for (const Op & op : commit.ops) {
    if (op.node) last_touch[op.node] = sequence;
    if (op.parent) last_touch[op.parent] = sequence;
  }
  queue.push_back(std::move(commit));
  if (tombstones > 64 && tombstones * 2 > queue.size()) {
    queue.erase(std::remove_if(queue.begin(), queue.end(), [](const Commit & c) { return c.ops.empty(); }), queue.end());
    tombstones = 0;
  }
  return sequence;
}

void Core::drain() {
  std::deque<Commit> work;
  {
    std::lock_guard<std::mutex> lock(queue_mutex);
    work.swap(queue);
    last_touch.clear();
    tombstones = 0;
  }
  for (Commit & commit : work) {
    if (commit.ops.empty()) continue;
    apply(commit);
  }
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

void Core::fail(Commit & commit, size_t index, Drop reason, uint64_t node) {
  dropped[static_cast<size_t>(reason)].fetch_add(1);
  if (!commit.strict) return;
  Failure failure_info{ reason, node, commit.sequence, index, commit.where };
  if (failure) {
    failure(failure_info);
    return;
  }
  std::fprintf(stderr, "scene: dropped operation %zu of commit %llu on node %llu: %s (%s)\n", index, static_cast<unsigned long long>(commit.sequence),
               static_cast<unsigned long long>(node), dropName(reason), commit.where.c_str());
  std::abort();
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

void Core::remove(uint64_t id) {
  auto it = table.find(id);
  if (it == table.end()) return;
  const std::vector<uint64_t> children = it->second.children;
  for (uint64_t child : children) remove(child);
  it = table.find(id);
  it->second.state->closed.store(true);
  it->second.state->allowed.store(false);
  table.erase(it);
}

void Core::apply(Commit & commit) {
  for (size_t index = 0; index < commit.ops.size(); index++) {
    Op & op = commit.ops[index];
    Drop why = Drop::DEAD_NODE;
    bool ok = true;
    switch (op.kind) {
      case Op::Kind::CREATE: {
        if (table.size() >= max_nodes) {
          op.state->closed.store(true);
          fail(commit, index, Drop::NODE_LIMIT, op.node);
          ok = false;
          break;
        }
        TreeNode * parent = find(op.parent_state, why);
        if (!parent) {
          op.state->closed.store(true);
          fail(commit, index, why == Drop::DEAD_NODE || why == Drop::NOT_CREATED ? Drop::PARENT_DEAD : why, op.node);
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
          fail(commit, index, why, op.node);
          ok = false;
          break;
        }
        if (op.node == kRootId) {
          fail(commit, index, Drop::ROOT, op.node);
          ok = false;
          break;
        }
        auto parent = table.find(node->parent);
        if (parent != table.end()) {
          auto & siblings = parent->second.children;
          siblings.erase(std::remove(siblings.begin(), siblings.end(), op.node), siblings.end());
        }
        remove(op.node);
        break;
      }
      case Op::Kind::REPARENT: {
        TreeNode * node = find(op.state, why);
        if (!node) {
          fail(commit, index, why, op.node);
          ok = false;
          break;
        }
        if (op.node == kRootId) {
          fail(commit, index, Drop::ROOT, op.node);
          ok = false;
          break;
        }
        TreeNode * parent = find(op.parent_state, why);
        if (!parent) {
          fail(commit, index, why == Drop::DEAD_NODE || why == Drop::NOT_CREATED ? Drop::PARENT_DEAD : why, op.node);
          ok = false;
          break;
        }
        const uint64_t parent_id = op.parent_state->id;
        if (isAncestorOrSelf(op.node, parent_id)) {
          fail(commit, index, Drop::CYCLE, op.node);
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
          fail(commit, index, why, op.node);
          ok = false;
          break;
        }
        if (op.node == kRootId) {
          fail(commit, index, Drop::ROOT, op.node);
          ok = false;
          break;
        }
        if (op.kind == Op::Kind::PLACE) {
          node->position = { clamp(op.position.row, -kPlaceLimit, kPlaceLimit), clamp(op.position.col, -kPlaceLimit, kPlaceLimit) };
        } else if (op.kind == Op::Kind::RESIZE) {
          node->size = { clamp(op.size.rows, 0, kSizeLimit), clamp(op.size.cols, 0, kSizeLimit) };
          refreshSnapshot(*node, false);
        } else if (op.kind == Op::Kind::SHOW) {
          if (node->shown != op.flag) {
            node->shown = op.flag;
            auto parent = table.find(node->parent);
            refreshAllowed(op.node, parent != table.end() && parent->second.state->allowed.load());
          }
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
          // A writer's publish, accepted at the call, for a node that has since died: the reading is moot.
          if (op.kind == Op::Kind::CONTENT && op.publish != 0 && why == Drop::DEAD_NODE) {
            publish_dropped.fetch_add(1);
            ok = false;
            break;
          }
          fail(commit, index, why, op.node);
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
            node->content = op.content;  // kept in the op too: the log shows what was applied
            if (op.publish > node->state->applied_published) node->state->applied_published = op.publish;
            if (op.by_application) {
              // Set by the application: what was published is gone, so there is nothing waiting for a frame.
              node->state->fresh.store(true);
              if (node->state->published.load() == node->state->applied_published) node->state->unconsumed.store(false);
            }
            break;
        }
        break;
      }
      case Op::Kind::DISPLAY: {
        const bool same = display.size == op.display.size && display.cell_width == op.display.cell_width && display.cell_height == op.display.cell_height &&
                          display.scale == op.display.scale && display.hdr == op.display.hdr && display.style == op.display.style;
        display = op.display;
        auto root_it = table.find(kRootId);
        if (root_it != table.end()) root_it->second.size = display.size;
        if (!same) {
          for (auto & [id, node] : table) refreshSnapshot(node, false);
        }
        break;
      }
    }
    if (ok) applied.fetch_add(1);
  }
  if (log) log(commit);
}

void Core::shutdown() {
  {
    std::lock_guard<std::mutex> lock(queue_mutex);
    gone = true;
    for (Commit & commit : queue) {
      for (Op & op : commit.ops) {
        if (op.kind == Op::Kind::CREATE && op.state) op.state->closed.store(true);
      }
    }
    queue.clear();
    last_touch.clear();
  }
  for (auto & [id, node] : table) {
    node.state->closed.store(true);
    node.state->allowed.store(false);
  }
  table.clear();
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

void Owner::drain() { core_->drain(); }

void Owner::consume(const Node & node) {
  if (!node.state_ || node.state_->owner != core_.get()) return;
  NodeState & s = *node.state_;
  // Cleared only when everything published has been applied: more may be on its way in the queue.
  s.unconsumed.store(false);
  s.fresh.store(false);
  if (s.published.load() != s.applied_published) {
    s.unconsumed.store(true);
    s.fresh.store(true);
  }
  auto it = core_->table.find(node.id());
  if (it != core_->table.end() && std::holds_alternative<std::shared_ptr<const Image>>(it->second.content) && std::get<std::shared_ptr<const Image>>(it->second.content))
    s.taken.fetch_add(1);
}

void Owner::setFrameRequester(FrameRequester frames) {
  std::lock_guard<std::mutex> lock(core_->frames_mutex);
  core_->frames = std::move(frames);
}

void Owner::setPaused(const Node & node, bool paused) {
  if (!node.state_ || node.state_->owner != core_.get()) return;
  const bool was = node.state_->paused.exchange(paused);
  if (was && !paused) {
    auto it = core_->table.find(node.id());
    if (it != core_->table.end()) core_->refreshSnapshot(it->second, true);
  }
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
  c.publish_dropped = core_->publish_dropped.load();
  c.coalesced = core_->coalesced.load();
  return c;
}

Display Owner::display() const { return core_->display; }

size_t Owner::nodeCount() const { return core_->table.size(); }

size_t Owner::queued() const {
  std::lock_guard<std::mutex> lock(core_->queue_mutex);
  size_t live = 0;
  for (const Commit & commit : core_->queue) if (!commit.ops.empty()) live++;
  return live;
}

std::vector<NodeInfo> Owner::describe() const {
  std::vector<NodeInfo> out;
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
    out.push_back(std::move(info));
  }
  std::sort(out.begin(), out.end(), [](const NodeInfo & a, const NodeInfo & b) { return a.id < b.id; });
  return out;
}

void Owner::setLog(std::function<void(const Commit &)> log) { core_->log = std::move(log); }
void Owner::setFailureHandler(std::function<void(const Failure &)> handler) { core_->failure = std::move(handler); }

}  // namespace cellui::scene

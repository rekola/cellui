#include "TestFramework.h"

#include "scene/SceneCompositor.h"

#include <cellui/StyleProvider.h>
#include <cellui/scene/Scene.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <stdexcept>
#include <thread>

// The proof of the scene's design: several threads change one scene at random while a compositor loop drains and
// draws it, every frame is checked, and the commit log is replayed into a plain sequential model that must agree
// with the real tree after every drain. CELLUI_FUZZ_SEEDS (default 6) and CELLUI_FUZZ_ITERATIONS (default 1200,
// operations rounds for each thread) scale it; a failure prints the seed.

using namespace cellui;
using namespace cellui::scene;

namespace {

constexpr uint64_t kRoot = 1;
// The scene's own limits (Scene.cpp); the model must clamp as it does.
constexpr int kPlaceLimit = 1 << 20;
constexpr int kSizeLimit = 20000;

int clampTo(int value, int lo, int hi) { return std::max(lo, std::min(value, hi)); }

int envInt(const char * name, int fallback) {
  const char * text = std::getenv(name);
  return text && *text ? std::atoi(text) : fallback;
}

// The sequential model: a plain tree with no concurrency, brought up to date by replaying the commits the scene
// applied, in the order it applied them. It knows the rules, not the code.
class Model {
 public:
  struct Node {
    uint64_t parent = 0;
    std::vector<uint64_t> children;
    Position position;
    Size size;
    bool shown = true;
    int order = 0;
    uint64_t tag = 0;
    Effects effects;
    Scroll scroll;
    std::optional<Caret> caret;
    Content content;
  };

  explicit Model(uint64_t max_nodes) : max_nodes_(max_nodes) { table_[kRoot] = Node{}; }

  void replay(const Commit & commit) {
    for (const Op & op : commit.ops) apply(op);
  }

  const std::map<uint64_t, Node> & table() const { return table_; }
  Size display() const { return display_; }
  const Counters & counters() const { return counters_; }

  bool allowed(uint64_t id) const {
    for (uint64_t at = id; at != 0;) {
      auto it = table_.find(at);
      if (it == table_.end()) return false;
      if (!it->second.shown) return false;
      at = it->second.parent;
    }
    return true;
  }

  // What describe() should give.
  std::vector<NodeInfo> infos() const {
    std::vector<NodeInfo> out;
    for (const auto & [id, node] : table_) {
      NodeInfo info;
      info.id = id;
      info.parent = node.parent;
      info.children = node.children;
      info.position = node.position;
      info.size = node.size;
      info.shown = node.shown;
      info.allowed = allowed(id);
      info.order = node.order;
      info.tag = node.tag;
      info.effects = node.effects;
      info.scroll = node.scroll;
      info.caret = node.caret;
      info.content = node.content;
      out.push_back(std::move(info));
    }
    return out;
  }

 private:
  enum class Why { OK, DEAD, NOT_CREATED };

  Why lookup(uint64_t id) const {
    if (table_.count(id)) return Why::OK;
    return closed_.count(id) ? Why::DEAD : Why::NOT_CREATED;
  }

  void drop(Drop reason) { counters_.dropped[static_cast<size_t>(reason)]++; }
  static Drop plain(Why why) { return why == Why::DEAD ? Drop::DEAD_NODE : Drop::NOT_CREATED; }
  static Drop parentOf(Why why) { (void) why; return Drop::PARENT_DEAD; }

  void remove(uint64_t id) {
    const std::vector<uint64_t> children = table_.at(id).children;
    for (uint64_t child : children) remove(child);
    table_.erase(id);
    closed_.insert(id);
  }

  bool ancestorOrSelf(uint64_t candidate, uint64_t of) const {
    for (uint64_t at = of; at != 0;) {
      if (at == candidate) return true;
      auto it = table_.find(at);
      if (it == table_.end()) return false;
      at = it->second.parent;
    }
    return false;
  }

  void apply(const Op & op) {
    switch (op.kind) {
      case Op::Kind::CREATE: {
        if (table_.size() >= max_nodes_) {
          closed_.insert(op.node);
          drop(Drop::NODE_LIMIT);
          return;
        }
        if (lookup(op.parent) != Why::OK) {
          closed_.insert(op.node);
          drop(parentOf(lookup(op.parent)));
          return;
        }
        Node node;
        node.parent = op.parent;
        table_[op.parent].children.push_back(op.node);
        table_[op.node] = std::move(node);
        break;
      }
      case Op::Kind::DESTROY: {
        const Why why = lookup(op.node);
        if (why == Why::DEAD) break;  // gone already: nothing to do, and no drop
        if (why == Why::NOT_CREATED) {
          drop(Drop::NOT_CREATED);
          return;
        }
        if (op.node == kRoot) {
          drop(Drop::ROOT);
          return;
        }
        auto & siblings = table_.at(table_.at(op.node).parent).children;
        siblings.erase(std::remove(siblings.begin(), siblings.end(), op.node), siblings.end());
        remove(op.node);
        break;
      }
      case Op::Kind::REPARENT: {
        const Why why = lookup(op.node);
        if (why != Why::OK) {
          drop(plain(why));
          return;
        }
        if (op.node == kRoot) {
          drop(Drop::ROOT);
          return;
        }
        if (lookup(op.parent) != Why::OK) {
          drop(Drop::PARENT_DEAD);
          return;
        }
        if (ancestorOrSelf(op.node, op.parent)) {
          drop(Drop::CYCLE);
          return;
        }
        Node & node = table_.at(op.node);
        if (node.parent != op.parent) {
          auto & old = table_.at(node.parent).children;
          old.erase(std::remove(old.begin(), old.end(), op.node), old.end());
          node.parent = op.parent;
          table_.at(op.parent).children.push_back(op.node);
        }
        break;
      }
      case Op::Kind::PLACE:
      case Op::Kind::RESIZE:
      case Op::Kind::SHOW:
      case Op::Kind::ORDER: {
        const Why why = lookup(op.node);
        if (why != Why::OK) {
          drop(plain(why));
          return;
        }
        if (op.node == kRoot) {
          drop(Drop::ROOT);
          return;
        }
        Node & node = table_.at(op.node);
        if (op.kind == Op::Kind::PLACE) {
          node.position = {clampTo(op.position.row, -kPlaceLimit, kPlaceLimit), clampTo(op.position.col, -kPlaceLimit, kPlaceLimit)};
        } else if (op.kind == Op::Kind::RESIZE) {
          node.size = {clampTo(op.size.rows, 0, kSizeLimit), clampTo(op.size.cols, 0, kSizeLimit)};
        } else if (op.kind == Op::Kind::SHOW) {
          node.shown = op.flag;
        } else {
          node.order = op.order;
        }
        break;
      }
      case Op::Kind::EFFECTS:
      case Op::Kind::SCROLL:
      case Op::Kind::CARET:
      case Op::Kind::TAG:
      case Op::Kind::CONTENT: {
        const Why why = lookup(op.node);
        if (why != Why::OK) {
          // A publish accepted at the call, for a node that has since died, is moot, not a drop.
          if (op.kind == Op::Kind::CONTENT && op.publish != 0 && why == Why::DEAD) {
            counters_.publish_dropped++;
            return;
          }
          drop(plain(why));
          return;
        }
        Node & node = table_.at(op.node);
        if (op.kind == Op::Kind::EFFECTS) node.effects = op.effects;
        else if (op.kind == Op::Kind::SCROLL) node.scroll = op.scroll;
        else if (op.kind == Op::Kind::CARET) node.caret = op.caret;
        else if (op.kind == Op::Kind::TAG) node.tag = op.tag;
        else node.content = op.content;
        break;
      }
      case Op::Kind::DISPLAY:
        display_ = op.display.size;
        table_.at(kRoot).size = op.display.size;
        break;
    }
    counters_.applied++;
  }

  uint64_t max_nodes_;
  std::map<uint64_t, Node> table_;
  std::set<uint64_t> closed_;  // ids that were created and removed, or whose create was dropped
  Size display_;
  Counters counters_;
};

bool sameContent(const Content & a, const Content & b) {
  if (a.index() != b.index()) return false;
  if (const auto * grid = std::get_if<std::shared_ptr<const CellGrid>>(&a)) return *grid == std::get<std::shared_ptr<const CellGrid>>(b);
  if (const auto * image = std::get_if<std::shared_ptr<const Image>>(&a)) return *image == std::get<std::shared_ptr<const Image>>(b);
  return true;
}

// The fields the fuzz sets are the ones that are compared.
bool sameEffectsUsed(const Effects & a, const Effects & b) {
  return a.elevation == b.elevation && a.hit == b.hit && a.label == b.label && a.scrim == b.scrim && a.casts_shadow == b.casts_shadow && a.writer == b.writer &&
         a.mouse_cursor == b.mouse_cursor;
}

struct Problems {
  std::mutex mutex;
  std::vector<std::string> list;
  void add(const std::string & what) {
    std::lock_guard<std::mutex> lock(mutex);
    if (list.size() < 20) list.push_back(what);
  }
  bool empty() {
    std::lock_guard<std::mutex> lock(mutex);
    return list.empty();
  }
  void report(const char * where, unsigned seed) {
    std::lock_guard<std::mutex> lock(mutex);
    for (const std::string & line : list) std::fprintf(stderr, "  scene fuzz (%s, seed %u): %s\n", where, seed, line.c_str());
  }
};

std::shared_ptr<const CellGrid> randomGrid(std::mt19937 & rng) {
  try {
    if (rng() % 200 == 0) return CellGrid::make(INT_MAX, INT_MAX, {});  // refused before it allocates
    const int rows = static_cast<int>(rng() % 6) - 1, cols = static_cast<int>(rng() % 6) - 1;
    const size_t have = static_cast<size_t>(rng() % 12);  // not the right number of cells
    return CellGrid::make(rows, cols, std::vector<CellBuffer::Cell>(have));
  } catch (const std::length_error &) {
    return nullptr;
  }
}

int extreme(std::mt19937 & rng) {
  switch (rng() % 8) {
    case 0: return INT_MIN;
    case 1: return INT_MAX;
    case 2: return -(1 << 21);
    case 3: return 1 << 21;
    default: return static_cast<int>(rng() % 120) - 30;
  }
}

struct Run {
  unsigned seed = 0;
  int threads = 6;
  int iterations = 1200;
  uint64_t max_nodes = 300;
  bool strict = false;
  bool compositor_thread = false;  // the compositor loop on a thread of its own, not the caller's
  bool destroy_scene_early = false;

  std::unique_ptr<Owner> owner;
  Node root;
  Problems problems;
  std::mutex pool_mutex;
  std::vector<Node> pool;
  std::atomic<uint64_t> ops_committed{0};  // operations in commits that took a sequence number
  std::atomic<bool> workers_done{false};
  std::atomic<uint64_t> frames{0};
  std::vector<Failure> failures;
};

void worker(Run & run, int index) {
  std::mt19937 rng(run.seed * 7919u + static_cast<unsigned>(index) * 104729u + 1u);
  std::optional<StrictScope> strict;
  if (run.strict) strict.emplace();
  uint64_t ops_mine = 0;
  auto pick = [&](const std::vector<Node> & local) -> Node {
    const unsigned roll = static_cast<unsigned>(rng() % 40);
    if (roll == 0) return Node{};
    if (roll < 3) return run.root;
    if (!local.empty() && roll < 12) return local[rng() % local.size()];
    std::lock_guard<std::mutex> lock(run.pool_mutex);
    if (run.pool.empty()) return run.root;
    const size_t at = rng() % run.pool.size();
    Node chosen = run.pool[at];
    // Mostly the living, so the operations do something; the dead and the unborn stay in the mix.
    if (!chosen.alive() && rng() % 4 != 0 && run.pool.size() > 1) {
      run.pool[at] = run.pool.back();
      run.pool.pop_back();
    }
    return chosen;
  };
  for (int round = 0; round < run.iterations; round++) {
    const bool will_commit = rng() % 6 != 0;
    auto tx = run.root.begin();
    std::vector<Node> local;  // created by this transaction
    uint64_t ops = 0;
    uint64_t accepted_publishes = 0;
    for (int k = 0, n = 1 + static_cast<int>(rng() % 6); k < n; k++) {
      Node target = pick(local);
      const bool real = static_cast<bool>(target);
      switch (rng() % 15) {
        case 0:
        case 1: {
          Node made = tx.create(target);
          ops++;
          local.push_back(made);
          if (will_commit) {
            // Visible to the other threads before its commit: they may use it before its create is applied.
            std::lock_guard<std::mutex> lock(run.pool_mutex);
            run.pool.push_back(made);
          }
          break;
        }
        case 2:
          if (rng() % 3 == 0) {
            tx.destroy(target);
            ops += real;
          }
          break;
        case 3:
          tx.reparent(target, pick(local));
          ops += real;
          break;
        case 4:
          tx.place(target, {extreme(rng), extreme(rng)});
          ops += real;
          break;
        case 5:
          tx.resize(target, {extreme(rng), extreme(rng)});
          ops += real;
          break;
        case 6:
          tx.show(target, rng() % 3 != 0);
          ops += real;
          break;
        case 7:
          tx.order(target, static_cast<int>(rng() % 5) - 2);
          ops += real;
          break;
        case 8: {
          Effects effects;
          effects.elevation = static_cast<float>(rng() % 4);
          effects.hit = rng() % 2 == 0;
          effects.scrim = rng() % 7 == 0;
          effects.writer = rng() % 3 == 0;
          effects.casts_shadow = rng() % 3 != 0;
          effects.label = rng() % 3 == 0 ? "" : "n" + std::to_string(rng() % 5);
          tx.effects(target, effects);
          ops += real;
          break;
        }
        case 9:
          tx.scroll(target, {static_cast<double>(rng() % 4) / 3.0, 0.0});
          ops += real;
          break;
        case 10:
          tx.caret(target, rng() % 2 ? std::optional<Caret>(Caret{static_cast<int>(rng() % 5), static_cast<int>(rng() % 5), CaretShape::BAR}) : std::nullopt);
          ops += real;
          break;
        case 11:
          tx.tag(target, 1 + rng() % 6);
          ops += real;
          break;
        case 12:
          if (auto grid = randomGrid(rng)) tx.content(target, Content(grid));
          else tx.content(target, Content{});
          ops += real;
          break;
        default:
          // A writer's publish, which is its own commit.
          if (real) {
            Publisher publisher = target.publisher();
            (void) publisher.snapshot();
            (void) publisher.wanted();
            if (auto grid = randomGrid(rng)) accepted_publishes += publisher.publish(Content(grid)) ? 1u : 0u;
          }
          break;
      }
      if (rng() % 16 == 0) {
        (void) target.alive();
        (void) target.snapshot();
      }
    }
    if (will_commit) {
      if (tx.commit() != 0) ops_mine += ops;
    }
    // else the transaction is dropped uncommitted: nothing of it is applied, and its nodes were never shown to the others.
    ops_mine += accepted_publishes;
    if (rng() % 8 == 0) std::this_thread::sleep_for(std::chrono::microseconds(50 + rng() % 400));
  }
  run.ops_committed.fetch_add(ops_mine);
}

// The model against the real tree, field by field.
void compare(Run & run, const Model & model, const std::vector<NodeInfo> & real, const char * when) {
  const std::vector<NodeInfo> expected = model.infos();
  std::map<uint64_t, const NodeInfo *> by_id;
  for (const NodeInfo & info : real) by_id[info.id] = &info;
  if (by_id.size() != real.size()) run.problems.add(std::string(when) + ": a node twice in describe()");
  if (by_id.size() != expected.size()) {
    run.problems.add(std::string(when) + ": " + std::to_string(by_id.size()) + " nodes, the model has " + std::to_string(expected.size()));
    return;
  }
  for (const NodeInfo & want : expected) {
    auto it = by_id.find(want.id);
    if (it == by_id.end()) {
      run.problems.add(std::string(when) + ": node " + std::to_string(want.id) + " missing");
      continue;
    }
    const NodeInfo & got = *it->second;
    auto bad = [&](const char * field) { run.problems.add(std::string(when) + ": node " + std::to_string(want.id) + " differs in " + field); };
    if (got.parent != want.parent) bad("parent");
    if (got.children != want.children) bad("children");
    if (!(got.position == want.position)) bad("position");
    if (!(got.size == want.size)) bad("size");
    if (got.shown != want.shown) bad("shown");
    if (got.allowed != want.allowed) bad("allowed");
    if (got.order != want.order) bad("order");
    if (got.tag != want.tag) bad("tag");
    if (!sameEffectsUsed(got.effects, want.effects)) bad("effects");
    if (!(got.scroll == want.scroll)) bad("scroll");
    if (got.caret.has_value() != want.caret.has_value() || (got.caret && !(*got.caret == *want.caret))) bad("caret");
    if (!sameContent(got.content, want.content)) bad("content");
  }
}

// What a frame must satisfy whatever the tree holds.
void validate(Run & run, const std::vector<NodeInfo> & nodes, const SceneFrame & frame, const Display & display, size_t node_count) {
  if (nodes.size() != node_count) run.problems.add("describe() and nodeCount() differ");
  if (nodes.size() > run.max_nodes) run.problems.add("more nodes than the limit");
  std::map<uint64_t, const NodeInfo *> by_id;
  for (const NodeInfo & info : nodes) by_id[info.id] = &info;
  std::set<uint64_t> hit_tags;
  for (const NodeInfo & info : nodes) {
    if (info.id == kRoot) {
      if (info.parent != 0) run.problems.add("the root has a parent");
    } else {
      auto parent = by_id.find(info.parent);
      if (parent == by_id.end()) {
        run.problems.add("a node whose parent is gone");
      } else if (std::find(parent->second->children.begin(), parent->second->children.end(), info.id) == parent->second->children.end()) {
        run.problems.add("a parent that does not list its child");
      }
      // Acyclic: walking up reaches the root in at most as many steps as there are nodes.
      uint64_t at = info.id;
      size_t steps = 0;
      while (at != kRoot && steps <= nodes.size()) {
        auto up = by_id.find(at);
        if (up == by_id.end()) break;
        at = up->second->parent;
        steps++;
      }
      if (at != kRoot) run.problems.add("a node that does not reach the root (a cycle)");
    }
    if (info.effects.hit) hit_tags.insert(info.tag);
  }
  if (frame.cells.rows() != display.size.rows || frame.cells.cols() != display.size.cols) run.problems.add("the frame is not the screen's size");
  for (const SceneFrame::Hit & hit : frame.hits) {
    if (!hit_tags.count(hit.tag)) run.problems.add("a hit area from no live node");
  }
}

// Drains, draws and checks until the workers are done, then once more with nothing in flight.
void compositorLoop(Run & run, Model & model) {
  SceneCompositor compositor;
  std::mt19937 rng(run.seed + 99u);
  auto check = [&](bool last) {
    std::vector<NodeInfo> real = run.owner->describe();
    const Display display = run.owner->display();
    SceneFrame frame = compositor.compose(real, display);
    run.frames++;
    validate(run, real, frame, display, run.owner->nodeCount());
    compare(run, model, real, last ? "at the end" : "after a drain");
    if (last || run.frames % 4 == 0) {
      // The same tree composes to the same frame.
      SceneCompositor again;
      SceneFrame expected = again.compose(model.infos(), display);
      bool same = expected.cells.rows() == frame.cells.rows() && expected.cells.cols() == frame.cells.cols() && expected.hits.size() == frame.hits.size() &&
                  expected.elevations.size() == frame.elevations.size() && expected.layers.size() == frame.layers.size();
      for (int r = 0; same && r < frame.cells.rows(); r++) {
        for (int c = 0; same && c < frame.cells.cols(); c++) same = frame.cells.at(r, c) == expected.cells.at(r, c);
      }
      if (!same) run.problems.add("the model composes to another frame");
    }
  };
  while (!run.workers_done.load()) {
    if (rng() % 24 == 0) {
      // The screen changes too.
      Display display;
      display.size = {static_cast<int>(8 + rng() % 40), static_cast<int>(10 + rng() % 90)};
      display.cell_width = 8;
      display.cell_height = 16;
      auto tx = run.owner->begin();
      tx.display(display);
      if (tx.commit(false) != 0) run.ops_committed.fetch_add(1);
    }
    run.owner->drain();
    check(false);
    // Frames at random intervals, none for a while during a burst.
    const unsigned roll = static_cast<unsigned>(rng() % 10);
    if (roll == 0) std::this_thread::sleep_for(std::chrono::milliseconds(3));
    else if (roll < 5) std::this_thread::sleep_for(std::chrono::microseconds(rng() % 400));
  }
}

void runOnce(unsigned seed, bool strict, bool compositor_thread) {
  Run run;
  run.seed = seed;
  run.strict = strict;
  run.compositor_thread = compositor_thread;
  run.threads = 4 + static_cast<int>(seed % 4);
  run.iterations = envInt("CELLUI_FUZZ_ITERATIONS", 1200);
  SceneOptions options;
  options.max_nodes = run.max_nodes;
  run.owner = std::make_unique<Owner>(makeScene(options));
  run.root = run.owner->root();
  run.pool.push_back(run.root);
  Model model(run.max_nodes);
  run.owner->setLog([&model](const Commit & commit) { model.replay(commit); });
  if (strict) {
    run.owner->setFailureHandler([&run](const Failure & failure) { run.failures.push_back(failure); });
  }
  {
    auto tx = run.owner->begin();
    Display display;
    display.size = {24, 80};
    display.cell_width = 8;
    display.cell_height = 16;
    tx.display(display);
    tx.commit(false);
    run.ops_committed.fetch_add(1);
  }

  std::vector<std::thread> workers;
  for (int t = 0; t < run.threads; t++) workers.emplace_back(worker, std::ref(run), t);
  // The compositor loop runs while the workers do: on this thread, or on one of its own.
  std::thread joiner([&] {
    for (std::thread & worker_thread : workers) worker_thread.join();
    run.workers_done.store(true);
  });
  std::thread loop;
  if (compositor_thread) {
    loop = std::thread([&] { compositorLoop(run, model); });
    loop.join();
  } else {
    compositorLoop(run, model);
  }
  joiner.join();

  // Nothing in flight: one more drain, and the whole accounting.
  run.owner->drain();
  {
    SceneCompositor compositor;
    std::vector<NodeInfo> real = run.owner->describe();
    const Display display = run.owner->display();
    SceneFrame frame = compositor.compose(real, display);
    validate(run, real, frame, display, run.owner->nodeCount());
    compare(run, model, real, "at the end");
    SceneCompositor again;
    SceneFrame expected = again.compose(model.infos(), display);
    bool same = expected.cells.rows() == frame.cells.rows() && expected.cells.cols() == frame.cells.cols() && expected.hits.size() == frame.hits.size();
    for (int r = 0; same && r < frame.cells.rows(); r++) {
      for (int c = 0; same && c < frame.cells.cols(); c++) same = frame.cells.at(r, c) == expected.cells.at(r, c);
    }
    if (!same) run.problems.add("the final frame differs from the model's");
  }
  const Counters real = run.owner->counters();
  const Counters & want = model.counters();
  if (real.applied != want.applied) run.problems.add("applied " + std::to_string(real.applied) + ", the model " + std::to_string(want.applied));
  for (size_t i = 0; i < static_cast<size_t>(Drop::COUNT); i++) {
    if (real.dropped[i] != want.dropped[i])
      run.problems.add(std::string("dropped (") + dropName(static_cast<Drop>(i)) + ") " + std::to_string(real.dropped[i]) + ", the model " + std::to_string(want.dropped[i]));
  }
  if (real.publish_dropped != want.publish_dropped) run.problems.add("publish_dropped differs from the model");
  // Every operation committed was applied, dropped for a reason, or coalesced.
  const uint64_t accounted = real.applied + real.total_dropped() + real.publish_dropped + real.coalesced;
  if (accounted != run.ops_committed.load())
    run.problems.add("operations committed " + std::to_string(run.ops_committed.load()) + ", applied+dropped+coalesced " + std::to_string(accounted));
  if (strict) {
    // The failure handler was called exactly for the dropped operations, each with its reason and a node.
    uint64_t by_reason[static_cast<size_t>(Drop::COUNT)] = {};
    for (const Failure & failure : run.failures) {
      by_reason[static_cast<size_t>(failure.reason)]++;
      if (failure.node == 0 && failure.reason != Drop::PARENT_DEAD) run.problems.add("a failure with no node");
      if (failure.sequence == 0) run.problems.add("a failure with no sequence");
    }
    for (size_t i = 0; i < static_cast<size_t>(Drop::COUNT); i++) {
      if (by_reason[i] != real.dropped[i]) run.problems.add(std::string("strict failures for ") + dropName(static_cast<Drop>(i)) + ": " + std::to_string(by_reason[i]) + ", dropped " + std::to_string(real.dropped[i]));
    }
  }
  if (!run.problems.empty()) run.problems.report(strict ? "strict" : compositor_thread ? "compositor thread" : "ui thread", seed);
  CHECK(run.problems.empty());
  if (std::getenv("CELLUI_FUZZ_VERBOSE")) {
    std::fprintf(stderr, "seed %u: applied %llu dropped %llu publish_dropped %llu coalesced %llu committed %llu frames %llu\n", seed, (unsigned long long) real.applied,
                 (unsigned long long) real.total_dropped(), (unsigned long long) real.publish_dropped, (unsigned long long) real.coalesced,
                 (unsigned long long) run.ops_committed.load(), (unsigned long long) run.frames.load());
  }
  CHECK(real.applied > 0);
}

}  // namespace

TEST(scene_fuzz_threads_against_the_sequential_model_with_the_compositor_on_the_calling_thread) {
  const int seeds = envInt("CELLUI_FUZZ_SEEDS", 6);
  for (int s = 0; s < seeds; s++) runOnce(static_cast<unsigned>(s) + 1u, false, false);
}

TEST(scene_fuzz_threads_against_the_sequential_model_with_the_compositor_on_a_thread_of_its_own) {
  const int seeds = envInt("CELLUI_FUZZ_SEEDS", 6);
  for (int s = 0; s < seeds; s++) runOnce(static_cast<unsigned>(s) + 101u, false, true);
}

TEST(scene_fuzz_strict_threads_are_told_of_exactly_the_operations_that_were_dropped) {
  const int seeds = envInt("CELLUI_FUZZ_SEEDS", 6);
  for (int s = 0; s < seeds; s++) runOnce(static_cast<unsigned>(s) + 201u, true, s % 2 == 1);
}

TEST(scene_fuzz_the_scene_destroyed_while_threads_hold_handles_and_a_transaction_is_open) {
  const int seeds = envInt("CELLUI_FUZZ_SEEDS", 6);
  for (int s = 0; s < seeds; s++) {
    Run run;
    run.seed = static_cast<unsigned>(s) + 301u;
    run.iterations = envInt("CELLUI_FUZZ_ITERATIONS", 1200);
    SceneOptions options;
    options.max_nodes = run.max_nodes;
    run.owner = std::make_unique<Owner>(makeScene(options));
    run.root = run.owner->root();
    run.pool.push_back(run.root);
    std::vector<std::thread> workers;
    for (int t = 0; t < 5; t++) workers.emplace_back(worker, std::ref(run), t);
    for (int i = 0; i < 40; i++) {
      run.owner->drain();
      std::this_thread::sleep_for(std::chrono::microseconds(300));
    }
    // The scene goes while the threads go on: every handle is dead, nothing crashes, a commit takes no sequence.
    run.owner.reset();
    for (std::thread & thread : workers) thread.join();
    CHECK(!run.root.alive());
    std::lock_guard<std::mutex> lock(run.pool_mutex);
    for (const Node & node : run.pool) CHECK(!node.alive());
    auto tx = run.root.begin();
    tx.place(run.root, {1, 1});
    CHECK(tx.commit() == 0);
  }
}

TEST(a_publisher_used_before_its_create_is_applied_is_refused_and_works_after) {
  Owner owner = makeScene();
  Node root = owner.root();
  {
    auto tx = owner.begin();
    Display display;
    display.size = {24, 80};
    display.cell_width = 8;
    display.cell_height = 16;
    tx.display(display);
    tx.commit();
    owner.drain();
  }
  for (int attempt = 0; attempt < 20; attempt++) {
    auto tx = root.begin();
    Node node = tx.create(root);
    tx.resize(node, {3, 10});
    Publisher publisher = node.publisher();
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> bad{0}, rounds{0};
    std::thread user([&] {
      auto grid = CellGrid::make(1, 1, std::vector<CellBuffer::Cell>(1));
      while (!stop.load()) {
        // While the compositor is held back the create is not applied: no snapshot, nothing
        // wanted, a publish refused.
        const bool held = true;
        const bool snap = publisher.snapshot() != nullptr;
        const bool want = publisher.wanted();
        const bool took = publisher.publish(Content(grid));
        if (held && (snap || want || took)) bad++;
        rounds++;
      }
    });
    // The user thread has run at least a few rounds (a loaded machine may start it late) before the commit.
    for (int wait = 0; wait < 2000 && rounds.load() < 3; wait++) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    tx.commit();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));  // committed, queued, still not applied
    stop.store(true);
    user.join();
    owner.drain();
    CHECK(bad.load() == 0);
    CHECK(rounds.load() > 0);
    CHECK(publisher.snapshot() != nullptr);
    CHECK(publisher.wanted());
    CHECK(publisher.publish(Content(CellGrid::make(1, 1, std::vector<CellBuffer::Cell>(1)))));
    owner.drain();
    CHECK(publisher.published() == 1);
    auto cleanup = root.begin();
    cleanup.destroy(node);
    cleanup.commit();
    owner.drain();
    CHECK(!publisher.alive());
  }
}

TEST(a_writer_that_ignores_wanted_under_a_frame_cap_cannot_grow_the_queue_or_the_grids_alive) {
  Owner owner = makeScene();
  Node root = owner.root();
  {
    auto tx = owner.begin();
    Display display;
    display.size = {24, 80};
    display.cell_width = 8;
    display.cell_height = 16;
    tx.display(display);
    tx.commit();
    owner.drain();
  }
  // Two nodes: a writer that ignores wanted(), and one that respects it.
  auto tx = root.begin();
  Node flat_out = tx.create(root), polite = tx.create(root);
  tx.resize(flat_out, {3, 10});
  tx.resize(polite, {3, 10});
  tx.commit();
  owner.drain();
  std::atomic<uint64_t> contents_applied_flat{0}, contents_applied_polite{0};
  owner.setLog([&](const Commit & commit) {
    for (const Op & op : commit.ops) {
      if (op.kind != Op::Kind::CONTENT) continue;
      if (op.node == flat_out.id()) contents_applied_flat++;
      if (op.node == polite.id()) contents_applied_polite++;
    }
  });

  std::atomic<bool> stop{false};
  std::atomic<uint64_t> flat_published{0}, polite_published{0};
  std::mutex weak_mutex;
  std::vector<std::weak_ptr<const CellGrid>> made;
  std::thread flat([&] {
    while (!stop.load()) {
      auto grid = CellGrid::make(2, 2, std::vector<CellBuffer::Cell>(4));
      if (flat_out.publisher().publish(Content(grid))) flat_published++;
      std::lock_guard<std::mutex> lock(weak_mutex);
      made.push_back(grid);
    }
  });
  std::thread respectful([&] {
    auto publisher = polite.publisher();
    while (!stop.load()) {
      if (publisher.wanted()) {
        if (publisher.publish(Content(CellGrid::make(2, 2, std::vector<CellBuffer::Cell>(4))))) polite_published++;
      }
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
  });
  // A 15 Hz frame cap: each frame drains and the frame takes what the nodes hold.
  constexpr int kFrames = 12;
  size_t max_alive = 0, max_queued = 0;
  for (int frame = 0; frame < kFrames; frame++) {
    std::this_thread::sleep_for(std::chrono::milliseconds(66));
    max_queued = std::max(max_queued, owner.queued());
    owner.drain();
    owner.consume(flat_out);
    owner.consume(polite);
    size_t alive = 0;
    {
      std::lock_guard<std::mutex> lock(weak_mutex);
      for (const auto & weak : made) alive += weak.expired() ? 0u : 1u;
      // What is gone is forgotten, so the list does not grow without bound.
      made.erase(std::remove_if(made.begin(), made.end(), [](const auto & weak) { return weak.expired(); }), made.end());
    }
    max_alive = std::max(max_alive, alive);
  }
  stop.store(true);
  flat.join();
  respectful.join();
  owner.drain();
  // Pure-content commits coalesce in the queue: at most one is applied for a node by each drain.
  CHECK(contents_applied_flat.load() <= static_cast<uint64_t>(kFrames) + 1);
  CHECK(flat_published.load() > contents_applied_flat.load() * 10);  // it really did publish flat out
  CHECK(owner.counters().coalesced > 0);
  // The queue held a bounded number of commits for it, however fast it published.
  CHECK(max_queued <= 8);
  // Grids alive: the queue's one, the node's, the frame's and the writer's current one; not one per publish.
  CHECK(max_alive <= 8);
  // The respectful writer drew about once for each frame shown.
  CHECK(polite_published.load() <= static_cast<uint64_t>(kFrames) + 2);
  CHECK(polite_published.load() >= 1);
}

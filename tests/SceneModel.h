#pragma once

#include <cellui/scene/Scene.h>

#include <algorithm>
#include <map>
#include <set>
#include <vector>

// The sequential model of the scene: a plain tree with no concurrency, brought up to date by replaying the commits
// the scene applied (Owner::setLog()). Shared by the fuzz and by the tests that replay a real UI's log.

namespace {

using namespace cellui;
using namespace cellui::scene;

constexpr uint64_t kRoot = 1;
// The scene's own limits (Scene.cpp); the model must clamp as it does.
constexpr int kPlaceLimit = 1 << 20;
constexpr int kSizeLimit = 20000;

int clampTo(int value, int lo, int hi) { return std::max(lo, std::min(value, hi)); }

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

  // Starts from a scene that already has nodes (a log attached late): the model is what describe() says.
  void seed(const std::vector<NodeInfo> & nodes, Size display) {
    table_.clear();
    for (const NodeInfo & info : nodes) {
      Node node;
      node.parent = info.parent;
      node.children = info.children;
      node.position = info.position;
      node.size = info.size;
      node.shown = info.shown;
      node.order = info.order;
      node.tag = info.tag;
      node.effects = info.effects;
      node.scroll = info.scroll;
      node.caret = info.caret;
      node.content = info.content;
      table_[info.id] = std::move(node);
    }
    display_ = display;
  }

  // Commits, in any order of arrival, up to and including `sequence`. False when one of them is not there yet.
  bool replayUpTo(std::map<uint64_t, Commit> & commits, uint64_t sequence) {
    for (; replayed_ < sequence; replayed_++) {
      auto next = commits.find(replayed_ + 1);
      if (next == commits.end()) return false;
      replay(next->second);
      commits.erase(next);
    }
    return true;
  }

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
      case Op::Kind::NOTES: break;
    }
    counters_.applied++;
  }

  uint64_t max_nodes_;
  uint64_t replayed_ = 0;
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

}  // namespace

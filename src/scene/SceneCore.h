#pragma once

#include <cellui/scene/Scene.h>

#include <mutex>
#include <unordered_map>

namespace cellui::scene::detail {

// The record every handle to a node shares with the scene. The flags are atomics so that a writer's wanted()
// and publish() read nothing else: they are written under the scene's lock.
struct NodeState {
  NodeState(uint64_t node_id, const Core * owner_core) : id(node_id), owner(owner_core) { }

  const uint64_t id;
  const Core * const owner;  // identity only, never dereferenced here
  std::weak_ptr<Core> core;

  std::atomic<bool> ready{ false };  // the create has been applied and the first snapshot exists (set last)
  std::atomic<bool> closed{ false };  // the node is gone, or never will be
  std::atomic<bool> allowed{ false };  // shown, and every ancestor is
  std::atomic<bool> paused{ false };
  std::atomic<bool> pause_under_backdrop{ false };
  std::atomic<bool> unconsumed{ false };
  std::atomic<bool> fresh{ false };  // content changed (published, or set by the application) and no frame has taken it
  std::atomic<uint64_t> taken{ 0 };  // pictures a frame took
  std::atomic<bool> has_area{ false };  // an area to draw in, in pixels
  std::atomic<uint64_t> published{ 0 };  // accepted publishes

  std::mutex mutex;  // held for a pointer swap or copy
  std::shared_ptr<const NodeSnapshot> snapshot;

  // Under the scene's lock.
  uint64_t generation = 0;
  uint64_t taken_version = 0;  // of the last content a frame took
};

// A node as the scene holds it.
struct TreeNode {
  std::shared_ptr<NodeState> state;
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
  uint64_t content_version = 0;  // counts every content it was given
};

struct Core : std::enable_shared_from_this<Core> {
  explicit Core(SceneOptions options);

  // Everything below that is not atomic, held while a commit is applied or the nodes are copied and never while anything
  // is composed, waited for, freed or called back. The nodes' own mutexes are taken inside it.
  mutable std::mutex mutex;
  uint64_t next_sequence = 0;
  bool gone = false;  // the owner is gone
  std::unordered_map<uint64_t, TreeNode> table;
  std::shared_ptr<NodeState> root;
  Display display;
  std::shared_ptr<const FrameNotes> notes;
  std::function<void(const Failure &)> failure;

  std::atomic<uint64_t> next_id{ 2 };  // 1 is the root

  FrameRequester frames;  // under frames_mutex
  std::mutex frames_mutex;
  void requestFrame();
  const uint64_t max_nodes;

  std::atomic<uint64_t> applied{ 0 };
  std::atomic<uint64_t> dropped[static_cast<size_t>(Drop::COUNT)] = {};

  // Held while the log is called, so that none is running once setLog() has returned.
  std::recursive_mutex log_mutex;
  std::function<void(const Commit &)> log;
  std::atomic<bool> logging{ false };

  // What a commit put out of use, freed once the lock is let go, and the failures it has to report then.
  struct Leftovers {
    std::vector<TreeNode> nodes;
    std::vector<Content> contents;
    std::vector<std::shared_ptr<const StyleProvider>> styles;
    std::vector<std::shared_ptr<const FrameNotes>> notes;
    std::vector<Failure> failures;
  };

  // Applies the commit, whole, before another. 0: the scene is gone (nothing done).
  uint64_t commit(Commit commit);
  // Swaps a writer's content in. False when the node does not take any.
  bool publish(const std::shared_ptr<NodeState> & state, Content content);
  void retire(NodeState & state);
  void shutdown();

 private:
  void apply(Commit & commit, Leftovers & left);
  void report(const Commit & commit);
  void setContent(TreeNode & node, Content content, Leftovers & left);
  void show(uint64_t id, bool shown);

  TreeNode * find(const std::shared_ptr<NodeState> & state, Drop & why);
  void fail(const Commit & commit, size_t index, Drop reason, uint64_t node, Leftovers & left);
  void remove(uint64_t id, Leftovers & left);
  void refreshAllowed(uint64_t id, bool parent_allowed);
  bool isAncestorOrSelf(uint64_t candidate, uint64_t of) const;

 public:
  void refreshSnapshot(TreeNode & node, bool bump);
};

}  // namespace cellui::scene::detail

#pragma once

#include <cellui/scene/Scene.h>

#include <deque>
#include <mutex>
#include <unordered_map>

namespace cellui::scene::detail {

// The record every handle to a node shares with the compositor. The flags are atomics so that a writer's wanted()
// and publish() read nothing else: they are written by the compositor (and by publish() for `unconsumed`).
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

  // The compositor's only.
  uint64_t generation = 0;
  uint64_t applied_published = 0;
};

// A node as the compositor holds it.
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
};

struct Core : std::enable_shared_from_this<Core> {
  explicit Core(SceneOptions options);

  // The queue: one mutex, held for a counter, a map lookup and a deque append.
  std::mutex queue_mutex;
  std::deque<Commit> queue;
  uint64_t next_sequence = 0;
  std::unordered_map<uint64_t, uint64_t> last_touch;  // node id -> sequence of the last queued commit that names it
  size_t tombstones = 0;
  bool gone = false;  // the owner is gone
  std::atomic<uint64_t> next_id{ 2 };  // 1 is the root

  FrameRequester frames;  // under frames_mutex
  std::mutex frames_mutex;
  void requestFrame();
  uint64_t max_nodes;

  // Counters (written by the compositor, and `coalesced` under the queue's mutex).
  std::atomic<uint64_t> applied{ 0 };
  std::atomic<uint64_t> dropped[static_cast<size_t>(Drop::COUNT)] = {};
  std::atomic<uint64_t> publish_dropped{ 0 };
  std::atomic<uint64_t> coalesced{ 0 };

  // The compositor's side: touched only by the Owner's thread.
  std::unordered_map<uint64_t, TreeNode> table;
  std::shared_ptr<NodeState> root;
  Display display;
  std::function<void(const Commit &)> log;
  std::function<void(const Failure &)> failure;

  // Takes a sequence number and appends, coalescing a pure-content commit into the last one for its node. 0: the
  // scene is gone (nothing queued).
  uint64_t append(Commit commit);

  void drain();
  void apply(Commit & commit);
  void shutdown();

  TreeNode * find(const std::shared_ptr<NodeState> & state, Drop & why);
  void fail(Commit & commit, size_t index, Drop reason, uint64_t node);
  void remove(uint64_t id);
  void refreshAllowed(uint64_t id, bool parent_allowed);
  void refreshSnapshot(TreeNode & node, bool bump);
  bool isAncestorOrSelf(uint64_t candidate, uint64_t of) const;
};

}  // namespace cellui::scene::detail

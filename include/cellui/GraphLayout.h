#pragma once

#include <cellui/GraphTopology.h>

#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <span>
#include <vector>

namespace cellui {

// Where a node is, in the layout's own units: x to the right, y down, the same length either way.
struct GraphPoint {
  // Not a NaN: a program built with -ffast-math could not tell one from a place.
  static constexpr float kNowhere = std::numeric_limits<float>::max();
  float x = kNowhere, y = kNowhere;
  // Whether the node has been put anywhere yet.
  bool placed() const { return std::fabs(x) < kNowhere && std::fabs(y) < kNowhere; }
};

// Places the nodes of a graph, a round at a time: the interface a program adds a layout of its own through
// (Graph::setLayout()). It knows nothing of the widget, and of the thread it runs on it may assume only that its calls
// come one at a time. Only the units' proportions count: the view is fitted to whatever comes out.
//
// A layout that only puts nodes in their places (on a circle, at stored coordinates) does so in start() and says from
// the first step() that there is no more to do.
class GraphLayout {
 public:
  virtual ~GraphLayout() = default;
  // A graph to lay out, in place of any before it. `positions` has a point for each node: where it is already (kept from an
  // earlier topology), or not placed(). They may be changed here; every one must be placed when the first step() returns.
  virtual void start(std::shared_ptr<const GraphTopology> graph, std::span<GraphPoint> positions) = 0;
  // One round, on the same positions. False when the layout is done. When `cancelled` becomes true it returns as soon as it
  // can, the positions placed but otherwise as they happen to be; what it returns is then not looked at.
  virtual bool step(std::span<GraphPoint> positions, const std::atomic<bool> & cancelled) = 0;
};

// The layout there is without another: edges pull their ends together, a stronger edge harder, and nodes push each other
// away (Fruchterman and Reingold's forces), each round moving them less until they rest. The same graph always comes out the
// same: nodes start on a spiral in their order, not at random.
//
// In a graph of up to kExactNodes every node pushes every other. In a larger one only those near by do, found with a
// grid, a crowded cell pushing as one: a round is then O(nodes + edges), neighbourhoods come out right, and the
// graph does not unfold as a whole.
class SpringLayout : public GraphLayout {
 public:
  void start(std::shared_ptr<const GraphTopology> graph, std::span<GraphPoint> positions) override;
  bool step(std::span<GraphPoint> positions, const std::atomic<bool> & cancelled) override;

  static constexpr uint32_t kExactNodes = 512;

 private:
  bool repelAll(std::span<const GraphPoint> positions, const std::atomic<bool> & cancelled);
  bool repelNear(std::span<const GraphPoint> positions, const std::atomic<bool> & cancelled);

  std::shared_ptr<const GraphTopology> graph_;
  float reach_ = 0.0f;  // how far a node may move this round
  std::vector<GraphPoint> force_;
  // The grid of repelNear(): the nodes in the order of their cells, where each cell's start, and each cell's middle.
  std::vector<uint32_t> cell_first_, cell_nodes_, cell_of_;
  std::vector<GraphPoint> cell_middle_;
};

}  // namespace cellui

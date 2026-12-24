#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace cellui {

// An edge of a graph, by the indices of its two nodes. It has no direction.
struct GraphEdge {
  uint32_t from = 0, to = 0;
  bool operator==(const GraphEdge &) const = default;
};

// The nodes and edges of a graph, in flat arrays: a node is an index, 0 up to nodeCount(). Never changed once made, so
// any thread may read it for as long as it holds it; a graph that changes is a new topology. What a node is called and
// how it looks is the GraphModel's.
class GraphTopology {
 public:
  // A node at the other end of an edge, and which edge that is.
  struct Neighbour {
    uint32_t node = 0, edge = 0;
  };

  // `weights` says how strong each edge is, 0 to 1, or is empty for a graph whose edges are all alike. nullptr where an
  // edge names a node there is not, or the weights are not one for each edge, each from 0 to 1.
  static std::shared_ptr<const GraphTopology> make(uint32_t node_count, std::vector<GraphEdge> edges, std::vector<float> weights = {}) {
    if (!weights.empty() && weights.size() != edges.size()) return nullptr;
    for (const GraphEdge & e : edges) {
      if (e.from >= node_count || e.to >= node_count) return nullptr;
    }
    for (float w : weights) {
      if (!(w >= 0.0f && w <= 1.0f)) return nullptr;  // NaN too
    }
    return std::shared_ptr<const GraphTopology>(new GraphTopology(node_count, std::move(edges), std::move(weights)));
  }

  uint32_t nodeCount() const { return node_count_; }
  std::span<const GraphEdge> edges() const { return edges_; }
  // 1 where the graph has no weights.
  float weight(uint32_t edge) const { return weights_.empty() ? 1.0f : weights_[edge]; }
  // A node's edges, in the order given. An edge from a node to itself is there once.
  std::span<const Neighbour> neighbours(uint32_t node) const {
    return std::span<const Neighbour>(neighbours_).subspan(first_[node], first_[node + size_t{1}] - first_[node]);
  }
  uint32_t degree(uint32_t node) const { return static_cast<uint32_t>(first_[node + size_t{1}] - first_[node]); }

 private:
  GraphTopology(uint32_t node_count, std::vector<GraphEdge> edges, std::vector<float> weights)
    : node_count_(node_count), edges_(std::move(edges)), weights_(std::move(weights)), first_(size_t{node_count} + 1, 0) {
    for (const GraphEdge & e : edges_) {
      first_[e.from + size_t{1}]++;
      if (e.to != e.from) first_[e.to + size_t{1}]++;
    }
    for (size_t i = 1; i < first_.size(); i++) first_[i] += first_[i - 1];
    neighbours_.resize(first_.back());
    std::vector<size_t> next(first_.begin(), first_.end() - 1);
    for (size_t i = 0; i < edges_.size(); i++) {
      const GraphEdge & e = edges_[i];
      neighbours_[next[e.from]++] = {e.to, static_cast<uint32_t>(i)};
      if (e.to != e.from) neighbours_[next[e.to]++] = {e.from, static_cast<uint32_t>(i)};
    }
  }

  uint32_t node_count_;
  std::vector<GraphEdge> edges_;
  std::vector<float> weights_;
  std::vector<size_t> first_;  // where each node's neighbours start, and the end of the last one's
  std::vector<Neighbour> neighbours_;
};

}  // namespace cellui

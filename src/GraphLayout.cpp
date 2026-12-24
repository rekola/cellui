#include <cellui/GraphLayout.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace cellui {

namespace {

// Lengths are in units of the distance two joined nodes would rest at.
constexpr float kNear = 2.0f;        // how far a node pushes in a large graph, and the least size of a grid cell
constexpr uint32_t kCrowd = 32;      // a cell with more nodes than this pushes as one
constexpr float kGravity = 0.1f;    // toward the middle, so that parts with no edge between them stay in sight of each other
constexpr float kCooling = 0.96f;
constexpr float kAtRest = 0.01f;
constexpr float kGoldenAngle = 2.39996323f;
constexpr uint32_t kCheckEvery = 4096;  // nodes between two looks at `cancelled`

// A direction of the node's own, for two nodes in the same place.
GraphPoint direction(uint32_t node) {
  const float angle = std::fmod(static_cast<float>(node % 100000u) * kGoldenAngle, 6.2831853f);
  return {std::cos(angle), std::sin(angle)};
}

GraphPoint spiral(uint32_t node) {
  const GraphPoint d = direction(node);
  const float radius = std::sqrt(static_cast<float>(node) + 0.5f);
  return {d.x * radius, d.y * radius};
}

// The push `count` nodes at `other` give a node at `at`: 1 / distance each.
void push(GraphPoint & force, const GraphPoint & at, const GraphPoint & other, float count, uint32_t node) {
  float dx = at.x - other.x, dy = at.y - other.y;
  float squared = dx * dx + dy * dy;
  if (squared < 1e-6f) {
    const GraphPoint d = direction(node);
    dx = d.x * 1e-3f;
    dy = d.y * 1e-3f;
    squared = 1e-6f;
  }
  force.x += count * dx / squared;
  force.y += count * dy / squared;
}

}  // namespace

void SpringLayout::start(std::shared_ptr<const GraphTopology> graph, std::span<GraphPoint> positions) {
  graph_ = std::move(graph);
  const uint32_t n = graph_->nodeCount();
  uint32_t kept = 0;
  for (const GraphPoint & p : positions) kept += p.placed();
  // A new node starts beside a neighbour that has a place, so that the graph it joins hardly moves.
  if (kept > 0 && kept < n) {
    std::vector<uint32_t> added;
    for (uint32_t i = 0; i < n; i++) {
      if (!positions[i].placed()) added.push_back(i);
    }
    for (uint32_t i : added) {
      for (const auto & neighbour : graph_->neighbours(i)) {
        const GraphPoint & beside = positions[neighbour.node];
        if (!beside.placed()) continue;
        const GraphPoint d = direction(i);
        positions[i] = {beside.x + d.x, beside.y + d.y};
        break;
      }
    }
  }
  for (uint32_t i = 0; i < n; i++) {
    if (!positions[i].placed()) positions[i] = spiral(i);
  }
  reach_ = kept * 2 > n ? 0.5f : std::max(1.0f, std::sqrt(static_cast<float>(n)) * 0.1f);
}

bool SpringLayout::step(std::span<GraphPoint> positions, const std::atomic<bool> & cancelled) {
  if (!graph_ || graph_->nodeCount() < 2) return false;
  const uint32_t n = graph_->nodeCount();
  force_.assign(n, GraphPoint{0.0f, 0.0f});
  if (!(n <= kExactNodes ? repelAll(positions, cancelled) : repelNear(positions, cancelled))) return false;

  const auto edges = graph_->edges();
  for (size_t i = 0; i < edges.size(); i++) {
    if (i % kCheckEvery == 0 && cancelled.load(std::memory_order_relaxed)) return false;
    const auto [a, b] = edges[i];
    const float dx = positions[a].x - positions[b].x, dy = positions[a].y - positions[b].y;
    const float pull = std::sqrt(dx * dx + dy * dy) * graph_->weight(static_cast<uint32_t>(i));
    force_[a].x -= dx * pull;
    force_[a].y -= dy * pull;
    force_[b].x += dx * pull;
    force_[b].y += dy * pull;
  }

  double middle_x = 0, middle_y = 0;
  for (const GraphPoint & p : positions) {
    middle_x += static_cast<double>(p.x);
    middle_y += static_cast<double>(p.y);
  }
  const float mx = static_cast<float>(middle_x / n), my = static_cast<float>(middle_y / n);
  float furthest = 0.0f;
  for (uint32_t i = 0; i < n; i++) {
    const float fx = force_[i].x - (positions[i].x - mx) * kGravity, fy = force_[i].y - (positions[i].y - my) * kGravity;
    const float length = std::sqrt(fx * fx + fy * fy);
    if (!(length > 0.0f && length < std::numeric_limits<float>::max())) continue;
    const float moved = std::min(length, reach_);
    positions[i].x += fx / length * moved;
    positions[i].y += fy / length * moved;
    furthest = std::max(furthest, moved);
  }
  reach_ *= kCooling;
  return reach_ > kAtRest && furthest > kAtRest;
}

bool SpringLayout::repelAll(std::span<const GraphPoint> positions, const std::atomic<bool> & cancelled) {
  if (cancelled.load(std::memory_order_relaxed)) return false;
  for (uint32_t i = 0; i < positions.size(); i++) {
    for (uint32_t j = 0; j < positions.size(); j++) {
      if (i != j) push(force_[i], positions[i], positions[j], 1.0f, i);
    }
  }
  return true;
}

bool SpringLayout::repelNear(std::span<const GraphPoint> positions, const std::atomic<bool> & cancelled) {
  const uint32_t n = static_cast<uint32_t>(positions.size());
  float left = positions[0].x, right = left, top = positions[0].y, bottom = top;
  for (const GraphPoint & p : positions) {
    left = std::min(left, p.x);
    right = std::max(right, p.x);
    top = std::min(top, p.y);
    bottom = std::max(bottom, p.y);
  }
  // Never many more cells than nodes, however far out the outermost are.
  const float size = std::max(kNear, std::max(right - left, bottom - top) / std::ceil(std::sqrt(static_cast<float>(n))));
  const int cols = static_cast<int>((right - left) / size) + 1, rows = static_cast<int>((bottom - top) / size) + 1;
  const size_t cells = static_cast<size_t>(cols) * static_cast<size_t>(rows);

  cell_first_.assign(cells + 1, 0);
  cell_nodes_.resize(n);
  cell_of_.resize(n);
  cell_middle_.assign(cells, GraphPoint{0.0f, 0.0f});
  for (uint32_t i = 0; i < n; i++) {
    const int x = std::clamp(static_cast<int>((positions[i].x - left) / size), 0, cols - 1);
    const int y = std::clamp(static_cast<int>((positions[i].y - top) / size), 0, rows - 1);
    cell_of_[i] = static_cast<uint32_t>(y * cols + x);
    cell_first_[cell_of_[i] + size_t{1}]++;
    cell_middle_[cell_of_[i]].x += positions[i].x;
    cell_middle_[cell_of_[i]].y += positions[i].y;
  }
  for (size_t c = 0; c < cells; c++) {
    if (const uint32_t count = cell_first_[c + 1]) {
      cell_middle_[c].x /= static_cast<float>(count);
      cell_middle_[c].y /= static_cast<float>(count);
    }
    cell_first_[c + 1] += cell_first_[c];
  }
  std::vector<uint32_t> next(cell_first_.begin(), cell_first_.end() - 1);
  for (uint32_t i = 0; i < n; i++) cell_nodes_[next[cell_of_[i]]++] = i;

  for (uint32_t i = 0; i < n; i++) {
    if (i % kCheckEvery == 0 && cancelled.load(std::memory_order_relaxed)) return false;
    const int x = static_cast<int>(cell_of_[i]) % cols, y = static_cast<int>(cell_of_[i]) / cols;
    for (int cy = std::max(0, y - 1); cy <= std::min(rows - 1, y + 1); cy++) {
      for (int cx = std::max(0, x - 1); cx <= std::min(cols - 1, x + 1); cx++) {
        const size_t c = static_cast<size_t>(cy * cols + cx);
        const uint32_t first = cell_first_[c], end = cell_first_[c + 1];
        if (end - first > kCrowd) {
          push(force_[i], positions[i], cell_middle_[c], static_cast<float>(end - first), i);
          continue;
        }
        for (uint32_t k = first; k < end; k++) {
          if (cell_nodes_[k] != i) push(force_[i], positions[i], positions[cell_nodes_[k]], 1.0f, i);
        }
      }
    }
  }
  return true;
}

}  // namespace cellui

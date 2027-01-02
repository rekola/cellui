#pragma once

#include <cellui/Color.h>
#include <cellui/GraphLayout.h>
#include <cellui/Graphics.h>
#include <cellui/Picture.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

namespace cellui {

// A graph as it is to be drawn (Charts::drawGraph()): where each node is in the plane, in cells with fractions from its
// top-left corner, the middle of the first cell being (0.5, 0.5). Nodes may be outside what is drawn. Everything is a view
// of the caller's, read during the call.
struct GraphDrawing {
  const GraphTopology * topology = nullptr;
  std::span<const GraphPoint> positions;
  std::span<const Color> colors;  // each node's
  std::optional<uint32_t> cursor;
  std::optional<uint32_t> hovered{};  // the node under the pointer
  std::optional<uint32_t> pressed{};  // the node held down, over `hovered`
  // The nodes and edges to look at, in the order they are drawn: a caller that knows which can be in the part it asks for
  // saves a look at all of them.
  std::optional<std::span<const uint32_t>> nodes{}, edges{};
};

struct GraphLook {
  Color background;
  Color edge;            // an edge at its strongest: a weaker one is thinner in a picture, dimmer in cells
  Color cursor_edge;     // the edges of the node under the cursor, over the others
  Color cursor;          // the mark on that node
  // The background is left out, for what lies below the plane to show (glass: Plane::frostedPopups()). `background` is then
  // only what a weak edge fades toward.
  bool transparent = false;
  Color hovered{};  // the mark on the node under the pointer
  Color pressed{};  // and on one held down
};

namespace graph_image {

// The part of a line inside a width x height box from (0, 0). False when none is.
bool clipLine(float & x0, float & y0, float & x1, float & y1, float width, float height);

// How far from the background an edge of weight 0 to 1 is drawn, 0 to 1: the weakest still shows.
inline float edgeStrength(float weight) { return 0.3f + 0.7f * weight; }

// The radius of a node's disc in a picture, in pixels. The rings round it reach kRingReach further, times the display scale.
constexpr float kRingReach = 5.0f;
inline float nodeRadius(int cell_width, int cell_height) {
  return std::max(2.0f, 0.28f * static_cast<float>(std::min(cell_height, 2 * cell_width)));
}
// How far from its middle anything of a node is drawn, in pixels; an edge is thinner.
inline float markReach(int cell_width, int cell_height, float scale) { return nodeRadius(cell_width, cell_height) + kRingReach * std::max(1.0f, scale); }

// The part of the graph in `cols` x `rows` cells of cell_width x cell_height pixels from cell (row, col), as a recording: opaque unless the look is
// transparent. Pictures of parts side by side join as one. SDR: a graph has no light past white. Null where there is nothing to draw on.
std::shared_ptr<const Graphics> record(const GraphDrawing & graph, const GraphLook & look, int cols, int rows, int cell_width, int cell_height, float scale, int row = 0, int col = 0);
// record(), rasterised here.
Picture renderPicture(const GraphDrawing & graph, const GraphLook & look, int cols, int rows, int cell_width, int cell_height, float scale, int row = 0, int col = 0);

}  // namespace graph_image

}  // namespace cellui

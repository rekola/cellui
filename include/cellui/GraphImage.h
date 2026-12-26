#pragma once

#include <cellui/Color.h>
#include <cellui/GraphLayout.h>
#include <cellui/Picture.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>

namespace cellui {

// A graph as it is to be drawn (Charts::drawGraph()): where each node is in the plane, in cells with fractions from its
// top-left corner, the middle of the first cell being (0.5, 0.5). Nodes may be outside the plane. Everything is a view
// of the caller's, read during the call.
struct GraphDrawing {
  const GraphTopology * topology = nullptr;
  std::span<const GraphPoint> positions;
  std::span<const Color> colors;  // each node's
  std::optional<uint32_t> cursor;
  std::optional<uint32_t> hovered{};  // the node under the pointer
  std::optional<uint32_t> pressed{};  // the node held down, over `hovered`
  // The cells that are drawn, in the plane's own; with no rows, the plane's. A picture may be of more than the plane shows, to
  // be moved under it (Plane::moveImages()).
  int row = 0, col = 0, rows = 0, cols = 0;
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

// The graph as a picture of `cols` x `rows` cells of cell_width x cell_height pixels, opaque unless the look is transparent. 8-bit: a graph has no light
// past white. No pixels where canvas has no backend for them.
Picture renderPicture(const GraphDrawing & graph, const GraphLook & look, int cols, int rows, int cell_width, int cell_height, float scale);

}  // namespace graph_image

}  // namespace cellui

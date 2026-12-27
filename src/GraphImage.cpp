#include <cellui/GraphImage.h>

#include <cellui/StageStats.h>

#include "NativeContext.h"

#include <canvas/Context.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace cellui {

namespace graph_image {

bool clipLine(float & x0, float & y0, float & x1, float & y1, float width, float height) {
  if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1)) return false;
  // Liang and Barsky: the stretch of the line, from 0 to 1, that is on the inner side of all four edges.
  const float dx = x1 - x0, dy = y1 - y0;
  float from = 0.0f, to = 1.0f;
  for (const auto & [p, q] : {std::pair{-dx, x0}, std::pair{dx, width - x0}, std::pair{-dy, y0}, std::pair{dy, height - y0}}) {
    if (p == 0.0f) {
      if (q < 0.0f) return false;
      continue;
    }
    const float t = q / p;
    if (p < 0.0f) from = std::max(from, t);
    else to = std::min(to, t);
  }
  if (from > to) return false;
  x1 = x0 + to * dx;
  y1 = y0 + to * dy;
  x0 += from * dx;
  y0 += from * dy;
  return true;
}

namespace {

// How far outside a picture a line is cut, in pixels.
constexpr float kCutPast = 8192.0f;
// What is drawn round a picture and left out of it, in pixels: a rasteriser rounds a line where it crosses the edge of its surface.
constexpr unsigned kMargin = 16;

// The picture without its margin.
Picture withoutMargin(Picture picture) {
  if (picture.pixels.empty()) return picture;
  const size_t from = static_cast<size_t>(picture.width);
  picture.width -= 2 * static_cast<int>(kMargin);
  picture.height -= 2 * static_cast<int>(kMargin);
  const size_t width = static_cast<size_t>(picture.width), height = static_cast<size_t>(picture.height);
  for (size_t y = 0; y < height; y++) std::copy_n(picture.pixels.begin() + static_cast<std::ptrdiff_t>((y + kMargin) * from + kMargin), width, picture.pixels.begin() + static_cast<std::ptrdiff_t>(y * width));
  picture.pixels.resize(width * height);
  return picture;
}

canvas::Color toCanvas(const Color & c) { return canvas::Color(c.r(), c.g(), c.b(), 1.0f); }

}  // namespace

Picture renderPicture(const GraphDrawing & graph, const GraphLook & look, int cols, int rows, int cell_width, int cell_height, float scale, int row, int col) {
  StageTimer timer(Stage::PICTURE_RENDER);
  if (cols <= 0 || rows <= 0 || cell_width <= 0 || cell_height <= 0) return {};
  const unsigned width = static_cast<unsigned>(cols * cell_width) + 2 * kMargin, height = static_cast<unsigned>(rows * cell_height) + 2 * kMargin;
  auto drawn = nativeLinearContext(width, height, 1.0f, false);
  if (!drawn.context) return {};
  canvas::Context & ctx = *drawn.context;
  const float w = static_cast<float>(width), h = static_cast<float>(height), px = std::max(1.0f, scale);
  if (look.transparent) {
    ctx.clearRect(0, 0, w, h);
  } else {
    ctx.fillStyle = toCanvas(look.background);
    ctx.fillRect(0, 0, w, h);
  }
  if (!graph.topology) return withoutMargin(readPicture(drawn, width, height, 1.0f, look.transparent));

  // A node's middle, in the picture's pixels: a 256th of a pixel in the graph's own, so that it is the same place in every part drawn.
  auto place = [&](uint32_t node) {
    auto along = [](float at, int cell, int from) { return std::floor(at * static_cast<float>(cell) * 256.0f + 0.5f) / 256.0f - static_cast<float>(from * cell - static_cast<int>(kMargin)); };
    return GraphPoint{along(graph.positions[node].x, cell_width, col), along(graph.positions[node].y, cell_height, row)};
  };
  const auto edges = graph.topology->edges();
  auto stroke = [&](uint32_t index, const Color & color) {
    const GraphEdge & e = edges[index];
    if (e.from == e.to) return;
    const GraphPoint a = place(e.from), b = place(e.to);
    // Whether any of it is in the picture, and its ends if so: cut only far outside, since a rasteriser rounds the ends and a line cut at
    // the picture's edge would lie otherwise in each part.
    auto cut = [&](float past) -> std::optional<std::pair<GraphPoint, GraphPoint>> {
      float x0 = a.x + past, y0 = a.y + past, x1 = b.x + past, y1 = b.y + past;
      if (!clipLine(x0, y0, x1, y1, w + 2.0f * past, h + 2.0f * past)) return std::nullopt;
      return std::pair{GraphPoint{x0 - past, y0 - past}, GraphPoint{x1 - past, y1 - past}};
    };
    if (!cut(4.0f * px)) return;
    const auto ends = cut(kCutPast);
    if (!ends) return;
    const float weight = graph.topology->weight(index);
    ctx.strokeStyle = toCanvas(look.background.blend(edgeStrength(weight), color));
    ctx.lineWidth = (0.75f + 2.25f * weight) * px;
    ctx.beginPath().moveTo(ends->first.x, ends->first.y).lineTo(ends->second.x, ends->second.y);
    ctx.stroke();
  };
  const uint32_t edge_count = static_cast<uint32_t>(graph.edges ? graph.edges->size() : edges.size());
  for (uint32_t k = 0; k < edge_count; k++) {
    const uint32_t i = graph.edges ? (*graph.edges)[k] : k;
    if (!graph.cursor || (edges[i].from != *graph.cursor && edges[i].to != *graph.cursor)) stroke(i, look.edge);
  }
  if (graph.cursor) {
    for (const auto & neighbour : graph.topology->neighbours(*graph.cursor)) stroke(neighbour.edge, look.cursor_edge);
  }

  const float radius = nodeRadius(cell_width, cell_height);
  auto disc = [&](uint32_t node, float r, const Color & color) {
    const auto [x, y] = place(node);
    if (!(x > -r && x < w + r && y > -r && y < h + r)) return;
    ctx.fillStyle = toCanvas(color);
    ctx.beginPath();
    ctx.arc(x, y, r, 0.0, 6.2831853);
    ctx.fill();
  };
  // The background again within a disc.
  auto hole = [&](uint32_t node, float r) {
    if (!look.transparent) return disc(node, r, look.background);
    const auto [x, y] = place(node);
    if (!(x > -r && x < w + r && y > -r && y < h + r)) return;
    ctx.save();
    ctx.beginPath();
    ctx.arc(x, y, r, 0.0, 6.2831853);
    ctx.clip();
    ctx.clearRect(x - r - 1.0f, y - r - 1.0f, 2.0f * r + 2.0f, 2.0f * r + 2.0f);
    ctx.restore();
  };
  // Each node is set apart from the edges that pass behind it by a rim of the background.
  const uint32_t node_count = graph.nodes ? static_cast<uint32_t>(graph.nodes->size()) : graph.topology->nodeCount();
  for (uint32_t k = 0; k < node_count; k++) {
    const uint32_t i = graph.nodes ? (*graph.nodes)[k] : k;
    if (graph.cursor && i == *graph.cursor) continue;
    hole(i, radius + px);
    disc(i, radius, graph.colors[i]);
  }
  if (graph.cursor) {
    disc(*graph.cursor, radius + 3.0f * px, look.cursor);
    hole(*graph.cursor, radius + px);
    disc(*graph.cursor, radius, graph.colors[*graph.cursor]);
  }
  // A ring outside the cursor's, so that a node can have both; one held down is filled out to it.
  if (graph.pressed) {
    disc(*graph.pressed, radius + 4.0f * px, look.pressed);
    disc(*graph.pressed, radius - px, graph.colors[*graph.pressed]);
  } else if (graph.hovered) {
    const bool on_cursor = graph.hovered == graph.cursor;
    disc(*graph.hovered, radius + kRingReach * px, look.hovered);
    if (on_cursor) disc(*graph.hovered, radius + 3.0f * px, look.cursor);
    hole(*graph.hovered, radius + (on_cursor ? 1.0f : 3.0f) * px);
    disc(*graph.hovered, radius, graph.colors[*graph.hovered]);
  }
  return withoutMargin(readPicture(drawn, width, height, 1.0f, look.transparent));
}

}  // namespace graph_image

}  // namespace cellui

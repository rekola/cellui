#include <cellui/term/TextBlocks.h>

#include <cellui/Utf8.h>

#include "TextParts.h"

#include <algorithm>
#include <cmath>

namespace cellui::term {

namespace {

// C0, DEL and C1: nothing of them may go into an escape sequence.
bool isControl(const std::string & cluster) {
  const auto first = static_cast<unsigned char>(cluster[0]);
  if (first < 0x20 || first == 0x7f) return true;
  return first == 0xC2 && cluster.size() > 1 && static_cast<unsigned char>(cluster[1]) < 0xA0;
}

}  // namespace

int blockScale(const TextRun & run) {
  const double s = run.font_scale;
  return s >= 2.0 && s <= kMaxBlockScale && s == std::floor(s) ? static_cast<int>(s) : 0;
}

std::vector<TextBlock> textBlocks(const TextRun & run, int scale) {
  struct Cluster {
    std::string text;
    size_t at;
    int width;
  };
  std::vector<Cluster> clusters;
  int total = 0;
  size_t at = 0;
  for (std::string & text : utf8::clusters(run.text)) {
    const size_t bytes = text.size();
    const int width = utf8::displayWidth(text);
    if (width > 0 && !isControl(text)) {
      clusters.push_back({std::move(text), at, width});
      total += width;
    }
    at += bytes;
  }
  const int room = std::max(0, run.box_cols) / std::max(1, scale);
  if (total > room) {
    const bool ellipsis = run.overflow == TextOverflow::ELLIPSIS;
    const int budget = room - (ellipsis ? 1 : 0);
    size_t keep = 0;
    total = 0;
    while (keep < clusters.size() && total + clusters[keep].width <= budget) total += clusters[keep++].width;
    const size_t end = keep < clusters.size() ? clusters[keep].at : run.text.size();
    clusters.resize(keep);
    if (ellipsis && room > 0) {
      clusters.push_back({"…", end, 1});
      total++;
    }
  }
  const auto parts = textParts(run, run.text);
  const int gap = std::max(0, run.box_cols - total * scale);
  int col = run.box_col + (run.align == TextAlign::RIGHT ? gap : run.align == TextAlign::CENTER ? gap / 2 : 0);
  const int row = run.box_row + (scale > 1 ? (run.box_rows - scale) / 2 : run.box_rows / 2);
  std::vector<TextBlock> blocks;
  for (Cluster & cluster : clusters) {
    TextBlock block;
    block.row = row;
    block.col = col;
    block.scale = scale;
    block.width = cluster.width;
    block.cells = cluster.width * scale;
    block.pen.fg = run.fg;
    block.pen.weight = run.weight;
    block.pen.italic = run.italic;
    block.pen.underline = run.underline;
    for (const TextPart & part : parts) {
      if (cluster.at < part.from || cluster.at >= part.to) continue;
      block.pen.weight = part.weight;
      block.pen.italic = part.italic;
      for (size_t r = 0; part.emphasised && r < run.emphasis.size(); r++) {
        if (static_cast<int>(cluster.at) < run.emphasis[r].first || static_cast<int>(cluster.at) >= run.emphasis[r].second) continue;
        if (r < run.emphasis_colors.size()) block.pen.fg = run.emphasis_colors[r];
        else if (run.emphasis_fg) block.pen.fg = run.emphasis_fg;
        break;
      }
    }
    col += block.cells;
    block.text = std::move(cluster.text);
    blocks.push_back(std::move(block));
  }
  return blocks;
}

}  // namespace cellui::term

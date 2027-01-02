#pragma once

// A line of several styles, as a run and as the parts it is set in: what draws it and what measures it take the same.

#include <cellui/scene/VisualTypes.h>
#include <cellui/TextStyle.h>

#include <algorithm>
#include <string>
#include <vector>

namespace cellui {

// The run of a text with parts of it emphasised, in no box yet and with no colour of its own.
inline TextRun textRunOf(const std::string & text, const TextStyle & style, const TextEmphasis & emphasis) {
  TextRun run;
  run.text = text;
  run.weight = std::clamp(style.face.weight, 100, 900);
  run.italic = style.face.slant == TextSlant::ITALIC;
  run.font = style.font;
  run.overflow = style.overflow;
  run.align = style.align;
  run.emphasis = emphasis.ranges;
  if (!emphasis.ranges.empty()) run.emphasis_fg = emphasis.colorOf(0);
  run.italic_ranges = emphasis.italic;
  run.emphasis_bold = emphasis.bold;
  if (!emphasis.colors.empty()) run.emphasis_colors = emphasis.colors;
  return run;
}

// Bytes [from, to) of a run's text in one style.
struct TextPart {
  size_t from, to;
  bool emphasised;
  int weight;
  bool italic;
};

// `text` (the run's, or what is left of it) cut wherever an emphasised or an italic range begins or ends.
inline std::vector<TextPart> textParts(const TextRun & run, const std::string & text) {
  auto clamped = [&](int byte) { return std::min(static_cast<size_t>(std::max(byte, 0)), text.size()); };
  std::vector<size_t> cuts = {0, text.size()};
  for (const auto * ranges : {&run.emphasis, &run.italic_ranges}) {
    for (const auto & [from, to] : *ranges) {
      cuts.push_back(clamped(from));
      cuts.push_back(clamped(to));
    }
  }
  std::sort(cuts.begin(), cuts.end());
  cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
  auto within = [&](const std::vector<std::pair<int, int>> & ranges, size_t at) {
    return std::any_of(ranges.begin(), ranges.end(), [&](const auto & r) { return at >= clamped(r.first) && at < clamped(r.second); });
  };
  std::vector<TextPart> parts;
  for (size_t i = 0; i + 1 < cuts.size(); i++) {
    const bool emphasised = within(run.emphasis, cuts[i]);
    parts.push_back({cuts[i], cuts[i + 1], emphasised, emphasised && run.emphasis_bold ? std::max(run.weight, 700) : run.weight,
                     run.italic || within(run.italic_ranges, cuts[i])});
  }
  return parts;
}

}  // namespace cellui

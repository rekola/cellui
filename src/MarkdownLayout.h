#pragma once

// The part of markdown::layout() that knows nothing of a plane, and what draws a laid-out line, shared by what shows one.

#include <cellui/Markdown.h>
#include <cellui/Plane.h>

#include <array>
#include <cmath>
#include <string>

namespace cellui::markdown {

// The height and font scale of a heading of levels 1 to 3.
struct Size {
  int rows = 1;
  double scale = 1.0;
};
using Sizes = std::array<Size, 3>;

inline constexpr Sizes kLargeSizes{{{2, 2.0}, {2, 1.5}, {2, 1.2}}};
inline constexpr Sizes kNormalSizes{};

// How wide a whole line is set at its font scale, in columns and not whole ones; unset, its cells.
using Measure = std::function<double(const Line &)>;

// Wraps `doc` to `width` columns with the headings of levels 1 to 3 at `sizes`; one at size 1/1 is told apart by style.
std::vector<Line> layoutSized(const Document & doc, int width, const Sizes & sizes, const Measure & measure = {});

// A line is one text whatever its faces, so the display spaces its parts: that text, and its parts in `emphasis`.
inline std::string textOf(const Line & line, TextEmphasis & emphasis) {
  std::string text;
  for (const Run & run : line.runs) {
    const int from = static_cast<int>(text.size());
    text += run.text;
    if (run.bold) emphasis.ranges.emplace_back(from, static_cast<int>(text.size()));
    if (run.italic) emphasis.italic.emplace_back(from, static_cast<int>(text.size()));
  }
  return text;
}

// The colours of the roles a line can have.
struct Inks {
  Color text, accent, muted;
};

// Writes `line` from (y, x) of `plane`, in a box of `cols` columns and the line's rows.
inline void drawLine(Plane & plane, const Line & line, int y, int x, int cols, const Inks & inks) {
  const Color & ink = line.role == Role::ACCENT ? inks.accent : line.role == Role::MUTED ? inks.muted : inks.text;
  TextEmphasis emphasis;
  emphasis.fg = ink;
  const std::string text = textOf(line, emphasis);
  if (text.empty()) return;
  plane.setFgColor(ink);
  // An underline goes under the text and not under the rest of its box, which cells would underline too.
  if (line.underline) {
    plane.setUnderline(true);
    cols = std::min(cols, static_cast<int>(std::ceil(plane.textWidth(text, TextStyle{}, emphasis, line.font_scale))));
  }
  if (line.rows > 1) plane.putText(y, x, TextBox{line.rows, cols, line.font_scale}, text, TextStyle{}, emphasis);
  else plane.putEmphasisedText(y, x, cols, text, TextStyle{}, emphasis);
  plane.setUnderline(false);
}

}  // namespace cellui::markdown

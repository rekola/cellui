#pragma once

#include <cellui/Color.h>
#include <cellui/LineSyntax.h>
#include <cellui/TextStyle.h>

#include <optional>
#include <string>
#include <vector>

namespace cellui {

class StyleProvider;
class Widget;

// What a stretch of a program's text output is, so a display that has colour can show it and one that has none
// shows it plain. The roles are the theme's, never colours: a program that needs a colour of its own (a trend's
// green and red) says it on the span.
enum class TextRole {
  PLAIN,
  STRONG,    // what the eye looks for: a command or instrument name
  QUIET,     // what is there but not the point: a description, a symbol's market
  EMPHASIS,  // what counts or is marked
};

struct StyledSpan {
  std::string text;
  TextRole role = TextRole::PLAIN;
  // Overrides the role's colour (a gain or a loss).
  std::optional<Color> color;
};

// A line of output: spans, which only a display with colour tells apart.
struct StyledLine {
  std::vector<StyledSpan> spans;

  StyledLine() = default;
  StyledLine(std::string text) { spans.push_back({std::move(text), TextRole::PLAIN, std::nullopt}); }
  StyledLine & add(std::string text, TextRole role = TextRole::PLAIN, std::optional<Color> color = std::nullopt) {
    spans.push_back({std::move(text), role, color});
    return *this;
  }
  // The text without the styling: what a display with no colour writes.
  std::string plain() const;
  // Its display width in columns.
  int width() const;
};

// The line cut to `columns` columns, ending in `ellipsis` where it was cut (the ellipsis counts in the width).
StyledLine truncateLine(const StyledLine & line, int columns, const std::string & ellipsis = "\xE2\x80\xA6");

// `cells` as a list in up to `columns` columns, flowed down each column first as `ls` does, each as wide as its
// widest cell, `gap` columns between. A cell wider than its share of the line is cut (`ellipsis`); where the share
// would be under 16 columns there are fewer columns, down to one. The lines carry no trailing blanks.
std::vector<StyledLine> flowColumns(const std::vector<StyledLine> & cells, int width, int columns = 2, int gap = 2, const std::string & ellipsis = "\xE2\x80\xA6");

// `rows` of cells as a table: one line to a row, each column as wide as its widest cell, `gap` blanks between, the cells of a column in
// `right` (by index) set against its right edge. The last column takes what is left of `width` and is cut (`ellipsis`) where it is longer; where
// the others leave it too little (under 16, or its widest cell if that is less) the widest of them is cut instead. The lines carry no trailing blanks.
std::vector<StyledLine> alignColumns(const std::vector<std::vector<StyledLine>> & rows, int width, int gap = 2, const std::string & ellipsis = "\xE2\x80\xA6",
                                     const std::vector<bool> & right = {});

// How a role is shown, from the theme.
LineLook roleLook(TextRole role, const StyleProvider & styles);

// The line's styling over its plain() text, for Plane::putEmphasisedText(): a range for each span that has a role or a colour. They are
// bold where all of them are STRONG, since the weight is one setting for all.
TextEmphasis emphasisOf(const StyledLine & line, const StyleProvider & styles);

// The line as rows of at most `columns` columns: a new row at each newline in the text, and where a row is full
// (cut between characters, never in one). Every row keeps its spans' roles and colours; an empty line is one empty row.
std::vector<StyledLine> wrapStyled(const StyledLine & line, int columns);

// Writes the line in cells on `into` at (y, x), each span in its colour or its role's, cut at `columns` columns.
// Returns the columns it took. The pen (colours, face) is left as the last span had it, so set what follows.
int putStyledLine(Widget & into, int y, int x, const StyledLine & line, int columns, const StyleProvider & styles);

}  // namespace cellui

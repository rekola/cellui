#pragma once

#include <cellui/Charts.h>
#include <cellui/Color.h>
#include <cellui/Plane.h>
#include <cellui/StyleProvider.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// A card: what one instrument (or anything with a price) says in a small box, as the quote boxes of a terminal do. Two titles, a line of its
// recent values, a price and the change. It is a drawing, like `drawScrollbar()`: the owner (a `CardView`, or any widget) says where, and
// the card knows nothing of what it stands for or where its numbers came from. The texts are given as they are to be read, so the card
// formats nothing (a program that shows a rate in basis points and a price in per cent says so in the text).
//
//   Nokia Oyj                    title (heavier), clipped with an ellipsis
//   NOKIA · XHEL                 subtitle (quiet): a symbol, a market, whatever tells it from another of the same name
//   (a line)                     two rows: the trace, a line through `trace` in the accent colour
//   4.23 €          +2.31 %      the price, and the change in the accent colour (right aligned)
//
// It is kCardRows rows high and at least kCardMinCols wide; wider cards give the line more room.
namespace cellui {

inline constexpr int kCardRows = 5;
inline constexpr int kCardMinCols = 24;

struct CardContent {
  std::string title;
  std::string subtitle;
  std::string value;   // the price, as it is read
  std::string change;  // "+2.31 %"
  // The colour of the change and the line (a rise, a fall); unset for none: the text's own.
  std::optional<Color> accent;
  // The line: values oldest first, and how bright each is (0 to 1, as Table's traces); the part of the width the line covers (a series that
  // reaches back only part of the period is the right part of the box).
  std::vector<float> trace;
  std::vector<float> light;
  double trace_span = 1.0;
  bool operator==(const CardContent &) const = default;
};

struct CardState {
  bool selected = false;  // the cursor is on it
  bool pressed = false;   // the pointer is held down on it
  bool focused = true;    // the widget that has the cursor has the focus: the cursor of one that has not is quiet
};

// The card's background in a state: the panel it lies on, the selection's tint, the pressed one's.
Color cardBackground(const StyleProvider &, const CardState &);

// Draws the card with its top left cell at (row, col) of `plane`, `cols` wide (at least kCardMinCols is expected). Rows of the card that
// are outside the plane's `rows` are left out; `rows` is how many rows the plane draws (one more than it shows where it scrolls by parts of a
// row, which the caller counts). `id` names its line for the plane's pictures (Plane::drawImageAt()), one for each card on a plane; 0 for none.
void drawCard(Plane & plane, const Charts & charts, const StyleProvider & styles, int row, int col, int cols, const CardContent & content,
              const CardState & state, int rows, uint64_t id = 0);

}  // namespace cellui

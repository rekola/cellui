#pragma once

#include <cellui/Color.h>

#include <cstdint>
#include <utility>
#include <vector>

namespace cellui {

// The face text is drawn in: the cells' own fixed-advance one, or the
// display's proportional one, which only a display that lays text out itself
// has (any other draws the cells' own).
enum class TextFont { MONOSPACE, PROPORTIONAL };

// What becomes of text that does not fit its box: cut off, or cut off with an
// ellipsis so it is clear that it goes on.
enum class TextOverflow { CLIP, ELLIPSIS };

enum class TextSlant { UPRIGHT, ITALIC };

// The weight and slant text is written in: 100 (thin) to 900 (black), 400
// normal and 700 bold. A display with only bold and normal draws 600 and up
// bold.
constexpr int kWeightNormal = 400, kWeightBold = 700;
struct TextFace {
  int weight = kWeightNormal;
  TextSlant slant = TextSlant::UPRIGHT;
  // How much larger the text is drawn, 0 to 255 of what the display allows (Cell::zoom). The text
  // of one call scales as one piece; `zoom_joined` makes it one piece with the text written just
  // before it, to its left (Cell::zoom_joined).
  uint8_t zoom = 0;
  bool zoom_joined = false;
};
constexpr TextFace kPlainFace{};
constexpr TextFace kBoldFace{ kWeightBold, TextSlant::UPRIGHT };
constexpr TextFace kItalicFace{ kWeightNormal, TextSlant::ITALIC };

// Where text that is shorter than its box sits in it.
enum class TextAlign { LEFT, RIGHT, CENTER };

// How Plane::putText() sets text. Colours and underline are the plane's
// current ones, as for putstr(); the face is per call.
struct TextStyle {
  TextFont font = TextFont::PROPORTIONAL;
  TextOverflow overflow = TextOverflow::CLIP;
  TextFace face;
  TextAlign align = TextAlign::LEFT;
};

// The cells a text is given: `rows` x `cols` from where it is put. Its font is `font_scale` times the normal size.
struct TextBox {
  int rows = 1, cols = -1;  // -1: to the plane's edge, as putText()
  double font_scale = 1.0;
};

// Parts of a text drawn bold in a colour of their own: byte ranges [start, end) of its UTF-8, as the matched letters
// of a search. Where text is laid out by the display it is set in the same proportional face, so no position is
// measured; where it is cells the ranges are the cells of those characters.
// `colors`, when not empty, gives each range its own colour (one for each range; `fg` is then unused), and `bold` false
// leaves the weight alone, so a range can be only a colour.
struct TextEmphasis {
  std::vector<std::pair<int, int>> ranges;
  Color fg;
  std::vector<Color> colors;
  bool bold = true;
  // Byte ranges set in italics, in the colour and weight they have anyway; they may overlap `ranges`.
  std::vector<std::pair<int, int>> italic;
  bool empty() const { return ranges.empty() && italic.empty(); }
  Color colorOf(size_t range) const { return range < colors.size() ? colors[range] : fg; }
};

}  // namespace cellui

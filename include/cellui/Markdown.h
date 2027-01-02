#pragma once

#include <functional>
#include <limits>
#include <string>
#include <vector>

// A deliberately tiny Markdown subset - just what the app's own info
// dialogs use, so the same text can be shown by any UI backend:
//   # Heading (1-6 #'s, one line)
//   paragraphs separated by blank lines (lines in one are joined)
//   *italic*, **bold**, and \ to escape a literal * or \ or #
// Anything else is plain text. An unmatched * stays a literal *.
namespace cellui {

class Plane;

namespace markdown {

struct Span {
  std::string text;
  bool bold = false;
  bool italic = false;
};

struct Block {
  enum class Kind { HEADING, PARAGRAPH };
  Kind kind = Kind::PARAGRAPH;
  int level = 0; // 1-6 for a heading
  std::vector<Span> spans;
};

using Document = std::vector<Block>;

Document parse(const std::string & source);

// Escapes `text` so parse() shows it literally - for dynamic text (a
// name, a description) put into a Markdown document.
std::string escape(const std::string & text);

// One piece of a laid-out line, in one style.
struct Run {
  std::string text;
  bool bold = false;
  bool italic = false;
};

// What colour a line is in, by what it is for: whoever draws it takes the theme's.
enum class Role { TEXT, ACCENT, MUTED };

struct Line {
  std::vector<Run> runs;
  int rows = 1;  // on the screen
  double font_scale = 1.0;
  bool underline = false;
  Role role = Role::TEXT;
};

inline constexpr int kNoLimit = std::numeric_limits<int>::max();

// Wraps `doc` to `width` columns as `plane`'s display sets text (Plane::textWidth()): a line breaks only at a space (an
// over-long word gets a line of its own), and blocks are separated by an empty line. The six levels of heading each look
// different. Levels 1 to 3 are larger, in two rows each; where the display does not scale text, where a word of theirs is
// wider than `width` at its size, or where the lines would take more than `max_rows` screen rows, they have the normal
// size and are told apart by style, all of them together. A graphical backend wraps by itself and only needs parse().
std::vector<Line> layout(const Document & doc, int width, const Plane & plane, int max_rows = kNoLimit);

// The sum of the lines' heights.
int screenRows(const std::vector<Line> & lines);

} // namespace markdown
} // namespace cellui

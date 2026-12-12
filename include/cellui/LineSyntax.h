#pragma once

#include <cellui/Color.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace cellui {

class StyleProvider;

// Optional: nothing here is needed to run a program. A teletype or dumb terminal (LineShell over cooked lines) never
// uses it; it is for displays that can colour and place a cursor.
//
// What a stretch of a command line is. The grammar is the one every program's commands share (LineShell): a
// command name, then its arguments, which may hold "strings", numbers and bracketed groups.
enum class LineRole {
  PLAIN,
  COMMAND,            // the first word, naming a command (or the start of exactly one)
  UNKNOWN_COMMAND,    // the first word, naming none
  STRING,             // "quoted", the quotes included; an unterminated one runs to the end
  NUMBER,             // a word that is a number
  BRACKET_MATCH,      // the bracket at the cursor and the one it pairs with
  BRACKET_UNMATCHED,  // a bracket with no partner
};

// A byte range of the text and what it is. Spans do not overlap and are in order; bytes in none are PLAIN.
struct LineSpan {
  size_t begin = 0;
  size_t end = 0;
  LineRole role = LineRole::PLAIN;
};

// Reads `text` as a command line. `commands` are the names the program has (nullptr or empty: the first word is
// not judged); a first word is a COMMAND when it names one, whatever its case, or is the start of one, else
// UNKNOWN_COMMAND. `cursor` is a byte offset: a bracket just before it or under it, and the bracket it pairs
// with, are BRACKET_MATCH. Pure: this is what a window's field and a terminal's line both draw from, so a
// change to the highlighting is made here once. When the grammar grows beyond "name, then arguments" it grows
// here, and LineShell::run() must read lines with the same parser, so what is shown and what runs agree.
std::vector<LineSpan> analyzeLine(std::string_view text, size_t cursor, const std::vector<std::string> * commands = nullptr);

// How a role is shown, from the theme's own colours: both displays turn this into what they can draw (a cell's
// colours and face, SGR codes).
struct LineLook {
  bool has_fg = false;
  Color fg;
  bool has_bg = false;
  Color bg;
  bool bold = false;
  bool underline = false;
};
LineLook lineLook(LineRole role, const StyleProvider & styles);

}  // namespace cellui

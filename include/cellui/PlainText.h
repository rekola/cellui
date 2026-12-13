#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace cellui {

// Text for paper and for terminals with no cursor: ASCII, no escape
// sequences, no carriage returns, lines no longer than a width.

// The width of a Teletype Model 33.
constexpr int kTeletypeWidth = 72;

// `text` in ASCII only: common typographic characters become their plain
// equivalents (quotes, dashes, box drawing, arrows, ...), letters with accents
// lose them, anything else becomes '?'. Control characters other than the
// newline are dropped, so no escape sequence survives, and a carriage return
// is dropped with them.
std::string toAscii(std::string_view text);

// `text` as it can be written to a log: valid UTF-8 kept as it is, control
// characters other than the newline dropped (so no escape sequence or carriage
// return survives), a tab a space, a byte that is not UTF-8 a replacement
// character.
std::string toPrintable(std::string_view text);

// `text` (already ASCII) as lines of at most `width` characters: broken at
// spaces, a word longer than a line broken where the line ends. Newlines in
// the text stay line breaks, an empty line stays one. A leading indent of a
// line is kept on the lines it wraps to.
std::vector<std::string> wrapPlain(std::string_view text, int width);

// The same for text that is kept as UTF-8 (a terminal that can show it, after toPrintable()): lines of at most
// `width` display columns, a wide character counting two and a combining mark none, a word too long broken
// between grapheme clusters.
std::vector<std::string> wrapDisplay(std::string_view text, int width);

// Whether a locale says UTF-8, read as the C library does: LC_ALL, else LC_CTYPE, else LANG, the first that is
// set and not empty ("en_US.UTF-8", "C.utf8"; "C", "POSIX" and "fi_FI.ISO-8859-1" are not).
bool localeIsUtf8(const char * lc_all, const char * lc_ctype, const char * lang);
// The same for this process's environment.
bool environmentIsUtf8();

// The width of the output: COLUMNS if it is a positive number, else the
// terminfo `columns` of TERM, else kTeletypeWidth. `rule` says which.
struct OutputWidth {
  int columns = kTeletypeWidth;
  std::string source = "default";
};
OutputWidth outputWidth();

}  // namespace cellui

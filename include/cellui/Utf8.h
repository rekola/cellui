#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Grapheme-cluster-aware UTF-8 display-width measurement and truncation,
// backed by utf8proc (UAX #29 in full: flags and emoji ZWJ sequences are one
// cluster); its header is not included here. A plain byte-offset
// std::string::erase() is wrong for display text: it can land mid-codepoint
// (corrupting a multi-byte character) or, even cut at a codepoint boundary,
// split a grapheme cluster (e.g. a base character plus a combining accent)
// that has to stay together.
namespace cellui::utf8 {

// Terminal-column display width of the whole (well-formed) UTF-8 string.
int displayWidth(const std::string & text);

// Right-truncates text at the last grapheme-cluster boundary whose
// cumulative display width is <= max_columns - never splits a codepoint
// or a cluster. max_columns <= 0 returns "".
std::string truncateToWidth(const std::string & text, int max_columns);

// Drops text's first `columns` display columns - the counterpart of
// truncateToWidth() for scrolling sideways. A wide cluster straddling the
// cut becomes spaces, so what follows stays where it was.
std::string dropLeadingColumns(const std::string & text, int columns);

// Right-pads text with ASCII spaces until displayWidth(text) == width; a
// no-op if text is already that wide or wider. Never truncates - combine
// with truncateToWidth() first when a call site needs both.
std::string padToWidth(const std::string & text, int width);

// Splits text into its grapheme clusters.
std::vector<std::string> clusters(const std::string & text);

// Encodes a single Unicode codepoint as UTF-8 - up through 3-byte (BMP)
// covers space and the Block Elements quadrants; the 4-byte case is
// needed for sextant glyphs (Unicode 13 Symbols for Legacy Computing,
// U+1FB00+), which sit past the BMP.
std::string encodeCodepoint(uint32_t codepoint);

}  // namespace cellui::utf8

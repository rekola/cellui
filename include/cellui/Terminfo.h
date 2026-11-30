#pragma once

#include <string>
#include <string_view>

namespace cellui {

// What the terminfo entry of a terminal says about it, as far as choosing a
// platform needs. cellui writes its own escape sequences, so this reads only
// the three things that say "no screen to address".
struct TerminfoEntry {
  bool found = false;      // an entry was read
  bool has_cup = false;    // cursor_address: the cursor can be placed
  bool hardcopy = false;   // hard_copy (hc): the output is paper
  int columns = 0;         // columns, 0 when the entry gives none
};

// Reads a compiled terminfo entry (legacy or 32-bit-number format); `found`
// is false for anything else.
TerminfoEntry parseTerminfo(std::string_view bytes);

// The entry for `term` from $TERMINFO, ~/.terminfo, $TERMINFO_DIRS and the
// system directories; `found` is false where there is none (or on Windows).
TerminfoEntry lookupTerminfo(const std::string & term);

}  // namespace cellui

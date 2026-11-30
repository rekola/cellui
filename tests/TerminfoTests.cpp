#include "TestFramework.h"

#include <cellui/Terminfo.h>

#include <cstdint>
#include <string>

using namespace cellui;

namespace {

void put16(std::string & out, int value) {
  out += static_cast<char>(value & 0xFF);
  out += static_cast<char>((value >> 8) & 0xFF);
}

// A legacy-format entry with `columns`, hard_copy set as asked and cursor_address present or absent.
std::string entry(int columns, bool hardcopy, bool cup, bool wide_numbers = false) {
  std::string out;
  put16(out, wide_numbers ? 0x21e : 0x11a);
  put16(out, 2);   // the names: "t\0"
  put16(out, 8);   // booleans
  put16(out, 1);   // numbers
  put16(out, 11);  // strings
  put16(out, 0);   // string table
  out += std::string("t\0", 2);
  std::string bools(8, '\0');
  bools[7] = hardcopy ? 1 : 0;
  out += bools;  // 14 + 8 = 22, even: no pad
  if (wide_numbers) {
    put16(out, columns);
    put16(out, 0);
  } else {
    put16(out, columns);
  }
  for (int i = 0; i < 11; i++) put16(out, i == 10 ? (cup ? 0 : -1) : -1);
  return out;
}

}  // namespace

TEST(terminfo_reads_cursor_address_hardcopy_and_columns) {
  TerminfoEntry screen = parseTerminfo(entry(80, false, true));
  CHECK(screen.found && screen.has_cup && !screen.hardcopy && screen.columns == 80);
  TerminfoEntry paper = parseTerminfo(entry(132, true, false));
  CHECK(paper.found && !paper.has_cup && paper.hardcopy && paper.columns == 132);
  TerminfoEntry wide = parseTerminfo(entry(100, false, true, true));
  CHECK(wide.found && wide.has_cup && wide.columns == 100);
}

TEST(terminfo_refuses_what_is_not_an_entry) {
  CHECK(!parseTerminfo("").found);
  CHECK(!parseTerminfo("not terminfo at all, but long enough").found);
  std::string truncated = entry(80, false, true);
  truncated.resize(30);
  CHECK(!parseTerminfo(truncated).found);
}

TEST(terminfo_lookup_of_a_name_that_is_not_one_finds_nothing) {
  CHECK(!lookupTerminfo("").found);
  CHECK(!lookupTerminfo("../../etc/passwd").found);
  CHECK(!lookupTerminfo("no-such-terminal-anywhere").found);
}

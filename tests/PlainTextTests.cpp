#include "TestFramework.h"

#include <cellui/PlainText.h>

#include <cstdlib>

using namespace cellui;

TEST(plain_text_is_ascii_without_escapes_or_carriage_returns) {
  CHECK(toAscii("a\x1b[31mb\x1b[0m") == "a[31mb[0m");
  CHECK(toAscii("one\r\ntwo\r") == "one\ntwo");
  CHECK(toAscii("a\tb") == "a b");
  CHECK(toAscii("\xc2\x9b" "31m") == "31m");  // a C1 control some terminals take for an escape
  CHECK(toAscii("caf\xc3\xa9 na\xc3\xaf" "ve \xc3\x9f") == "cafe naive ss");
  CHECK(toAscii("\xe2\x80\x9cq\xe2\x80\x9d \xe2\x80\x98" "s\xe2\x80\x99 \xe2\x80\xa6 \xe2\x80\x93 \xe2\x80\x94") == "\"q\" 's' ... - --");
  CHECK(toAscii("\xe2\x94\x8c\xe2\x94\x80\xe2\x94\x90\xe2\x94\x82") == "+-+|");
  CHECK(toAscii("\xe2\x82\xac" "5 \xe2\x86\x92 \xe2\x89\xa5") == "EUR5 -> >=");
  CHECK(toAscii("\xf0\x9f\x98\x80") == "?");           // no plain form
  CHECK(toAscii("a\xe2\x80\x8d" "b\xef\xb8\x8f") == "ab");  // joiners and selectors vanish
  CHECK(toAscii("bad \xff\xfe bytes") == "bad ?? bytes");
}

TEST(plain_text_drops_the_marks_of_latin_letters_beyond_latin_1) {
  // macrons, carons, dots below and the transliteration's ayin: the names of the Mesopotamian and Arabic scales
  CHECK(toAscii("N\xc4\xab\xc5\xa1 tu\xe1\xb8\xabrim") == "Nis tuhrim");
  CHECK(toAscii("\xe1\xb8\xa4ij\xc4\x81z R\xc4\x81st") == "Hijaz Rast");
  CHECK(toAscii("\xca\xbf" "Ajam \xc5\x81\xc3\xb3" "d\xc5\xba \xc5\x92") == "'Ajam Lodz OE");
  CHECK(toAscii("\xc7\x80") == "?");  // not a letter with a plain form
}

TEST(plain_text_wraps_at_spaces_and_breaks_a_word_that_cannot_fit) {
  CHECK((wrapPlain("aaa bbb ccc", 7) == std::vector<std::string>{"aaa bbb", "ccc"}));
  CHECK((wrapPlain("aaa bbb", 3) == std::vector<std::string>{"aaa", "bbb"}));
  CHECK((wrapPlain("abcdefghij", 4) == std::vector<std::string>{"abcd", "efgh", "ij"}));
  CHECK((wrapPlain("one\n\ntwo", 10) == std::vector<std::string>{"one", "", "two"}));
  CHECK((wrapPlain("", 10) == std::vector<std::string>{""}));
  CHECK((wrapPlain("  aaa bbb ccc", 9) == std::vector<std::string>{"  aaa bbb", "  ccc"}));
  for (const std::string & line : wrapPlain("the quick brown fox jumps over the lazy dog", 11)) CHECK(line.size() <= 11);
}

#ifndef _WIN32
TEST(plain_text_width_is_columns_then_terminfo_then_a_teletype) {
  const char * saved_columns = std::getenv("COLUMNS");
  const char * saved_term = std::getenv("TERM");
  std::string columns = saved_columns ? saved_columns : "", term = saved_term ? saved_term : "";
  setenv("COLUMNS", "55", 1);
  CHECK(outputWidth().columns == 55 && outputWidth().source == "COLUMNS");
  setenv("COLUMNS", "nonsense", 1);
  setenv("TERM", "no-such-terminal-anywhere", 1);
  CHECK(outputWidth().columns == 72 && outputWidth().source == "default");
  unsetenv("COLUMNS");
  unsetenv("TERM");
  CHECK(outputWidth().columns == kTeletypeWidth);
  if (saved_columns) setenv("COLUMNS", columns.c_str(), 1);
  if (saved_term) setenv("TERM", term.c_str(), 1);
}
#endif

TEST(printable_text_keeps_utf8_and_drops_what_could_act_as_a_control_sequence) {
  CHECK(toPrintable("caf\xc3\xa9 \xe2\x82\xac" "5 \xe2\x80\x9cq\xe2\x80\x9d") == "caf\xc3\xa9 \xe2\x82\xac" "5 \xe2\x80\x9cq\xe2\x80\x9d");
  CHECK(toPrintable("a\x1b[31mb\r\nc\td") == "a[31mb\nc d");
  CHECK(toPrintable("\xc2\x9b" "31m") == "31m");  // a C1 control
  CHECK(toPrintable("bad \xff bytes") == "bad \xef\xbf\xbd bytes");
  CHECK(toPrintable("\xf0\x9f\x98\x80") == "\xf0\x9f\x98\x80");  // an emoji is text too
}

TEST(wrap_display_counts_columns_not_bytes_and_keeps_utf8) {
  // "café" is 5 bytes and 4 columns; a width of 9 holds "café café" and not a third word.
  auto lines = wrapDisplay("café café café", 9);
  CHECK(lines.size() == 2);
  CHECK(lines[0] == "café café" && lines[1] == "café");
  // A wide character is two columns, and a word too long breaks between characters, never inside one.
  lines = wrapDisplay("日本語日本語", 6);
  CHECK(lines.size() == 2 && lines[0] == "日本語" && lines[1] == "日本語");
  // Indent and newlines are kept as wrapPlain keeps them.
  lines = wrapDisplay("  ab cd\n\nef", 5);
  CHECK(lines.size() == 4 && lines[0] == "  ab" && lines[1] == "  cd" && lines[2].empty() && lines[3] == "ef");
}

TEST(locale_is_utf8_reads_the_first_variable_that_is_set) {
  CHECK(localeIsUtf8(nullptr, nullptr, "en_US.UTF-8"));
  CHECK(localeIsUtf8("", nullptr, "fi_FI.utf8"));
  CHECK(localeIsUtf8("C.UTF-8", nullptr, "C"));
  CHECK(!localeIsUtf8("C", nullptr, "en_US.UTF-8"));  // LC_ALL wins
  CHECK(!localeIsUtf8(nullptr, "fi_FI.ISO-8859-1", "en_US.UTF-8"));  // so does LC_CTYPE over LANG
  CHECK(!localeIsUtf8(nullptr, nullptr, "POSIX"));
  CHECK(!localeIsUtf8(nullptr, nullptr, nullptr));
}

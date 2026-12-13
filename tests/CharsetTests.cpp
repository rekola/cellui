#include "TestFramework.h"

#include <cellui/Charset.h>

using namespace cellui;

TEST(locale_charset_is_what_follows_the_dot_of_the_first_variable_set) {
  CHECK(localeCharset(nullptr, nullptr, "fi_FI.ISO-8859-1") == "ISO-8859-1");
  CHECK(localeCharset(nullptr, nullptr, "de_DE.ISO-8859-15@euro") == "ISO-8859-15");
  CHECK(localeCharset("", "ru_RU.KOI8-R", "en_US.UTF-8") == "KOI8-R");
  CHECK(localeCharset("C", nullptr, "fi_FI.ISO-8859-1").empty());  // LC_ALL says none
  CHECK(localeCharset(nullptr, nullptr, "fi_FI").empty());
  CHECK(localeCharset(nullptr, nullptr, nullptr).empty());
}

#ifndef _WIN32
TEST(charset_converter_reads_and_writes_latin1) {
  CharsetConverter latin1("ISO-8859-1");
  CHECK(latin1.ok());
  CHECK(latin1.toUtf8("caf\xe9") == "caf\xc3\xa9");
  CHECK(latin1.fromUtf8("caf\xc3\xa9") == "caf\xe9");
  // What the set has no letter for is something, never nothing and never a broken byte.
  const std::string out = latin1.fromUtf8("a\xe2\x82\xac" "b");
  CHECK(out.front() == 'a' && out.back() == 'b' && out.size() >= 3);
  for (char c : out) CHECK(static_cast<unsigned char>(c) < 0x80);
  CHECK(latin1.fromUtf8("\xe6\x97\xa5x") .back() == 'x');
}

TEST(charset_converter_keeps_half_a_character_for_the_next_read) {
  CharsetConverter wide("UTF-16LE");
  CHECK(wide.ok());
  CHECK(wide.toUtf8("A").empty());
  CHECK(wide.toUtf8(std::string("\0", 1)) == "A");
  CharsetConverter ascii("ANSI_X3.4-1968");
  CHECK(ascii.toUtf8("a\xe9" "b") == "ab");  // a byte that is no character is dropped
}

TEST(charset_converter_is_not_ok_for_a_set_it_does_not_know) {
  CharsetConverter nothing("NO-SUCH-SET");
  CHECK(!nothing.ok());
  CHECK(nothing.toUtf8("abc") == "abc");
}
#endif

#include "TestFramework.h"

#include <cellui/LineSyntax.h>

using namespace cellui;

namespace {
LineRole roleAt(const std::vector<LineSpan> & spans, size_t at) {
  for (const LineSpan & s : spans) {
    if (at >= s.begin && at < s.end) return s.role;
  }
  return LineRole::PLAIN;
}
const std::vector<std::string> kNames{"buy", "sell", "show"};
}  // namespace

TEST(linesyntax_first_word_is_a_command_when_it_starts_one) {
  CHECK(roleAt(analyzeLine("buy 10", 6, &kNames), 0) == LineRole::COMMAND);
  CHECK(roleAt(analyzeLine("SE x", 4, &kNames), 0) == LineRole::COMMAND);
  CHECK(roleAt(analyzeLine("zap x", 5, &kNames), 0) == LineRole::UNKNOWN_COMMAND);
  CHECK(roleAt(analyzeLine("zap x", 5, nullptr), 0) == LineRole::PLAIN);
}

TEST(linesyntax_strings_and_numbers_in_the_arguments) {
  auto spans = analyzeLine("buy \"A B\" 1,5 x2", 0, &kNames);
  CHECK(roleAt(spans, 4) == LineRole::STRING);
  CHECK(roleAt(spans, 8) == LineRole::STRING);  // the closing quote
  CHECK(roleAt(spans, 10) == LineRole::NUMBER);
  CHECK(roleAt(spans, 14) == LineRole::PLAIN);  // x2 is a word
  // A quote with no end runs to the end and hides the brackets in it.
  spans = analyzeLine("buy \"(a", 0, &kNames);
  CHECK(roleAt(spans, 5) == LineRole::STRING);
}

TEST(linesyntax_marks_the_bracket_at_the_cursor_and_its_partner) {
  auto spans = analyzeLine("buy (a [b])", 11, &kNames);  // the cursor is after the last )
  CHECK(roleAt(spans, 10) == LineRole::BRACKET_MATCH);
  CHECK(roleAt(spans, 4) == LineRole::BRACKET_MATCH);
  CHECK(roleAt(spans, 7) == LineRole::PLAIN);
  spans = analyzeLine("buy (a [b])", 4, &kNames);  // under the cursor
  CHECK(roleAt(spans, 10) == LineRole::BRACKET_MATCH);
}

TEST(linesyntax_flags_brackets_with_no_partner) {
  auto spans = analyzeLine("buy (a ]", 0, &kNames);
  CHECK(roleAt(spans, 4) == LineRole::BRACKET_UNMATCHED);
  CHECK(roleAt(spans, 7) == LineRole::BRACKET_UNMATCHED);
  CHECK(roleAt(analyzeLine("buy (a]", 0, &kNames), 6) == LineRole::BRACKET_UNMATCHED);  // a ] does not close a (
}

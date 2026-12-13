#include "TestFramework.h"

#include <cellui/Completion.h>

using namespace cellui;

TEST(completion_extends_to_the_common_prefix_whatever_the_case) {
  const std::vector<std::string> names{"open-portfolio", "open-position", "quit"};
  auto c = completeName("OP", names);
  CHECK(c.text == "open-po");
  CHECK(c.note.empty());
  c = completeName("q", names);
  CHECK(c.text == "quit");
}

TEST(completion_says_why_it_added_nothing) {
  const std::vector<std::string> names{"open-portfolio", "open-position"};
  CHECK(completeName("x", names).note == "[No match]");
  CHECK(completeName("open-po", names).note.empty());
  CHECK(completeName("open-portfolio", names).note == "[Sole completion]");
}

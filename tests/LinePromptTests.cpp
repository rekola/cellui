#include "TestFramework.h"

#include <cellui/InputDispatcher.h>
#include <cellui/LinePrompt.h>

using namespace cellui;

namespace {
KeyDown key(int id, bool ctrl = false, bool alt = false) { return InputDispatcher::keyDownFor(Input(id, 0, 0, alt, false, ctrl, false, Input::Kind::PRESS)); }
LinePrompt::Result type(LinePrompt & p, const std::string & text) {
  LinePrompt::Result r = LinePrompt::Result::NONE;
  for (char c : text) r = p.key(key(c));
  return r;
}
LinePrompt make() {
  LinePrompt p;
  p.setHost({[] { return std::vector<std::string>{"open-portfolio", "open-position", "quit", "help"}; }});
  return p;
}
}  // namespace

TEST(lineprompt_edits_with_the_field_keys_and_submits_on_enter) {
  LinePrompt p = make();
  type(p, "helo");
  p.key(key(Key::Left));
  p.key(key('l'));
  CHECK(p.screen(40).text == "hello");
  CHECK(p.screen(40).cursor_column == 2 + 4);  // "> " and the cursor before the last o
  CHECK(p.key(key(Key::Enter)) == LinePrompt::Result::SUBMIT);
  CHECK(p.submitted() == "hello");
  CHECK(p.empty());
}

TEST(lineprompt_history_recalls_lines_and_keeps_the_draft) {
  LinePrompt p = make();
  type(p, "one");
  p.key(key(Key::Enter));
  type(p, "two");
  p.key(key(Key::Enter));
  type(p, "dra");
  p.key(key(Key::Up));
  CHECK(p.screen(40).text == "two");
  p.key(key('p', true));
  CHECK(p.screen(40).text == "one");
  p.key(key(Key::Up));
  CHECK(p.screen(40).text == "one");
  p.key(key(Key::Down));
  p.key(key(Key::Down));
  CHECK(p.screen(40).text == "dra");
}

TEST(lineprompt_blank_and_repeated_lines_are_not_kept_twice) {
  LinePrompt p = make();
  p.key(key(Key::Enter));
  type(p, "x");
  p.key(key(Key::Enter));
  type(p, "x");
  p.key(key(Key::Enter));
  CHECK(p.history().size() == 1);
}

TEST(lineprompt_tab_completes_the_name_then_lists_the_choices) {
  LinePrompt p = make();
  type(p, "op");
  p.key(key(Key::Tab));
  CHECK(p.screen(60).text == "open-po");
  CHECK(p.screen(60).choices.empty());
  p.key(key(Key::Tab));  // nothing to add: the first of two Tabs
  CHECK(p.screen(60).choices.empty());
  p.key(key(Key::Tab));
  CHECK(p.screen(60).choices == "open-portfolio  open-position");
  type(p, "r");
  CHECK(p.screen(60).choices.empty());
}

TEST(lineprompt_tab_says_when_nothing_matches_and_leaves_arguments_alone) {
  LinePrompt p = make();
  type(p, "zz");
  p.key(key(Key::Tab));
  CHECK(p.screen(60).note == "[No match]");
  type(p, "q");
  CHECK(p.screen(60).note.empty());
  p = make();
  type(p, "quit x");
  p.key(key(Key::Tab));
  CHECK(p.screen(60).text == "quit x" && p.screen(60).note.empty());
}

TEST(lineprompt_ctrl_c_clears_twice_ends_ctrl_d_ends_only_an_empty_line) {
  LinePrompt p = make();
  type(p, "abc");
  CHECK(p.key(key('d', true)) == LinePrompt::Result::NONE);  // deletes under the cursor, which is at the end
  CHECK(p.key(key('c', true)) == LinePrompt::Result::NONE);
  CHECK(p.empty());
  CHECK(p.key(key('c', true)) == LinePrompt::Result::END);
  p = make();
  CHECK(p.key(key('d', true)) == LinePrompt::Result::END);
}

TEST(lineprompt_a_long_line_scrolls_and_a_paste_is_one_line) {
  LinePrompt p = make();
  p.paste("ab\ncd");
  CHECK(p.screen(40).text == "ab cd");
  type(p, "0123456789");
  const auto s = p.screen(10);
  CHECK(s.cursor_column <= 9);
  CHECK((s.prompt + s.text).size() <= 10);
}

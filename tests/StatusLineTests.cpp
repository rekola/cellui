#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/InputDispatcher.h>
#include <cellui/StatusLine.h>

using namespace cellui;

namespace {

KeyDown key(int id, bool ctrl = false, bool alt = false, bool shift = false) {
  return InputDispatcher::keyDownFor(Input(id, 0, 0, alt, shift, ctrl, false, Input::Kind::PRESS));
}

struct Fixture {
  StyleProvider styles;
  CellBuffer buffer{3, 30};
  SurfacePlane root{buffer, styles};
  StatusLine line{root};
  Fixture() {
    line.resize(1, 30);
    line.move(2, 0);
  }
  void type(const std::string & s) {
    for (char c : s) CHECK(line.keyDown(key(c)));
  }
};

}  // namespace

TEST(statusline_shows_a_message_and_holds_one_set_while_the_prompt_is_open) {
  Fixture f;
  f.line.setMessage("Saved");
  f.root.refresh();
  CHECK(f.buffer.toPlainText().find("Saved") != std::string::npos);
  f.line.showPrompt("Name: ", [](const std::string &) { });
  f.line.setMessage("Later");
  f.root.refresh();
  CHECK(f.buffer.toPlainText().find("Later") == std::string::npos);
  f.line.cancelReader();
  f.root.refresh();
  CHECK(f.buffer.toPlainText().find("Later") != std::string::npos);  // shown once the prompt closed
}

TEST(statusline_prompt_submits_on_enter_and_cancels_on_ctrl_g) {
  Fixture f;
  std::string got = "none";
  f.line.showPrompt("Name: ", [&](const std::string & s) { got = s; });
  CHECK(f.line.isReaderActive());
  f.type("abc");
  CHECK(f.line.keyDown(key(Key::Enter)));
  CHECK(got == "abc" && !f.line.isReaderActive());
  got = "none";
  f.line.showPrompt("Name: ", [&](const std::string & s) { got = s; });
  f.type("x");
  CHECK(f.line.keyDown(key('g', true)));
  CHECK(got == "none" && !f.line.isReaderActive());
}

TEST(statusline_tab_completes_a_candidate_set_and_says_when_nothing_matches) {
  Fixture f;
  std::string got;
  auto candidates = [](const std::string & text) {
    std::set<std::string> all = {"sort-by-name", "sort-by-price", "quit"}, out;
    for (auto & n : all) {
      if (n.compare(0, text.size(), text) == 0) out.insert(n);
    }
    return out;
  };
  f.line.showPromptWithCompletion("M-x ", [&](const std::string & s) { got = s; }, candidates);
  f.type("so");
  CHECK(f.line.keyDown(key(Key::Tab)));
  f.line.keyDown(key('x'));  // typed on, so the next Tab starts again from "sort-by-x"
  CHECK(f.line.keyDown(key(Key::Tab)));  // no match for "sort-by-x": the prompt stays open
  CHECK(f.line.isReaderActive());
  f.line.keyDown(key(Key::Backspace));
  CHECK(f.line.keyDown(key(Key::Enter)));
  CHECK(got == "sort-by-");  // the common prefix, which Enter submitted as typed
}

TEST(statusline_command_prompt_shortcut_follows_the_keymap_profile) {
  Fixture f;
  bool opened = false;
  f.line.setCommandPaletteCallback([&] { opened = true; });
  CHECK(!f.line.keyDown(key('a')));
  CHECK(f.line.keyDown(key('x', false, true)));  // Meta-x on the terminal keymap
  CHECK(opened);
  CHECK(!f.line.isCommandPromptShortcut(key('p', true, false, true)));  // Ctrl+Shift+P is the desktop's
}

TEST(statusline_message_is_a_proportional_text_run_where_the_display_lays_text_out) {
  StyleProvider styles;
  CellBuffer buffer(3, 30);
  SurfacePlane root(buffer, styles);
  root.setProportionalText(true);
  StatusLine line(root);
  line.resize(1, 30);
  line.move(2, 0);
  line.setMessage("Showing Commodities");
  root.refresh();
  auto runs = root.takeTextRuns();
  CHECK(runs.size() == 1u && runs[0].text == "Showing Commodities" && runs[0].font == TextFont::PROPORTIONAL && runs[0].overflow == TextOverflow::ELLIPSIS);
  line.setFont(TextFont::MONOSPACE);
  line.setMessage("Other");
  root.refresh();
  CHECK(buffer.toPlainText().find("Other") != std::string::npos);  // the cells' own face
}

TEST(statusline_styled_message_stays_a_proportional_run_with_a_colour_for_each_part) {
  StyleProvider styles;
  CellBuffer buffer(3, 30);
  SurfacePlane root(buffer, styles);
  root.setProportionalText(true);
  StatusLine line(root);
  line.resize(1, 30);
  line.move(2, 0);
  Color red("#ff0000"), blue("#0000ff");
  line.setMessage(StyledLine().add("B").add("^", TextRole::PLAIN, red).add(" and C").add("v", TextRole::PLAIN, blue));
  root.refresh();
  auto runs = root.takeTextRuns();
  CHECK(runs.size() == 1u);
  CHECK(runs[0].text == "B^ and Cv" && runs[0].font == TextFont::PROPORTIONAL);
  CHECK(runs[0].emphasis.size() == 2u && runs[0].emphasis_colors.size() == 2u);
  CHECK(!runs[0].emphasis_bold);
  CHECK(runs[0].emphasis[0] == std::make_pair(1, 2) && runs[0].emphasis[1] == std::make_pair(8, 9));
  CHECK(!(runs[0].emphasis_colors[0] == runs[0].emphasis_colors[1]));
}

TEST(statusline_shows_a_styled_message_in_its_colours_and_a_plain_one_as_a_message) {
  Fixture f;
  Color red("#ff0000");
  f.line.setMessage(StyledLine().add("Key ").add("C", TextRole::PLAIN, red));
  f.root.refresh();
  CHECK(f.buffer.toPlainText().find("Key C") != std::string::npos);
  const auto & cell = f.buffer.at(2, 4);  // the C
  CHECK(cell.fg.has_value());
  CHECK(cell.fg->getRed() == 255 && cell.fg->getGreen() == 0);
  // No styling at all is the plain message.
  f.line.setMessage(StyledLine("Saved"));
  f.root.refresh();
  CHECK(f.buffer.toPlainText().find("Saved") != std::string::npos);
  // A colour a message ended in does not stay on the pen for the next one.
  const auto & saved = f.buffer.at(2, 0);
  CHECK(!saved.fg.has_value() || saved.fg->getRed() != 255 || saved.fg->getGreen() != 0);
  // One set while the prompt is open waits for it, styled too.
  f.line.showPrompt("Name: ", [](const std::string &) { });
  f.line.setMessage(StyledLine().add("Later", TextRole::STRONG));
  f.line.cancelReader();
  f.root.refresh();
  CHECK(f.buffer.toPlainText().find("Later") != std::string::npos);
}

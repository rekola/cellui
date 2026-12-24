#include "TestFramework.h"

#include <cellui/InputDispatcher.h>
#include <cellui/SurfacePlane.h>
#include <cellui/CommandPalette.h>
#include <cellui/FuzzyMatch.h>
#include <cellui/KeyStrokeNames.h>
#include <cellui/Keymap.h>

using namespace cellui;

namespace {

CommandPalette::Result offer(CommandPalette & p, const Input & in) {
  int id = in.getId();
  bool release = in.getKind() == Input::Kind::RELEASE;
  if (id == Key::Button1) return release ? p.click(in.getY(), in.getX()) : CommandPalette::Result::NONE;
  if (id == Key::Button4 || id == Key::Button5) return p.wheel(id == Key::Button4);
  if (release) return CommandPalette::Result::NONE;
  return p.key(InputDispatcher::keyDownFor(in));
}

Input key(int id, bool ctrl = false) {
  return Input(id, 0, 0, false, false, ctrl, false, Input::Kind::PRESS);
}
Input type(const char * text) { return key(text[0]); }
Input click(int y, int x) { return Input(Key::Button1, y, x, false, false, false, false, Input::Kind::RELEASE); }

std::vector<PaletteEntry> entries() {
  return {
      {"save-buffer", "Save the current song", "Ctrl+S"},
      {"save-buffer-as", "Save under a new name", ""},
      {"undo", "Undo the last change", "Ctrl+Z"},
      {"undo-redo", "Redo the last undone change", "Ctrl+Shift+Z"},
      {"toggle-view", "Switch views", "Tab"},
  };
}

struct Fixture {
  StyleProvider styles;
  CellBuffer buffer{20, 80};
  SurfacePlane root{buffer, styles};
  CommandPalette palette;
  Fixture() {
    palette.open(entries());
    palette.show(root, 20, 80);
    root.refresh();
  }
  void feed(const char * text) {
    for (const char * c = text; *c; c++) offer(palette, type(c));
    palette.show(root, 20, 80);
    root.refresh();
  }
};

}  // namespace

TEST(fuzzy_match_finds_subsequences_case_insensitively) {
  CHECK(fuzzyMatch("TGV", "toggle-view").has_value());
  CHECK(!fuzzyMatch("vt", "toggle-view").has_value());  // the letters have to come in order
  CHECK(!fuzzyMatch("xyz", "toggle-view").has_value());
  CHECK(!fuzzyMatch("toggle-views", "toggle-view").has_value());
  CHECK(fuzzyMatch("", "anything").has_value());
  auto m = fuzzyMatch("tgv", "toggle-view");
  CHECK(m && m->positions == std::vector<int>({0, 2, 7}));
}

TEST(fuzzy_match_ranks_exact_then_prefix_then_word_starts_then_scatter) {
  auto score = [](const char * q, const char * t) { return fuzzyMatch(q, t)->score; };
  CHECK(score("undo", "undo") > score("undo", "undo-redo"));
  CHECK(score("undo", "undo-redo") > score("undo", "redo-undo"));
  CHECK(score("sa", "save-buffer-as") > score("sa", "toggle-scopes-a"));
  CHECK(score("ts", "toggle-solo") > score("ts", "set-song"));
}

TEST(palette_lists_everything_alphabetically_for_an_empty_query) {
  Fixture f;
  CHECK(f.palette.shownNames() == std::vector<std::string>({"save-buffer", "save-buffer-as", "toggle-view", "undo", "undo-redo"}));
}

TEST(palette_ranks_the_exact_name_first_and_drops_non_matches) {
  Fixture f;
  f.feed("undo");
  CHECK(f.palette.shownNames() == std::vector<std::string>({"undo", "undo-redo"}));
  CHECK(f.palette.chosen() && f.palette.chosen()->name == "undo");
  f.feed("-");
  CHECK(f.palette.shownNames() == std::vector<std::string>({"undo-redo"}));
}

TEST(palette_shows_bindings_the_description_and_the_query) {
  Fixture f;
  f.feed("redo");
  auto text = f.buffer.toPlainText();
  CHECK(text.find("M-x redo") != std::string::npos);
  CHECK(text.find("undo-redo") != std::string::npos);
  CHECK(text.find("Ctrl+Shift+Z") != std::string::npos);
  CHECK(text.find("Redo the last undone change") != std::string::npos);
  CHECK(text.find("save-buffer") == std::string::npos);
}

TEST(palette_says_when_nothing_matches_and_enter_chooses_nothing) {
  Fixture f;
  f.feed("zzz");
  CHECK(f.buffer.toPlainText().find("No matching command") != std::string::npos);
  CHECK(f.palette.chosen() == nullptr);
  CHECK(offer(f.palette, key(Key::Enter)) == CommandPalette::Result::NONE);
}

TEST(palette_a_paste_goes_into_the_query_as_one_line) {
  Fixture f;
  f.palette.paste("sav\ne");
  CHECK(f.palette.query() == "sav e");
  f.palette.paste("x");
  CHECK(f.palette.query() == "sav ex");
}

TEST(palette_moves_edits_chooses_and_cancels) {
  Fixture f;
  CHECK(f.palette.chosen()->name == "save-buffer");
  offer(f.palette, key(Key::Down));
  CHECK(f.palette.chosen()->name == "save-buffer-as");
  offer(f.palette, key('n', true));
  CHECK(f.palette.chosen()->name == "toggle-view");
  offer(f.palette, key('p', true));
  CHECK(f.palette.chosen()->name == "save-buffer-as");
  f.feed("un");
  offer(f.palette, key(Key::Backspace));
  offer(f.palette, key(Key::Backspace));
  CHECK(f.palette.query().empty());
  f.feed("undo");
  offer(f.palette, key('u', true));
  CHECK(f.palette.query().empty());
  CHECK(offer(f.palette, key(Key::Enter)) == CommandPalette::Result::CHOSEN);
  CHECK(offer(f.palette, key(Key::Escape)) == CommandPalette::Result::CANCELLED);
  CHECK(offer(f.palette, key('g', true)) == CommandPalette::Result::CANCELLED);
}

TEST(palette_ignores_releases_and_modified_letters) {
  Fixture f;
  offer(f.palette, Input('a', 0, 0, false, false, false, false, Input::Kind::RELEASE));
  offer(f.palette, key('a', true));
  CHECK(f.palette.query().empty());
}

TEST(palette_click_on_a_row_chooses_it_and_outside_cancels) {
  Fixture f;
  // Five commands: the list is on rows 13-17, the description and the query
  // below it.
  CHECK(offer(f.palette, click(15, 10)) == CommandPalette::Result::CHOSEN);
  CHECK(f.palette.chosen()->name == "toggle-view");
  Fixture g;
  CHECK(offer(g.palette, click(0, 10)) == CommandPalette::Result::CANCELLED);
}

TEST(keymap_finds_the_sequences_for_a_command_per_profile) {
  using P = KeymapProfile;
  Keymap map;
  auto cx = KeyStroke::pack('x', true, false, false, false);
  auto cs = KeyStroke::pack('s', true, false, false, false);
  map.bindPrefixed(P::TERMINAL, cx, cs, Command{"save"});
  map.bind(P::DESKTOP, cs, Command{"save"});
  auto emacs = map.sequencesFor("save", P::TERMINAL);
  CHECK(emacs.size() == 1 && emacs[0] == std::vector<uint64_t>({cx, cs}));
  auto desktop = map.sequencesFor("save", P::DESKTOP);
  CHECK(desktop.size() == 1 && desktop[0] == std::vector<uint64_t>({cs}));
  CHECK(map.sequencesFor("nothing", P::TERMINAL).empty());
}

TEST(shortcuts_are_described_per_profile) {
  using P = KeymapProfile;
  auto cx = KeyStroke::pack('x', true, false, false, false);
  auto cs = KeyStroke::pack('s', true, false, false, false);
  CHECK(KeyStroke::describe({cx, cs}, P::TERMINAL) == "C-x C-s");
  CHECK(KeyStroke::describe({cs}, P::DESKTOP) == "Ctrl+S");
  CHECK(KeyStroke::describe({KeyStroke::pack('w', false, true, false, false)}, P::TERMINAL) == "M-w");
  CHECK(KeyStroke::describe({KeyStroke::pack(Key::Up, true, false, true, false)}, P::TERMINAL) == "C-S-Up");
  CHECK(KeyStroke::describe({KeyStroke::pack('d', true, false, true, false)}, P::TERMINAL) == "C-S-D");
  CHECK(KeyStroke::describe({KeyStroke::pack('z', true, false, true, false)}, P::DESKTOP) == "Ctrl+Shift+Z");
  CHECK(KeyStroke::describe({KeyStroke::pack(' ', false, false, false, false)}, P::TERMINAL) == "SPC");
  CHECK(KeyStroke::describe({KeyStroke::pack(Key::F2, false, false, false, false)}, P::DESKTOP) == "F2");
}

TEST(palette_tab_completes_to_the_longest_shared_prefix) {
  Fixture f;
  f.feed("sa");
  offer(f.palette, key(Key::Tab));
  CHECK(f.palette.query() == "save-buffer");  // save-buffer and save-buffer-as agree up to here
  offer(f.palette, key(Key::Tab));
  CHECK(f.palette.query() == "save-buffer");  // nothing more to add
  CHECK(f.palette.note().empty());
  f.feed("-");
  offer(f.palette, key(Key::Tab));
  CHECK(f.palette.query() == "save-buffer-as");
  offer(f.palette, key(Key::Tab));
  CHECK(f.palette.note() == "[Sole completion]");
  offer(f.palette, key(Key::Backspace));
  CHECK(f.palette.note().empty());
}

TEST(palette_tab_with_no_command_starting_with_the_query_says_so) {
  Fixture f;
  f.feed("view");  // matches toggle-view by fuzzy, but no name starts with it
  offer(f.palette, key(Key::Tab));
  CHECK(f.palette.query() == "view");
  CHECK(f.palette.note() == "[No match]");
  f.palette.show(f.root, 20, 80);
  f.root.refresh();
  CHECK(f.buffer.toPlainText().find("[No match]") != std::string::npos);
}

TEST(palette_tab_completion_ignores_case_and_runs_nothing) {
  Fixture f;
  f.feed("UN");
  CHECK(offer(f.palette, key(Key::Tab)) == CommandPalette::Result::NONE);
  CHECK(f.palette.query() == "undo");
}

TEST(palette_sits_on_the_bottom_rows_with_the_query_on_the_last) {
  Fixture f;
  f.feed("undo");
  auto text = f.buffer.toPlainText();
  std::vector<std::string> lines;
  size_t from = 0;
  for (size_t at; (at = text.find('\n', from)) != std::string::npos; from = at + 1) lines.push_back(text.substr(from, at - from));
  lines.push_back(text.substr(from));
  // Two matches: their rows, the description and the query are the last four
  // of the twenty rows.
  CHECK(lines.size() >= 20);
  CHECK(lines[16].find("undo") == 1);
  CHECK(lines[17].find("undo-redo") == 1);
  CHECK(lines[18].find("Undo the last change") == 1);
  CHECK(lines[19].find("M-x undo") == 1);
  CHECK(lines[15].find("undo") == std::string::npos);  // nothing above the list
}

namespace {
bool sameColor(const Color & a, const Color & b) {
  return a.getRed() == b.getRed() && a.getGreen() == b.getGreen() && a.getBlue() == b.getBlue();
}
}  // namespace

TEST(palette_list_is_a_raised_panel_but_the_description_and_query_use_the_display_background) {
  Fixture f;
  f.feed("undo");
  // Rows 16 and 17 list the two matches, 18 is the description, 19 the query.
  auto panel = f.styles.picker_bg_color;
  // The selected row (16) takes the cursor colour, the other the panel's.
  CHECK(f.buffer.at(16, 10).bg && sameColor(*f.buffer.at(16, 10).bg, f.styles.highlight_bg_color));
  CHECK(f.buffer.at(17, 10).bg && sameColor(*f.buffer.at(17, 10).bg, panel));
  for (int row : {18, 19}) {
    for (int col : {0, 1, 10, 79}) CHECK(!f.buffer.at(row, col).bg);
  }
  // The description is quiet and italic, so it does not read as a command.
  auto & description = f.buffer.at(18, 3);
  CHECK(description.italic);
  CHECK(description.fg && sameColor(*description.fg, f.styles.theme.text_secondary));
  CHECK(!f.buffer.at(16, 3).italic);
  CHECK(f.buffer.at(16, 3).fg && !sameColor(*f.buffer.at(16, 3).fg, *description.fg));
}

TEST(palette_shows_a_scrollbar_only_when_the_list_is_longer_than_its_rows) {
  Fixture few;
  CHECK(few.buffer.toPlainText().find("┃") == std::string::npos);

  StyleProvider styles;
  CellBuffer buffer{20, 80};
  SurfacePlane root{buffer, styles};
  CommandPalette palette;
  std::vector<PaletteEntry> many;
  for (int i = 0; i < 30; i++) many.push_back({"command-" + std::to_string(i), "", ""});
  palette.open(many);
  palette.show(root, 20, 80);
  root.refresh();
  // The thumb is at the top of the track in the last column, and moves down with the selection.
  auto thumb_at = [&](int row) { return buffer.at(row, 79).text == "┃"; };
  CHECK(thumb_at(6));
  for (int i = 0; i < 29; i++) offer(palette, key(Key::Down));
  palette.show(root, 20, 80);
  root.refresh();
  CHECK(!thumb_at(6));
  CHECK(thumb_at(17));
}

TEST(palette_names_are_proportional_runs_with_the_matched_letters_emphasised_where_the_display_lays_text_out) {
  StyleProvider styles;
  CellBuffer buffer{20, 80};
  SurfacePlane root{buffer, styles};
  root.setProportionalText(true);
  CommandPalette palette;
  palette.open(entries());
  for (const char * c = "tgv"; *c; c++) offer(palette, type(c));
  palette.show(root, 20, 80);
  root.refresh();
  bool found = false;
  for (auto & run : root.takeTextRuns()) {
    if (run.text != "toggle-view") continue;
    found = true;
    CHECK(run.font == TextFont::PROPORTIONAL && !run.emphasis.empty() && run.emphasis[0].first == 0);
  }
  CHECK(found);
}

namespace {
std::vector<PaletteEntry> manyEntries() {
  std::vector<PaletteEntry> many;
  for (int i = 0; i < 30; i++) many.push_back({"command-" + std::to_string(i), "", ""});
  return many;
}
}  // namespace

TEST(palette_wheel_scrolls_the_list_and_leaves_the_selection_where_it_is) {
  StyleProvider styles;
  CellBuffer buffer{20, 80};
  SurfacePlane root{buffer, styles};
  CommandPalette palette;
  palette.open(manyEntries());
  palette.show(root, 20, 80);
  for (int i = 0; i < 20; i++) palette.wheel(false);
  palette.show(root, 20, 80);
  root.refresh();
  CHECK(palette.chosen() && palette.chosen()->name == "command-0");  // out of view, still the selection
  CHECK(buffer.toPlainText().find("command-0\n") == std::string::npos);
  // Moving the selection brings the list back to it.
  palette.key(InputDispatcher::keyDownFor(key(Key::Down)));
  palette.show(root, 20, 80);
  root.refresh();
  CHECK(palette.chosen()->name == "command-1");
  CHECK(buffer.toPlainText().find("command-1") != std::string::npos);
}

TEST(palette_chooses_the_command_the_button_is_released_over_after_a_press_on_a_command) {
  Fixture f;
  // Rows 13-17 list the five commands.
  CHECK(f.palette.press(14, 10) == CommandPalette::Result::NONE);
  CHECK(f.palette.drag(16, 10) == CommandPalette::Result::NONE);  // the press follows the pointer
  CHECK(f.palette.click(16, 10) == CommandPalette::Result::CHOSEN);
  CHECK(f.palette.chosen()->name == "undo-redo" || f.palette.chosen()->name == "undo");
}

TEST(palette_release_off_the_commands_after_a_press_on_one_chooses_nothing) {
  Fixture f;
  f.palette.press(14, 10);
  CHECK(f.palette.click(19, 10) == CommandPalette::Result::NONE);  // the query row, inside the panel
  CHECK(f.palette.isOpen());
}

TEST(palette_cancels_only_when_the_press_and_the_release_are_outside) {
  Fixture f;
  f.palette.press(2, 10);
  CHECK(f.palette.click(2, 10) == CommandPalette::Result::CANCELLED);
  Fixture g;
  g.palette.press(14, 10);
  CHECK(g.palette.click(2, 10) == CommandPalette::Result::NONE);  // pressed on a command, let go outside
}

TEST(palette_list_eases_to_a_new_scroll_position_where_the_display_scrolls_smoothly) {
  StyleProvider styles;
  CellBuffer buffer{20, 80};
  SurfacePlane root{buffer, styles};
  root.setSmoothScroll(true);
  CommandPalette palette;
  palette.open(manyEntries());
  auto show = [&]() {
    palette.show(root, 20, 80);
    root.refresh();
    return root.takeBackdropLayers();
  };
  show();
  CHECK(!palette.animating());
  // Down past the last of the twelve rows: the list scrolls, and takes frames to get there.
  for (int i = 0; i < 14; i++) palette.key(InputDispatcher::keyDownFor(key(Key::Down)));
  bool shifted = false;
  CHECK(!palette.animating());  // nothing has been drawn for the new position yet
  for (int i = 0; i < 100; i++) {
    auto layers = show();
    for (auto & layer : layers)
      if (layer.scroll && layer.scroll->shift_rows > 0 && layer.scroll->shift_rows < 1) shifted = true;
    if (!palette.animating()) break;
    palette.tick(0.016);
  }
  CHECK(shifted);
  CHECK(!palette.animating());
  // The fifteenth of the names as they are listed (by name).
  auto names = palette.shownNames();
  CHECK(palette.chosen() && palette.chosen()->name == names[14]);
  CHECK(buffer.toPlainText().find(names[14]) != std::string::npos);
}

TEST(palette_reduced_motion_finishes_the_scroll_without_changing_the_selection) {
  StyleProvider styles;
  CellBuffer buffer{20, 80};
  SurfacePlane root{buffer, styles};
  root.setSmoothScroll(true);
  CommandPalette palette;
  palette.open(manyEntries());
  palette.show(root, 20, 80);
  for (int i = 0; i < 14; i++) palette.key(InputDispatcher::keyDownFor(key(Key::Down)));
  palette.show(root, 20, 80);
  palette.tick(0.016);
  CHECK(palette.animating());
  const auto name = palette.chosen()->name;
  styles.reduced_motion = true;
  palette.show(root, 20, 80);
  root.refresh();
  CHECK(!palette.animating());
  CHECK(palette.chosen()->name == name);
  CHECK(buffer.toPlainText().find(name) != std::string::npos);
  for (const auto & layer : root.takeBackdropLayers())
    CHECK(!layer.scroll || layer.scroll->shift_rows == 0.0);
}

TEST(palette_list_does_not_ease_where_the_display_does_not_scroll_smoothly) {
  StyleProvider styles;
  CellBuffer buffer{20, 80};
  SurfacePlane root{buffer, styles};
  CommandPalette palette;
  palette.open(manyEntries());
  palette.show(root, 20, 80);
  for (int i = 0; i < 14; i++) palette.key(InputDispatcher::keyDownFor(key(Key::Down)));
  palette.show(root, 20, 80);
  CHECK(!palette.animating());
}

TEST(palette_list_is_glass_where_the_display_blurs_pixels_and_opaque_elsewhere) {
  for (bool frosted : {true, false}) {
    StyleProvider styles;
    CellBuffer buffer{20, 80};
    SurfacePlane root{buffer, styles};
    root.setFrostedPopups(frosted);
    CommandPalette palette;
    palette.open(entries());
    palette.show(root, 20, 80);
    root.refresh();
    CHECK(root.takeBackdropLayers().empty() != frosted);
    bool see_through = false;
    for (int r = 0; r < buffer.rows(); r++)
      for (int c = 0; c < buffer.cols(); c++) see_through |= buffer.at(r, c).see_through;
    CHECK(see_through == frosted);
  }
}

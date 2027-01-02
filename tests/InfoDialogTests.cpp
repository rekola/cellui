#include "TestFramework.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>

#include "DialogSelection.h"

#include <cellui/SurfacePlane.h>
#include <cellui/InfoDialog.h>
#include <cellui/InfoModal.h>
#include <cellui/InputDispatcher.h>
#include <cellui/PlatformEventLoop.h>

#include <algorithm>

using namespace cellui;

TEST(infodialog_draws_a_titled_panel_without_a_border_around_wrapped_markdown) {
  StyleProvider styles;
  CellBuffer b(10, 24);
  SurfacePlane root(b, styles);
  InfoDialog d;
  CHECK(!d.isOpen());
  d.show(root, "About", "# Hi\n\nSome *words* here", 20, 8);
  d.move(1, 2);
  root.refresh();
  CHECK(d.isOpen());
  CHECK(d.rows() == 7 && d.width() == 20);
  CHECK(b.toPlainText() ==
        "\n\n"
        "    About\n"
        "\n"
        "    Hi\n"
        "\n"
        "    Some words here\n");
  CHECK(b.at(2, 4).bold());
}

TEST(infodialog_cuts_text_that_does_not_fit_the_rows) {
  StyleProvider styles;
  CellBuffer b(6, 20);
  SurfacePlane root(b, styles);
  InfoDialog d;
  d.show(root, "T", "one\n\ntwo\n\nthree", 16, 6);
  d.move(0, 0);
  root.refresh();
  CHECK(d.rows() == 6);
  CHECK(b.toPlainText().find("three") == std::string::npos);
  CHECK(b.toPlainText().find("one") != std::string::npos);
}

TEST(infodialog_bold_and_italic_runs_keep_their_style) {
  StyleProvider styles;
  CellBuffer b(8, 30);
  SurfacePlane root(b, styles);
  InfoDialog d;
  d.show(root, "T", "plain **bold** and *italic*", 28, 8);
  d.move(0, 0);
  root.refresh();
  // Row 3: "plain bold and italic" - the text starts in column 2.
  CHECK(!b.at(3, 2).bold());
  CHECK(b.at(3, 8).bold());
  CHECK(b.at(3, 17).italic);
}

TEST(infodialog_center_and_close) {
  StyleProvider styles;
  CellBuffer b(10, 30);
  SurfacePlane root(b, styles);
  InfoDialog d;
  d.show(root, "T", "x", 10, 6);
  d.center(10, 30);
  root.refresh();
  CHECK(b.at(3, 12).text == "T");
  d.close();
  root.refresh();
  CHECK(!d.isOpen());
  CHECK(b.toPlainText().empty());
}

TEST(infodialog_italic_ends_with_its_run) {
  StyleProvider styles;
  CellBuffer b(7, 30);
  SurfacePlane root(b, styles);
  InfoDialog d;
  d.show(root, "T", "a *b* c", 28, 7);
  root.refresh();
  // Row 3: "a b c" - "a" at column 2, "b" at 4, "c" at 6.
  CHECK(!b.at(3, 2).italic);
  CHECK(b.at(3, 4).italic);
  CHECK(!b.at(3, 6).italic);
}

TEST(infodialog_sets_each_line_as_one_proportional_run_where_the_display_lays_text_out) {
  StyleProvider styles;
  CellBuffer b(9, 30);
  SurfacePlane root(b, styles);
  root.setProportionalText(true);
  root.setTextMeasure([](const std::string & text, const TextStyle &, const TextEmphasis &, double) { return static_cast<double>(text.size()) / 2; });
  InfoDialog d;
  // 39 letters: two lines in cells, one where a letter is half a cell wide.
  d.show(root, "T", "plain **bold** and *italic* or **some *both* here**", 28, 9);
  d.move(0, 0);
  root.refresh();
  CHECK(d.rows() == 5);
  auto runs = root.takeTextRuns();
  CHECK(runs.size() == 2);
  for (const TextRun & run : runs) CHECK(run.font == TextFont::PROPORTIONAL);
  const auto line = std::find_if(runs.begin(), runs.end(), [](const TextRun & r) { return r.text != "T"; });
  CHECK(line != runs.end());
  if (line == runs.end()) return;
  CHECK(line->text == "plain bold and italic or some both here");
  using Ranges = std::vector<std::pair<int, int>>;
  CHECK((line->emphasis == Ranges{ { 6, 10 }, { 25, 29 }, { 30, 34 }, { 35, 39 } }));  // the spaces between words are plain
  CHECK((line->italic_ranges == Ranges{ { 15, 21 }, { 30, 34 } }));
}

TEST(infodialog_is_glass_where_the_display_blurs_pixels_with_a_border_instead_of_an_edge) {
  for (bool frosted : {true, false}) {
    StyleProvider styles;
    CellBuffer b(10, 24);
    SurfacePlane root(b, styles);
    root.setFrostedPopups(frosted);
    InfoDialog d;
    d.show(root, "About", "Some words", 20, 8);
    d.move(1, 2);
    root.refresh();
    bool bordered = false;
    for (const ElevatedArea & a : root.takeElevations()) bordered |= a.border_px > 0;
    CHECK(bordered);
    CHECK(root.takeBackdropLayers().empty() != frosted);
  }
}

TEST(text_selected_after_a_bold_part_is_the_text_that_is_marked) {
  StyleProvider styles;
  CellBuffer b(3, 40);
  SurfacePlane root(b, styles);
  root.setProportionalText(true);
  // Bold letters are three cells wide, the others one.
  root.setTextMeasure([](const std::string & text, const TextStyle &, const TextEmphasis & emphasis, double) {
    double width = 0;
    for (size_t i = 0; i < text.size(); i++) {
      bool bold = false;
      for (const auto & [from, to] : emphasis.ranges) bold |= static_cast<int>(i) >= from && static_cast<int>(i) < to;
      width += bold ? 3 : 1;
    }
    return width;
  });
  root.putEmphasisedText(1, 0, 40, "aaa bcdef", TextStyle{}, TextEmphasis{ { { 0, 3 } }, Color{}, {}, true, {} });
  root.refresh();
  FrameInfo info;
  info.text_runs = root.takeTextRuns();
  const ComposedText composed(b, info);
  TextRange range{ { 0, 0, 3, 40, 1 }, { 1, 10 }, { 1, 12 } };
  CHECK(composed.copy(range, root) == "bcd");
}

TEST(a_selection_over_a_large_title_begun_on_either_row_copies_it_once) {
  StyleProvider styles;
  CellBuffer b(5, 20);
  SurfacePlane root(b, styles);
  root.setProportionalText(true);
  root.setMaxFontScale(2);
  root.putText(1, 0, TextBox{2, 10, 2.0}, "Title", {});
  root.putstr(3, 0, "below");
  root.refresh();
  FrameInfo info;
  info.text_runs = root.takeTextRuns();
  const ComposedText composed(b, info);
  for (int row : {1, 2}) {
    CHECK(composed.lineOf(row, 3) == 1);
    TextRange range{ { 0, 0, 5, 20, 1 }, { composed.lineOf(row, 0), 0 }, { 3, 4 } };
    CHECK(composed.copy(range, root) == "Title\nbelow");
    // The tint marks the same columns in all the rows of the box.
    TextRange one{ { 0, 0, 5, 20, 1 }, { composed.lineOf(row, 2), 2 }, { composed.lineOf(row, 4), 4 } };
    std::set<std::pair<int, int>> marked;
    composed.cells(one, [&](int r, int c) { marked.emplace(r, c); });
    CHECK((marked == std::set<std::pair<int, int>>{ { 1, 2 }, { 1, 3 }, { 1, 4 }, { 2, 2 }, { 2, 3 }, { 2, 4 } }));
  }
}

namespace {

// A dialog of `source` on a display that lays text out, a letter a column at the normal size, and scales it or not.
struct Shown {
  StyleProvider styles;
  CellBuffer cells{20, 30};
  SurfacePlane root{cells, styles};
  InfoDialog dialog;
  std::vector<TextRun> runs;
  Shown(const std::string & source, int max_rows, double max_scale) {
    root.setProportionalText(true);
    root.setMaxFontScale(max_scale);
    root.setTextMeasure([](const std::string & text, const TextStyle &, const TextEmphasis &, double scale) {
      return static_cast<double>(text.size()) * scale;
    });
    dialog.show(root, "T", source, 20, max_rows);
    root.refresh();
    runs = root.takeTextRuns();
  }
  double scaleOf(const std::string & text) const {
    for (const TextRun & run : runs) {
      if (run.text == text) return run.font_scale;
    }
    return 0.0;
  }
};

}  // namespace

TEST(infodialog_is_as_high_as_its_text_with_large_headings_and_has_normal_ones_for_lack_of_room) {
  const std::string source = "# One\n\nbody\n\n## Two\n\nmore";
  // Two headings of two rows, two lines and three gaps, in four rows of the dialog's own.
  Shown large(source, 20, 8);
  CHECK(large.dialog.rows() == 13);
  CHECK(large.scaleOf("One") == 2.0 && large.scaleOf("Two") == 1.5);
  Shown one_short(source, 12, 8);
  CHECK(one_short.dialog.rows() == 11);
  CHECK(one_short.scaleOf("One") == 1.0 && one_short.scaleOf("Two") == 1.0 && one_short.scaleOf("more") == 1.0);
  Shown cut(source, 9, 8);
  CHECK(cut.dialog.rows() == 9);
  CHECK(cut.scaleOf("One") == 1.0 && cut.scaleOf("more") == 0.0);
}

TEST(infodialog_has_normal_headings_when_a_word_of_one_is_too_wide_at_its_size) {
  Shown shown("# Abcdefghij\n\n## Two", 20, 8);
  CHECK(shown.scaleOf("Abcdefghij") == 1.0 && shown.scaleOf("Two") == 1.0);
}

TEST(infodialog_has_the_same_characters_in_the_same_cells_where_the_display_does_not_scale_text) {
  const std::string source = "# One\n\nbody **bold**\n\n## Two\n\n### Three";
  StyleProvider styles;
  CellBuffer headings(14, 30), plain(14, 30);
  for (auto [cells, text] : {std::pair{&headings, source}, std::pair{&plain, std::string("One\n\nbody **bold**\n\nTwo\n\nThree")}}) {
    SurfacePlane root(*cells, styles);
    InfoDialog dialog;
    dialog.show(root, "T", text, 20, 14);
    dialog.move(0, 0);
    root.refresh();
  }
  CHECK(headings.toPlainText() == plain.toPlainText());
}

namespace {

// The dialog's cells, then its runs with their boxes and scales.
std::string described(const Shown & shown) {
  std::string out = shown.cells.toPlainText();
  for (const TextRun & run : shown.runs) {
    char scale[16];
    std::snprintf(scale, sizeof scale, "%d/10", static_cast<int>(run.font_scale * 10 + 0.5));
    out += std::to_string(run.box_row) + "," + std::to_string(run.box_col) + " " + std::to_string(run.box_rows) + "x" +
           std::to_string(run.box_cols) + " " + scale + (run.underline ? " underlined" : "") + " |" + run.text + "|\n";
  }
  return out;
}

void checkGolden(const std::string & name, const std::string & page) {
  const std::string path = std::string(CELLUI_TEST_DIR) + "/golden/" + name;
  if (std::getenv("CELLUI_UPDATE_GOLDEN")) std::ofstream(path, std::ios::binary) << page;
  std::ifstream in(path, std::ios::binary);
  CHECK(in.good());
  std::stringstream expected;
  expected << in.rdbuf();
  CHECK(page == expected.str());
}

}  // namespace

TEST(infodialog_matches_its_golden_files) {
  const std::string source = "# One\n\nSome words of *text*.\n\n## Two\n\n### Three\n\n#### Four";
  checkGolden("infodialog_large.txt", described(Shown(source, 20, 8)));
  checkGolden("infodialog_no_room.txt", described(Shown(source, 13, 8)));
  checkGolden("infodialog_unscaled.txt", described(Shown(source, 20, 1)));
}

namespace {

Input key(int id) { return Input(id, 0, 0, false, false, false, false, Input::Kind::PRESS); }

// An InfoModal on a screen of `rows` x 40 that is given one input a turn, and what the screen showed after each.
struct ModalRun {
  StyleProvider styles;
  CellBuffer buffer;
  SurfacePlane screen;
  Widget root;
  InputDispatcher dispatcher{root};
  PlatformEventLoop loop;
  std::vector<Input> script;
  std::vector<std::string> seen;
  std::vector<CellArea> controls;

  explicit ModalRun(int rows) : buffer(rows, 40), screen(buffer, styles) {
    screen.setMaxFontScale(7);
    screen.setWholeFontScales(true);
  }
  void run(const std::string & text) {
    InfoModal modal(root, screen, loop, "Title", text);
    loop.setBefore([] { return 0; });
    size_t turn = 0;
    auto frame = loop.onFrame([&] {
      screen.refresh();
      seen.push_back(buffer.toPlainText());
      controls.push_back(modal.pointerControl());
      if (turn < script.size()) dispatcher.offer(script[turn++]);
      else loop.quit();
    });
    modal.showModal();
  }
};

bool has(const std::string & screen, const std::string & text) { return screen.find(text) != std::string::npos; }

const char * const kLong = "one\n\ntwo\n\nthree\n\nfour\n\nfive\n\nsix\n\nlast line";

}  // namespace

TEST(infomodal_scrolls_a_long_text_to_its_last_line_by_keys_wheel_and_scrollbar) {
  ModalRun keys(10);
  keys.script = {key(Key::Down), key(Key::Down), key(Key::End), key(Key::Home), key(Key::PageDown)};
  keys.run(kLong);
  CHECK(has(keys.seen[0], "one") && !has(keys.seen[0], "last line"));
  CHECK(!has(keys.seen[2], "one") && has(keys.seen[2], "two"));
  CHECK(has(keys.seen[3], "last line") && has(keys.seen[3], "Title"));
  CHECK(has(keys.seen[4], "one"));
  CHECK(!has(keys.seen[5], "one"));

  ModalRun wheel(10);
  wheel.script = std::vector<Input>(20, Input(Key::Button5, 5, 5, false, false, false, false, Input::Kind::PRESS));
  wheel.run(kLong);
  CHECK(has(wheel.seen.back(), "last line"));

  ModalRun bar(10);
  bar.run(kLong);
  const CellArea control = bar.controls.back();
  CHECK(control.cols == 1 && control.rows == 6);
  bar.seen.clear();
  bar.script = {Input(Key::Button1, control.row + control.rows - 1, control.col, false, false, false, false, Input::Kind::PRESS),
                Input(Key::Button1, control.row + control.rows - 1, control.col, false, false, false, false, Input::Kind::RELEASE)};
  bar.run(kLong);
  CHECK(has(bar.seen.back(), "last line"));
}

TEST(infomodal_keeps_large_headings_when_the_text_scrolls) {
  ModalRun run(10);
  run.script = {key(Key::End)};
  run.run("# Big\n\none\n\ntwo\n\nthree\n\nfour\n\n# Bigger");
  // A large heading's cells hold no characters: its rows are empty here, where a normal one would show.
  CHECK(!has(run.seen[0], "Big"));
  CHECK(has(run.seen[0], "one") && has(run.seen[1], "four") && !has(run.seen[1], "Bigger"));
}

TEST(infomodal_has_no_scrollbar_for_a_text_that_fits) {
  ModalRun run(12);
  run.script = {key(Key::End)};
  run.run("short");
  CHECK(run.controls.back() == CellArea{});
  CHECK(run.seen[0] == run.seen[1]);
}

TEST(infodialog_text_has_the_strong_ink_and_a_muted_heading_the_secondary_one) {
  StyleProvider styles;
  styles.window_accent_fg_color = Color(200, 10, 10);
  styles.theme.text_secondary = Color(10, 200, 10);
  CellBuffer b(10, 30);
  SurfacePlane root(b, styles);
  InfoDialog d;
  d.show(root, "T", "plain\n\n###### muted", 28, 10);
  d.move(0, 0);
  root.refresh();
  CHECK(b.at(3, 2).fg == styles.window_accent_fg_color);
  CHECK(b.at(5, 2).fg == styles.theme.text_secondary);
}

TEST(infomodal_scrolls_without_measuring_its_text_again) {
  ModalRun run(10);
  int measured = 0;
  run.screen.setProportionalText(true);
  run.screen.setTextMeasure([&](const std::string & text, const TextStyle &, const TextEmphasis &, double) {
    measured++;
    return static_cast<double>(text.size());
  });
  std::vector<int> counts;
  run.script = {key(Key::Down), key(Key::End), key(Key::Home)};
  const Connection count = run.loop.onFrame([&] { counts.push_back(measured); });
  run.run(kLong);
  CHECK(counts.size() > 3 && counts[1] > 0);
  CHECK(counts.back() == counts[1]);
}

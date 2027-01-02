#include "TestFramework.h"

#include <set>

#include "DialogSelection.h"

#include <cellui/SurfacePlane.h>
#include <cellui/InfoDialog.h>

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

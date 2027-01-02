#include <cellui/term/CellCharts.h>
#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/Gallery.h>

#include <cstdlib>
#include <fstream>
#include <sstream>

using namespace cellui;

namespace {

std::string renderPage(int & rows) {
  Theme theme = Theme::dark();
  StyleProvider styles(theme);
  CellBuffer buffer(140, 72);
  SurfacePlane plane(buffer, styles);
  Gallery gallery(plane, theme, term::cellCharts());
  plane.refresh();
  rows = gallery.rows();
  return buffer.toPlainText();
}

}  // namespace

// The page as plain text is compared with tests/golden/gallery.txt. After a
// deliberate change, run the tests with CELLUI_UPDATE_GOLDEN=1 to rewrite it.
TEST(gallery_page_matches_the_golden_text) {
  int rows = 0;
  std::string page = renderPage(rows);
  std::string path = std::string(CELLUI_TEST_DIR) + "/golden/gallery.txt";
  if (std::getenv("CELLUI_UPDATE_GOLDEN")) {
    std::ofstream(path, std::ios::binary) << page;
  }
  std::ifstream in(path, std::ios::binary);
  CHECK(in.good());
  std::stringstream expected;
  expected << in.rdbuf();
  CHECK(page == expected.str());
}

TEST(gallery_row_count_matches_the_text) {
  int rows = 0;
  std::string page = renderPage(rows);
  int lines = 0;
  for (char c : page) lines += c == '\n';
  CHECK(rows > 40);
  // The page ends with a widget a few rows tall that draws on only some of
  // them, so the text has at most as many lines as the page has rows.
  CHECK(lines <= rows && rows - lines < 6);
}

TEST(gallery_ansi_carries_the_theme_colours) {
  Theme theme = Theme::dark();
  StyleProvider styles(theme);
  CellBuffer buffer(140, 72);
  SurfacePlane plane(buffer, styles);
  Gallery gallery(plane, theme, term::cellCharts());
  plane.refresh();
  std::string ansi = buffer.toAnsi(gallery.rows());
  // The accent token #75d4eb is a background in the accent list.
  CHECK(ansi.find("48;2;117;212;235") != std::string::npos);
  // Bold, italic and underline each appear.
  CHECK(ansi.find(";1") != std::string::npos);
  CHECK(ansi.find(";3") != std::string::npos);
  CHECK(ansi.find(";4") != std::string::npos);
  CHECK(ansi.size() > 4000);
}

namespace {

// The runs of the page as a window composes it: each with its box, and the stretches of the cells that show it.
std::string renderRuns() {
  Theme theme = Theme::dark();
  StyleProvider styles(theme);
  CellBuffer buffer(140, 72);
  SurfacePlane plane(buffer, styles);
  plane.setProportionalText(true);
  Gallery gallery(plane, theme, term::cellCharts());
  plane.refresh();
  const auto runs = plane.takeTextRuns();
  std::string out;
  for (size_t i = 0; i < runs.size(); i++) {
    const TextRun & run = runs[i];
    std::string shown;
    for (int r = 0; r < buffer.rows(); r++) {
      for (int c = 0; c < buffer.cols(); c++) {
        if (buffer.at(r, c).text_run != static_cast<int>(i) + 1) continue;
        const int from = c;
        while (c + 1 < buffer.cols() && buffer.at(r, c + 1).text_run == static_cast<int>(i) + 1) c++;
        shown += " " + std::to_string(r) + ":" + std::to_string(from) + "-" + std::to_string(c);
      }
    }
    if (shown.empty()) continue;
    out += std::to_string(run.box_row) + "," + std::to_string(run.box_col) + " " + std::to_string(run.box_rows) + "x" +
           std::to_string(run.box_cols) + " |" + run.text + "| shows" + shown + "\n";
  }
  return out;
}

}  // namespace

TEST(gallery_runs_match_the_golden_text) {
  const std::string page = renderRuns();
  const std::string path = std::string(CELLUI_TEST_DIR) + "/golden/gallery_runs.txt";
  if (std::getenv("CELLUI_UPDATE_GOLDEN")) std::ofstream(path, std::ios::binary) << page;
  std::ifstream in(path, std::ios::binary);
  CHECK(in.good());
  std::stringstream expected;
  expected << in.rdbuf();
  CHECK(page == expected.str());
}

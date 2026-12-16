#include "TestFramework.h"

#include <cellui/StyleProvider.h>
#include <cellui/StyledText.h>
#include <cellui/Utf8.h>
#include <cellui/term/Sgr.h>

using namespace cellui;

namespace {
StyledLine cell(const std::string & name, const std::string & note) { return StyledLine().add(name, TextRole::STRONG).add("  " + note, TextRole::QUIET); }
std::vector<std::string> plain(const std::vector<StyledLine> & lines) {
  std::vector<std::string> out;
  for (const StyledLine & l : lines) out.push_back(l.plain());
  return out;
}
}  // namespace

TEST(flow_columns_fills_down_each_column_first_and_pads_to_the_widest) {
  std::vector<StyledLine> cells{StyledLine("a"), StyledLine("bb"), StyledLine("ccc"), StyledLine("d"), StyledLine("e")};
  auto lines = plain(flowColumns(cells, 80, 2, 2));
  // Three rows: a bb ccc down the first column, d e down the second.
  CHECK((lines == std::vector<std::string>{"a    d", "bb   e", "ccc"}));
}

TEST(flow_columns_cuts_a_cell_to_its_share_and_falls_back_to_fewer_columns) {
  std::vector<StyledLine> cells{cell("show-top-etfs", "Show the top performers of ETFs over every period, as cards"), cell("quit", "Leave the program")};
  auto two = plain(flowColumns(cells, 60, 2, 2, "~"));
  CHECK(two.size() == 1);
  CHECK(utf8::displayWidth(two[0]) <= 60);
  CHECK(two[0].find('~') != std::string::npos);
  auto narrow = plain(flowColumns(cells, 20, 2, 2, "~"));  // 9 columns each is no use
  CHECK(narrow.size() == 2);
  for (const std::string & l : narrow) CHECK(utf8::displayWidth(l) <= 20);
}

TEST(flow_columns_never_pads_the_last_cell_of_a_line) {
  std::vector<StyledLine> cells{StyledLine("one"), StyledLine("two"), StyledLine("three")};
  for (const StyledLine & l : flowColumns(cells, 40, 2, 2)) CHECK(l.plain().back() != ' ');
}

TEST(truncate_line_keeps_the_looks_and_counts_the_ellipsis) {
  const StyledLine cut = truncateLine(cell("name", "a long note"), 10, "~");
  CHECK(cut.plain() == "name  a l~");
  CHECK(cut.width() == 10);
  CHECK(cut.spans.front().role == TextRole::STRONG && cut.spans.back().role == TextRole::QUIET);
  CHECK(truncateLine(StyledLine("short"), 10).plain() == "short");
}

TEST(render_sgr_writes_colour_only_as_deep_as_the_terminal_and_none_for_none) {
  StyleProvider styles;
  StyledLine line;
  line.add("up", TextRole::PLAIN, Color("#ff0000")).add(" plain");
  CHECK(term::renderSgr(line, styles, term::ColorDepth::NONE) == "up plain");
  CHECK(term::renderSgr(line, styles, term::ColorDepth::TRUECOLOR) == "\x1b[38;2;255;0;0mup\x1b[0m plain");
  CHECK(term::renderSgr(line, styles, term::ColorDepth::C8) == "\x1b[31mup\x1b[0m plain");
  CHECK(term::renderSgr(line, styles, term::ColorDepth::C16) == "\x1b[91mup\x1b[0m plain");
  CHECK(term::renderSgr(line, styles, term::ColorDepth::C256).find("38;5;") != std::string::npos);
}

TEST(color_depth_follows_the_override_then_colorterm_then_term) {
  term::Environment e;
  e.term = "xterm";
  CHECK(term::colorDepthFromEnvironment(e) == term::ColorDepth::C16);
  e.term = "xterm-256color";
  CHECK(term::colorDepthFromEnvironment(e) == term::ColorDepth::C256);
  e.colorterm = "truecolor";
  CHECK(term::colorDepthFromEnvironment(e) == term::ColorDepth::TRUECOLOR);
  e.colors_override = "none";
  CHECK(term::colorDepthFromEnvironment(e) == term::ColorDepth::NONE);
  e.colors_override = "";
  e.term = "dumb";
  CHECK(term::colorDepthFromEnvironment(e) == term::ColorDepth::NONE);
}

TEST(align_columns_sets_each_column_as_wide_as_its_widest_and_cuts_only_the_last) {
  std::vector<std::vector<StyledLine>> rows{{StyledLine("go"), StyledLine("Run it")}, {StyledLine("version"), StyledLine("Show the version of the program and of the tools it was built with")}};
  auto lines = plain(alignColumns(rows, 40, 2, "~"));
  CHECK(lines.size() == 2);
  CHECK(lines[0] == "go       Run it");  // the names' column is as wide as "version"
  CHECK(lines[1].size() == 40 && lines[1].substr(0, 9) == "version  " && lines[1].back() == '~');
}

TEST(align_columns_sets_a_right_column_against_its_edge_and_leaves_no_trailing_blank) {
  std::vector<std::vector<StyledLine>> rows{{StyledLine("A"), StyledLine("9.5"), StyledLine("Alpha")}, {StyledLine("BB"), StyledLine("120.25"), StyledLine("")}};
  auto lines = plain(alignColumns(rows, 40, 2, "~", {false, true, false}));
  CHECK(lines[0] == "A      9.5  Alpha");
  CHECK(lines[1] == "BB  120.25");
  CHECK(alignColumns({}, 40).empty());
}

TEST(wrap_styled_breaks_at_newlines_and_at_the_width_and_keeps_each_look) {
  Color red("#ff0000");
  StyledLine line;
  line.add("ab", TextRole::PLAIN).add("cdef\ng", TextRole::PLAIN, red);
  auto rows = wrapStyled(line, 4);
  CHECK((plain(rows) == std::vector<std::string>{"abcd", "ef", "g"}));
  CHECK(rows[0].spans.size() == 2);  // "ab" plain, "cd" red
  CHECK(rows[0].spans[1].color.has_value());
  CHECK(rows[1].spans.size() == 1);
  CHECK(wrapStyled(StyledLine(), 4).size() == 1);  // an empty line is one empty row
}

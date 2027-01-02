#include "TestFramework.h"

#include <tuple>

#include <cellui/Markdown.h>
#include <cellui/StyleProvider.h>
#include <cellui/SurfacePlane.h>

#include "MarkdownLayout.h"

using namespace cellui;

using namespace markdown;

TEST(markdown_parses_headings_and_paragraphs) {
  auto doc = parse("# Title\n\nfirst line\nsecond line\n\nlast");
  CHECK(doc.size() == 3);
  CHECK(doc[0].kind == Block::Kind::HEADING);
  CHECK(doc[0].level == 1);
  CHECK(doc[0].spans.size() == 1 && doc[0].spans[0].text == "Title");
  CHECK(doc[1].kind == Block::Kind::PARAGRAPH);
  CHECK(doc[1].spans[0].text == "first line second line");
  CHECK(doc[2].spans[0].text == "last");
}

TEST(markdown_heading_interrupts_paragraph) {
  auto doc = parse("text\n## Sub\nmore");
  CHECK(doc.size() == 3);
  CHECK(doc[1].kind == Block::Kind::HEADING && doc[1].level == 2);
}

TEST(markdown_parses_emphasis) {
  auto doc = parse("a *b* **c** d");
  CHECK(doc.size() == 1);
  auto & spans = doc[0].spans;
  CHECK(spans.size() == 5);
  CHECK(spans[0].text == "a " && !spans[0].bold && !spans[0].italic);
  CHECK(spans[1].text == "b" && spans[1].italic && !spans[1].bold);
  CHECK(spans[3].text == "c" && spans[3].bold && !spans[3].italic);
  CHECK(spans[4].text == " d");
}

TEST(markdown_unmatched_marker_is_literal) {
  auto doc = parse("2 * 3");
  CHECK(doc[0].spans.size() == 1 && doc[0].spans[0].text == "2 * 3");
}

TEST(markdown_escape_round_trips) {
  std::string raw = "# a *b* \\c";
  auto doc = parse(escape(raw));
  CHECK(doc.size() == 1);
  CHECK(doc[0].kind == Block::Kind::PARAGRAPH);
  CHECK(doc[0].spans.size() == 1 && doc[0].spans[0].text == raw);
}

TEST(markdown_layout_wraps_and_separates_blocks) {
  auto lines = layoutSized(parse("# Hi\n\naaa bbb ccc"), 7, kNormalSizes);
  CHECK(lines.size() == 4);
  CHECK(lines[0].runs[0].text == "Hi" && lines[0].runs[0].bold);
  CHECK(lines[1].runs.empty());
  CHECK(lines[2].runs[0].text == "aaa bbb");
  CHECK(lines[3].runs[0].text == "ccc");
}

TEST(markdown_layout_keeps_styles_and_glues_adjacent_runs) {
  auto lines = layoutSized(parse("**ab**cd *e*"), 20, kNormalSizes);
  CHECK(lines.size() == 1);
  CHECK(lines[0].runs.size() == 3);
  CHECK(lines[0].runs[0].text == "ab" && lines[0].runs[0].bold);
  CHECK(lines[0].runs[1].text == "cd " && !lines[0].runs[1].bold);
  CHECK(lines[0].runs[2].text == "e" && lines[0].runs[2].italic);
}

TEST(markdown_layout_never_breaks_inside_a_word_whose_style_changes) {
  const Document doc = parse("aa bb cc**dddd**ee f *gg*hh");
  for (int width = 1; width <= 30; width++) {
    std::vector<std::string> words;
    for (const Line & line : layoutSized(doc, width, kNormalSizes)) {
      std::string text;
      for (const Run & run : line.runs) text += run.text;
      for (size_t from = 0; from < text.size();) {
        const size_t to = std::min(text.find(' ', from), text.size());
        words.push_back(text.substr(from, to - from));
        from = to + 1;
      }
    }
    CHECK((words == std::vector<std::string>{"aa", "bb", "ccddddee", "f", "gghh"}));
  }
}

TEST(markdown_layout_gives_a_space_the_style_its_neighbours_share) {
  const auto heading = layoutSized(parse("# Two bold words"), 40, kNormalSizes);
  CHECK(heading.size() == 1 && heading[0].runs.size() == 1 && heading[0].runs[0].bold);
  const auto mixed = layoutSized(parse("**a** b **c** **d**"), 40, kNormalSizes);
  CHECK(mixed.size() == 1 && mixed[0].runs.size() == 3);
  CHECK(mixed[0].runs[1].text == " b " && !mixed[0].runs[1].bold);
  CHECK(mixed[0].runs[2].text == "c d" && mixed[0].runs[2].bold);
}

TEST(markdown_layout_tells_the_six_levels_apart_at_their_sizes_and_at_the_normal_one) {
  const Document doc = parse("# a\n\n## a\n\n### a\n\n#### a\n\n##### a\n\n###### a\n\n**a**");
  for (const Sizes & sizes : {kLargeSizes, kNormalSizes}) {
    const auto lines = layoutSized(doc, 20, sizes);
    CHECK(lines.size() == 13);
    auto look = [&](size_t i, bool with_colour) {
      const Line & line = lines[i * 2];
      return std::tuple(line.rows, line.font_scale, line.runs[0].bold, line.runs[0].italic, line.underline,
                        with_colour ? line.role : Role::TEXT);
    };
    const bool normal = sizes[0].scale == 1.0;
    for (size_t a = 0; a < 6; a++) {
      for (size_t b = a + 1; b < 6; b++) {
        CHECK(look(a, true) != look(b, true));
        // Without colour two pairs look alike.
        const bool alike = (normal && a == 0 && b == 1) || (a == 4 && b == 5);
        CHECK((look(a, false) == look(b, false)) == alike);
      }
    }
    // Levels 4 to 6 differ from a bold word in a paragraph too.
    for (size_t a = 3; a < 6; a++) CHECK(!lines[a * 2].runs[0].bold && lines[12].runs[0].bold);
  }
}

TEST(markdown_layout_sets_what_is_italic_in_an_italic_heading_upright) {
  const auto lines = layoutSized(parse("##### a *b* **c**"), 20, kNormalSizes);
  const auto & runs = lines[0].runs;
  CHECK(runs.size() >= 3);
  for (const Run & run : runs) {
    if (run.text == "b") CHECK(!run.italic);
    if (run.text == "c") CHECK(run.italic && run.bold);
  }
}

TEST(markdown_layout_wraps_a_heading_at_its_scale_and_counts_each_line_at_full_height) {
  // A character is as many columns as the scale.
  const Measure measure = [](const Line & line) {
    size_t n = 0;
    for (const Run & run : line.runs) n += run.text.size();
    return static_cast<double>(n) * line.font_scale;
  };
  const auto lines = layoutSized(parse("# aaaa bbbb\n\ncccc dddd"), 12, kLargeSizes, measure);
  CHECK(lines.size() == 4);
  CHECK(lines[0].runs[0].text == "aaaa" && lines[1].runs[0].text == "bbbb");
  CHECK(lines[0].rows == 2 && lines[1].rows == 2);
  CHECK(lines[2].runs.empty() && lines[2].rows == 1);
  CHECK(lines[3].runs[0].text == "cccc dddd");
  CHECK(screenRows(lines) == 6);
}

TEST(markdown_layout_makes_only_the_first_level_large_where_the_display_draws_whole_scales_alone) {
  StyleProvider styles;
  CellBuffer cells(20, 40);
  SurfacePlane plane(cells, styles);
  plane.setMaxFontScale(7);
  plane.setWholeFontScales(true);
  const auto lines = layout(parse("# a\n\n## b\n\n### c"), 30, plane);
  CHECK(lines.size() == 5);
  CHECK(lines[0].rows == 2 && lines[0].font_scale == 2.0);
  CHECK(lines[2].rows == 1 && lines[2].underline);
  CHECK(lines[4].rows == 1 && !lines[4].underline);
}

// Text set, drawn and packed in memory: no display, no graphics device.
#include "GlyphSheet.h"
#include "TestFramework.h"

#include "TextParts.h"
#include "TextRunRasterizer.h"
#include "TextRunSheet.h"

#include <cmath>
#include <thread>

using namespace cellui;

namespace {

std::unique_ptr<TextRunRasterizer> fonts(int cell_w = 8, int cell_h = 16) { return TextRunRasterizer::create(cell_w, cell_h, "sans-serif", "monospace"); }

TextRun runOf(const std::string & text, TextAlign align = TextAlign::LEFT) {
  TextRun run;
  run.text = text;
  run.align = align;
  return run;
}

// The first and last column with ink, -1 without any.
std::pair<int, int> inkColumns(const std::vector<uint8_t> & coverage, int w) {
  int first = -1, last = -1;
  for (size_t i = 0; i < coverage.size(); i++) {
    const int col = static_cast<int>(i % static_cast<size_t>(w));
    if (coverage[i] < 64) continue;
    if (first < 0 || col < first) first = col;
    last = std::max(last, col);
  }
  return {first, last};
}

}  // namespace

TEST(atlas_sheet_packs_boxes_on_shelves_without_overlap) {
  AtlasSheet sheet({16, 8, 8, 8}, 1);
  const auto a = sheet.place(6, 2), b = sheet.place(6, 4), c = sheet.place(6, 3);
  CHECK(a && b && c);
  CHECK(a->x == 0 && a->y == 0 && b->x == 6 && b->y == 0);
  CHECK(c->x == 0 && c->y == 4);  // below the tallest of the shelf before
  CHECK(!sheet.place(17, 1));     // wider than the sheet
  CHECK(!sheet.place(16, 2));     // below what is there is one row too few
}

TEST(atlas_sheet_grows_to_its_limit_and_past_it_only_when_a_frame_emptied_it) {
  AtlasSheet sheet({8, 4, 8, 32}, 1);
  sheet.beginFrame();
  CHECK(sheet.place(8, 4) && sheet.height() == 4);
  *sheet.row(3, 2) = 7;
  CHECK(sheet.place(8, 4) && sheet.height() == 8);
  CHECK(*sheet.row(3, 2) == 7);  // what was drawn stays
  CHECK(!sheet.place(8, 4));
  sheet.clear();
  CHECK(*sheet.row(3, 2) == 0);
  for (int i = 0; i < 8; i++) CHECK(sheet.place(8, 4).has_value());
  CHECK(sheet.height() == 32 && !sheet.place(8, 4));
  sheet.beginFrame();
  CHECK(!sheet.place(8, 4));
}

TEST(atlas_sheet_says_which_rows_changed) {
  AtlasSheet sheet({8, 8, 16, 16}, 4);
  CHECK(sheet.changedRows() == std::make_pair(0, 8));  // new: all of it
  sheet.clean();
  CHECK(sheet.changedRows().first == sheet.changedRows().second);
  CHECK(sheet.place(8, 2) && sheet.place(8, 3));
  CHECK(sheet.changedRows() == std::make_pair(0, 5));
  sheet.clean();
  CHECK(sheet.place(4, 2).has_value());
  CHECK(sheet.changedRows() == std::make_pair(5, 7));
}

TEST(text_run_width_counts_the_spaces_at_its_ends) {
  auto text = fonts(20, 40);
  if (!text) return;
  const double word = text->width("word", 400, false, TextFont::PROPORTIONAL), space = text->width(" ", 400, false, TextFont::PROPORTIONAL);
  CHECK(space > 1.0);
  CHECK_NEAR(text->width("word ", 400, false, TextFont::PROPORTIONAL), word + space, 0.5);
  CHECK_NEAR(text->width(" word", 400, false, TextFont::PROPORTIONAL), word + space, 0.5);
}

TEST(text_run_cut_into_parts_keeps_the_place_of_each) {
  auto text = fonts(20, 40);
  if (!text) return;
  // Marked parts in the run's own face stand where they do in the text drawn whole.
  const int cols = 20, w = cols * 20;
  for (const auto & [from, to] : {std::pair(0, 1), std::pair(1, 11), std::pair(4, 7), std::pair(8, 11)}) {
    TextRun run = runOf("iii lil iii");
    std::vector<uint8_t> whole, none, rest, marked;
    CHECK(text->draw(run, 1, cols, whole, none));
    run.emphasis = {{from, to}};
    run.emphasis_bold = false;
    CHECK(text->draw(run, 1, cols, rest, marked));
    for (size_t i = 0; i < rest.size(); i++) rest[i] = std::max(rest[i], marked[i]);
    const auto expected = inkColumns(whole, w), got = inkColumns(rest, w);
    CHECK(std::abs(expected.first - got.first) <= 1);
    CHECK(std::abs(expected.second - got.second) <= 1);
  }
}

TEST(glyph_sheet_draws_a_glyph_once) {
  std::string error;
  auto glyphs = GlyphSheet::create(8, 16, "monospace", {}, &error);
  if (!glyphs) return;
  CellBuffer::Cell cell;
  cell.text = "M";
  AtlasSlot first, again;
  CHECK(glyphs->slot(cell, first, &error) == AtlasResult::OK);
  glyphs->sheet().clean();
  CHECK(glyphs->slot(cell, again, &error) == AtlasResult::OK);
  CHECK(first.x == again.x && first.y == again.y && glyphs->glyphs() == 1);
  CHECK(glyphs->sheet().changedRows().first == glyphs->sheet().changedRows().second);
}

TEST(text_measure_is_in_cells_and_proportional) {
  auto set = fonts();
  if (!set) return;
  const auto measure = canvasTextMeasure(8, 16, "sans-serif", "monospace");
  const double wide = measure->width("MMMM", kPlainFace), narrow = measure->width("iiii", kPlainFace);
  CHECK(narrow > 0.0 && wide > narrow);
  CHECK(measure->width("MMMM", kBoldFace) >= wide);
  CHECK(measure->width("", kPlainFace) == 0.0);
  CHECK_NEAR(wide, (set->width("MMMM", 400, false, TextFont::PROPORTIONAL) + set->margin()) / 8, 1e-9);
  // A monospace run is as wide as its characters are numerous.
  CHECK_NEAR(set->width("MMMM", 400, false, TextFont::MONOSPACE) / 8, 4.0, 0.3);
}

TEST(text_run_is_drawn_as_wide_as_it_is_measured) {
  auto set = fonts();
  if (!set) return;
  // Drawn in one set of fonts and measured in another, as two threads do.
  const auto measure = canvasTextMeasure(8, 16, "sans-serif", "monospace");
  for (const std::string text : {"MMMMMMMM", "Hill, Mill and Hall", "H\xC3\xA4m\xC3\xA4l\xC3\xA4inen H"}) {
    std::vector<uint8_t> plain, strong;
    CHECK(set->draw(runOf(text), 1, 40, plain, strong));
    const auto left = inkColumns(plain, 320);
    CHECK(set->draw(runOf(text, TextAlign::RIGHT), 1, 40, plain, strong));
    const auto right = inkColumns(plain, 320);
    CHECK(left.first >= 0 && inkColumns(strong, 320).first < 0);
    // Set against the right edge, the text moves by the room its measured width leaves.
    // The measure has one margin in it, the box keeps one at either end it is set against.
    CHECK_NEAR(right.first - left.first, 320 - measure->width(text, kPlainFace) * 8 - set->margin(), 1.5);
  }
}

TEST(text_run_of_several_styles_is_measured_as_it_is_drawn) {
  auto set = fonts(10, 20);
  if (!set) return;
  const auto measure = canvasTextMeasure(10, 20, "sans-serif", "monospace");
  const std::string text = "Mill un believable Hill and a bold end";
  unsigned seed = 7;
  auto next = [&](int below) { return static_cast<int>((seed = seed * 1103515245 + 12345) >> 16) % below; };
  for (int round = 0; round < 40; round++) {
    TextEmphasis emphasis;
    for (auto * ranges : {&emphasis.ranges, &emphasis.italic}) {
      const int from = next(static_cast<int>(text.size()) - 1);
      ranges->emplace_back(from, from + 1 + next(static_cast<int>(text.size()) - from));
    }
    TextRun run = textRunOf(text + "|", TextStyle{}, emphasis);
    const int w = 60 * 10;
    std::vector<uint8_t> plain, strong;
    CHECK(set->draw(run, 1, 60, plain, strong));
    const int end = std::max(inkColumns(plain, w).second, inkColumns(strong, w).second);
    // The last glyph is a stroke with a little room on either side of it.
    const double width = measure->width(text + "|", TextStyle{}, emphasis, 1.0) * 10;
    CHECK(end < width && end > width - set->margin() - 7);
    CHECK_NEAR(width, set->width(run) + set->margin(), 1e-9);
  }
}

TEST(text_run_sheet_keeps_a_run_for_each_box) {
  std::string error;
  auto runs = TextRunSheet::create(8, 16, "sans-serif", "monospace", {}, &error);
  if (!runs) return;
  AtlasSlot a, b, again;
  CHECK(runs->slot(runOf("text"), 1, 10, a, &error) == AtlasResult::OK);
  CHECK(runs->slot(runOf("text"), 1, 12, b, &error) == AtlasResult::OK);
  CHECK(runs->slot(runOf("text"), 1, 10, again, &error) == AtlasResult::OK);
  CHECK(runs->runs() == 2 && a.w == 80 && b.w == 96 && again.x == a.x && again.y == a.y);
  CHECK(runs->slot(runOf("text"), 1, 200, b, &error) == AtlasResult::OK);  // wider than a tile: its first tile
  CHECK(b.w == runs->tileCols() * 8);
}

TEST(text_run_tiles_of_a_box_fit_together) {
  auto set = fonts(10, 20);
  if (!set) return;
  TextRun run = runOf("Several words set large, across more than one tile of the box", TextAlign::CENTER);
  run.box_rows = 10;
  run.box_cols = 60;
  run.font_scale = 3;
  std::vector<uint8_t> whole, strong;
  CHECK(set->draw(run, 10, 60, whole, strong));
  for (int tile_row = 0; tile_row < 10; tile_row += 8) {
    for (int tile_col = 0; tile_col < 60; tile_col += 25) {
      const TextRunRasterizer::Part part{tile_row, tile_col, std::min(8, 10 - tile_row), std::min(25, 60 - tile_col)};
      std::vector<uint8_t> tile, unused;
      CHECK(set->draw(run, 10, 60, part, tile, unused));
      int differ = 0;
      bool ink = false;
      for (int y = 0; y < part.rows * 20; y++) {
        for (int x = 0; x < part.cols * 10; x++) {
          const int a = whole[static_cast<size_t>((y + tile_row * 20) * 600 + x + tile_col * 10)];
          const int b = tile[static_cast<size_t>(y * part.cols * 10 + x)];
          differ += std::abs(a - b) > 8;
          ink |= b > 0;
        }
      }
      CHECK(differ == 0);
      // A tile with ink is never passed over.
      CHECK(!ink || set->inked(run, 10, 60, part));
    }
  }
}

TEST(text_run_sheet_makes_as_many_tiles_for_a_very_tall_box_as_for_one_as_high_as_the_screen) {
  std::string error;
  auto runs = TextRunSheet::create(8, 16, "sans-serif", "monospace", {}, &error);
  if (!runs) return;
  // The tiles of the rows a screen of 40 shows, of a box in whose middle the text stands.
  auto made = [&](int rows) {
    runs->clear();
    TextRun run = runOf("one line");
    run.box_rows = rows;
    run.box_cols = 20;
    int inked = 0;
    const int top = rows / 2 - 20;
    for (int tile = std::max(top, 0) / runs->tileRows(); tile * runs->tileRows() < std::min(top + 40, rows); tile++) {
      AtlasSlot slot;
      CHECK(runs->slot(run, rows, 20, slot, &error, tile, 0) == AtlasResult::OK);
      inked += slot.w > 0;
    }
    return inked;
  };
  const int screen = made(40), tall = made(10000);
  CHECK(screen >= 1 && tall >= 1 && tall <= 2 && screen <= 2);
}

TEST(text_is_measured_on_one_thread_while_another_draws_it) {
  auto set = fonts();
  if (!set) return;
  const auto measure = canvasTextMeasure(8, 16, "sans-serif", "monospace");
  auto textOf = [](int i) { return "Row " + std::to_string(i) + " \xE2\x99\xAF \xE2\x86\x92"; };  // with characters a font may lack
  std::vector<double> alone;
  for (int i = 0; i < 40; i++) alone.push_back(measure->width(textOf(i), kPlainFace));
  std::thread drawing([&] {
    std::vector<uint8_t> plain, strong;
    for (int i = 0; i < 40; i++) set->draw(runOf(textOf(i)), 1, 30, plain, strong);
  });
  bool same = true;
  for (int i = 0; i < 40; i++) same = same && measure->width(textOf(i), kPlainFace) == alone[static_cast<size_t>(i)];
  drawing.join();
  CHECK(same);
}

TEST(proportional_text_keeps_a_margin_from_the_edge_it_is_set_against) {
  auto set = fonts();
  if (!set) return;
  CHECK(set->margin() == 2);
  std::vector<uint8_t> plain, strong;
  CHECK(set->draw(runOf("HHHH"), 1, 40, plain, strong));
  CHECK(inkColumns(plain, 320).first >= set->margin());
  CHECK(set->draw(runOf("HHHH", TextAlign::RIGHT), 1, 40, plain, strong));
  CHECK(inkColumns(plain, 320).second < 320 - set->margin());
  // Cut text keeps it too.
  CHECK(set->draw(runOf("HHHHHHHHHHHHHHHHHHHH", TextAlign::RIGHT), 1, 4, plain, strong));
  CHECK(inkColumns(plain, 32).second < 32 - set->margin());
  // A display with twice the pixels has a margin of twice as many.
  const auto dense = TextRunRasterizer::create(16, 32, "sans-serif", "monospace", 2.0);
  CHECK(dense && dense->margin() == 4);
}

#ifdef CELLUI_TEXT_PROVIDER
TEST(text_run_counts_the_spaces_it_is_given) {
  auto set = fonts(16, 32);
  if (!set) return;
  auto width = [&](const char * s) { return set->width(s, 400, false, TextFont::PROPORTIONAL); };
  CHECK(width(" ") > 0.0);
  CHECK(width("ok ") > width("ok") && width("  ok") > width("ok "));
}

TEST(text_run_keeps_the_space_before_an_emphasised_word) {
  auto set = fonts(16, 32);
  if (!set) return;
  TextRun run = runOf("ok HH");
  run.emphasis = {{3, 5}};
  std::vector<uint8_t> plain, strong;
  CHECK(set->draw(run, 1, 10, plain, strong));
  const double space = set->width(" ", 400, false, TextFont::PROPORTIONAL);
  CHECK(inkColumns(strong, 160).first - inkColumns(plain, 160).second - 1 >= static_cast<int>(space) - 1);
}
#endif

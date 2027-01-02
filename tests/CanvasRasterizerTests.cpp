#include "TestFramework.h"

#include <cellui/CellRasterizer.h>

#ifndef __APPLE__
#include <fontconfig/fontconfig.h>
#endif

#include <cstdio>

using namespace cellui;

namespace {

uint32_t pixelAt(const Image & img, int x, int y) {
  return img.pixels[static_cast<size_t>(y) * static_cast<size_t>(img.width) + static_cast<size_t>(x)];
}

}  // namespace

TEST(canvas_rasterizer_draws_backgrounds_blocks_and_images) {
  auto rasterizer = canvasRasterizer();
  CHECK(rasterizer != nullptr);
  CellBuffer cells(1, 3);
  CellBuffer::Cell red;
  red.bg = Color(255, 0, 0);
  cells.put(0, 0, red);
  CellBuffer::Cell block;
  block.text = "█";
  block.fg = Color(0, 255, 0);
  cells.put(0, 1, block);
  auto blue = std::make_shared<Image>();
  blue->width = 10;
  blue->height = 20;
  blue->pixels.assign(200, Image::pack(0, 0, 255));
  ImagePlacement p;
  p.image = blue;
  p.col = 2;
  CellBuffer::Cell marked;
  marked.image = 1;
  cells.put(0, 2, marked);

  Image img = rasterizer->render(cells, {p}, 0, 0, 1, 3, 20, 10, 1, Color(255, 255, 255), Color(0, 0, 0));
  CHECK(img.width == 30 && img.height == 20);
  CHECK(Image::red(pixelAt(img, 5, 10)) == 255 && Image::green(pixelAt(img, 5, 10)) == 0);
  CHECK(Image::green(pixelAt(img, 15, 10)) == 255 && Image::red(pixelAt(img, 15, 10)) == 0);
  CHECK(Image::blue(pixelAt(img, 25, 10)) == 255 && Image::red(pixelAt(img, 25, 10)) == 0);

  // Drawn smaller: the same picture at half the size.
  Image half = rasterizer->render(cells, {p}, 0, 0, 1, 3, 20, 10, 2, Color(255, 255, 255), Color(0, 0, 0));
  CHECK(half.width == 15 && half.height == 10);
  CHECK(Image::red(pixelAt(half, 2, 5)) == 255);
}

TEST(canvas_rasterizer_draws_text_in_the_foreground) {
  auto rasterizer = canvasRasterizer();
  CellBuffer cells(1, 1);
  CellBuffer::Cell m;
  m.text = "M";
  m.fg = Color(255, 255, 255);
  cells.put(0, 0, m);
  Image img = rasterizer->render(cells, {}, 0, 0, 1, 1, 40, 20, 1, Color(255, 255, 255), Color(0, 0, 0));
  int lit = 0;
  for (uint32_t px : img.pixels) lit += Image::red(px) > 128;
  // Some ink, but not a filled cell: a glyph from the system's font.
  CHECK(lit > 20 && lit < 600);
}

namespace {

// How many pixels of a one-cell picture of `text` are lit.
int inkOf(CellRasterizer & rasterizer, const std::string & text) {
  CellBuffer cells(1, 1);
  CellBuffer::Cell cell;
  cell.text = text;
  cell.fg = Color(255, 255, 255);
  cells.put(0, 0, cell);
  Image img = rasterizer.render(cells, {}, 0, 0, 1, 1, 40, 20, 1, Color(255, 255, 255), Color(0, 0, 0));
  int lit = 0;
  for (uint32_t px : img.pixels) lit += Image::red(px) > 128;
  return lit;
}

#ifdef __APPLE__
// Core Text falls back to a font that has it (Apple Symbols has the musical
// symbols), so the drawing is checked rather than skipped.
bool someFontHas(uint32_t) { return true; }
#else
// Whether any installed font has the character.
bool someFontHas(uint32_t cp) {
  FcInit();
  FcCharSet * wanted = FcCharSetCreate();
  FcCharSetAddChar(wanted, cp);
  FcPattern * pattern = FcPatternCreate();
  FcPatternAddCharSet(pattern, FC_CHARSET, wanted);
  FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
  FcDefaultSubstitute(pattern);
  FcResult result;
  FcPattern * best = FcFontMatch(nullptr, pattern, &result);
  bool has = false;
  FcCharSet * set = nullptr;
  if (best && FcPatternGetCharSet(best, FC_CHARSET, 0, &set) == FcResultMatch) has = FcCharSetHasChar(set, cp);
  if (best) FcPatternDestroy(best);
  FcPatternDestroy(pattern);
  FcCharSetDestroy(wanted);
  return has;
}
#endif

}  // namespace

// The accidentals of the microtonal note names are in few fonts, rarely the
// monospace one: a character it lacks is drawn from one that has it, not left
// as a box or a gap.
TEST(canvas_rasterizer_draws_a_character_the_font_lacks_from_another_font) {
  if (!someFontHas(0x1D12B)) {
    std::printf("SKIP: no installed font has the double flat\n");
    return;
  }
  auto rasterizer = canvasRasterizer();
  // A character no font has is whatever the system draws for a missing one.
  int missing = inkOf(*rasterizer, "\xF4\x8F\xBF\xBD");
  int double_flat = inkOf(*rasterizer, "\xF0\x9D\x84\xAB");  // U+1D12B
  CHECK(double_flat > 20);
  CHECK(double_flat != missing);
}

// Text around it stays in the font asked for, in its own cells.
TEST(canvas_rasterizer_keeps_the_cells_of_text_around_a_fallback_character) {
  if (!someFontHas(0x1D12B)) {
    std::printf("SKIP: no installed font has the double flat\n");
    return;
  }
  auto rasterizer = canvasRasterizer();
  CellBuffer cells(1, 3);
  for (int c = 0; c < 3; c++) {
    CellBuffer::Cell cell;
    cell.text = c == 1 ? "\xF0\x9D\x84\xAB" : "M";  // M, a double flat, M
    cell.fg = Color(255, 255, 255);
    cells.put(0, c, cell);
  }
  Image img = rasterizer->render(cells, {}, 0, 0, 1, 3, 40, 20, 1, Color(255, 255, 255), Color(0, 0, 0));
  auto lit = [&](int c) {
    int n = 0;
    for (int y = 0; y < 40; y++)
      for (int x = c * 20; x < (c + 1) * 20; x++) n += Image::red(pixelAt(img, x, y)) > 128;
    return n;
  };
  CHECK(lit(0) > 20 && lit(1) > 5 && lit(2) > 20);
  // The third cell is the first one's twin.
  CHECK(lit(0) == lit(2));
}

// An underlined cell has a line across its bottom, and an italic one a slanted glyph.
TEST(canvas_rasterizer_draws_underlines_and_italics) {
  auto rasterizer = canvasRasterizer();
  auto render = [&](bool underline, bool italic) {
    CellBuffer cells(1, 1);
    CellBuffer::Cell cell;
    cell.text = "M";
    cell.fg = Color(255, 255, 255);
    cell.underline = underline;
    cell.italic = italic;
    cells.put(0, 0, cell);
    return rasterizer->render(cells, {}, 0, 0, 1, 1, 40, 20, 1, Color(255, 255, 255), Color(0, 0, 0));
  };
  auto plain = render(false, false);
  auto underlined = render(true, false);
  auto italic = render(false, true);
  // The whole width of a row near the bottom is lit.
  int lit_row = 0;
  for (int y = 0; y < underlined.height; y++) {
    int lit = 0;
    for (int x = 0; x < underlined.width; x++) lit += Image::red(pixelAt(underlined, x, y)) > 128;
    if (lit == underlined.width) lit_row = y;
  }
  CHECK(lit_row > underlined.height / 2);
  CHECK(plain.pixels != underlined.pixels);
  CHECK(plain.pixels != italic.pixels);
}

// A wide character from a fallback font is underlined as any other, across both its cells.
TEST(canvas_rasterizer_underlines_a_character_of_another_font) {
  auto rasterizer = canvasRasterizer();
  CellBuffer cells(1, 2);
  CellBuffer::Cell wide;
  wide.text = "\xE4\xBD\xA0";  // drawn or not, the line is there
  wide.fg = Color(255, 255, 255);
  wide.underline = true;
  cells.put(0, 0, wide);
  CellBuffer::Cell half;
  half.text = "";
  half.continuation = true;
  cells.put(0, 1, half);
  Image img = rasterizer->render(cells, {}, 0, 0, 1, 2, 28, 14, 1, Color(255, 255, 255), Color(0, 0, 0));
  // The row the line is on is lit from one edge to the other.
  int best = 0;
  for (int y = img.height / 2; y < img.height; y++) {
    int lit = 0;
    for (int x = 0; x < img.width; x++) lit += Image::red(pixelAt(img, x, y)) > 128;
    best = std::max(best, lit);
  }
  CHECK(best == img.width);
}

TEST(canvasrasterizer_draws_a_scaled_run_over_the_rows_of_its_blocks) {
  auto rasterizer = canvasRasterizer();
  if (!rasterizer) return;
  CellBuffer cells(2, 8);
  for (int r = 0; r < 2; r++) {
    for (int c = 0; c < 8; c++) {
      CellBuffer::Cell cell;
      cell.text = " ";
      cell.text_run = 1;
      cells.put(r, c, cell);
    }
  }
  TextRun run;
  run.text = "MMMM";
  run.box_rows = 2;
  run.box_cols = 8;
  run.font_scale = 2;
  const Image drawn = rasterizer->render(cells, {}, 0, 0, 2, 8, 20, 10, 1, Color(255, 255, 255), Color(0, 0, 0), {run});
  auto inked = [&](int from, int to) {
    for (int y = from; y < to; y++)
      for (int x = 0; x < drawn.width; x++)
        if (Image::red(drawn.pixels[static_cast<size_t>(y * drawn.width + x)]) > 128) return true;
    return false;
  };
  CHECK(inked(0, 20) && inked(20, 40));
}

TEST(canvasrasterizer_underlines_a_scaled_run) {
  auto rasterizer = canvasRasterizer();
  if (!rasterizer) return;
  CellBuffer cells(2, 8);
  for (int r = 0; r < 2; r++) {
    for (int c = 0; c < 8; c++) {
      CellBuffer::Cell cell;
      cell.text = " ";
      cell.text_run = 1;
      cells.put(r, c, cell);
    }
  }
  TextRun run;
  run.text = "    ";  // nothing but the line would show
  run.box_rows = 2;
  run.box_cols = 8;
  run.font_scale = 2;
  const auto draw = [&] { return rasterizer->render(cells, {}, 0, 0, 2, 8, 20, 10, 1, Color(255, 255, 255), Color(0, 0, 0), {run}); };
  const Image plain = draw();
  run.underline = true;
  CHECK(plain.pixels != draw().pixels);
}

// A font the application ships (ApplicationFonts.h), with a made one: a solid box on a very tall line.

#include "TestFramework.h"

#include "ApplicationFontRegistry.h"
#include "TextRunRasterizer.h"

#include <cellui/ApplicationFonts.h>
#include <cellui/CellRasterizer.h>
#include <cellui/Graphics.h>
#include <cellui/Image.h>

#include "scene/GraphicsRasterizer.h"

#include <algorithm>

using namespace cellui;

namespace {

const char * const kMark = "\xee\x80\x80";  // U+E000, which the font is given for

bool addMarks() {
  static const bool added = addApplicationFont(CELLUI_TEST_DIR "/fixtures/test_marks.ttf", {{0xE000, 0xE000}});
  return added;
}

// The box around the pixels that are lit.
struct Ink {
  int left = 1 << 30, top = 1 << 30, right = -1, bottom = -1, count = 0;
};

Ink inkOfCell(CellRasterizer & rasterizer, const std::string & text, int cell_h, int cell_w) {
  CellBuffer cells(3, 3);
  CellBuffer::Cell cell;
  cell.text = text;
  cell.fg = Color(255, 255, 255);
  cells.put(1, 1, cell);
  const Image img = rasterizer.render(cells, {}, 0, 0, 3, 3, cell_h, cell_w, 1, Color(255, 255, 255), Color(0, 0, 0));
  Ink ink;
  for (int y = 0; y < img.height; y++) {
    for (int x = 0; x < img.width; x++) {
      if (Image::red(img.pixels[static_cast<size_t>(y) * static_cast<size_t>(img.width) + static_cast<size_t>(x)]) <= 128) continue;
      ink = {std::min(ink.left, x), std::min(ink.top, y), std::max(ink.right, x), std::max(ink.bottom, y), ink.count + 1};
    }
  }
  return ink;
}

}  // namespace

TEST(application_font_takes_only_what_it_has_and_was_given) {
  CHECK(!addApplicationFont(CELLUI_TEST_DIR "/fixtures/no_such_font.ttf", {{0xE000, 0xE000}}));
  CHECK(addMarks());
  CHECK(applicationFontFamily(0xE000) != nullptr);
  CHECK(applicationFontFamily(0xE001) == nullptr);  // in the font, not asked for
  CHECK(applicationFontFamily('M') == nullptr);
}

TEST(application_font_glyph_stands_centred_on_the_cell_fonts_baseline) {
  CHECK(addMarks());
  auto rasterizer = canvasRasterizer();
  const Ink letter = inkOfCell(*rasterizer, "H", 40, 20), mark = inkOfCell(*rasterizer, kMark, 40, 20);
  CHECK(mark.count > 50);
  // Its own line box would put it elsewhere: 1.4 em of ascent against a text font's 0.9.
  CHECK(std::abs(mark.bottom - letter.bottom) <= 1);
  CHECK(std::abs((mark.left - 20) - (39 - mark.right)) <= 2);
}

TEST(application_font_centred_glyph_stands_at_the_middle_of_the_capitals) {
  CHECK(addApplicationFont(CELLUI_TEST_DIR "/fixtures/test_marks.ttf", {{0xE002, 0xE002}}, GlyphPlacement::CENTERED));
  auto rasterizer = canvasRasterizer();
  const Ink letter = inkOfCell(*rasterizer, "H", 40, 20), low = inkOfCell(*rasterizer, "\xee\x80\x82", 40, 20);
  CHECK(low.count > 10);
  // The box stands on the baseline in the font; centred it is off it, its middle at the capital's.
  CHECK(low.bottom < letter.bottom - 4);
  CHECK(std::abs((low.top + low.bottom) - (letter.top + letter.bottom)) <= 3);
}

TEST(application_font_keeps_its_advance_in_a_run) {
  CHECK(addMarks());
  auto rasterizer = TextRunRasterizer::create(20, 40, "sans-serif", "monospace", 1.0);
  CHECK(rasterizer != nullptr);
  const double one = rasterizer->width(kMark, 400, false, TextFont::MONOSPACE);
  const double two = rasterizer->width(std::string(kMark) + kMark, 400, false, TextFont::MONOSPACE);
  // 300 units in 1000, not the 200 of the ink.
  CHECK(one > 0);
  CHECK_NEAR(two, 2.0 * one, 0.5);
  const double beside = rasterizer->width(std::string("H") + kMark + "H", 400, false, TextFont::MONOSPACE);
  CHECK(beside > rasterizer->width("HH", 400, false, TextFont::MONOSPACE));
}

TEST(application_font_draws_text_in_pictures) {
  CHECK(addMarks());
  graphics::Context context(60, 60);
  context.font.size = 40;
  context.fillStyle = graphics::Ink{Color(255, 255, 255)};
  context.fillText(kMark, 10, 45);
  const Picture picture = rasterizeGraphics(*std::move(context).finish(), false);
  int solid = 0;
  for (const uint32_t pixel : picture.pixels) solid += Image::red(pixel) > 200;
  // The box, 200 units by 600 at 40 px: a missing glyph's outline has far less.
  CHECK(solid > 150);
}

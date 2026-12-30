#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/CellBuffer.h>
#include <cellui/Lamp.h>

#include <algorithm>
#include <cmath>

using namespace cellui;

namespace {

float peak709(const Color & c) {
  auto v = c.linearSrgb();
  return std::max({v[0], v[1], v[2]});
}

}  // namespace

TEST(lamp_is_a_circle_in_the_lamps_colour_on_the_background) {
  StyleProvider styles;
  CellBuffer b(3, 8);
  SurfacePlane root(b, styles);
  Color bg(10, 20, 30);
  drawLamp(root, 1, 3, true, bg, 0, 3);
  drawLamp(root, 2, 3, false, bg, 0, 3);
  root.refresh();
  CHECK(b.at(1, 3).text == kLampGlyph && b.at(2, 3).text == kLampGlyph);
  CHECK(b.at(1, 4).text != kLampGlyph && b.at(1, 2).text != kLampGlyph);
  CHECK(b.at(1, 3).bg == bg && b.at(2, 3).bg == bg);
  // Lit, the colour is past white (a window glows it, a terminal makes it bold); off, it is not.
  Color lit = b.at(1, 3).fg.value_or(Color()), off = b.at(2, 3).fg.value_or(Color());
  CHECK(peak709(lit) > 1.5f && peak709(off) <= 1.0f);
  // Lit it is the alarm colour, red; off it is colourless, a grey, so it is plain which it is.
  auto v = lit.linearSrgb();
  CHECK(v[0] > v[1] * 5.0f && v[0] > v[2] * 2.0f);
  auto g = off.linearSrgb();
  CHECK(std::abs(g[0] - g[1]) < 0.02f && std::abs(g[1] - g[2]) < 0.02f);
  CHECK(lit == styles.lampColor(true, bg) && off == styles.lampColor(false, bg));
}

TEST(lamp_draws_only_in_the_rows_it_may) {
  StyleProvider styles;
  CellBuffer b(3, 8);
  SurfacePlane root(b, styles);
  Color bg(10, 20, 30);
  drawLamp(root, 0, 3, true, bg, 1, 3);
  drawLamp(root, 2, 3, true, bg, 1, 2);
  root.refresh();
  CHECK(b.at(0, 3).text != kLampGlyph && b.at(2, 3).text != kLampGlyph);
}

TEST(lamp_is_a_picture_of_one_cell_where_there_are_pictures) {
  for (bool hdr : {false, true}) {
    StyleProvider styles;
    CellBuffer b(3, 8);
    SurfacePlane root(b, styles);
    root.setCellPixelSize(19, 10);
    root.setHdrPictures(hdr);
    Color bg(10, 20, 30);
    drawLamp(root, 1, 3, false, bg, 0, 3);
    drawLamp(root, 1, 5, true, bg, 0, 3);
    root.refresh();
    CHECK(b.at(1, 3).text != kLampGlyph && b.at(1, 5).text != kLampGlyph);
    CHECK(root.images().size() == 2);
    const Image & off = *root.images()[0].image;
    const Image & lit = *root.images()[1].image;
    CHECK(off.width == 10 && off.height == 19 && lit.width == 10 && lit.height == 19);
    CHECK(off.isHdr() == hdr && lit.isHdr() == hdr);
    if (hdr) {
      // Only the lit one has light past white, for the display to bloom.
      CHECK(lit.hdr_peak * lit.hdr_scale > 1.5f && off.hdr_peak * off.hdr_scale <= 1.0f);
      continue;
    }
    CHECK(off.pixels != lit.pixels);
    // No glow is painted round the glass: a lit lamp's background is an unlit one's.
    CHECK(lit.pixels.front() == off.pixels.front() && lit.pixels.back() == off.pixels.back());
    CHECK(lit.pixels[2 * 10 + 5] == off.pixels.front());
    // The corner is the background; round an unlit lamp's glass there is a border that is neither.
    const auto at = [](const Image & image, int x, int y) { return image.pixels[static_cast<size_t>(y * image.width + x)]; };
    const auto corner = at(off, 0, 0);
    int rim = 0;
    while (rim < 10 && at(off, rim, 8) == corner) rim++;
    CHECK(rim < 5 && at(off, rim + 1, 8) != corner);
  }
}

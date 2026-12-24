#include "TestFramework.h"

#include <cellui/CellBuffer.h>
#include <cellui/Gauge.h>
#include <cellui/SurfacePlane.h>

#include <limits>
#include <string>

using namespace cellui;

namespace {

const GaugeLook kLook{Color(0, 255, 0), Color(0, 0, 255), Color(0, 0, 0)};

bool isGreen(uint32_t p) { return ((p >> 8) & 255) > 200 && ((p >> 16) & 255) < 60; }
bool isBlue(uint32_t p) { return ((p >> 16) & 255) > 200 && ((p >> 8) & 255) < 60; }

}  // namespace

TEST(pie_gauge_glyph_is_the_nearest_quarter) {
  CHECK(std::string(pieGaugeGlyph(0.0f)) == "○");
  CHECK(std::string(pieGaugeGlyph(0.25f)) == "◔");
  CHECK(std::string(pieGaugeGlyph(0.5f)) == "◑");
  CHECK(std::string(pieGaugeGlyph(0.75f)) == "◕");
  CHECK(std::string(pieGaugeGlyph(1.0f)) == "●");
  // Out of range is the nearest end, and no number is none.
  CHECK(std::string(pieGaugeGlyph(-3.0f)) == "○" && std::string(pieGaugeGlyph(7.0f)) == "●");
  CHECK(pieGaugeStep(std::numeric_limits<float>::quiet_NaN()) == 0);
}

TEST(pie_gauge_is_a_glyph_without_pictures_and_one_shared_picture_with_them) {
  StyleProvider styles;
  CellBuffer b(3, 12);
  SurfacePlane root(b, styles);
  drawPieGauge(root, 1, 2, 0.5f, kLook);
  drawPieGauge(root, 2, 2, 0.5f, kLook, 0, 2);  // outside the rows it may draw in
  root.refresh();
  CHECK(b.at(1, 2).text == "◑");
  CHECK(b.at(2, 2).text != "◑");
  CHECK(root.images().empty());

  CellBuffer pb(3, 12);
  SurfacePlane pictures(pb, styles);
  pictures.setCellPixelSize(20, 10);
  drawPieGauge(pictures, 1, 2, 0.5f, kLook);
  pictures.refresh();
  CHECK(pb.at(1, 2).text != "◑");
  CHECK(pictures.images().size() == 1);
}

TEST(pie_gauge_picture_fills_clockwise_from_the_top) {
  const unsigned size = 40;
  auto at = [&](const std::vector<uint32_t> & p, unsigned x, unsigned y) { return p[y * size + x]; };
  auto quarter = gauge_image::renderPie(0.25f, kLook, size, size);
  CHECK(quarter.size() == size * size);
  if (quarter.size() != size * size) return;
  CHECK(isGreen(at(quarter, 26, 14)));
  CHECK(isBlue(at(quarter, 26, 26)) && isBlue(at(quarter, 14, 26)) && isBlue(at(quarter, 14, 14)));
  auto most = gauge_image::renderPie(0.75f, kLook, size, size);
  CHECK(isGreen(at(most, 26, 14)) && isGreen(at(most, 26, 26)) && isGreen(at(most, 14, 26)) && isBlue(at(most, 14, 14)));
  auto none = gauge_image::renderPie(0.0f, kLook, size, size), all = gauge_image::renderPie(1.0f, kLook, size, size);
  for (auto [x, y] : {std::pair{26u, 14u}, {26u, 26u}, {14u, 26u}, {14u, 14u}, {20u, 20u}}) CHECK(isBlue(at(none, x, y)) && isGreen(at(all, x, y)));
}

TEST(bar_gauge_fills_from_the_left_in_eighths_of_a_cell) {
  StyleProvider styles;
  CellBuffer b(1, 8);
  SurfacePlane root(b, styles);
  auto bar = [&](float fraction) {
    drawBarGauge(root, 0, 1, 4, fraction, kLook);
    root.refresh();
    std::string out;
    for (int x = 1; x < 5; x++) out += b.at(0, x).text.empty() ? " " : b.at(0, x).text;
    return out;
  };
  CHECK(bar(0.0f) == "    ");
  CHECK(bar(0.5f) == "██  ");
  CHECK(bar(0.375f) == "█▌  ");
  CHECK(bar(1.0f) == "████");
  CHECK(bar(2.0f) == "████");
}

TEST(bar_gauge_is_one_picture_filled_to_the_pixel_where_the_display_has_pictures) {
  StyleProvider styles;
  CellBuffer b(1, 8);
  SurfacePlane root(b, styles);
  root.setCellPixelSize(20, 10);
  drawBarGauge(root, 0, 1, 4, 0.33f, kLook);
  root.refresh();
  CHECK(root.images().size() == 1);
  for (int c = 0; c < 8; c++) CHECK(b.at(0, c).text.empty() || b.at(0, c).text == " ");  // no block characters

  auto bar = gauge_image::renderBar(13, kLook, 40, 2);
  CHECK(bar.size() == 80);
  if (bar.size() != 80) return;
  for (size_t i = 0; i < bar.size(); i++) CHECK(i % 40 < 13 ? isGreen(bar[i]) : isBlue(bar[i]));
  auto none = gauge_image::renderBar(-1, kLook, 4, 1), all = gauge_image::renderBar(9, kLook, 4, 1);
  CHECK(isBlue(none.front()) && isGreen(all.back()));
}

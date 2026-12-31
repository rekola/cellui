#include "TestFramework.h"

#include <cellui/CellBuffer.h>
#include <cellui/Gauge.h>
#include <cellui/Graphics.h>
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
  StyleProvider styles;
  CellBuffer cells(1, 2);
  SurfacePlane root(cells, styles);
  root.setCellPixelSize(40, 20);
  auto render = [&](float fraction) -> std::vector<uint32_t> {
    drawPieGauge(root, 0, 0, fraction, kLook);
    root.refresh();
    CHECK(root.images().size() == 1);
    return root.images().size() == 1 ? root.images()[0].image->pixels : std::vector<uint32_t>{};
  };
  auto at = [&](const std::vector<uint32_t> & p, unsigned x, unsigned y) { return p[y * size + x]; };
  auto quarter = render(0.25f);
  CHECK(quarter.size() == size * size);
  if (quarter.size() != size * size) return;
  CHECK(isGreen(at(quarter, 26, 14)));
  CHECK(isBlue(at(quarter, 26, 26)) && isBlue(at(quarter, 14, 26)) && isBlue(at(quarter, 14, 14)));
  auto most = render(0.75f);
  CHECK(most.size() == size * size);
  if (most.size() != size * size) return;
  CHECK(isGreen(at(most, 26, 14)) && isGreen(at(most, 26, 26)) && isGreen(at(most, 14, 26)) && isBlue(at(most, 14, 14)));
  auto none = render(0.0f), all = render(1.0f);
  CHECK(none.size() == size * size && all.size() == size * size);
  if (none.size() != size * size || all.size() != size * size) return;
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

  if (root.images().size() != 1) return;
  const auto bar = root.images()[0].image;
  CHECK(bar->width == 40 && bar->height == 20 && bar->pixels.size() == 800);
  if (bar->pixels.size() != 800) return;
  const auto pack = [](const Color & color) {
    const auto c = color.toSrgb8();
    return Image::pack(c[0], c[1], c[2]);
  };
  for (size_t i = 0; i < bar->pixels.size(); i++) CHECK(bar->pixels[i] == (i % 40 < 13 ? pack(kLook.fill) : pack(kLook.track)));
  auto render = [&](float fraction) -> std::vector<uint32_t> {
    drawBarGauge(root, 0, 1, 4, fraction, kLook);
    root.refresh();
    CHECK(root.images().size() == 1);
    return root.images().size() == 1 ? root.images()[0].image->pixels : std::vector<uint32_t>{};
  };
  auto none = render(-1.0f), all = render(2.0f);
  CHECK(none.size() == 800 && all.size() == 800);
  if (none.size() != 800 || all.size() != 800) return;
  CHECK(isBlue(none.front()) && isGreen(all.back()));
}

TEST(gauges_share_rasters_by_exact_look_geometry_and_value) {
  StyleProvider styles;
  CellBuffer cells(2, 12);
  SurfacePlane root(cells, styles);
  root.setCellPixelSize(20, 10);
  auto show = [&](float level) {
    drawPieGauge(root, 0, 0, level, kLook);
    drawPieGauge(root, 0, 3, level, kLook);
    drawBarGauge(root, 1, 0, 4, level, kLook);
    drawBarGauge(root, 1, 6, 4, level, kLook);
    root.refresh();
  };
  show(0.25f);
  CHECK(root.images().size() == 4);
  if (root.images().size() != 4) return;
  const auto pie = root.images()[0].image, bar = root.images()[2].image;
  CHECK(root.images()[1].image == pie && root.images()[3].image == bar);
  CHECK(root.images()[0].shared == root.images()[1].shared && root.images()[0].shared.valid());
  CHECK(root.images()[2].shared == root.images()[3].shared && root.images()[2].shared.valid());
  CHECK(root.images()[0].shared.id == pie->version && root.images()[2].shared.id == bar->version);
  show(0.75f);
  CHECK(root.images().size() == 4);
  if (root.images().size() != 4) return;
  CHECK(root.images()[0].image != pie && root.images()[2].image != bar);
  show(0.25f);
  CHECK(root.images().size() == 4);
  if (root.images().size() != 4) return;
  CHECK(root.images()[0].image == pie && root.images()[2].image == bar);
  // The gauges were SDR pictures before the Graphics migration, even on
  // displays that also show HDR lamps and sparklines.
  root.setHdrPictures(true);
  show(0.25f);
  CHECK(root.images().size() == 4);
  if (root.images().size() != 4) return;
  for (const auto & placed : root.images()) CHECK(!placed.image->isHdr());
  const auto sdr_pie = root.images()[0].image, sdr_bar = root.images()[2].image;
  // A change of physical size changes geometry. A scale change changes the
  // pie's inset, not a span already snapped to physical pixels.
  root.setDisplayScale(2.0);
  show(0.25f);
  CHECK(root.images().size() == 4);
  if (root.images().size() != 4) return;
  CHECK(root.images()[0].image != sdr_pie && root.images()[2].image == sdr_bar);
  root.setCellPixelSize(24, 12);
  show(0.25f);
  CHECK(root.images().size() == 4);
  if (root.images().size() != 4) return;
  CHECK(root.images()[0].image->width == 24 && root.images()[2].image->width == 48);
}

TEST(gauge_and_span_publish_shared_geometry_without_rasterising) {
  StyleProvider styles;
  SurfacePlane root(2, 12, styles);  // publication-only: no compositor or canvas
  root.setCellPixelSize(20, 10);
  drawPieGauge(root, 0, 0, 0.25f, kLook);
  drawPieGauge(root, 0, 3, 0.251f, kLook);  // same discrete pie step
  drawBarGauge(root, 1, 0, 4, 0.33f, kLook);
  drawBarGauge(root, 1, 6, 4, 0.33f, kLook);
  root.refresh();
  std::vector<std::shared_ptr<const Graphics>> pies, bars;
  for (const auto & node : root.sceneOwner().describe()) {
    if (!node.effects.picture) continue;
    const auto * drawing = std::get_if<scene::GraphicsContent>(&node.content);
    CHECK(drawing && drawing->recording && !node.effects.hit);
    if (!drawing || !drawing->recording) continue;
    const auto & shared = node.effects.picture->shared;
    CHECK(shared.valid());
    if (shared.kind && std::string_view(shared.kind) == "pie") pies.push_back(drawing->recording);
    if (shared.kind && std::string_view(shared.kind) == "bar") bars.push_back(drawing->recording);
  }
  CHECK(pies.size() == 2 && bars.size() == 2);
  if (pies.size() != 2 || bars.size() != 2) return;
  CHECK(pies[0] == pies[1] && bars[0] == bars[1]);
  CHECK(pies[0]->colorRange() == graphics::ColorRange::SDR && bars[0]->colorRange() == graphics::ColorRange::SDR);
  CHECK(pies[0]->commands().size() == 3 && bars[0]->commands().size() == 2);
  if (pies[0]->commands().size() != 3 || bars[0]->commands().size() != 2) return;
  const auto & sector = std::get<graphics::DrawPath>(pies[0]->commands().back());
  CHECK(sector.path.size() == 3);
  if (sector.path.size() == 3) {
    CHECK(std::holds_alternative<graphics::MoveTo>(sector.path[0]));
    CHECK(std::holds_alternative<graphics::Arc>(sector.path[1]));
    CHECK(std::holds_alternative<graphics::ClosePath>(sector.path[2]));
  }
  const auto & fill = std::get<graphics::FillRect>(bars[0]->commands().back());
  CHECK(fill.x == 0 && fill.width == 13 && fill.height == 20);
}

// Recordings drawn without canvas (RasterEngine::COVERAGE).
#include "TestFramework.h"

#include <cellui/Graphics.h>
#include <cellui/Image.h>

#include "scene/GraphicsRasterizer.h"
#include "CoveragePainter.h"

#include <cellui/ApplicationFonts.h>

#include <algorithm>
#include <cmath>

using namespace cellui;

namespace {

Picture draw(graphics::Context && ctx, bool hdr = true, graphics::ColorRange range = graphics::ColorRange::DISPLAY) {
  const auto drawing = std::move(ctx).finish(range);
  return rasterizeGraphics(*drawing, hdr, {}, RasterEngine::COVERAGE);
}

float channel(const Picture & p, int x, int y, int c) { return p.hdr[static_cast<size_t>((y * p.width + x) * 4 + c)]; }

const Color kWhite = Color::linear(1, 1, 1);
const Color kBlack = Color::linear(0, 0, 0);

}  // namespace

TEST(coverage_graphics_fills_by_the_fraction_of_a_pixel) {
  graphics::Context ctx(8, 8);
  ctx.fillStyle = graphics::Ink{kWhite};
  ctx.fillRect(1.25, 1, 2, 2);
  const Picture p = draw(std::move(ctx));
  CHECK_NEAR(channel(p, 1, 1, 3), 0.75f, 1e-5);
  CHECK_NEAR(channel(p, 2, 1, 3), 1.0f, 1e-5);
  CHECK_NEAR(channel(p, 3, 1, 3), 0.25f, 1e-5);
  CHECK_NEAR(channel(p, 1, 1, 0), 1.0f, 1e-5);  // straight alpha: the colour is the ink's
  CHECK(channel(p, 5, 5, 3) == 0);
}

TEST(coverage_graphics_fills_a_rectangle_as_it_fills_its_path) {
  for (const double w : {0.4, 1.0, 5.3, -3.0}) {
    graphics::Context rect(12, 8), path(12, 8);
    rect.fillStyle = graphics::Ink{kWhite};
    path.fillStyle = graphics::Ink{kWhite};
    rect.fillRect(4.7, 1.5, w, 20);
    path.beginPath().moveTo(4.7, 1.5).lineTo(4.7 + w, 1.5).lineTo(4.7 + w, 21.5).lineTo(4.7, 21.5).closePath().fill();
    const Picture a = draw(std::move(rect)), b = draw(std::move(path));
    float worst = 0;
    for (size_t i = 0; i < a.hdr.size(); i++) worst = std::max(worst, std::abs(a.hdr[i] - b.hdr[i]));
    CHECK(worst < 1e-5f);
  }
}

TEST(coverage_graphics_composites_in_linear_light_in_order) {
  graphics::Context ctx(4, 4);
  ctx.fillStyle = graphics::Ink{kBlack};
  ctx.fillRect(0, 0, 4, 4);
  ctx.fillStyle = graphics::Ink{kWhite, 0.5f};
  ctx.fillRect(0, 0, 4, 4);
  const Picture p = draw(std::move(ctx));
  CHECK_NEAR(channel(p, 1, 1, 1), 0.5f, 1e-5);
  CHECK_NEAR(channel(p, 1, 1, 3), 1.0f, 1e-5);
}

TEST(coverage_graphics_keeps_light_above_white_and_says_its_peak) {
  graphics::Context ctx(4, 4);
  ctx.fillStyle = graphics::Ink{Color::linear(3, 1, 0)};
  ctx.fillRect(0, 0, 4, 4);
  const Picture p = draw(std::move(ctx));
  CHECK_NEAR(channel(p, 2, 2, 0), 3.0f, 1e-5);
  CHECK_NEAR(p.hdr_peak, 3.0f, 1e-5);
}

TEST(coverage_graphics_gradient_runs_between_its_ends) {
  graphics::Context ctx(10, 2);
  auto g = ctx.createLinearGradient(0, 0, 10, 0);
  g.addColorStop(1, {kWhite});
  g.addColorStop(0, {kWhite, 0.0f});  // a clear stop of any colour lends none
  ctx.fillStyle = g;
  ctx.fillRect(0, 0, 10, 2);
  const Picture p = draw(std::move(ctx));
  CHECK_NEAR(channel(p, 4, 0, 3), 0.45f, 1e-5);
  CHECK_NEAR(channel(p, 4, 0, 0), 1.0f, 1e-5);
  CHECK(channel(p, 9, 0, 3) > channel(p, 0, 0, 3));

  graphics::Context none(4, 4);
  none.fillStyle = none.createLinearGradient(1, 1, 1, 1);
  none.fillRect(0, 0, 4, 4);
  CHECK(channel(draw(std::move(none)), 2, 2, 3) == 0);
}

TEST(coverage_graphics_strokes_and_fills_paths_at_the_recordings_scale) {
  graphics::Context ctx(20, 20, 2.0);
  ctx.strokeStyle = graphics::Ink{kWhite};
  ctx.lineWidth = 0.5f;  // one physical pixel
  ctx.beginPath().moveTo(0, 2.25).lineTo(10, 2.25).stroke();
  ctx.fillStyle = graphics::Ink{kWhite};
  ctx.beginPath().arc(5, 7, 2, 0, 7).fill();
  const Picture p = draw(std::move(ctx));
  CHECK_NEAR(channel(p, 5, 4, 3), 1.0f, 1e-5);  // centred on 4.5
  CHECK(channel(p, 5, 3, 3) == 0 && channel(p, 5, 5, 3) == 0);
  CHECK(channel(p, 10, 14, 3) == 1 && channel(p, 1, 14, 3) == 0);
}

TEST(coverage_graphics_gives_sdr_pictures_where_asked) {
  graphics::Context ctx(4, 4);
  ctx.fillStyle = graphics::Ink{kWhite};
  ctx.fillRect(0, 0, 4, 2);
  const Picture p = draw(std::move(ctx), true, graphics::ColorRange::SDR);
  CHECK(!p.isHdr() && p.pixels.size() == 16);
  CHECK(p.pixels[0] == Image::pack(255, 255, 255) && p.pixels[15] == 0);
}

TEST(coverage_graphics_overlays_an_image_once_for_each_pixel) {
  Picture image;
  image.width = image.height = 1;
  image.pixels = {Image::pack(0, 0, 0)};
  for (const bool smoothing : {false, true}) {  // the direct way for an enlarged image, and the general one
    graphics::Context ctx(4, 4);
    ctx.imageSmoothingEnabled = smoothing;
    ctx.drawImage(image, 0, 0, 4, 4);
    ctx.fillStyle = graphics::Ink{kWhite, 0.5f};
    ctx.fillRect(0, 0, 4, 4);
    ctx.fillRect(0, 0, 4, 4);
    const Picture p = draw(std::move(ctx));
    CHECK_NEAR(channel(p, 2, 2, 0), 0.75f, 1e-5);
  }
}

TEST(coverage_graphics_sets_text_by_its_anchor) {
  auto columns = [](graphics::TextAlign align, double x, std::optional<double> clamped) {
    graphics::Context ctx(100, 20);
    ctx.fillStyle = graphics::Ink{kWhite};
    ctx.font.size = 14;
    ctx.textAlign = align;
    ctx.textBaseline = graphics::TextBaseline::MIDDLE;
    if (clamped) ctx.fillTextClamped("HHHH", x, 10, *clamped);
    else ctx.fillText("HHHH", x, 10);
    const Picture p = draw(std::move(ctx));
    std::pair<int, int> out{100, -1};
    for (int row = 0; row < 20; row++)
      for (int col = 0; col < 100; col++)
        if (channel(p, col, row, 3) > 0.5f) out = {std::min(out.first, col), std::max(out.second, col)};
    return out;
  };
  const auto left = columns(graphics::TextAlign::LEFT, 30, std::nullopt);
  CHECK(left.first >= 30 && left.second > left.first);
  const auto centred = columns(graphics::TextAlign::CENTER, 50, std::nullopt);
  CHECK_NEAR((centred.first + centred.second) / 2.0, 50.0, 1.5);
  const auto at_edge = columns(graphics::TextAlign::LEFT, 99, 0.5);
  CHECK(at_edge.second >= 90 && at_edge.second < 100);
}

#ifdef CELLUI_TEXT_PROVIDER
TEST(coverage_graphics_paints_an_applications_font_without_canvas) {
  CHECK(addApplicationFont(CELLUI_TEST_DIR "/fixtures/test_marks.ttf", {{0xE000, 0xE000}}));
  graphics::Context ctx(40, 40);
  ctx.fillStyle = graphics::Ink{kWhite};
  ctx.font.size = 20;
  ctx.fillText("\xee\x80\x80", 10, 30);
  const auto drawing = std::move(ctx).finish();
  std::vector<float> pixels(40 * 40 * 4, 0.0f);
  CHECK(graphics::paintCommand(drawing->commands()[0], 1.0, {pixels.data(), 40, 40}));
  CHECK(std::any_of(pixels.begin(), pixels.end(), [](float v) { return v > 0.5f; }));
}
#endif

TEST(coverage_graphics_erases_what_was_drawn_before) {
  graphics::Context ctx(16, 16);
  ctx.fillStyle = graphics::Ink{kWhite};
  ctx.fillRect(0, 0, 16, 16);
  ctx.beginPath().moveTo(4, 4).lineTo(12.5, 4).lineTo(12.5, 12).lineTo(4, 12).closePath().erase();
  ctx.fillRect(6, 6, 2, 2);
  const Picture p = draw(std::move(ctx));
  CHECK(channel(p, 2, 2, 3) == 1);
  CHECK(channel(p, 10, 10, 3) == 0);
  CHECK_NEAR(channel(p, 12, 10, 3), 0.5f, 1e-5);  // half of the pixel's coverage taken
  CHECK(channel(p, 6, 6, 3) == 1);                // what comes after is drawn as ever
}

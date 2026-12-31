#include "TestFramework.h"

#include <cellui/Charts.h>
#include <cellui/Graphics.h>
#include <cellui/HeatmapImage.h>
#include <cellui/SurfacePlane.h>

#include "scene/GraphicsRasterizer.h"

#include <cmath>

using namespace cellui;

namespace {

Picture twoPixels(uint32_t first, uint32_t second) {
  Picture image;
  image.width = 2;
  image.height = 1;
  image.pixels = {first, second};
  return image;
}

bool near(float a, float b, float tolerance = 0.0001f) { return std::abs(a - b) <= tolerance; }

}  // namespace

TEST(graphics_image_owns_source_pixels_and_captures_smoothing_per_command) {
  const uint32_t red = Image::pack(255, 0, 0), blue = Image::pack(0, 0, 255);
  auto source = twoPixels(red, blue);
  graphics::Context ctx(8, 2, 2.0);
  ctx.imageSmoothingEnabled = false;
  ctx.drawImage(source, 0, 0, 2, 1);
  source.pixels[0] = blue;  // the recording has its own immutable copy
  ctx.imageSmoothingEnabled = true;
  ctx.drawImage(twoPixels(red, blue), 2, 0, 2, 1);
  auto drawing = std::move(ctx).finish();
  CHECK(drawing && drawing->commands().size() == 2);
  if (!drawing) return;
  const auto & first = std::get<graphics::DrawImage>(drawing->commands()[0]);
  const auto & second = std::get<graphics::DrawImage>(drawing->commands()[1]);
  CHECK(!first.smoothing && second.smoothing && first.image.pixels[0] == red);
  auto pixels = rasterizeGraphics(*drawing, false);
  CHECK(pixels.pixels.size() == 16);
  if (pixels.pixels.size() != 16) return;
  for (size_t y = 0; y < 2; ++y) {
    CHECK(pixels.pixels[y * 8] == red && pixels.pixels[y * 8 + 1] == red);
    CHECK(pixels.pixels[y * 8 + 2] == blue && pixels.pixels[y * 8 + 3] == blue);
    CHECK(pixels.pixels[y * 8 + 4] == red && pixels.pixels[y * 8 + 7] == blue);
    CHECK(pixels.pixels[y * 8 + 5] != red && pixels.pixels[y * 8 + 5] != blue);
    CHECK(pixels.pixels[y * 8 + 6] != red && pixels.pixels[y * 8 + 6] != blue);
  }
}

TEST(graphics_image_samples_transparent_pixels_in_premultiplied_linear_light) {
  Picture image;
  image.width = 2;
  image.height = 1;
  image.hdr = {2, 0, 0, 1, 0, 0, 100, 0};
  graphics::Context ctx(1, 1);
  ctx.drawImage(std::move(image), 0, 0, 1, 1);
  auto drawing = std::move(ctx).finish();
  auto pixels = rasterizeGraphics(*drawing, true);
  CHECK(pixels.hdr.size() == 4);
  if (pixels.hdr.size() != 4) return;
  CHECK(near(pixels.hdr[0], 2) && near(pixels.hdr[1], 0) && near(pixels.hdr[2], 0));
  CHECK(near(pixels.hdr[3], 0.5f));
}

TEST(graphics_image_clips_fractional_and_negative_destination_rectangles) {
  graphics::Context ctx(3, 1);
  ctx.imageSmoothingEnabled = false;
  ctx.drawImage(twoPixels(Image::pack(255, 0, 0), Image::pack(0, 0, 255)), 2.5, 0, -3, 1);
  // Invalid commands are not recorded or replayed.
  ctx.drawImage(Picture{}, 0, 0, 1, 1);
  ctx.drawImage(twoPixels(0, 0), 0, 0, 0, 1);
  auto drawing = std::move(ctx).finish();
  CHECK(drawing->commands().size() == 1);
  auto result = rasterizeGraphics(*drawing, false);
  CHECK(result.pixels.size() == 3);
  if (result.pixels.size() != 3) return;
  CHECK(result.pixels[0] == Image::pack(255, 0, 0));
  CHECK(result.pixels[1] == Image::pack(0, 0, 255));
  CHECK(result.pixels[2] == Image::pack(0, 0, 255, 128));
}

TEST(graphics_image_interleaves_ordinary_drawing_and_pixels_in_order) {
  graphics::Context ctx(4, 1);
  ctx.fillStyle = Color(255, 0, 0);
  ctx.fillRect(0, 0, 4, 1);
  ctx.imageSmoothingEnabled = false;
  ctx.drawImage(twoPixels(Image::pack(0, 255, 0), Image::pack(0, 0, 255)), 1, 0, 2, 1);
  ctx.fillStyle = Color(255, 255, 255);
  ctx.fillRect(2, 0, 2, 1);
  auto result = rasterizeGraphics(*std::move(ctx).finish(), false);
  CHECK(result.pixels.size() == 4);
  if (result.pixels.size() != 4) return;
  CHECK(result.pixels[0] == Image::pack(255, 0, 0));
  CHECK(result.pixels[1] == Image::pack(0, 255, 0));
  CHECK(result.pixels[2] == Image::pack(255, 255, 255));
  CHECK(result.pixels[3] == Image::pack(255, 255, 255));
}

TEST(graphics_heatmap_preserves_hdr_light_under_labels_on_all_platforms) {
  StyleProvider style;
  std::vector<float> grid(4, 1.0f);
  auto drawing = heatmap_image::record(grid, grid, 2, 2, {}, {{0.5f, 0.5f, "90", 0.5f, 0.5f}}, 128, 64, style, 14.0f);
  CHECK(drawing && drawing->commands().size() == 2);
  if (!drawing) return;
  const auto & source = std::get<graphics::DrawImage>(drawing->commands().front());
  CHECK(source.image.width == 2 && source.image.height == 2 && source.image.hdr.size() == 16 && !source.smoothing);
  const Color hot = heatmap_image::litCellColor(style.window_bg_color, 1.0f, 1.0f);
  const auto result = rasterizeGraphics(*drawing, true);
  CHECK(result.isHdr() && result.hdr.size() == 128u * 64u * 4);
  if (result.hdr.size() != 128u * 64u * 4) return;
  size_t changed = 0;
  for (size_t i = 0; i < result.hdr.size(); i += 4) {
    CHECK(near(result.hdr[i + 3], 1.0f));
    if (near(result.hdr[i], hot.r())) continue;
    ++changed;
    // White label opacity is at most 0.55; the hot background must not
    // be tone-mapped to SDR even on a platform lacking float Canvas.
    CHECK(result.hdr[i] >= hot.r() * (1.0f - heatmap_image::kLabelAlpha) + heatmap_image::kLabelAlpha - 0.04f);
    CHECK(result.hdr[i] > 1.0f);
  }
  CHECK(changed > 0);
}

TEST(graphics_heatmap_widget_publishes_one_recording_and_reuses_unchanged_content) {
  StyleProvider styles;
  CellBuffer cells(10, 20);
  SurfacePlane root(cells, styles);
  root.setCellPixelSize(16, 8);
  auto charts = pixelCharts();
  auto chart = charts->heatmap(root, 2, 2);
  chart->resize(4, 10);
  chart->setGrid({0, 0, 0, 1}, {1, 1, 1, 1});
  chart->setLabels({{0.5f, 1.0f, "90"}});
  chart->commit();
  root.refresh();
  CHECK(root.images().size() == 1);
  if (root.images().size() != 1) return;
  const auto old = root.images().front().image;
  size_t recordings = 0;
  for (const auto & node : root.sceneOwner().describe())
    if (std::holds_alternative<scene::GraphicsContent>(node.content)) ++recordings;
  CHECK(recordings == 1);
  chart->commit();
  root.refresh();
  CHECK(root.images().size() == 1 && root.images().front().image == old);
  chart->setGrid({1, 0, 0, 0}, {1, 1, 1, 1});
  chart->commit();
  root.refresh();
  CHECK(root.images().size() == 1 && root.images().front().image != old);
}

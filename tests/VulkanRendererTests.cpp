#include "TestFramework.h"
#include "VulkanFixtureSkip.h"

#include "LitRegions.h"
#include "Renderer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using cellui::CellBuffer;
using cellui::Color;
using namespace cellui::vulkan;

namespace {

struct Fixture {
  std::unique_ptr<Device> device;
  std::unique_ptr<Renderer> renderer;
  Fixture() {
    std::string error;
    device = Device::create(true, &error);
    if (!device) {
      vulkanFixtureUnavailable("no Vulkan device", error.c_str());
      return;
    }
    renderer = Renderer::create(*device, &error);
    CHECK(renderer != nullptr);  // a device that is there must be one the renderer works on
    if (!renderer) std::printf("  %s\n", error.c_str());
  }
  explicit operator bool() const { return renderer != nullptr; }
};

float halfToFloat(uint16_t h) {
  uint32_t sign = (h >> 15) & 1u, exponent = (h >> 10) & 0x1fu, mantissa = h & 0x3ffu;
  float value;
  if (exponent == 0) value = std::ldexp(static_cast<float>(mantissa), -24);
  else if (exponent == 31) value = INFINITY;
  else value = std::ldexp(static_cast<float>(mantissa | 0x400u), static_cast<int>(exponent) - 25);
  return sign ? -value : value;
}

// The frame as linear RGBA floats, row 0 first.
struct Picture {
  uint32_t width = 0, height = 0;
  std::vector<float> rgba;
  const float * at(int x, int y) const { return &rgba[(static_cast<size_t>(y) * width + static_cast<size_t>(x)) * 4]; }
};

bool read(Fixture & f, Image & image, Picture & out) {
  std::vector<uint8_t> bytes;
  std::string error;
  if (!f.device->download(image, bytes, &error)) return false;
  out.width = image.width();
  out.height = image.height();
  out.rgba.resize(bytes.size() / 2);
  for (size_t i = 0; i < out.rgba.size(); i++) {
    uint16_t h;
    std::memcpy(&h, &bytes[i * 2], sizeof h);
    out.rgba[i] = halfToFloat(h);
  }
  // CELLUI_VULKAN_DUMP=dir writes each frame read as a PPM there, tone-mapped by
  // the one thing a person needs to look at it: a clamp and the sRGB curve.
  if (const char * dir = std::getenv("CELLUI_VULKAN_DUMP")) {
    static int count = 0;
    std::string path = std::string(dir) + "/frame" + std::to_string(count++) + ".ppm";
    if (FILE * file = std::fopen(path.c_str(), "wb")) {
      std::fprintf(file, "P6\n%u %u\n255\n", out.width, out.height);
      for (size_t i = 0; i < out.rgba.size(); i += 4)
        for (size_t c = 0; c < 3; c++) {
          const float v = std::clamp(out.rgba[i + c], 0.0f, 1.0f);
          const float e = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;  // Rec.2020 shown as sRGB: only to look at
          std::fputc(static_cast<int>(e * 255.0f + 0.5f), file);
        }
      std::fclose(file);
    }
  }
  return true;
}

// Whether the pixel is `c` (to the precision of a half float).
bool is(const float * pixel, const Color & c, float alpha = 1.0f) {
  auto close = [](float a, float b) { return std::fabs(a - b) <= 2e-3f * std::fmax(1.0f, std::fabs(b)); };
  return close(pixel[0], c.r()) && close(pixel[1], c.g()) && close(pixel[2], c.b()) && close(pixel[3], alpha);
}

CellBuffer::Cell cellWithBg(const Color & c) {
  CellBuffer::Cell cell;
  cell.bg = c;
  return cell;
}

}  // namespace

TEST(vulkan_render_cell_backgrounds_are_linear_light_and_fill_the_cell) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.bloom = false;
  params.cell_w = 4;
  params.cell_h = 6;
  params.default_bg = Color(10, 20, 30);
  CellBuffer frame(2, 3);
  const Color red(255, 0, 0), green(0, 200, 0), hot = Color::linear(4.0f, 1.0f, 0.5f);
  frame.put(0, 0, cellWithBg(red));
  frame.put(0, 1, cellWithBg(green));
  frame.put(0, 2, cellWithBg(hot));
  // (1, 0) to (1, 2) have no colour of their own.
  std::string error;
  Image target = f.renderer->makeTarget(frame.rows(), frame.cols(), params, &error);
  CHECK(target);
  if (!target) return;
  CHECK(target.width() == 12);
  CHECK(target.height() == 12);
  CHECK(f.renderer->render(frame, params, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  // Every pixel of a cell, corners included.
  for (int y : {0, 5}) {
    for (int x : {0, 3}) CHECK(is(p.at(x, y), red));
    for (int x : {4, 7}) CHECK(is(p.at(x, y), green));
    for (int x : {8, 11}) CHECK(is(p.at(x, y), hot));
  }
  // Light above white is kept, not clipped.
  CHECK(p.at(9, 2)[0] > 3.9f);
  // The default background where a cell has none.
  for (int x : {0, 5, 11}) CHECK(is(p.at(x, 6), params.default_bg));
  CHECK(is(p.at(11, 11), params.default_bg));
}

TEST(vulkan_render_a_run_of_one_colour_leaves_no_seams) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 3;
  params.cell_h = 3;
  CellBuffer frame(1, 6);
  const Color a(200, 100, 50), b(20, 40, 240);
  for (int i = 0; i < 4; i++) frame.put(0, i, cellWithBg(a));
  frame.put(0, 4, cellWithBg(b));
  frame.put(0, 5, cellWithBg(a));
  std::string error;
  Image target = f.renderer->makeTarget(1, 6, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  for (int x = 0; x < 12; x++) CHECK(is(p.at(x, 1), a));
  for (int x = 12; x < 15; x++) CHECK(is(p.at(x, 1), b));
  for (int x = 15; x < 18; x++) CHECK(is(p.at(x, 1), a));
}

TEST(vulkan_render_a_see_through_cell_leaves_what_is_below) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 2;
  params.cell_h = 2;
  CellBuffer frame(1, 3);
  const Color c(90, 90, 200);
  frame.put(0, 0, cellWithBg(c));
  CellBuffer::Cell glass = cellWithBg(c);
  glass.see_through = true;
  frame.put(0, 1, glass);
  frame.put(0, 2, cellWithBg(c));
  std::string error;
  Image target = f.renderer->makeTarget(1, 3, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(0, 0), c));
  CHECK(is(p.at(2, 0), Color::linear(0, 0, 0), 0.0f));  // nothing drawn: still the clear
  CHECK(is(p.at(3, 1), Color::linear(0, 0, 0), 0.0f));
  CHECK(is(p.at(4, 0), c));
}

TEST(vulkan_render_refuses_a_target_of_the_wrong_size) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  CellBuffer frame(2, 2);
  std::string error;
  Image target = f.renderer->makeTarget(1, 1, params, &error);
  if (!target) return;
  CHECK(!f.renderer->render(frame, params, target, &error));
  CHECK(!error.empty());
}

namespace {

CellBuffer::Cell glyph(const char * text, const Color & fg, const Color & bg) {
  CellBuffer::Cell cell;
  cell.text = text;
  cell.fg = fg;
  cell.bg = bg;
  return cell;
}

}  // namespace

TEST(vulkan_render_a_full_block_is_the_foreground_over_the_whole_cell) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.bloom = false;
  params.cell_w = 6;
  params.cell_h = 10;
  CellBuffer frame(1, 2);
  const Color hot = Color::linear(3.0f, 0.5f, 0.0f), bg(20, 30, 40);
  frame.put(0, 0, glyph("\xE2\x96\x88", hot, bg));  // U+2588 FULL BLOCK
  frame.put(0, 1, glyph(" ", hot, bg));
  std::string error;
  Image target = f.renderer->makeTarget(1, 2, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  // Every pixel of the block, light above white kept; none of the space's.
  for (int y : {0, 4, 9})
    for (int x : {0, 3, 5}) CHECK(is(p.at(x, y), hot));
  CHECK(is(p.at(6, 0), bg));
  CHECK(is(p.at(11, 9), bg));
}

TEST(vulkan_render_a_half_block_covers_half_the_cell) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  CellBuffer frame(1, 1);
  const Color fg(240, 240, 40), bg(0, 0, 60);
  frame.put(0, 0, glyph("\xE2\x96\x8C", fg, bg));  // U+258C LEFT HALF BLOCK
  std::string error;
  Image target = f.renderer->makeTarget(1, 1, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(0, 3), fg));
  CHECK(is(p.at(3, 3), fg));
  CHECK(is(p.at(4, 3), bg));
  CHECK(is(p.at(7, 3), bg));
}

TEST(vulkan_render_text_lights_some_pixels_and_never_goes_past_the_colours) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 10;
  params.cell_h = 20;
  CellBuffer frame(1, 3);
  const Color fg(250, 120, 10), bg(5, 5, 30);
  frame.put(0, 0, glyph("M", fg, bg));
  frame.put(0, 1, glyph(" ", fg, bg));
  frame.put(0, 2, glyph("i", fg, bg));
  std::string error;
  Image target = f.renderer->makeTarget(1, 3, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  auto lit = [&](int c0) {
    int n = 0;
    for (int y = 0; y < 20; y++)
      for (int x = c0 * 10; x < c0 * 10 + 10; x++) {
        const float * px = p.at(x, y);
        // A blend of the two: each channel between them.
        for (int ch = 0; ch < 3; ch++) {
          const float lo = std::fmin(ch == 0 ? bg.r() : ch == 1 ? bg.g() : bg.b(), ch == 0 ? fg.r() : ch == 1 ? fg.g() : fg.b());
          const float hi = std::fmax(ch == 0 ? bg.r() : ch == 1 ? bg.g() : bg.b(), ch == 0 ? fg.r() : ch == 1 ? fg.g() : fg.b());
          CHECK(px[ch] >= lo - 2e-3f && px[ch] <= hi + 2e-3f);
        }
        if (!is(px, bg)) n++;
      }
    return n;
  };
  CHECK(lit(0) > 15);  // an M has strokes
  CHECK(lit(1) == 0);  // a space has none
  CHECK(lit(2) > 3);
}

TEST(vulkan_render_the_same_glyph_is_drawn_once) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  CellBuffer frame(2, 4);
  for (int r = 0; r < 2; r++)
    for (int c = 0; c < 4; c++) frame.put(r, c, glyph(c % 2 ? "\xE2\x96\x8C" : "\xE2\x96\x88", Color(255, 255, 255), Color(0, 0, 0)));
  std::string error;
  Image target = f.renderer->makeTarget(2, 4, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, target, &error));
  CHECK(f.renderer->atlasGlyphs() == 2);
  CHECK(f.renderer->render(frame, params, target, &error));
  CHECK(f.renderer->atlasGlyphs() == 2);
}

TEST(vulkan_render_a_full_atlas_is_emptied_and_the_frame_still_draws) {
  Fixture f;
  if (!f) return;
  RendererOptions options;
  options.atlas.width = 64;  // eight glyphs to a row of the atlas
  options.atlas.initial_height = 8;
  options.atlas.max_height = 16;  // two rows: sixteen glyphs
  std::string error;
  auto renderer = Renderer::create(*f.device, options, &error);
  CHECK(renderer != nullptr);
  if (!renderer) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  const char * blocks[] = {"\xE2\x96\x88", "\xE2\x96\x8C", "\xE2\x96\x90", "\xE2\x96\x80", "\xE2\x96\x84"};  // full, left, right, upper, lower
  auto frameOf = [&](bool bold, bool italic) {
    CellBuffer frame(1, 5);
    for (int c = 0; c < 5; c++) {
      CellBuffer::Cell cell = glyph(blocks[c], Color(255, 255, 255), Color(0, 0, 0));
      cell.weight = bold ? 700 : 400;
      cell.italic = italic;
      frame.put(0, c, cell);
    }
    return frame;
  };
  Image target = renderer->makeTarget(1, 5, params, &error);
  if (!target) return;
  // Four frames of five glyphs each: twenty distinct, room for sixteen.
  for (auto [bold, italic] : {std::pair{false, false}, std::pair{true, false}, std::pair{false, true}, std::pair{true, true}}) {
    CHECK(renderer->render(frameOf(bold, italic), params, target, &error));
  }
  CHECK(renderer->atlasGlyphs() <= 16);
  Picture p;
  CHECK(read(f, target, p));
  // The last frame, after the atlas was emptied: left half block is lit on the left only.
  CHECK(p.at(8 + 1, 3)[0] > 0.99f);
  CHECK(p.at(8 + 6, 3)[0] < 0.01f);
}

TEST(vulkan_render_a_frame_with_more_glyphs_than_the_atlas_holds_says_so) {
  Fixture f;
  if (!f) return;
  RendererOptions options;
  options.atlas.width = 32;
  options.atlas.initial_height = 8;
  options.atlas.max_height = options.atlas.frame_height = 8;  // four glyphs
  std::string error;
  auto renderer = Renderer::create(*f.device, options, &error);
  if (!renderer) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  CellBuffer frame(1, 5);
  const char * letters[] = {"a", "b", "c", "d", "e"};
  for (int c = 0; c < 5; c++) frame.put(0, c, glyph(letters[c], Color(255, 255, 255), Color(0, 0, 0)));
  Image target = renderer->makeTarget(1, 5, params, &error);
  if (!target) return;
  CHECK(!renderer->render(frame, params, target, &error));
  CHECK(!error.empty());
}

namespace {

std::shared_ptr<cellui::Image> pictureOf(int w, int h, const std::vector<uint32_t> & pixels) {
  auto image = std::make_shared<cellui::Image>();
  image->width = w;
  image->height = h;
  image->pixels = pixels;
  image->version = cellui::nextImageVersion();
  return image;
}

// A placement of `image` at (row, col) as the `index`th, and the cells it
// covers (as many as its size reaches) marked in `frame`.
cellui::ImagePlacement place(CellBuffer & frame, std::shared_ptr<cellui::Image> image, int row, int col, int cell_w, int cell_h, int index = 0) {
  cellui::ImagePlacement p;
  p.image = image;
  p.row = row;
  p.col = col;
  p.index = index;
  const int rows = image->coveredRows(cell_h), cols = image->coveredCols(cell_w);
  for (int r = row; r < row + rows && r < frame.rows(); r++)
    for (int c = col; c < col + cols && c < frame.cols(); c++) {
      CellBuffer::Cell cell = frame.at(r, c);
      cell.image = index + 1;
      frame.put(r, c, cell);
    }
  return p;
}

uint32_t px(int r, int g, int b, int a = 255) { return cellui::Image::pack(static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b), static_cast<uint8_t>(a)); }

}  // namespace

TEST(vulkan_render_a_picture_shows_its_pixels_in_linear_rec2020) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 4;
  params.cell_h = 6;
  params.default_bg = Color(0, 0, 0);
  CellBuffer frame(1, 3);
  // Two cells wide: red, then a colour that is none of the primaries.
  std::vector<uint32_t> pixels;
  for (int y = 0; y < 6; y++)
    for (int x = 0; x < 8; x++) pixels.push_back(x < 4 ? px(255, 0, 0) : px(128, 64, 200));
  auto image = pictureOf(8, 6, pixels);
  std::vector<cellui::ImagePlacement> images{place(frame, image, 0, 0, 4, 6)};
  std::string error;
  Image target = f.renderer->makeTarget(1, 3, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, images, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(0, 0), Color(255, 0, 0)));
  CHECK(is(p.at(3, 5), Color(255, 0, 0)));
  CHECK(is(p.at(4, 0), Color(128, 64, 200)));
  CHECK(is(p.at(7, 5), Color(128, 64, 200)));
  CHECK(is(p.at(8, 0), params.default_bg));  // the third cell is not marked
  CHECK(f.renderer->pictureTextures() == 1);
}

TEST(vulkan_render_a_translucent_picture_blends_with_the_background_in_linear_light) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 2;
  params.cell_h = 2;
  CellBuffer frame(1, 1);
  const Color bg(0, 0, 255), top(255, 0, 0);
  frame.put(0, 0, glyph(" ", Color(255, 255, 255), bg));
  auto image = pictureOf(2, 2, std::vector<uint32_t>(4, px(255, 0, 0, 128)));
  std::vector<cellui::ImagePlacement> images{place(frame, image, 0, 0, 2, 2)};
  std::string error;
  Image target = f.renderer->makeTarget(1, 1, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, images, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  const float a = 128.0f / 255.0f;
  const float * pixel = p.at(1, 1);
  CHECK_NEAR(pixel[0], top.r() * a + bg.r() * (1 - a), 3e-3f);
  CHECK_NEAR(pixel[1], top.g() * a + bg.g() * (1 - a), 3e-3f);
  CHECK_NEAR(pixel[2], top.b() * a + bg.b() * (1 - a), 3e-3f);
}

TEST(vulkan_render_a_float_picture_keeps_light_above_white_and_its_scale) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.bloom = false;
  params.cell_w = 2;
  params.cell_h = 2;
  CellBuffer frame(1, 1);
  auto image = std::make_shared<cellui::Image>();
  image->width = image->height = 2;
  image->hdr.assign(2 * 2 * 4, 0.0f);
  for (int i = 0; i < 4; i++) {
    image->hdr[static_cast<size_t>(i) * 4 + 0] = 4.0f;
    image->hdr[static_cast<size_t>(i) * 4 + 1] = 0.25f;
    image->hdr[static_cast<size_t>(i) * 4 + 3] = 1.0f;
  }
  image->hdr_scale = 2.0f;  // the light is the colour channels times this
  image->hdr_peak = 8.0f;
  image->version = cellui::nextImageVersion();
  std::vector<cellui::ImagePlacement> images{place(frame, image, 0, 0, 2, 2)};
  std::string error;
  Image target = f.renderer->makeTarget(1, 1, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, images, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(0, 0), Color::linear(8.0f, 0.5f, 0.0f)));
}

TEST(vulkan_render_a_picture_is_cut_where_cells_are_not_marked_or_it_ends) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 4;
  params.cell_h = 4;
  params.default_bg = Color(10, 10, 10);
  CellBuffer frame(1, 3);
  // Six pixels wide in cells four wide: the second cell is half the picture.
  auto image = pictureOf(6, 4, std::vector<uint32_t>(24, px(0, 255, 0)));
  std::vector<cellui::ImagePlacement> images{place(frame, image, 0, 0, 4, 4)};
  CHECK(frame.at(0, 0).image == 1);
  CHECK(frame.at(0, 1).image == 1);
  // Another plane covers the first cell.
  CellBuffer::Cell covered = frame.at(0, 0);
  covered.image = 0;
  frame.put(0, 0, covered);
  std::string error;
  Image target = f.renderer->makeTarget(1, 3, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, images, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(1, 1), params.default_bg));            // covered: none of it
  CHECK(is(p.at(4, 1), Color(0, 255, 0)));             // its first pixel
  CHECK(is(p.at(5, 3), Color(0, 255, 0)));             // its last
  CHECK(is(p.at(6, 1), params.default_bg));            // past the picture
  CHECK(is(p.at(11, 3), params.default_bg));
}

TEST(vulkan_render_a_stretched_picture_fills_its_cells) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 4;
  params.cell_h = 4;
  CellBuffer frame(1, 3);
  auto image = pictureOf(2, 2, std::vector<uint32_t>(4, px(40, 90, 250)));
  image->cols = 2;  // two cells wide and one tall, however few pixels
  image->rows = 1;
  std::vector<cellui::ImagePlacement> images{place(frame, image, 0, 0, 4, 4)};
  CHECK(frame.at(0, 1).image == 1);
  std::string error;
  Image target = f.renderer->makeTarget(1, 3, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, images, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  for (int x : {0, 3, 4, 7}) CHECK(is(p.at(x, 2), Color(40, 90, 250)));
  CHECK(is(p.at(8, 2), params.default_bg));
}

TEST(vulkan_render_pictures_are_kept_while_shown_and_dropped_when_not) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 2;
  params.cell_h = 2;
  std::string error;
  Image target = f.renderer->makeTarget(1, 2, params, &error);
  if (!target) return;
  auto a = pictureOf(2, 2, std::vector<uint32_t>(4, px(255, 0, 0)));
  auto b = pictureOf(2, 2, std::vector<uint32_t>(4, px(0, 0, 255)));
  CellBuffer both(1, 2);
  std::vector<cellui::ImagePlacement> two{place(both, a, 0, 0, 2, 2, 0), place(both, b, 0, 1, 2, 2, 1)};
  CHECK(f.renderer->render(both, params, two, target, &error));
  CHECK(f.renderer->pictureTextures() == 2);
  CHECK(f.renderer->render(both, params, two, target, &error));
  CHECK(f.renderer->pictureTextures() == 2);
  // Only b now: a's texture goes, and its slot is used again by the next picture.
  CellBuffer only_b(1, 2);
  std::vector<cellui::ImagePlacement> one{place(only_b, b, 0, 1, 2, 2, 0)};
  CHECK(f.renderer->render(only_b, params, one, target, &error));
  CHECK(f.renderer->pictureTextures() == 1);
  auto c = pictureOf(2, 2, std::vector<uint32_t>(4, px(0, 255, 0)));
  CellBuffer with_c(1, 2);
  std::vector<cellui::ImagePlacement> again{place(with_c, c, 0, 0, 2, 2, 0)};
  CHECK(f.renderer->render(with_c, params, again, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(0, 0), Color(0, 255, 0)));
}

namespace {

// An area of `rows` x `cols` cells at (row, col), `height` cell widths up, its cells filled with `colour`.
cellui::ElevatedArea areaOf(CellBuffer & frame, int row, int col, int rows, int cols, float height, const Color & colour, bool shadow = true) {
  cellui::ElevatedArea a;
  a.row = row;
  a.col = col;
  a.rows = rows;
  a.cols = cols;
  a.elevation = height;
  a.shadow = shadow;
  for (int r = row; r < row + rows; r++)
    for (int c = col; c < col + cols; c++) frame.put(r, c, cellWithBg(colour));
  return a;
}

float lightOf(const float * px) { return px[0] + px[1] + px[2]; }

}  // namespace

TEST(vulkan_render_a_raised_area_casts_a_shadow_that_falls_down_and_to_the_right) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  params.default_bg = Color(255, 255, 255);
  CellBuffer frame(6, 8);
  const Color body(200, 50, 50);
  cellui::FrameInfo info;
  info.elevations.push_back(areaOf(frame, 1, 2, 3, 4, 2.0f, body));
  std::string error;
  Image target = f.renderer->makeTarget(6, 8, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  const float white = lightOf(p.at(63, 0));
  CHECK(lightOf(p.at(0, 0)) > white * 0.999f);     // far from it: untouched
  CHECK(is(p.at(20, 12), body));                   // the area itself, exactly
  const float below = lightOf(p.at(32, 33)), above = lightOf(p.at(32, 7)), right = lightOf(p.at(49, 20)), left = lightOf(p.at(14, 20));
  CHECK(below < white * 0.93f);                    // darkened under it
  CHECK(right < white * 0.97f);                    // and beside it
  CHECK(below < above);                            // more below than above
  CHECK(right < left);                             // more to the right than the left
  // Fading with distance.
  CHECK(lightOf(p.at(32, 33)) < lightOf(p.at(32, 41)));
  CHECK(lightOf(p.at(32, 41)) < lightOf(p.at(32, 47)) + 1e-4f);
}

// Raised cells scrolled partly out of view: only what is in view is drawn and casts, with no edge where the view
// cuts them, and the shadow falls outside the view as it does at rest.
TEST(vulkan_render_raised_cells_cut_by_a_scrolled_view_draw_nothing_beyond_it_but_their_shadow) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  params.default_bg = Color(255, 255, 255);
  const Color body(200, 50, 50);
  std::string error;
  auto draw = [&](int rows, bool clipped, Picture & p) {
    CellBuffer frame(8, 8);
    cellui::FrameInfo info;
    info.elevations.push_back(areaOf(frame, 1, 2, 2, 4, 2.0f, body));
    info.elevations[0].rows = rows;
    if (clipped) info.elevations[0].scroll_clip = std::array<int, 4>{0, 0, 3, 8};
    Image target = f.renderer->makeTarget(8, 8, params, &error);
    return target && f.renderer->render(frame, params, {}, info, target, &error) && read(f, target, p);
  };
  Picture cut, whole;
  CHECK(draw(4, true, cut));     // four rows, of which the view shows two
  CHECK(draw(2, false, whole));  // an area of those two rows
  if (cut.rgba.empty() || whole.rgba.empty()) return;
  bool same = true;
  for (int y = 24; y < 64; y++)
    for (int x = 0; x < 64; x++)
      for (int c = 0; c < 3; c++) same &= cut.at(x, y)[c] == whole.at(x, y)[c];
  CHECK(same);                                                        // below the view: the shadow of what shows
  CHECK(lightOf(cut.at(32, 25)) < lightOf(cut.at(63, 0)) * 0.93f);    // which is there
  CHECK(is(cut.at(32, 23), body));                                    // the last row in view has no edge
  CHECK(!is(whole.at(32, 23), body));                                 // as an area that ends there has
}

TEST(vulkan_render_an_area_that_casts_no_shadow_leaves_what_is_around_it) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  params.default_bg = Color(255, 255, 255);
  CellBuffer frame(6, 8);
  cellui::FrameInfo info;
  info.elevations.push_back(areaOf(frame, 1, 2, 3, 4, 2.0f, Color(200, 50, 50), false));
  std::string error;
  Image target = f.renderer->makeTarget(6, 8, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(32, 33), params.default_bg));
  CHECK(is(p.at(49, 20), params.default_bg));
}

TEST(vulkan_render_a_shadow_falls_on_what_is_lower_and_not_on_what_is_as_high) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  params.default_bg = Color(255, 255, 255);
  CellBuffer frame(6, 8);
  const Color low_colour(230, 230, 60), high_colour(40, 200, 120);
  cellui::FrameInfo info;
  info.elevations.push_back(areaOf(frame, 1, 0, 3, 3, 1.0f, low_colour));   // lowest first
  info.elevations.push_back(areaOf(frame, 1, 3, 3, 3, 3.0f, high_colour));  // next to it, higher
  std::string error;
  Image target = f.renderer->makeTarget(6, 8, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  // The high area's shadow darkens the low one beside it, more near the join than away from it.
  const float near_join = lightOf(p.at(23, 16)), far_from_it = lightOf(p.at(2, 16)), unshaded = low_colour.r() + low_colour.g() + low_colour.b();
  CHECK(near_join < unshaded * 0.97f);
  CHECK(near_join < far_from_it);
  // The low area's shadow does not fall on the high one: its first column is exactly its own.
  CHECK(is(p.at(24, 16), high_colour));
  CHECK(is(p.at(24, 25), high_colour));
  CHECK(is(p.at(47, 16), high_colour));
}

TEST(vulkan_render_a_rounded_area_shows_what_was_under_its_corners) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  params.default_bg = Color(255, 255, 255);
  CellBuffer frame(5, 6);
  const Color body(200, 50, 50), under(10, 200, 10);
  cellui::FrameInfo info;
  cellui::ElevatedArea a = areaOf(frame, 1, 1, 3, 4, 2.0f, body, false);  // no shadow: the colours stay exact
  a.radius = 8.0;
  a.corner_bg[0] = under;  // only the top left corner has a colour of its own
  info.elevations.push_back(a);
  std::string error;
  Image target = f.renderer->makeTarget(5, 6, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(8, 8), under));                     // the corner pixel: what lay under it
  CHECK(is(p.at(9, 9), under));
  CHECK(is(p.at(40, 8), params.default_bg));        // another corner: no colour of its own, the display's
  CHECK(is(p.at(39, 31), params.default_bg));       // bottom right
  CHECK(is(p.at(8 + 4, 8 + 4), body));              // inside the arc (5.7 px from the centre of a radius 8)
  CHECK(is(p.at(8 + 8, 8), body));                  // along the top edge, past the arc
  CHECK(is(p.at(20, 20), body));                    // the middle
}

TEST(vulkan_render_a_border_is_inside_the_rim_and_as_wide_as_asked) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  params.default_bg = Color(255, 255, 255);
  CellBuffer frame(5, 6);
  const Color body(200, 50, 50), line(250, 230, 20);
  cellui::FrameInfo info;
  cellui::ElevatedArea a = areaOf(frame, 1, 1, 3, 4, 0.0f, body, false);
  a.border_px = 2.0;
  a.border_color = line;
  info.elevations.push_back(a);
  std::string error;
  Image target = f.renderer->makeTarget(5, 6, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(8, 16), line));
  CHECK(is(p.at(9, 16), line));
  CHECK(is(p.at(10, 16), body));
  CHECK(is(p.at(39, 16), line));
  CHECK(is(p.at(38, 16), line));
  CHECK(is(p.at(37, 16), body));
  CHECK(is(p.at(20, 8), line));
  CHECK(is(p.at(20, 9), line));
  CHECK(is(p.at(20, 10), body));
  CHECK(is(p.at(20, 31), line));
  CHECK(is(p.at(7, 16), params.default_bg));  // outside the rim
  // A display twice as dense makes it twice as wide.
  params.display_scale = 2.0;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  CHECK(read(f, target, p));
  CHECK(is(p.at(11, 16), line));
  CHECK(is(p.at(12, 16), body));
}

TEST(vulkan_render_a_raised_area_has_a_light_top_edge_and_a_dark_bottom_one) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  params.default_bg = Color(255, 255, 255);
  CellBuffer frame(5, 6);
  const Color body(120, 120, 120);
  cellui::FrameInfo info;
  info.elevations.push_back(areaOf(frame, 1, 1, 3, 4, 1.0f, body));
  std::string error;
  Image target = f.renderer->makeTarget(5, 6, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  const float plain = lightOf(p.at(20, 16));
  CHECK(is(p.at(20, 16), body));
  CHECK(lightOf(p.at(20, 8)) > plain * 1.1f);   // the top row is lighter
  CHECK(is(p.at(20, 9), body));                 // and only the one row
  CHECK(lightOf(p.at(20, 31)) < plain * 0.95f); // the bottom row is darker
  CHECK(is(p.at(20, 30), body));
  CHECK(is(p.at(8, 16), body));                 // none on the sides
  CHECK(is(p.at(39, 16), body));
}

TEST(vulkan_render_a_border_of_its_own_replaces_the_edges) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  params.default_bg = Color(255, 255, 255);
  CellBuffer frame(5, 6);
  const Color body(120, 120, 120), line(0, 0, 255);
  cellui::FrameInfo info;
  cellui::ElevatedArea a = areaOf(frame, 1, 1, 3, 4, 1.0f, body);
  a.border_px = 1.0;
  a.border_color = line;
  info.elevations.push_back(a);
  std::string error;
  Image target = f.renderer->makeTarget(5, 6, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(20, 8), line));
  CHECK(is(p.at(20, 31), line));
  CHECK(is(p.at(20, 9), body));
}

namespace {

// A layer under a backdrop: `cells` as they are, the backdrop over the rectangle.
cellui::BackdropLayer layerOf(CellBuffer cells, const cellui::Backdrop & backdrop, int row, int col, int rows, int cols) {
  cellui::BackdropLayer layer{std::move(cells), backdrop, row, col, rows, cols, std::nullopt};
  return layer;
}

}  // namespace

TEST(vulkan_render_a_dim_pulls_what_is_below_toward_the_tint_inside_its_rectangle) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  CellBuffer below(4, 6);
  for (int r = 0; r < 4; r++) {
    for (int c = 0; c < 6; c++) below.put(r, c, {.text = " ", .bg = Color::linear(1, 1, 1)});
  }
  cellui::Backdrop dim;
  dim.dim = 0.5f;
  dim.tint = Color::linear(0, 0, 0);
  cellui::FrameInfo info;
  info.backdrops.push_back(layerOf(below, dim, 1, 1, 2, 3));
  CellBuffer frame(4, 6);
  frame.put(1, 1, {.text = " ", .bg = Color::linear(0, 0, 1)});  // a plane above the backdrop
  std::string error;
  Image target = f.renderer->makeTarget(4, 6, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(20, 20), Color::linear(0.5f, 0.5f, 0.5f)));  // dimmed
  CHECK(is(p.at(4, 4), Color::linear(1, 1, 1)));              // outside the rectangle
  CHECK(is(p.at(12, 12), Color::linear(0, 0, 1)));            // the frame is not dimmed
}

TEST(vulkan_render_a_blur_spreads_an_edge_and_leaves_the_far_side_and_the_screen_edge_alone) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  CellBuffer below(6, 16);
  for (int r = 0; r < 6; r++) {
    for (int c = 0; c < 16; c++) below.put(r, c, {.text = " ", .bg = c < 8 ? Color::linear(1, 1, 1) : Color::linear(0, 0, 0)});
  }
  cellui::Backdrop blur;
  blur.blur = 1;
  cellui::FrameInfo info;
  info.backdrops.push_back(layerOf(below, blur, 0, 0, 6, 16));
  CellBuffer frame(6, 16);
  std::string error;
  Image target = f.renderer->makeTarget(6, 16, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  const float left = p.at(63, 24)[0], right = p.at(64, 24)[0];
  CHECK(left < 0.9f && left > 0.3f);   // the edge is soft
  CHECK(right > 0.1f && right < 0.7f);
  CHECK(left > right);
  CHECK_NEAR(p.at(63, 24)[0] + p.at(64, 24)[0], 1.0f, 0.02f);  // a blur keeps the light
  CHECK(is(p.at(8, 24), Color::linear(1, 1, 1)));              // far from the edge, and the screen's own edge, unchanged
  CHECK(is(p.at(0, 0), Color::linear(1, 1, 1)));
  CHECK(is(p.at(120, 40), Color::linear(0, 0, 0)));
}

// A wide blur must take in every pixel: samples spaced apart turn fine stripes into a pattern.
TEST(vulkan_backdrop_blur_of_fine_stripes_is_even) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 2;
  params.cell_h = 20;
  CellBuffer below(8, 120);
  for (int r = 0; r < 8; r++)
    for (int c = 0; c < 120; c++) below.put(r, c, cellWithBg(c % 2 ? Color::linear(1, 1, 1) : Color::linear(0, 0, 0)));
  std::string error;
  Image target = f.renderer->makeTarget(8, 120, params, &error);
  if (!target) return;
  for (int blur = 1; blur <= cellui::Backdrop::kMaxBlur; blur++) {
    cellui::FrameInfo info;
    info.backdrops.push_back(layerOf(below, cellui::Backdrop{blur, 0.0f}, 0, 0, 8, 120));
    CHECK(f.renderer->render(CellBuffer(8, 120), params, {}, info, target, &error));
    Picture p;
    CHECK(read(f, target, p));
    for (int x = 100; x < 140; x++) CHECK(std::abs(p.at(x, 80)[0] - 0.5f) < 0.02f);
  }
}

TEST(vulkan_backdrop_blurs_the_borders_under_it) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = params.cell_h = 8;
  cellui::FrameInfo info;
  cellui::ElevatedArea card{1, 1, 4, 10, 0.0f};
  card.shadow = false;
  card.border_px = 1;
  card.border_color = Color::linear(0, 1, 0);
  info.elevations.push_back(card);
  // Glass over the card's right half.
  info.backdrops.push_back(layerOf(CellBuffer(6, 16), cellui::Backdrop{1, 0.0f}, 0, 6, 6, 10));
  std::string error;
  Image target = f.renderer->makeTarget(6, 16, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(CellBuffer(6, 16), params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(p.at(20, 8)[1] > 0.5f);  // the border's top, clear of the glass
  CHECK(p.at(70, 8)[1] < 0.5f);  // under it, spread out
  CHECK(p.at(70, 8)[1] > 0.02f);
  CHECK(p.at(70, 11)[1] > 0.02f);  // and past its own pixel
  CHECK(p.at(20, 11)[1] < 0.01f);  // which the sharp one is not
}

TEST(vulkan_partial_backdrop_blur_does_not_read_old_scratch_pixels) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.bloom = false;
  params.cell_w = 8;
  params.cell_h = 30;  // fractional tap spacing, with an outermost tap beyond three sigma
  CellBuffer frame(12, 6), below(12, 6);
  auto fill = [&](Color color) {
    for (int r = 0; r < below.rows(); r++)
      for (int c = 0; c < below.cols(); c++) below.put(r, c, cellWithBg(color));
  };
  std::string error;
  Image target = f.renderer->makeTarget(12, 6, params, &error);
  CHECK(target);
  if (!target) return;
  Picture partial, reference;
  auto draw = [&](int row, int rows, Picture & picture) {
    cellui::FrameInfo info;
    info.backdrops.push_back(layerOf(below, cellui::Backdrop{1, 0.0f}, row, 0, rows, 6));
    return f.renderer->render(frame, params, {}, info, target, &error) && read(f, target, picture);
  };
  // Populate the entire scratch with an unmistakably different HDR colour.
  fill(Color::linear(32, 0, 0));
  if (!draw(0, 12, partial)) { CHECK(false); return; }
  fill(Color::linear(0, 0.5f, 0));
  if (!draw(5, 2, partial) || !draw(0, 12, reference)) { CHECK(false); return; }
  // The result inside a partial blur must match the same blur of the
  // whole target, irrespective of the scratch contents left by earlier frames.
  const size_t first = static_cast<size_t>(5 * params.cell_h) * target.width() * 4;
  const size_t last = static_cast<size_t>(7 * params.cell_h) * target.width() * 4;
  CHECK(std::equal(partial.rgba.begin() + static_cast<std::ptrdiff_t>(first),
                   partial.rgba.begin() + static_cast<std::ptrdiff_t>(last),
                   reference.rgba.begin() + static_cast<std::ptrdiff_t>(first)));
  CHECK(is(partial.at(24, 150), Color::linear(0, 0.5f, 0)));
}

TEST(vulkan_render_a_blur_keeps_light_above_white_and_the_frame_over_it_stays_sharp) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.bloom = false;
  params.cell_w = 8;
  params.cell_h = 8;
  CellBuffer below(8, 8);
  below.put(4, 4, {.text = " ", .bg = Color::linear(4, 4, 4)});
  cellui::Backdrop blur;
  blur.blur = 1;
  cellui::FrameInfo info;
  info.backdrops.push_back(layerOf(below, blur, 0, 0, 8, 8));
  CellBuffer frame(8, 8);
  frame.put(0, 0, {.text = " ", .bg = Color::linear(1, 0, 0)});
  std::string error;
  Image target = f.renderer->makeTarget(8, 8, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  const float centre = p.at(35, 35)[0], beside = p.at(35, 28)[0];
  CHECK(centre > 0.2f && centre < 4.0f);  // spread, not clipped to white
  CHECK(beside > 0.0f);                   // it reached the next cell
  CHECK(is(p.at(3, 3), Color::linear(1, 0, 0)));
}

TEST(vulkan_frozen_backdrop_keeps_exact_pixels_and_leaves_other_content_live) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = params.cell_h = 8;
  params.bloom = false;
  CellBuffer frame(6, 8), below(6, 8);
  auto fill = [&](CellBuffer & cells, Color color) {
    for (int r = 0; r < cells.rows(); r++)
      for (int c = 0; c < cells.cols(); c++) cells.put(r, c, {.text = " ", .bg = color});
  };
  fill(below, Color::linear(1, 1, 1));
  cellui::FrameInfo info;
  info.backdrops.push_back(layerOf(below, cellui::Backdrop{1, 0.25f}, 1, 2, 4, 4));
  auto & layer = info.backdrops.front();
  layer.source_scene = 1;
  layer.source_node = 2;
  frame.put(1, 2, {.text = " ", .bg = Color::linear(0, 0, 1)});
  std::string error;
  Image target = f.renderer->makeTarget(6, 8, params, &error);
  CHECK(target);
  if (!target) return;
  auto draw = [&](Picture & picture) {
    return f.renderer->render(frame, params, {}, info, target, &error) && read(f, target, picture);
  };
  Picture live, captured, retained;
  if (!draw(live)) { CHECK(false); return; }
  params.freeze_backdrops = true;
  if (!draw(captured)) { CHECK(false); return; }
  CHECK(captured.rgba == live.rgba);
  CHECK(f.renderer->frozenBackdropsKept() == 1);
  fill(layer.cells, Color::linear(1, 0, 0));
  frame.put(1, 2, {.text = " ", .bg = Color::linear(0, 1, 0)});
  if (!draw(retained)) { CHECK(false); return; }
  CHECK(f.renderer->frozenBackdropHits() == 1);
  CHECK(is(retained.at(28, 20), Color::linear(0.75f, 0.75f, 0.75f)));
  CHECK(is(retained.at(4, 4), Color::linear(1, 0, 0)));
  CHECK(is(retained.at(20, 12), Color::linear(0, 1, 0)));

  // Changing the effect, geometry, scene or node must capture new pixels.
  layer.col = 3;
  if (!draw(retained)) { CHECK(false); return; }
  CHECK(f.renderer->frozenBackdropsKept() == 2);
  CHECK(is(retained.at(20, 20), Color::linear(1, 0, 0)));
  CHECK(is(retained.at(28, 20), Color::linear(0.75f, 0, 0)));
  layer.backdrop.dim = 0.5f;
  if (!draw(retained)) { CHECK(false); return; }
  CHECK(f.renderer->frozenBackdropsKept() == 3);
  CHECK(is(retained.at(28, 20), Color::linear(0.5f, 0, 0)));
  layer.source_node++;
  if (!draw(retained)) { CHECK(false); return; }
  CHECK(f.renderer->frozenBackdropsKept() == 4);
  layer.source_scene++;
  if (!draw(retained)) { CHECK(false); return; }
  CHECK(f.renderer->frozenBackdropsKept() == 5);
  params.display_scale = 2.0;
  if (!draw(retained)) { CHECK(false); return; }
  CHECK(f.renderer->frozenBackdropsKept() == 6);

  fill(layer.cells, Color::linear(0, 0, 1));
  params.freeze_backdrops = false;
  if (!draw(retained)) { CHECK(false); return; }
  CHECK(is(retained.at(28, 20), Color::linear(0, 0, 0.5f)));
  CHECK(f.renderer->frozenBackdropsKept() == 6);
  params.freeze_backdrops = true;
  if (!draw(retained)) { CHECK(false); return; }
  CHECK(f.renderer->frozenBackdropsKept() == 7);
  f.renderer->clearBackdropCache();
  if (!draw(retained)) { CHECK(false); return; }
  CHECK(f.renderer->frozenBackdropsKept() == 8);

  // Reopening, even with the same identity, cannot reuse a removed layer.
  auto saved = std::move(info.backdrops.front());
  info.backdrops.clear();
  if (!draw(retained)) { CHECK(false); return; }
  info.backdrops.push_back(std::move(saved));
  if (!draw(retained)) { CHECK(false); return; }
  CHECK(f.renderer->frozenBackdropsKept() == 9);
  // Pure dimming and anonymous layers remain live at reduced quality.
  info.backdrops.front().backdrop.blur = 0;
  fill(info.backdrops.front().cells, Color::linear(0, 1, 0));
  if (!draw(retained)) { CHECK(false); return; }
  CHECK(f.renderer->frozenBackdropsKept() == 9);
  CHECK(is(retained.at(28, 20), Color::linear(0, 0.5f, 0)));
  info.backdrops.front().backdrop.blur = 1;
  info.backdrops.front().source_node = 0;
  fill(info.backdrops.front().cells, Color::linear(1, 0, 0));
  if (!draw(retained)) { CHECK(false); return; }
  CHECK(f.renderer->frozenBackdropsKept() == 9);
  CHECK(is(retained.at(28, 20), Color::linear(0.5f, 0, 0)));
}

TEST(vulkan_frozen_backdrop_retains_hdr_bloom_after_source_light_disappears) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = params.cell_h = 16;
  CellBuffer frame(6, 8), below(6, 8);
  for (int r = 1; r < 5; r++)
    for (int c = 2; c < 6; c++) below.put(r, c, {.text = " ", .bg = Color::linear(4, 4, 4)});
  cellui::FrameInfo info;
  info.backdrops.push_back(layerOf(below, cellui::Backdrop{1, 0.0f}, 0, 0, 6, 8));
  info.backdrops.front().source_scene = 1;
  info.backdrops.front().source_node = 2;
  std::string error;
  Image target = f.renderer->makeTarget(6, 8, params, &error);
  CHECK(target);
  if (!target) return;
  auto draw = [&](Picture & picture) {
    return f.renderer->render(frame, params, {}, info, target, &error) && read(f, target, picture);
  };
  Picture reference, plain, retained;
  if (!draw(reference)) { CHECK(false); return; }
  params.bloom = false;
  params.freeze_backdrops = true;
  if (!draw(plain)) { CHECK(false); return; }
  CHECK(plain.at(64, 48)[0] > 1.0f);
  CHECK(reference.at(64, 48)[0] > plain.at(64, 48)[0]);
  // Capture before bloom; the frozen HDR pixels must still generate bloom
  // even when nothing in the current cells contains light above white.
  info.backdrops.front().cells = CellBuffer(6, 8);
  params.bloom = true;
  if (!draw(retained)) { CHECK(false); return; }
  CHECK(f.renderer->frozenBackdropsKept() == 1);
  CHECK(f.renderer->frozenBackdropHits() == 1);
  CHECK(retained.rgba == reference.rgba);
  params.freeze_backdrops = false;
  if (!draw(retained)) { CHECK(false); return; }
  CHECK(is(retained.at(64, 48), Color::linear(0, 0, 0)));
}


namespace {

// A layer of `rows` x `cols` cells all of `bg`, with a plane scrolled over (row, col, rows, cols).
cellui::BackdropLayer scrolledLayer(int rows, int cols, const Color & bg, int row, int col, int prows, int pcols, cellui::ScrollContent content) {
  CellBuffer cells(rows, cols);
  for (int r = 0; r < rows; r++) {
    for (int c = 0; c < cols; c++) cells.put(r, c, {.text = " ", .bg = bg});
  }
  content.row = row;
  content.col = col;
  content.rows = prows;
  content.cols = pcols;
  return cellui::BackdropLayer{std::move(cells), cellui::Backdrop{}, 0, 0, rows, cols, std::move(content)};
}

}  // namespace

TEST(vulkan_render_a_scrolled_plane_is_shifted_by_a_part_of_a_cell_and_cut_to_its_rectangle) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  cellui::ScrollContent content;
  content.cells = CellBuffer(5, 5);
  const Color a(255, 0, 0), b(0, 255, 0);
  for (int c = 0; c < 5; c++) {
    content.cells.put(0, c, {.text = " ", .bg = a});
    content.cells.put(1, c, {.text = " ", .bg = b});
    content.cells.put(2, c, {.text = " ", .bg = a});
  }
  content.shift_rows = 0.5;
  cellui::FrameInfo info;
  info.backdrops.push_back(scrolledLayer(5, 5, Color(0, 0, 0), 1, 1, 2, 3, content));
  CellBuffer frame(5, 5);
  std::string error;
  Image target = f.renderer->makeTarget(5, 5, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(10, 8), a));                               // the plane's first rows show the first row's lower half
  CHECK(is(p.at(10, 11), a));
  CHECK(is(p.at(10, 12), b));                              // then the next row
  CHECK(is(p.at(10, 19), b));
  CHECK(is(p.at(10, 6), Color(0, 0, 0)));                  // left of the plane
  CHECK(is(p.at(10, 24 + 8), Color(0, 0, 0)));             // right of it
  CHECK(is(p.at(10, 3), Color(0, 0, 0)));                  // above it: the shifted part is cut
}

// The pictures of a shifted plane go with it, and join with nothing between.
TEST(vulkan_render_a_scrolled_planes_pictures_are_shifted_with_it) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  // Two pictures side by side, each red above and green below, from the plane's first cell, which is at (1, 1) of the screen.
  std::vector<uint32_t> pixels(16 * 16, px(255, 0, 0));
  std::fill(pixels.begin() + 16 * 8, pixels.end(), px(0, 255, 0));
  cellui::ScrollContent content;
  content.cells = CellBuffer(2, 4);
  std::vector<cellui::ImagePlacement> images{place(content.cells, pictureOf(16, 16, pixels), 0, 0, 8, 8, 0), place(content.cells, pictureOf(16, 16, pixels), 0, 2, 8, 8, 1)};
  std::string error;
  Image target = f.renderer->makeTarget(5, 5, params, &error);
  if (!target) return;
  for (double shift_cols : {0.0, 0.25, 0.3}) {
    content.shift_rows = 0.5;
    content.shift_cols = shift_cols;
    cellui::FrameInfo info;
    info.backdrops.push_back(scrolledLayer(5, 5, Color(0, 0, 0), 1, 1, 1, 3, content));
    CHECK(f.renderer->render(CellBuffer(5, 5), params, images, info, target, &error));
    Picture p;
    CHECK(read(f, target, p));
    for (int x = 8; x < 32; x++) CHECK(is(p.at(x, 9), Color(255, 0, 0)) && is(p.at(x, 14), Color(0, 255, 0)));
    CHECK(is(p.at(10, 6), Color(0, 0, 0)) && is(p.at(10, 17), Color(0, 0, 0)));  // cut to the plane
    CHECK(is(p.at(6, 10), Color(0, 0, 0)) && is(p.at(33, 10), Color(0, 0, 0)));
  }
}

TEST(vulkan_render_a_band_is_laid_over_the_plane_not_shifted_with_it) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  cellui::ScrollContent content;
  content.cells = CellBuffer(5, 5);
  content.shift_rows = 0.5;
  cellui::Band band;
  band.row = 1;
  band.rows = 1;
  band.col = 0;
  band.cols = 2;
  band.color = Color::linear(1, 1, 1);
  band.alpha = 0.5f;
  content.band = band;
  cellui::FrameInfo info;
  info.backdrops.push_back(scrolledLayer(5, 5, Color::linear(0, 0, 0), 1, 1, 3, 3, content));
  CellBuffer frame(5, 5);
  std::string error;
  Image target = f.renderer->makeTarget(5, 5, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(18, 20), Color::linear(0.5f, 0.5f, 0.5f)));  // inside the strip
  CHECK(is(p.at(28, 20), Color::linear(0, 0, 0)));           // right of it
  CHECK(is(p.at(18, 12), Color::linear(0, 0, 0)));           // above it
}

TEST(vulkan_render_a_multiply_band_multiplies_the_encoded_colours) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  cellui::ScrollContent content;
  content.cells = CellBuffer(4, 4);
  cellui::Band band;
  band.row = 1;
  band.rows = 1;
  band.cols = 2;
  band.color = Color(128, 128, 128);
  band.alpha = 1.0f;
  band.blend = cellui::BlendMode::MULTIPLY;
  content.band = band;
  cellui::FrameInfo info;
  info.backdrops.push_back(scrolledLayer(4, 4, Color(128, 128, 128), 0, 0, 3, 3, content));
  CellBuffer frame(4, 4);
  std::string error;
  Image target = f.renderer->makeTarget(4, 4, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  const cellui::Color expected = cellui::blendColors(cellui::BlendMode::MULTIPLY, Color(128, 128, 128), Color(128, 128, 128), 1.0f);
  CHECK_NEAR(p.at(4, 12)[0], expected.r(), 0.01f);
  CHECK_NEAR(p.at(4, 12)[1], expected.g(), 0.01f);
  CHECK(is(p.at(20, 12), Color(128, 128, 128)));  // outside the strip
}

TEST(vulkan_render_a_blended_plane_is_laid_over_what_is_below_with_its_mode_and_alpha) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  cellui::ScrollContent content;
  content.cells = CellBuffer(4, 4);
  for (int r = 0; r < 4; r++) {
    for (int c = 0; c < 4; c++) content.cells.put(r, c, {.text = " ", .bg = Color(128, 128, 128)});
  }
  content.blend = cellui::BlendMode::MULTIPLY;
  content.blend_alpha = 1.0f;
  cellui::FrameInfo info;
  info.backdrops.push_back(scrolledLayer(4, 4, Color(128, 128, 128), 1, 1, 2, 2, content));
  CellBuffer frame(4, 4);
  std::string error;
  Image target = f.renderer->makeTarget(4, 4, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  const cellui::Color expected = cellui::blendColors(cellui::BlendMode::MULTIPLY, Color(128, 128, 128), Color(128, 128, 128), 1.0f);
  CHECK_NEAR(p.at(12, 12)[0], expected.r(), 0.01f);
  CHECK(is(p.at(4, 4), Color(128, 128, 128)));    // outside the plane
  CHECK(is(p.at(28, 28), Color(128, 128, 128)));
}

TEST(vulkan_render_a_band_border_is_drawn_inside_its_strip) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  cellui::ScrollContent content;
  content.cells = CellBuffer(5, 5);
  cellui::Band band;
  band.row = 1;
  band.rows = 2;
  band.col = 1;
  band.cols = 3;
  band.color = Color::linear(0, 0, 0);
  band.alpha = 0.0f;
  band.border_px = 2.0;
  band.border_color = Color::linear(1, 1, 0);
  content.band = band;
  cellui::FrameInfo info;
  info.backdrops.push_back(scrolledLayer(5, 5, Color::linear(0, 0, 0), 0, 0, 5, 5, content));
  CellBuffer frame(5, 5);
  std::string error;
  Image target = f.renderer->makeTarget(5, 5, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(16, 8), Color::linear(1, 1, 0)));   // the strip's top row of pixels
  CHECK(is(p.at(16, 9), Color::linear(1, 1, 0)));
  CHECK(is(p.at(16, 10), Color::linear(0, 0, 0)));  // inside
  CHECK(is(p.at(16, 7), Color::linear(0, 0, 0)));   // outside
}

TEST(vulkan_render_light_past_white_blooms_into_its_neighbours_and_adds_to_them) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 16;
  params.cell_h = 16;
  CellBuffer frame(5, 5);
  frame.put(2, 2, {.text = " ", .bg = Color::linear(5, 5, 5)});
  std::string error;
  Image target = f.renderer->makeTarget(5, 5, params, &error);
  if (!target) return;
  params.bloom = false;
  CHECK(f.renderer->render(frame, params, {}, cellui::FrameInfo{}, target, &error));
  Picture plain;
  CHECK(read(f, target, plain));
  params.bloom = true;
  CHECK(f.renderer->render(frame, params, {}, cellui::FrameInfo{}, target, &error));
  Picture lit;
  CHECK(read(f, target, lit));
  CHECK(is(plain.at(30, 40), Color::linear(0, 0, 0)));  // without it, a dark neighbour is dark
  CHECK(lit.at(30, 40)[0] > 0.05f);  // with it, the glow reaches the next cell
  CHECK(lit.at(40, 40)[0] > plain.at(40, 40)[0]);       // and adds to the source
  CHECK(lit.at(2, 2)[0] < 0.2f);                        // far away it is faint
  CHECK(lit.at(2, 2)[0] >= 0.0f);
}

// Only the places the light reaches are drawn, so what an earlier frame left elsewhere must not show.
TEST(vulkan_bloom_of_lights_that_come_go_and_move_is_that_of_a_first_frame) {
  Fixture f;
  if (!f) return;
  // Cells whose halo is blurred on a grid 2 and 4 times coarser; the second leaves partial blocks at the far edges.
  for (const int cell : {16, 33}) {
  FrameParams params;
  params.cell_w = params.cell_h = cell;
  std::string error;
  const Color light = Color::linear(6, 3, 1);
  using Places = std::vector<std::array<int, 2>>;
  for (const Places & places : {Places{{1, 1}}, Places{{1, 1}, {18, 28}}, Places{{2, 2}, {4, 3}}, Places{{0, 29}, {19, 0}, {10, 15}}, Places{{10, 16}}, Places{}}) {
    CellBuffer frame(20, 30);
    for (const auto & p : places) frame.put(p[0], p[1], cellWithBg(light));
    auto fresh = Renderer::create(*f.device, &error);
    Image a = f.renderer->makeTarget(20, 30, params, &error), b = f.renderer->makeTarget(20, 30, params, &error);
    CHECK(fresh && a && b);
    if (!fresh || !a || !b) return;
    CHECK(f.renderer->render(frame, params, a, &error));
    CHECK(fresh->render(frame, params, b, &error));
    Picture kept, first;
    CHECK(read(f, a, kept) && read(f, b, first));
    CHECK(kept.rgba == first.rgba);
    // Each light glows: just past its cell is brighter than a place far from all of them.
    for (const auto & p : places) {
      const int x = p[1] > 0 ? p[1] * cell - 1 : cell, y = p[0] * cell + cell / 2;
      CHECK(first.at(x, y)[0] > first.at(8 * cell, 5 * cell)[0]);
    }
  }
  }
}

TEST(vulkan_lit_rectangles_that_overlap_become_one) {
  using cellui::vulkan::PixelRect;
  CHECK(cellui::vulkan::disjoint({}).empty());
  CHECK(cellui::vulkan::disjoint({{0, 0, 4, 4}, {4, 0, 8, 4}}).size() == 2);  // touching is not overlapping
  // The third joins the first two into one that reaches the fourth.
  const auto one = cellui::vulkan::disjoint({{0, 0, 4, 4}, {10, 10, 14, 14}, {9, 0, 12, 3}, {3, 3, 11, 11}});
  CHECK(one == (std::vector<PixelRect>{{0, 0, 14, 14}}));
  std::vector<PixelRect> many;
  for (int i = 0; i < 500; i++) many.push_back({i * 10, i, i * 10 + 5, i + 1});
  CHECK(cellui::vulkan::disjoint(many) == (std::vector<PixelRect>{{0, 0, 4995, 500}}));
}

TEST(vulkan_bloom_reuses_only_an_unchanged_light_field) {
  Fixture f;
  if (!f) return;
  uint32_t count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(f.device->physical(), &count, nullptr);
  std::vector<VkQueueFamilyProperties> families(count);
  vkGetPhysicalDeviceQueueFamilyProperties(f.device->physical(), &count, families.data());
  const bool compute = (families[f.device->queueFamily()].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;

  FrameParams params;
  params.cell_w = params.cell_h = 8;
  CellBuffer frame(5, 5);
  frame.put(2, 2, cellWithBg(Color::linear(4, 2, 1)));
  std::vector<cellui::ImagePlacement> images;
  std::string error;
  auto reference = Renderer::create(*f.device, &error);
  Image target = f.renderer->makeTarget(5, 5, params, &error);
  Image reference_target = f.renderer->makeTarget(5, 5, params, &error);
  CHECK(reference && target && reference_target);
  if (!reference || !target || !reference_target) return;
  Picture actual, fresh;
  auto draw = [&] {
    FrameParams live = params;
    live.reuse_bloom = false;
    return f.renderer->render(frame, params, images, target, &error) &&
           reference->render(frame, live, images, reference_target, &error) &&
           read(f, target, actual) && read(f, reference_target, fresh);
  };
  auto checkCounts = [&](size_t comparisons, size_t reuses) {
    CHECK(f.renderer->bloomComparisons() == (compute ? comparisons : 0));
    CHECK(f.renderer->bloomReuses() == (compute ? reuses : 0));
  };
  if (!draw()) { CHECK(false); return; }
  CHECK(actual.rgba == fresh.rgba);
  checkCounts(0, 0);
  const Picture initial = actual;

  // A change elsewhere in the scene does not change the glow.
  frame.put(0, 0, cellWithBg(Color::linear(0.5f, 0.25f, 0)));
  if (!draw()) { CHECK(false); return; }
  CHECK(actual.rgba == fresh.rgba);
  CHECK(actual.rgba != initial.rgba);
  checkCounts(1, 1);

  frame.put(2, 2, cellWithBg(Color::linear(2, 4, 1)));
  if (!draw()) { CHECK(false); return; }
  CHECK(actual.rgba == fresh.rgba);
  checkCounts(2, 1);

  // The gain is part of the live composite, not the convolution.
  const Picture previous = actual;
  params.bloom_look.core_gain *= 0.5f;
  if (!draw()) { CHECK(false); return; }
  CHECK(actual.rgba == fresh.rgba);
  CHECK(actual.rgba != previous.rgba);
  checkCounts(3, 2);

  params.bloom_look.core_radius *= 2.0f;
  if (!draw()) { CHECK(false); return; }
  CHECK(actual.rgba == fresh.rgba);
  checkCounts(3, 2);

  // Newly published HDR images are likely to have different light, so
  // skip the comparison until their versions are stable.
  auto makePicture = [](float light) {
    auto picture = std::make_shared<cellui::Image>();
    picture->width = picture->height = 8;
    picture->hdr.resize(8 * 8 * 4);
    for (size_t i = 0; i < picture->hdr.size(); i += 4) {
      picture->hdr[i] = light;
      picture->hdr[i + 3] = 1.0f;
    }
    picture->hdr_peak = light;
    picture->version = cellui::nextImageVersion();
    return picture;
  };
  images = {place(frame, makePicture(3), 1, 1, 8, 8)};
  if (!draw()) { CHECK(false); return; }
  CHECK(actual.rgba == fresh.rgba);
  checkCounts(3, 2);
  if (!draw()) { CHECK(false); return; }
  CHECK(actual.rgba == fresh.rgba);
  checkCounts(4, 3);
  images = {place(frame, makePicture(5), 1, 1, 8, 8)};
  if (!draw()) { CHECK(false); return; }
  CHECK(actual.rgba == fresh.rgba);
  checkCounts(4, 3);

  // Changing the target extent invalidates the retained images.
  frame = CellBuffer(5, 6);
  images.clear();
  frame.put(2, 2, cellWithBg(Color::linear(4, 2, 1)));
  target = f.renderer->makeTarget(5, 6, params, &error);
  reference_target = f.renderer->makeTarget(5, 6, params, &error);
  CHECK(target && reference_target);
  if (!target || !reference_target) return;
  if (!draw()) { CHECK(false); return; }
  CHECK(actual.rgba == fresh.rgba);
  checkCounts(4, 3);
  if (!draw()) { CHECK(false); return; }
  CHECK(actual.rgba == fresh.rgba);
  checkCounts(5, 4);
}

// Opt-in scene-only benchmark; no presentation or timing thresholds.
// CELLUI_VULKAN_EFFECTS_BENCH=1 cellui_vulkan_tests vulkan_bench_effects
TEST(vulkan_bench_effects) {
  if (!std::getenv("CELLUI_VULKAN_EFFECTS_BENCH")) return;
  Fixture f;
  if (!f) return;
  const bool timed = f.renderer->enableCostTiming();
  constexpr int rows = 40, cols = 128, warmup = 4, samples = 32;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 18;
  std::string error;
  Image target = f.renderer->makeTarget(rows, cols, params, &error);
  CHECK(target);
  if (!target) return;
  CellBuffer base(rows, cols);
  for (int r = 0; r < rows; r++)
    for (int c = 0; c < cols; c++)
      base.put(r, c, cellWithBg(Color::linear((r + c) % 2 == 0 ? 0.1f : 0.2f, 0.1f, 0.1f)));

  struct Case {
    const char * name;
    bool bloom = false, reuse = false, moving = false, backdrop = false, freeze = false;
  };
  auto run = [&](Case scenario) {
    params.bloom = scenario.bloom;
    params.reuse_bloom = scenario.reuse;
    params.freeze_backdrops = scenario.freeze;
    f.renderer->clearBackdropCache();
    std::vector<double> wall, gpu;
    size_t comparisons = 0, bloom_hits = 0, backdrop_hits = 0;
    for (int n = -warmup; n < samples; n++) {
      if (n == 0) {
        comparisons = f.renderer->bloomComparisons();
        bloom_hits = f.renderer->bloomReuses();
        backdrop_hits = f.renderer->frozenBackdropHits();
      }
      CellBuffer frame = base;
      // Sparse illuminated strips, plus an unrelated SDR change on every
      // frame. The moving case changes the extracted light itself.
      for (int c = 0; c < cols; c++)
        frame.put(rows - 5 + c % 3, c, cellWithBg(Color::linear(scenario.moving && n % 2 == 0 ? 2.0f : 4.0f, 0.5f, 0.25f)));
      frame.put(0, 0, cellWithBg(Color::linear(n % 2 == 0 ? 0.25f : 0.5f, 0, 0)));
      cellui::FrameInfo info;
      if (scenario.backdrop) {
        info.backdrops.push_back(layerOf(std::move(frame), cellui::Backdrop{2, 0.25f}, 5, 16, 30, 96));
        info.backdrops.front().source_scene = 1;
        info.backdrops.front().source_node = 2;
        frame = CellBuffer(rows, cols);
      }
      const auto begin = std::chrono::steady_clock::now();
      if (!f.renderer->render(frame, params, {}, info, target, &error)) {
        CHECK(false);
        return;
      }
      if (n >= 0) {
        wall.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begin).count());
        if (const auto ms = f.renderer->lastSceneGpuMs()) gpu.push_back(*ms * 1000.0);
      }
    }
    auto summary = [](std::vector<double> times) {
      std::sort(times.begin(), times.end());
      return std::array<long long, 2>{std::llround(times[times.size() / 2]),
                                     std::llround(times[(times.size() * 95 + 99) / 100 - 1])};
    };
    const auto w = summary(wall);
    std::printf("BENCH %-25s render p50/p95 %lld/%lld us", scenario.name, w[0], w[1]);
    if (timed && gpu.size() == wall.size()) {
      const auto g = summary(gpu);
      std::printf(", GPU p50/p95 %lld/%lld us", g[0], g[1]);
    }
    std::printf(", comparisons %zu, bloom hits %zu, backdrop hits %zu\n",
                f.renderer->bloomComparisons() - comparisons, f.renderer->bloomReuses() - bloom_hits,
                f.renderer->frozenBackdropHits() - backdrop_hits);
  };
  std::printf("Vulkan effect benchmark: %s, %ux%u pixels, %d measured frames per case\n",
              f.device->info().name.c_str(), target.width(), target.height(), samples);
  run({.name = "no bloom"});
  run({.name = "fixed light/live blur", .bloom = true});
  run({.name = "fixed light/reuse", .bloom = true, .reuse = true});
  run({.name = "moving light/live blur", .bloom = true, .moving = true});
  run({.name = "moving light/reuse", .bloom = true, .reuse = true, .moving = true});
  run({.name = "live backdrop", .moving = true, .backdrop = true});
  run({.name = "cached backdrop", .moving = true, .backdrop = true, .freeze = true});
}

TEST(vulkan_render_nothing_past_white_leaves_the_frame_as_it_was) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  CellBuffer frame(3, 3);
  frame.put(1, 1, {.text = " ", .bg = Color::linear(1, 1, 1)});
  std::string error;
  Image target = f.renderer->makeTarget(3, 3, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, cellui::FrameInfo{}, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(4, 4), Color::linear(0, 0, 0)));
  CHECK(is(p.at(12, 12), Color::linear(1, 1, 1)));
}

TEST(vulkan_render_the_glow_is_the_colour_of_its_source) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 16;
  params.cell_h = 16;
  CellBuffer frame(5, 5);
  frame.put(2, 2, {.text = " ", .bg = Color::linear(6, 0, 0)});
  std::string error;
  Image target = f.renderer->makeTarget(5, 5, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, cellui::FrameInfo{}, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(p.at(30, 40)[0] > 0.05f);
  CHECK_NEAR(p.at(30, 40)[1], 0.0f, 0.001f);  // a red source glows red
}

namespace {

// The 8-bit output of a frame, as RGBA bytes, row 0 first.
bool sdrOf(Fixture & f, const CellBuffer & frame, const FrameParams & params, std::vector<uint8_t> & bytes, uint32_t & width) {
  std::string error;
  Image scene = f.renderer->makeTarget(frame.rows(), frame.cols(), params, &error);
  if (!scene) return false;
  if (!f.renderer->render(frame, params, scene, &error)) return false;
  Image out = f.renderer->makeSdrTarget(scene, &error);
  if (!out || !f.renderer->toSdr(scene, out, &error)) return false;
  width = out.width();
  return f.device->download(out, bytes, &error);
}

}  // namespace

TEST(vulkan_output_srgb_colours_come_out_as_the_levels_they_were_made_from) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  params.bloom = false;
  CellBuffer frame(2, 3);
  frame.put(0, 0, {.text = " ", .bg = Color(200, 100, 50)});
  frame.put(0, 1, {.text = " ", .bg = Color(0, 0, 0)});
  frame.put(0, 2, {.text = " ", .bg = Color(255, 255, 255)});
  std::vector<uint8_t> bytes;
  uint32_t width = 0;
  CHECK(sdrOf(f, frame, params, bytes, width));
  auto at = [&](int x, int y, int c) { return static_cast<int>(bytes[(static_cast<size_t>(y) * width + static_cast<size_t>(x)) * 4 + static_cast<size_t>(c)]); };
  CHECK(at(4, 4, 0) == 200 && at(4, 4, 1) == 100 && at(4, 4, 2) == 50);
  CHECK(at(12, 4, 0) == 0 && at(12, 4, 1) == 0 && at(12, 4, 2) == 0);
  CHECK(at(20, 4, 0) == 255 && at(20, 4, 1) == 255 && at(20, 4, 2) == 255);
  CHECK(at(4, 4, 3) == 255);
}

TEST(vulkan_output_light_past_white_is_compressed_toward_white_and_stays_the_hue) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  params.bloom = false;
  CellBuffer frame(1, 3);
  frame.put(0, 0, {.text = " ", .bg = Color::linear(8, 8, 8)});
  frame.put(0, 1, {.text = " ", .bg = Color::fromLinearSrgb(4, 1, 0)});
  std::vector<uint8_t> bytes;
  uint32_t width = 0;
  CHECK(sdrOf(f, frame, params, bytes, width));
  auto at = [&](int x, int c) { return static_cast<int>(bytes[(4 * width + static_cast<size_t>(x)) * 4 + static_cast<size_t>(c)]); };
  CHECK(at(4, 0) == 255 && at(4, 1) == 255 && at(4, 2) == 255);
  // Red over white: the red channel is full, and the others lifted toward white, not left at their own.
  CHECK(at(12, 0) == 255);
  CHECK(at(12, 1) > 128);
  CHECK(at(12, 0) >= at(12, 1) && at(12, 1) >= at(12, 2));
}

TEST(vulkan_output_a_colour_outside_srgb_agrees_with_the_cell_mapping) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  params.bloom = false;
  CellBuffer frame(1, 2);
  const Color green = Color::linear(0.0f, 0.8f, 0.05f);  // a Rec.2020 green no sRGB display has
  const Color blue = Color::linear(0.1f, 0.0f, 0.9f);
  frame.put(0, 0, {.text = " ", .bg = green});
  frame.put(0, 1, {.text = " ", .bg = blue});
  std::vector<uint8_t> bytes;
  uint32_t width = 0;
  CHECK(sdrOf(f, frame, params, bytes, width));
  auto at = [&](int x, int c) { return static_cast<int>(bytes[(4 * width + static_cast<size_t>(x)) * 4 + static_cast<size_t>(c)]); };
  const auto g = green.toSrgb8(), b = blue.toSrgb8();
  for (int c = 0; c < 3; c++) {
    CHECK(std::abs(at(4, c) - g[static_cast<size_t>(c)]) <= 2);
    CHECK(std::abs(at(12, c) - b[static_cast<size_t>(c)]) <= 2);
  }
}

TEST(vulkan_output_the_dither_is_a_function_of_the_place_and_never_a_full_level_off) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  params.bloom = false;
  CellBuffer frame(4, 4);
  // A colour between two levels: its encoded value is 100.5 of 255.
  const float linear = Color::srgb8ToLinear(100) * 0.5f + Color::srgb8ToLinear(101) * 0.5f;
  for (int r = 0; r < 4; r++) {
    for (int c = 0; c < 4; c++) frame.put(r, c, {.text = " ", .bg = Color::fromLinearSrgb(linear, linear, linear)});
  }
  std::vector<uint8_t> first, second;
  uint32_t width = 0;
  CHECK(sdrOf(f, frame, params, first, width));
  CHECK(sdrOf(f, frame, params, second, width));
  CHECK(first == second);
  int low = 0, high = 0;
  for (size_t i = 0; i < first.size(); i += 4) {
    if (first[i] == 100) low++;
    else if (first[i] == 101) high++;
    else CHECK(false);
  }
  CHECK(low > 0 && high > 0);  // both levels appear: that is what a dither is
}

namespace {

// A frame of `cols` cells in one row, cells [from, to) a text run of `run`, over black.
struct RunFrame {
  CellBuffer cells;
  cellui::FrameInfo info;
  RunFrame(int cols, int from, int to, const cellui::TextRun & run) : cells(2, cols) {
    info.text_runs.push_back(run);
    for (int c = 0; c < cols; c++) {
      CellBuffer::Cell cell{.text = " ", .bg = Color(0, 0, 0)};
      if (c >= from && c < to) cell.text_run = 1;
      cells.put(0, c, cell);
    }
  }
};

// How much light is in the pixel columns [x0, x1) of the frame's first row of cells (red, and green).
void lightIn(const Picture & p, int x0, int x1, int rows, float & red, float & green) {
  red = green = 0.0f;
  for (int y = 0; y < rows; y++) {
    for (int x = x0; x < x1; x++) {
      red += p.at(x, y)[0];
      green += p.at(x, y)[1];
    }
  }
}

}  // namespace

TEST(vulkan_render_a_text_run_draws_its_text_inside_its_box_only) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 16;
  params.bloom = false;
  cellui::TextRun run;
  run.text = "Hello";
  run.fg = Color(255, 255, 255);
  RunFrame frame(12, 2, 8, run);
  std::string error;
  Image target = f.renderer->makeTarget(2, 12, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame.cells, params, {}, frame.info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  float inside, outside, unused;
  lightIn(p, 16, 64, 16, inside, unused);
  lightIn(p, 64, 96, 16, outside, unused);
  CHECK(inside > 5.0f);
  CHECK_NEAR(outside, 0.0f, 0.0001f);
  lightIn(p, 0, 16, 16, outside, unused);
  CHECK_NEAR(outside, 0.0f, 0.0001f);
}

// Rows of text runs `cols` cells wide, each its own text.
struct RunPage {
  CellBuffer cells;
  cellui::FrameInfo info;
  RunPage(int rows, int cols, const std::string & prefix) : cells(rows, cols) {
    for (int r = 0; r < rows; r++) {
      cellui::TextRun run;
      run.text = prefix + std::to_string(r);
      run.fg = Color(255, 255, 255);
      info.text_runs.push_back(run);
      for (int c = 0; c < cols; c++) {
        CellBuffer::Cell cell{.text = " ", .bg = Color(0, 0, 0)};
        cell.text_run = r + 1;
        cells.put(r, c, cell);
      }
    }
  }
};

TEST(vulkan_render_a_text_run_wider_than_the_atlas_was_made_is_drawn) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 20;
  params.cell_h = 40;
  params.bloom = false;
  RunPage page(2, 120, "Wide ");  // 2400 pixels
  for (cellui::TextRun & run : page.info.text_runs) run.align = cellui::TextAlign::RIGHT;
  std::string error;
  Image target = f.renderer->makeTarget(2, 120, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(page.cells, params, {}, page.info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  float light, unused;
  lightIn(p, 2300, 2400, 40, light, unused);
  CHECK(light > 5.0f);
}

TEST(vulkan_render_a_frame_of_more_text_than_the_atlas_keeps_makes_it_grow) {
  Fixture f;
  if (!f) return;
  RendererOptions options;
  options.atlas.width = 128;
  options.atlas.initial_height = 16;
  options.atlas.max_height = 32;  // two rows of text
  std::string error;
  auto renderer = Renderer::create(*f.device, options, &error);
  CHECK(renderer != nullptr);
  if (!renderer) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 16;
  params.bloom = false;
  Image target = renderer->makeTarget(15, 16, params, &error), expected = f.renderer->makeTarget(15, 16, params, &error);
  if (!target || !expected) return;
  // Each page is new text, so what the one before left has to go too; the same as an atlas with room to spare draws.
  for (const char * prefix : {"One ", "Two ", "Three ", "Four "}) {
    RunPage page(12, 16, prefix);
    // And more glyphs than fit. The layer below has none, so the two atlases are emptied at different times.
    CellBuffer whole(15, 16);
    for (int r = 0; r < 12; r++)
      for (int c = 0; c < 16; c++) whole.put(r, c, page.cells.at(r, c));
    page.cells = whole;
    for (int i = 0; i < 48; i++) whole.put(12 + i / 16, i % 16, glyph(std::string(1, static_cast<char>('A' + i)).c_str(), Color(255, 255, 255), Color(0, 0, 0)));
    page.info.backdrops.push_back(layerOf(page.cells, cellui::Backdrop{}, 0, 0, 15, 16));
    CHECK(renderer->render(whole, params, {}, page.info, target, &error));
    CHECK(f.renderer->render(whole, params, {}, page.info, expected, &error));
    Picture got, want;
    CHECK(read(f, target, got));
    CHECK(read(f, expected, want));
    int differing = 0;
    for (int y = 0; y < 15 * 16; y++)
      for (int x = 0; x < 16 * 8; x++) differing += got.at(x, y)[0] != want.at(x, y)[0];
    CHECK(differing == 0);
    float light, unused;
    lightIn(got, 0, 128, 12 * 16, light, unused);
    CHECK(light > 5.0f);
  }
}

TEST(vulkan_render_a_text_run_follows_its_alignment_and_is_cut_at_an_ellipsis) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 16;
  params.bloom = false;
  std::string error;
  Image target = f.renderer->makeTarget(2, 20, params, &error);
  if (!target) return;
  Picture p;
  float left, right, unused;
  cellui::TextRun run;
  run.text = "ab";
  run.fg = Color(255, 255, 255);
  run.align = cellui::TextAlign::RIGHT;
  {
    RunFrame frame(20, 0, 20, run);
    CHECK(f.renderer->render(frame.cells, params, {}, frame.info, target, &error));
    CHECK(read(f, target, p));
    lightIn(p, 0, 80, 16, left, unused);
    lightIn(p, 80, 160, 16, right, unused);
    CHECK_NEAR(left, 0.0f, 0.0001f);
    CHECK(right > 1.0f);
  }
  run.align = cellui::TextAlign::LEFT;
  run.text = "a very long line of text that cannot fit in its box at all";
  run.overflow = cellui::TextOverflow::ELLIPSIS;
  {
    RunFrame frame(20, 0, 6, run);
    CHECK(f.renderer->render(frame.cells, params, {}, frame.info, target, &error));
    CHECK(read(f, target, p));
    lightIn(p, 36, 48, 16, left, unused);   // the last cell holds the end of the line: the ellipsis
    lightIn(p, 48, 160, 16, right, unused);
    CHECK(left > 0.2f);
    CHECK_NEAR(right, 0.0f, 0.0001f);
  }
}

TEST(vulkan_render_the_emphasised_part_of_a_run_has_its_own_colour_and_is_wider) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 16;
  params.bloom = false;
  cellui::TextRun run;
  run.text = "WWWW";
  run.fg = Color::linear(0, 1, 0);
  run.emphasis_fg = Color::linear(1, 0, 0);
  run.emphasis = {{2, 4}};
  RunFrame frame(10, 0, 10, run);
  std::string error;
  Image target = f.renderer->makeTarget(2, 10, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame.cells, params, {}, frame.info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  float red_a, green_a, red_b, green_b;
  lightIn(p, 0, 8, 16, red_a, green_a);    // the first letter: the run's own colour
  lightIn(p, 32, 80, 16, red_b, green_b);  // the last: the emphasis colour
  CHECK(green_a > 0.5f && red_a < 0.01f);
  CHECK(red_b > 0.5f && green_b < 0.01f);
}

TEST(vulkan_render_an_italic_part_of_a_run_is_drawn_slanted_in_the_runs_colour) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 16;
  params.bloom = false;
  std::string error;
  auto draw = [&](bool italic, Picture & p) {
    cellui::TextRun run;
    run.text = "HHHH";
    run.fg = Color::linear(0, 1, 0);
    if (italic) run.italic_ranges = {{2, 4}};
    RunFrame frame(10, 0, 10, run);
    Image target = f.renderer->makeTarget(2, 10, params, &error);
    if (!target) return false;
    return f.renderer->render(frame.cells, params, {}, frame.info, target, &error) && read(f, target, p);
  };
  Picture upright, slanted;
  CHECK(draw(false, upright) && draw(true, slanted));
  CHECK(upright.rgba != slanted.rgba);
  float red, green;
  lightIn(slanted, 0, 80, 16, red, green);
  CHECK(green > 0.5f && red < 0.01f);
}

#if !defined(__APPLE__) && !defined(_WIN32)
#include "FontFallback.h"

#include <fontconfig/fontconfig.h>

namespace {

// An installed family that has no glyph for `cp`, or "" where every one has.
std::string familyWithout(uint32_t cp) {
  FcInit();
  FcPattern * all = FcPatternCreate();
  FcObjectSet * what = FcObjectSetBuild(FC_FAMILY, FC_CHARSET, nullptr);
  FcFontSet * fonts = FcFontList(nullptr, all, what);
  std::string found;
  for (int i = 0; fonts && i < fonts->nfont && found.empty(); i++) {
    FcCharSet * set = nullptr;
    FcChar8 * family = nullptr;
    if (FcPatternGetCharSet(fonts->fonts[i], FC_CHARSET, 0, &set) != FcResultMatch || FcPatternGetString(fonts->fonts[i], FC_FAMILY, 0, &family) != FcResultMatch) continue;
    // A family that has the Latin letters but not the character, so that it is the one asked for and not a bare symbol font.
    if (FcCharSetHasChar(set, 'A') && FcCharSetHasChar(set, 'z') && !FcCharSetHasChar(set, cp)) found = reinterpret_cast<const char *>(family);
  }
  if (fonts) FcFontSetDestroy(fonts);
  FcObjectSetDestroy(what);
  FcPatternDestroy(all);
  return found;
}

}  // namespace

TEST(vulkan_render_a_text_run_draws_a_character_its_font_lacks_in_another_font) {
  Fixture f;
  if (!f) return;
  const std::string lacking = familyWithout(0x25C1);
  cellui::FontFallback fonts(lacking);
  const std::string other = lacking.empty() ? "" : fonts.familyFor(0x25C1);
  if (other.empty()) {
    std::printf("SKIP: no installed font lacks U+25C1, or none else has it\n");
    return;
  }
  // The arrow in the font that lacks it is the arrow in the font that has it, as if that had been asked for.
  auto draw = [&](const std::string & family, Picture & p) {
    FrameParams params;
    params.cell_w = 8;
    params.cell_h = 16;
    params.bloom = false;
    params.proportional_family = family;
    cellui::TextRun run;
    run.text = "\xE2\x97\x81";
    run.fg = Color(255, 255, 255);
    run.align = cellui::TextAlign::LEFT;
    RunFrame frame(6, 1, 5, run);
    std::string error;
    Image target = f.renderer->makeTarget(2, 6, params, &error);
    return target && f.renderer->render(frame.cells, params, {}, frame.info, target, &error) && read(f, target, p);
  };
  Picture asked, direct;
  CHECK(draw(lacking, asked));
  CHECK(draw(other, direct));
  float ink, unused;
  lightIn(direct, 8, 40, 16, ink, unused);
  CHECK(ink > 3.0f);
  float same;
  lightIn(asked, 8, 40, 16, same, unused);
  // The line keeps the asked-for font's height, so the baseline may fall elsewhere within a pixel.
  CHECK_NEAR(same, ink, 0.01f * ink);
}
#endif

namespace {
// Independent ST 2084 reference (absolute luminance).
double pqCode(double nits) {
  const double m = std::pow(std::clamp(nits / 10000.0, 0.0, 1.0), 2610.0 / 16384);
  return 1023 * std::pow((3424.0 / 4096 + 2413.0 / 128 * m) / (1 + 2392.0 / 128 * m), 2523.0 / 32);
}

double shoulderScale(double peak, double limit) {
  const double knee = (1 + limit) / 2;
  if (peak <= knee) return 1;
  const double span = limit - knee;
  return (limit - span * span / (span + peak - knee)) / peak;
}

bool hdr10Supported(const Device & device) {
  VkImageFormatProperties props{};
  return vkGetPhysicalDeviceImageFormatProperties(device.physical(), VK_FORMAT_A2B10G10R10_UNORM_PACK32,
      VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, &props) == VK_SUCCESS;
}

uint32_t packedPixel(const std::vector<uint8_t> & bytes, size_t i) {
  uint32_t word = 0;
  std::memcpy(&word, bytes.data() + i * sizeof(word), sizeof(word));
  return word;
}

double channel(uint32_t word, unsigned c) {
  return static_cast<double>((word >> (10 * c)) & 1023u);
}
}

TEST(vulkan_hdr10_pq_reference_code_values) {
  CHECK(std::lround(pqCode(0)) == 0);
  CHECK(std::lround(pqCode(80)) == 497);
  CHECK(std::lround(pqCode(100)) == 520);
  CHECK(std::lround(pqCode(203)) == 594);
  CHECK(std::lround(pqCode(406)) == 669);
  CHECK(std::lround(pqCode(1000)) == 769);
  CHECK(std::lround(pqCode(10000)) == 1023);
}

TEST(vulkan_hdr10_output_keeps_white_wide_gamut_and_highlights_and_encodes_margins) {
  Fixture f;
  if (!f) return;
  if (!hdr10Supported(*f.device)) {
    std::printf("packed HDR10 render target unsupported on %s\n", f.device->info().name.c_str());
    return;
  }
  std::string error;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  params.bloom = false;
  const std::vector<Color> colours{Color::linear(0,0,0), Color::linear(1,1,1), Color::linear(0,1,0),
      Color::linear(2,2,2), Color::linear(3,3,3), Color::linear(4,4,4), Color::linear(8,8,8),
      Color::linear(8,4,2)};
  CellBuffer frame(1, static_cast<int>(colours.size()));
  for (size_t i = 0; i < colours.size(); ++i)
    frame.put(0, static_cast<int>(i), cellWithBg(colours[i]));
  Image scene = f.renderer->makeTarget(frame.rows(), frame.cols(), params, &error);
  CHECK(scene);
  if (!scene) return;
  CHECK(f.renderer->render(frame, params, scene, &error));
  const uint32_t width = scene.width() + 3, height = scene.height() + 2;
  Image out = f.renderer->makeHdr10Target(width, height, &error);
  CHECK(out);
  if (!out) return;
  const Color bg = Color::linear(0.25f, 0.5f, 1);
  if (!f.renderer->toHdr10(scene, out, 203, 4, bg, &error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    CHECK(false);
    return;
  }
  std::vector<uint8_t> bytes, again;
  CHECK(f.device->download(out, bytes, &error));
  if (bytes.size() != static_cast<size_t>(width) * height * 4) { CHECK(false); return; }
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) {
      const Color & c = x < scene.width() && y < scene.height() ? colours[x / 8] : bg;
      const double scale = shoulderScale(std::max({c.r(), c.g(), c.b()}), 4);
      const uint32_t pixel = packedPixel(bytes, static_cast<size_t>(y) * width + x);
      CHECK((pixel >> 30) == 3);
      CHECK_NEAR(channel(pixel, 0), pqCode(c.r() * scale * 203), 1.01);
      CHECK_NEAR(channel(pixel, 1), pqCode(c.g() * scale * 203), 1.01);
      CHECK_NEAR(channel(pixel, 2), pqCode(c.b() * scale * 203), 1.01);
    }
  }
  CHECK(f.renderer->toHdr10(scene, out, 203, 4, bg, &error));
  CHECK(f.device->download(out, again, &error));
  CHECK(bytes == again);
  // An origin moves the scene in from the top left, with the background round it.
  CHECK(f.renderer->toHdr10(scene, out, 203, 4, bg, &error, {2, 1}));
  CHECK(f.device->download(out, again, &error));
  if (again.size() == bytes.size()) {
    const auto at = [&](const std::vector<uint8_t> & b, uint32_t x, uint32_t y) { return packedPixel(b, static_cast<size_t>(y) * width + x); };
    CHECK_NEAR(channel(at(again, 0, 0), 2), pqCode(203), 1.01);
    CHECK_NEAR(channel(at(again, 2 + 8, 1), 0), channel(at(bytes, 8, 0), 0), 1.01);
  }
  CHECK(!f.renderer->toHdr10(scene, out, 0, 4, bg, &error));
  CHECK(!f.renderer->toHdr10(scene, out, 203, 1, bg, &error));
}

TEST(vulkan_hdr10_output_sanitizes_nonfinite_scene_values) {
  Fixture f;
  if (!f || !hdr10Supported(*f.device)) return;
  std::string error;
  Image scene = Image::create(*f.device, {1, 1, VK_FORMAT_R16G16B16A16_SFLOAT,
      VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT}, &error);
  CHECK(scene);
  if (!scene) return;
  const uint16_t rgba[] = {0x7e00, 0x7c00, 0xfc00, 0x3c00};  // NaN, +inf, -inf, 1
  CHECK(f.device->upload(scene, rgba, sizeof rgba, &error));
  Image out = f.renderer->makeHdr10Target(1, 1, &error);
  CHECK(out);
  if (!out) return;
  CHECK(f.renderer->toHdr10(scene, out, 203, 4, Color(), &error));
  std::vector<uint8_t> bytes;
  CHECK(f.device->download(out, bytes, &error));
  if (bytes.size() != 4) { CHECK(false); return; }
  const uint32_t pixel = packedPixel(bytes, 0);
  CHECK(channel(pixel, 0) == 0 && channel(pixel, 2) == 0);
  CHECK_NEAR(channel(pixel, 1), pqCode(812), 1.01);
  CHECK((pixel >> 30) == 3);
}

TEST(vulkan_hdr10_output_keeps_float_picture_light_and_its_bloom) {
  Fixture f;
  if (!f || !hdr10Supported(*f.device)) return;
  FrameParams params;
  params.cell_w = params.cell_h = 16;
  params.bloom = true;
  CellBuffer frame(5, 5);
  auto picture = std::make_shared<cellui::Image>();
  picture->width = picture->height = 16;
  picture->hdr.resize(16 * 16 * 4);
  for (size_t i = 0; i < picture->hdr.size(); i += 4) {
    picture->hdr[i] = 4;
    picture->hdr[i + 1] = 0.5f;
    picture->hdr[i + 3] = 1;
  }
  picture->hdr_scale = 2;
  picture->hdr_peak = 8;
  picture->version = cellui::nextImageVersion();
  std::vector<cellui::ImagePlacement> images{place(frame, picture, 2, 2, 16, 16)};
  std::string error;
  Image scene = f.renderer->makeTarget(5, 5, params, &error);
  CHECK(scene);
  if (!scene) return;
  CHECK(f.renderer->render(frame, params, images, scene, &error));
  Picture linear;
  if (!read(f, scene, linear)) { CHECK(false); return; }
  CHECK(linear.at(40, 40)[0] > 8);
  CHECK(linear.at(30, 40)[0] > 0.05);
  Image out = f.renderer->makeHdr10Target(scene.width(), scene.height(), &error);
  CHECK(out);
  if (!out) return;
  CHECK(f.renderer->toHdr10(scene, out, 203, 10, Color(), &error));
  std::vector<uint8_t> bytes;
  CHECK(f.device->download(out, bytes, &error));
  if (bytes.size() != static_cast<size_t>(scene.width()) * scene.height() * 4) { CHECK(false); return; }
  for (int x : {30, 40}) {
    const float * c = linear.at(x, 40);
    const double scale = shoulderScale(std::max({c[0], c[1], c[2]}), 10);
    const uint32_t pixel = packedPixel(bytes, 40 * static_cast<size_t>(scene.width()) + static_cast<size_t>(x));
    for (unsigned i = 0; i < 3; ++i) CHECK_NEAR(channel(pixel, i), pqCode(c[i] * scale * 203), 1.01);
  }
}

TEST(vulkan_scene_cost_uses_optional_gpu_queries_without_presentation) {
  Fixture f;
  if (!f) return;
  CHECK(!f.renderer->lastSceneGpuMs());
  const bool timed = f.renderer->enableCostTiming();
  FrameParams params;
  params.bloom = false;
  CellBuffer frame(2, 3);
  frame.put(0, 0, cellWithBg(Color(255, 0, 0)));
  std::string error;
  Image target = f.renderer->makeTarget(frame.rows(), frame.cols(), params, &error);
  CHECK(target);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, target, &error));
  const auto cost = f.renderer->lastSceneGpuMs();
  if (timed) CHECK(cost && std::isfinite(*cost) && *cost >= 0);
  else CHECK(!cost);
  // A failed render must not reuse the previous successful query.
  CellBuffer wrong_size(3, 3);
  CHECK(!f.renderer->render(wrong_size, params, target, &error));
  CHECK(!f.renderer->lastSceneGpuMs());
}

// A list scrolled by part of a cell has its cells in a plane of their own, below the frame.
TEST(vulkan_render_a_shadow_does_not_fall_on_the_raised_cells_of_a_scrolled_plane) {
  Fixture f;
  if (!f) return;
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 8;
  params.default_bg = Color(255, 255, 255);
  const Color body(200, 50, 50);
  cellui::ScrollContent content;
  content.cells = CellBuffer(5, 6);
  for (int r = 0; r < 5; r++)
    for (int c = 0; c < 6; c++) content.cells.put(r, c, cellWithBg(body));
  content.shift_rows = 0.5;
  cellui::FrameInfo info;
  info.backdrops.push_back(scrolledLayer(6, 8, params.default_bg, 1, 1, 4, 6, content));
  CellBuffer frame(6, 8);  // shows the plane through
  cellui::ElevatedArea a;
  a.row = 1;
  a.col = 1;
  a.rows = 4;
  a.cols = 3;
  a.elevation = 2.0f;
  a.shadow = true;
  a.layer = 1;
  info.elevations.push_back(a);
  a.col = 4;  // a neighbour of the same height
  info.elevations.push_back(a);
  std::string error;
  Image target = f.renderer->makeTarget(6, 8, params, &error);
  if (!target) return;
  CHECK(f.renderer->render(frame, params, {}, info, target, &error));
  Picture p;
  CHECK(read(f, target, p));
  CHECK(is(p.at(31, 20), body));                                    // each side of the join, exactly
  CHECK(is(p.at(32, 20), body));
  CHECK(lightOf(p.at(32, 41)) < lightOf(p.at(63, 0)) * 0.97f);      // with its shadow still under it
}

namespace {

// The light of each cell of a frame of `rows` x `cols` cells of 8 x 16 with the run's marks where `marked` says.
struct Marked {
  std::vector<float> light;
  int cols;
  float at(int r, int c) const { return light[static_cast<size_t>(r * cols + c)]; }
};

bool drawMarked(Fixture & f, const cellui::TextRun & run, int rows, int cols, const std::function<bool(int, int)> & marked, Marked & out) {
  FrameParams params;
  params.cell_w = 8;
  params.cell_h = 16;
  params.bloom = false;
  CellBuffer cells(rows, cols);
  cellui::FrameInfo info;
  info.text_runs.push_back(run);
  for (int r = 0; r < rows; r++) {
    for (int c = 0; c < cols; c++) {
      CellBuffer::Cell cell{.text = " ", .bg = Color(0, 0, 0)};
      if (marked(r, c)) cell.text_run = 1;
      cells.put(r, c, cell);
    }
  }
  std::string error;
  Image target = f.renderer->makeTarget(rows, cols, params, &error);
  Picture p;
  if (!target || !f.renderer->render(cells, params, {}, info, target, &error) || !read(f, target, p)) return false;
  out.cols = cols;
  for (int r = 0; r < rows; r++) {
    for (int c = 0; c < cols; c++) {
      float sum = 0.0f;
      for (int y = r * 16; y < (r + 1) * 16; y++) {
        for (int x = c * 8; x < (c + 1) * 8; x++) sum += p.at(x, y)[1];
      }
      out.light.push_back(sum);
    }
  }
  return true;
}

}  // namespace

TEST(vulkan_render_a_covered_box_shows_the_rest_of_its_text_in_place) {
  Fixture f;
  if (!f) return;
  cellui::TextRun run;
  run.text = "Heading text";
  run.fg = Color(255, 255, 255);
  run.box_row = 0;
  run.box_col = 0;
  run.box_rows = 2;
  run.box_cols = 24;
  run.font_scale = 2;
  Marked whole, covered;
  CHECK(drawMarked(f, run, 2, 24, [](int, int) { return true; }, whole));
  // Covered in the middle of its second row.
  auto shown = [](int r, int c) { return r == 0 || c < 5 || c >= 9; };
  CHECK(drawMarked(f, run, 2, 24, shown, covered));
  for (int r = 0; r < 2; r++) {
    float ink = 0.0f;
    for (int c = 0; c < 24; c++) {
      if (shown(r, c)) CHECK_NEAR(covered.at(r, c), whole.at(r, c), 0.5f);
      else CHECK(covered.at(r, c) == 0.0f);
      ink += whole.at(r, c);
    }
    // Text drawn once over both rows, not once in each.
    CHECK(ink > 5.0f);
  }
}

TEST(vulkan_render_a_box_far_taller_than_the_screen_shows_its_text_once_or_not_at_all) {
  Fixture f;
  if (!f) return;
  cellui::TextRun run;
  run.text = "Middle";
  run.fg = Color(255, 255, 255);
  run.box_cols = 12;
  run.box_rows = 10000;
  auto all = [](int, int) { return true; };
  for (int box_row : {-4997, -100}) {
    run.box_row = box_row;
    Marked m;
    CHECK(drawMarked(f, run, 8, 12, all, m));
    std::vector<int> inked;
    for (int r = 0; r < 8; r++) {
      float ink = 0.0f;
      for (int c = 0; c < 12; c++) ink += m.at(r, c);
      if (ink > 1.0f) inked.push_back(r);
    }
    if (box_row == -4997) CHECK(!inked.empty() && inked.size() <= 2 && inked.back() <= 4 && inked.front() >= 2);
    else CHECK(inked.empty());
  }
}

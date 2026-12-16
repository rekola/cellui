#include "TestFramework.h"

#include "Renderer.h"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace cellui;
using namespace cellui::vulkan;

namespace {

struct Fixture {
  std::unique_ptr<Device> device;
  std::unique_ptr<Renderer> renderer;
  Fixture() {
    std::string error;
    device = Device::create(true, &error);
    if (device) renderer = Renderer::create(*device, &error);
    if (!renderer) {
      std::printf("SKIP: no Vulkan device (%s)\n", error.c_str());
      device.reset();
    }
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

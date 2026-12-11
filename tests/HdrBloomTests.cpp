#include "TestFramework.h"

#include <cellui/Color.h>
#include <cellui/HdrBloom.h>

#include <format>
#include <cmath>

using namespace cellui;

namespace {
Image lamp(int w, int h, float level) {
  Image img;
  img.width = w;
  img.height = h;
  const size_t pixels = static_cast<size_t>(w) * static_cast<size_t>(h);
  img.hdr.assign(pixels * 4, 0.0f);
  for (size_t i = 0; i < pixels; i++) img.hdr[i * 4 + 3] = 1.0f;
  size_t mid = static_cast<size_t>(h / 2) * static_cast<size_t>(w) + static_cast<size_t>(w / 2);
  img.hdr[mid * 4] = img.hdr[mid * 4 + 1] = img.hdr[mid * 4 + 2] = level;
  return img;
}
}  // namespace

TEST(flatten_hdr_8bit_picture_is_unchanged) {
  Image img;
  img.width = 1;
  img.height = 1;
  img.pixels = {Image::pack(1, 2, 3)};
  CHECK(flattenHdr(img, 20).pixels == img.pixels);
}

TEST(flatten_hdr_bright_pixel_blooms_into_neighbours) {
  Image bright = lamp(41, 41, 6.0f);
  Image out = flattenHdr(bright, 20);
  CHECK(out.hdr.empty() && out.pixels.size() == 41u * 41u);
  uint32_t next = out.pixels[20 * 41 + 22];
  CHECK(Image::red(next) > 0);  // lit by the glow, though the picture is black there
  CHECK(Image::red(out.pixels[20 * 41 + 20]) == 255);
  // a lamp at white and under has no glow
  Image plain = flattenHdr(lamp(41, 41, 1.0f), 20);
  CHECK(Image::red(plain.pixels[20 * 41 + 22]) == 0);
}

TEST(flatten_hdr_more_light_reaches_further) {
  auto reach = [](float level) {
    Image out = flattenHdr(lamp(81, 81, level), 20);
    int n = 0;
    for (size_t x = 40; x < 81; x++) n += Image::red(out.pixels[40u * 81u + x]) > 8;
    return n;
  };
  CHECK(reach(30.0f) > reach(3.0f));
}

TEST(flatten_hdr_incremental_equals_full_and_keeps_far_pixels) {
  Image a = lamp(120, 90, 6.0f);
  HdrFlattenState state;
  Image first = flattenHdr(a, 20, &state);
  Image b = a;  // a second lamp, far from the first
  size_t at = (10u * 120u + 100u) * 4;
  b.hdr[at] = b.hdr[at + 1] = b.hdr[at + 2] = 9.0f;
  b.version = 1;
  Image inc = flattenHdr(b, 20, &state);
  Image full = flattenHdr(b, 20);
  CHECK(inc.pixels == full.pixels);
  CHECK(inc.version == 1u);
  // far from the change the pixels are the earlier result's
  CHECK(inc.pixels[45u * 120u + 5u] == first.pixels[45u * 120u + 5u]);
  CHECK(first.pixels != inc.pixels);
}

namespace {
float srgbDecode(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
}  // namespace

TEST(flatten_hdr_same_picture_gives_the_same_bytes) {
  Image a = lamp(61, 47, 7.0f);
  Image once = flattenHdr(a, 20), twice = flattenHdr(a, 20);
  CHECK(once.pixels == twice.pixels);
  HdrFlattenState state;
  CHECK(flattenHdr(a, 20, &state).pixels == once.pixels);
  CHECK(flattenEncoded(a, 20) == flattenEncoded(a, 20));
}

TEST(quantise_a_value_on_a_level_stays_on_it_wherever_it_is) {
  for (int level = 0; level < 256; level++) {
    const float v = static_cast<float>(level) / 255.0f;
    std::vector<float> flat(24u * 24u * 4u, v);
    for (size_t i = 3; i < flat.size(); i += 4) flat[i] = 1.0f;
    std::vector<uint32_t> out = quantiseEncoded(flat, 24, 24, 5, 9);
    bool all = true;
    for (uint32_t p : out) all = all && Image::red(p) == level && Image::green(p) == level && Image::blue(p) == level && Image::alpha(p) == 255;
    CHECK(all);
  }
}

TEST(quantise_noise_is_strictly_inside_half_a_level_and_differs_by_channel) {
  float lo = 1.0f, hi = -1.0f;
  int differ = 0;
  for (int y = 0; y < 64; y++) {
    for (int x = 0; x < 64; x++) {
      for (int c = 0; c < 3; c++) {
        float n = ditherNoise(x, y, c);
        lo = std::min(lo, n);
        hi = std::max(hi, n);
      }
      differ += ditherNoise(x, y, 0) != ditherNoise(x, y, 1) && ditherNoise(x, y, 1) != ditherNoise(x, y, 2);
    }
  }
  CHECK(lo > -0.5f && hi < 0.5f && lo < -0.4f && hi > 0.4f);
  CHECK(differ > 64 * 64 * 9 / 10);
  CHECK(ditherNoise(3, 4, 1) == ditherNoise(3, 4, 1));  // a function of the position alone
}

TEST(quantise_dithers_a_slow_gradient_between_neighbouring_levels) {
  // 100.5 of 255: half the pixels are 100 and half 101, in no run of one value.
  std::vector<float> flat(64u * 64u * 4u, 100.5f / 255.0f);
  for (size_t i = 3; i < flat.size(); i += 4) flat[i] = 1.0f;
  int up = 0;
  for (uint32_t p : quantiseEncoded(flat, 64, 64)) up += Image::red(p) == 101;
  CHECK(up > 64 * 64 * 4 / 10 && up < 64 * 64 * 6 / 10);
}

TEST(quantise_keeps_a_premultiplied_pixel_valid) {
  std::vector<float> px = {1.0f, 1.0f, 1.0f, 0.2f};
  for (int x = 0; x < 50; x++) {
    uint32_t p = quantiseEncoded(px, 1, 1, x, 3, true)[0];
    CHECK(Image::red(p) <= Image::alpha(p) && Image::green(p) <= Image::alpha(p) && Image::blue(p) <= Image::alpha(p));
  }
}

TEST(flatten_hdr_a_picture_with_no_light_past_white_is_the_plain_conversion_apart_from_dither) {
  Image img;
  img.width = 16;
  img.height = 16;
  img.hdr.resize(16u * 16u * 4u);
  for (int i = 0; i < 256; i++) {
    float* p = &img.hdr[static_cast<size_t>(i) * 4];
    p[0] = static_cast<float>(i) / 255.0f * 0.9f;
    p[1] = static_cast<float>((i * 7) % 256) / 255.0f * 0.6f;
    p[2] = static_cast<float>((i * 13) % 256) / 255.0f;
    p[3] = 1.0f;
  }
  img.hdr_peak = 1.0f;
  Image out = flattenHdr(img, 20);
  bool close = true;
  for (int i = 0; i < 256; i++) {
    const float* p = &img.hdr[static_cast<size_t>(i) * 4];
    auto plain = Color::linear(p[0], p[1], p[2]).toSrgb8();
    uint32_t q = out.pixels[static_cast<size_t>(i)];
    close = close && std::abs(Image::red(q) - plain[0]) <= 1 && std::abs(Image::green(q) - plain[1]) <= 1 && std::abs(Image::blue(q) - plain[2]) <= 1;
  }
  CHECK(close);
  // A peak that says nothing is past white skips the bloom even for a pixel that is: a declared bound is trusted.
  Image lit = lamp(41, 41, 6.0f);
  lit.hdr_peak = 1.0f;
  CHECK(Image::red(flattenHdr(lit, 20).pixels[20 * 41 + 22]) == 0);
  // A peak above 1 with no pixel past white finds no excess and adds nothing.
  Image dark = lamp(41, 41, 0.5f);
  dark.hdr_peak = 8.0f;
  CHECK(Image::red(flattenHdr(dark, 20).pixels[20 * 41 + 22]) == 0);
}

TEST(flatten_hdr_doubling_the_excess_doubles_the_glow_before_tone_mapping) {
  // A pixel beside the lamp is black in the picture, so its light is the glow alone, in grey (Rec.2020 channels
  // equal), far under white: encoded back to linear it is what was added.
  auto glow_at = [](float level) {
    std::vector<float> e = flattenEncoded(lamp(81, 81, level), 20);
    return srgbDecode(e[(static_cast<size_t>(40) * 81 + 44) * 4]);
  };
  const float one = glow_at(3.0f), two = glow_at(5.0f);  // excess 2 and 4
  CHECK(one > 1e-4f && two < 0.5f);
  CHECK(std::fabs(two / one - 2.0f) < 2e-3f);
}

TEST(flatten_hdr_the_same_picture_at_two_scales_gives_the_same_output) {
  Image a = lamp(61, 61, 6.0f);
  Image b = a;  // stored a quarter, worth four times as much
  for (size_t i = 0; i < b.hdr.size(); i++) {
    if (i % 4 != 3) b.hdr[i] *= 0.25f;
  }
  b.hdr_scale = 4.0f;
  CHECK(flattenEncoded(a, 20) == flattenEncoded(b, 20));
  CHECK(flattenHdr(a, 20).pixels == flattenHdr(b, 20).pixels);
}

TEST(flatten_hdr_a_change_of_scale_is_damage_to_the_whole_picture) {
  Image a = lamp(80, 60, 6.0f);
  a.hdr_scale = 1.0f;
  HdrFlattenState state;
  Image first = flattenHdr(a, 20, &state);
  Image b = a;  // the same stored floats, now worth twice as much
  b.hdr_scale = 2.0f;
  b.version = 1;
  Image second = flattenHdr(b, 20, &state);
  CHECK(second.pixels == flattenHdr(b, 20).pixels);
  CHECK(second.pixels != first.pixels);
}

TEST(flatten_hdr_incremental_is_bit_identical_outside_the_damage_and_its_reach) {
  Image a = lamp(160, 120, 6.0f);
  HdrFlattenState state;
  Image first = flattenHdr(a, 20, &state);
  std::vector<float> first_encoded = state.encoded;
  Image b = a;
  const int px = 140, py = 12;
  size_t at = (static_cast<size_t>(py) * 160u + static_cast<size_t>(px)) * 4;
  b.hdr[at] = b.hdr[at + 1] = b.hdr[at + 2] = 9.0f;
  b.version = 1;
  Image inc = flattenHdr(b, 20, &state);
  const int reach = hdrBloomReach(20);
  bool outside_same = true, changed = false;
  for (int y = 0; y < 120; y++) {
    for (int x = 0; x < 160; x++) {
      const size_t i = static_cast<size_t>(y) * 160u + static_cast<size_t>(x);
      const bool outside = x < px - reach || x > px + reach || y < py - reach || y > py + reach;
      if (outside && (inc.pixels[i] != first.pixels[i] || !std::equal(&state.encoded[i * 4], &state.encoded[i * 4] + 4, &first_encoded[i * 4]))) outside_same = false;
      if (!outside && inc.pixels[i] != first.pixels[i]) changed = true;
    }
  }
  CHECK(outside_same && changed);
  CHECK(inc.pixels == flattenHdr(b, 20).pixels);
}

TEST(to_srgb_float_table_matches_the_exact_curve) {
  // An in-gamut grey: Rec.2020 grey is sRGB grey, so the result is the sRGB curve of the value.
  float worst = 0.0f;
  for (int i = 0; i <= 20000; i++) {
    float x = static_cast<float>(i) / 20000.0f;
    float exact = x <= 0.0031308f ? 12.92f * x : 1.055f * std::pow(x, 1.0f / 2.4f) - 0.055f;
    worst = std::max(worst, std::fabs(Color::linear(x, x, x).toSrgbFloat()[1] - exact) * 255.0f);
  }
  if (worst >= 0.005f) std::fputs(std::format("worst {} levels\n", worst).c_str(), stdout);
  CHECK(worst < 0.005f);
}

TEST(bloom_keep_hue_makes_the_glow_the_colour_of_the_source) {
  BloomLook per_channel = kCpuBloom, hue = kCpuBloom;
  hue.keep_hue = true;
  Image img = lamp(81, 81, 1.0f);
  size_t mid = 40 * 81 + 40;
  img.hdr[mid * 4] = 8.0f; img.hdr[mid * 4 + 1] = 2.5f; img.hdr[mid * 4 + 2] = 0.2f;
  auto a = flattenEncoded(img, 20, per_channel), b = flattenEncoded(img, 20, hue);
  size_t n = (40 * 81 + 44) * 4;  // a neighbour: both are lit, only the hue split differs
  CHECK(a[n] > a[n + 2]);
  CHECK(b[n] > b[n + 2]);
  CHECK(b[n + 1] >= a[n + 1]);  // the middle channel is under white in the source, so only the hue split gives it a glow
}

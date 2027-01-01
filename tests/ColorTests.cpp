#include "TestFramework.h"

#include <cellui/Color.h>
#include <cellui/StyleProvider.h>
#include <cellui/ToneMap.h>

#include <canvas/ColorSpace.h>

#include <clocale>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <set>
#include <string>

using namespace cellui;

namespace {
bool srgb8(const Color & c, int r, int g, int b) {
  auto v = c.toSrgb8();
  return v[0] == r && v[1] == g && v[2] == b;
}
}  // namespace

TEST(color_parses_long_and_short_hex) {
  Color a("#c67610");
  CHECK(a.getRed() == 0xc6 && a.getGreen() == 0x76 && a.getBlue() == 0x10);
  Color b("fff");
  CHECK(b.getRed() == 255 && b.getGreen() == 255 && b.getBlue() == 255);
  Color c("#0af");
  CHECK(c.getRed() == 0x00 && c.getGreen() == 0xaa && c.getBlue() == 0xff);
}

TEST(color_treats_bad_hex_digits_as_zero_and_short_text_as_black) {
  Color a("#zz00ff");
  CHECK(a.getRed() == 0 && a.getGreen() == 0 && a.getBlue() == 255);
  Color b("#12");
  CHECK(b.getRed() == 0 && b.getGreen() == 0 && b.getBlue() == 0);
}

TEST(color_srgb8_round_trips_through_the_float_for_every_value) {
  for (int r = 0; r < 256; r++)
    for (int g = 0; g < 256; g += 5)
      for (int b = 0; b < 256; b += 7) {
        Color c(r, g, b);
        auto v = c.toSrgb8();
        CHECK(v[0] == r && v[1] == g && v[2] == b);
      }
  // Every level of every channel, alone and as a grey.
  for (int i = 0; i < 256; i++) {
    CHECK(srgb8(Color(i, i, i), i, i, i));
    CHECK(srgb8(Color(i, 0, 0), i, 0, 0));
    CHECK(srgb8(Color(0, i, 0), 0, i, 0));
    CHECK(srgb8(Color(0, 0, i), 0, 0, i));
  }
}

TEST(color_white_is_one_in_every_channel_and_green_is_inside_rec2020) {
  Color white(255, 255, 255);
  CHECK_NEAR(white.r(), 1.0f, 1e-5f);
  CHECK_NEAR(white.g(), 1.0f, 1e-5f);
  CHECK_NEAR(white.b(), 1.0f, 1e-5f);
  CHECK_NEAR(white.luminance(), 1.0f, 1e-5f);
  // sRGB green in Rec.2020 light.
  Color green(0, 255, 0);
  CHECK_NEAR(green.r(), 0.3293f, 2e-4f);
  CHECK_NEAR(green.g(), 0.9195f, 2e-4f);
  CHECK_NEAR(green.b(), 0.0880f, 2e-4f);
}

TEST(color_has_no_negative_component_whatever_it_is_built_from) {
  const Color samples[] = {Color::linear(-0.5f, 1.0f, -0.2f), Color::fromOklch(0.8f, 0.5f, 140.0f), Color::fromOklch(0.5f, 0.9f, 30.0f),
                           Color::displayP3(0.0f, 1.0f, 0.0f), Color::rec2020(0.0f, 1.0f, 0.0f), Color::srgb(-0.2f, 1.3f, 0.5f),
                           Color("color(srgb-linear 2 -0.5 0.1)"), Color(255, 0, 0).mix(Color(0, 0, 255), 0.5f, MixSpace::OKLAB)};
  for (const Color & c : samples) CHECK(c.r() >= 0.0f && c.g() >= 0.0f && c.b() >= 0.0f);
  for (int i = 0; i < 360; i += 7)
    for (float chroma = 0.0f; chroma < 1.2f; chroma += 0.1f) {
      Color c = Color::fromOklch(0.7f, chroma, static_cast<float>(i));
      CHECK(c.r() >= 0.0f && c.g() >= 0.0f && c.b() >= 0.0f);
    }
}

TEST(color_rec2020_green_primary_is_unit_green_and_clips_to_srgb_green) {
  Color g = Color::rec2020(0.0f, 1.0f, 0.0f);
  CHECK_NEAR(g.r(), 0.0f, 1e-5f);
  CHECK_NEAR(g.g(), 1.0f, 1e-5f);
  CHECK_NEAR(g.b(), 0.0f, 1e-5f);
  // The sink keeps the hue: a green, with no red.
  auto v = g.toSrgb8();
  CHECK(v[1] > 200 && v[0] == 0 && v[2] < v[1]);
  Color g2("color(rec2020 0 1 0)");
  CHECK(g2 == g);
}

TEST(color_matrices_put_sRGB_and_p3_inside_rec2020) {
  // P3 red is more saturated than sRGB red, and both are inside Rec.2020.
  Color p3 = Color::displayP3(1.0f, 0.0f, 0.0f);
  Color s = Color::srgb(1.0f, 0.0f, 0.0f);
  CHECK(p3.r() > s.r());
  CHECK(p3.g() >= 0.0f && p3.b() >= 0.0f);
  Color a(40, 120, 200);
  Color b = Color::srgb(40 / 255.0f, 120 / 255.0f, 200 / 255.0f);
  CHECK_NEAR(a.r(), b.r(), 1e-5f);
  CHECK_NEAR(a.g(), b.g(), 1e-5f);
  CHECK_NEAR(a.b(), b.b(), 1e-5f);
}

TEST(color_notation) {
  CHECK(Color("#ff8040") == Color(255, 128, 64));
  CHECK(Color("color(srgb 1 0.5 0.25)") == Color::srgb(1.0f, 0.5f, 0.25f));
  CHECK(Color("COLOR(display-p3 1 0 0)") == Color::displayP3(1.0f, 0.0f, 0.0f));
  CHECK(Color("color(rec2020 0.25 0.5 0.75)") == Color::rec2020(0.25f, 0.5f, 0.75f));
  CHECK(Color("oklch(0.75 0.15 60)") == Color::fromOklch(0.75f, 0.15f, 60.0f));
  CHECK(Color("oklch(75% 0.15 60deg)") == Color::fromOklch(0.75f, 0.15f, 60.0f));
  CHECK(Color("oklch(0.75 0.15 60 / 0.5)") == Color::fromOklch(0.75f, 0.15f, 60.0f));
  // srgb-linear is linear Rec.709 light, and may be above 1.
  Color hdr("color(srgb-linear 2 1 0.5)");
  CHECK(hdr.luminance() > 1.0f);
  Color one("color(srgb-linear 1 1 1)");
  CHECK_NEAR(one.r(), 1.0f, 1e-5f);
  CHECK_NEAR(one.b(), 1.0f, 1e-5f);
  // Nothing else is accepted: nits and unknown spaces read as black.
  CHECK(Color("color(rec2100-pq 0.5 0.5 0.5)") == Color(0, 0, 0));
  CHECK(Color("oklch(0.5)") == Color(0, 0, 0));
}

TEST(color_gain_lights_and_the_sink_washes_it_toward_white) {
  Color red(200, 30, 30);
  Color lit = red * 6.0f;
  CHECK_NEAR(lit.luminance(), red.luminance() * 6.0f, 1e-4f);
  auto v = lit.toSrgb8();
  // Still red, but whiter the more it is lit past white.
  CHECK(v[0] == 255);
  CHECK(v[1] < v[0] && v[2] < v[0]);
  auto mild = (red * 2.0f).toSrgb8();
  CHECK(mild[1] < v[1] && mild[2] < v[2]);
  CHECK(v[1] > 100);
  CHECK(srgb8(red * 1.0f, 200, 30, 30));
  CHECK(srgb8(red * 0.0f, 0, 0, 0));
  CHECK(srgb8(red * -2.0f, 0, 0, 0));
}

TEST(color_out_of_srgb_gamut_maps_in_with_the_hue_kept) {
  // Display-P3 green is outside sRGB: the sink shows a saturated green, not a
  // channel-clipped one.
  auto v = Color::displayP3(0.0f, 1.0f, 0.0f).toSrgb8();
  CHECK(v[1] > 200);
  CHECK(v[0] < 60 && v[2] < 120);
  // Black stays black; an in-gamut grey stays grey.
  CHECK(srgb8(Color(), 0, 0, 0));
  CHECK(srgb8(Color(128, 128, 128), 128, 128, 128));
}

TEST(color_mix_in_linear_light_and_in_encoded_srgb) {
  Color black(0, 0, 0), white(255, 255, 255);
  // Half the light is far above the encoded middle.
  auto lin = black.mix(white, 0.5f).toSrgb8();
  CHECK(lin[0] == 188 && lin[1] == 188 && lin[2] == 188);
  // A widget's tween halves the encoded value.
  auto mid = black.blend(0.5f, white).toSrgb8();
  CHECK(mid[0] >= 127 && mid[0] <= 128 && mid[0] == mid[1] && mid[1] == mid[2]);
  CHECK(black.mix(white, 0.0f) == black);
  CHECK(black.mix(white, 1.0f) == white);
  CHECK(black.mix(white, 2.0f) == white);
  // OKLab keeps the lightness of the middle perceptually even.
  auto ok = black.mix(white, 0.5f, MixSpace::OKLAB).toSrgb8();
  CHECK(ok[0] > 90 && ok[0] < 130 && ok[0] == ok[1] && ok[1] == ok[2]);
}

TEST(color_hsl_and_hue) {
  Color red = Color::fromHSL(0.0f, 1.0f, 0.5f);
  CHECK(red.getRed() == 255 && red.getGreen() == 0 && red.getBlue() == 0);
  Color wrapped = Color::fromHSL(360.0f, 1.0f, 0.5f);
  CHECK(wrapped.getRed() == 255 && wrapped.getGreen() == 0);
  CHECK_NEAR(Color(0, 255, 0).hslHue(), 120.0f, 0.5f);
  CHECK_NEAR(Color(128, 128, 128).hslHue(), 0.0f, 1e-6f);
}

TEST(color_equality_and_hash) {
  CHECK(Color(10, 20, 30) == Color("#0a141e"));
  CHECK(Color(10, 20, 30) != Color(10, 20, 31));
  CHECK(Color(10, 20, 30).hash() == Color("#0a141e").hash());
  std::set<size_t> hashes;
  for (int i = 0; i < 100; i++) hashes.insert(Color(i, 2 * i, 255 - i).hash());
  CHECK(hashes.size() == 100);
}

// A window toolkit sets the locale; with a decimal comma "0.7" must still parse.
TEST(color_parsing_ignores_the_locale_decimal_separator) {
  std::string previous = std::setlocale(LC_NUMERIC, nullptr);
  bool comma = false;
  for (const char * name : {"fi_FI.UTF-8", "de_DE.UTF-8", "fr_FR.UTF-8", "sv_SE.UTF-8"}) {
    if (std::setlocale(LC_NUMERIC, name) && std::localeconv()->decimal_point[0] == ',') {
      comma = true;
      break;
    }
  }
  Color parsed("oklch(0.75 0.15 60)");
  Color percent("oklch(75% 0.15 60deg)");
  std::setlocale(LC_NUMERIC, previous.c_str());
  if (!comma) return;  // no such locale installed here
  CHECK(parsed == Color::fromOklch(0.75f, 0.15f, 60.0f));
  CHECK(percent == Color::fromOklch(0.75f, 0.15f, 60.0f));
}

TEST(tone_map_leaves_what_the_display_can_show_alone) {
  float rgb[3] = { 0.2f, 0.9f, 1.0f };
  neutralToneMap(rgb);
  CHECK(rgb[0] == 0.2f && rgb[1] == 0.9f && rgb[2] == 1.0f);
}

TEST(tone_map_washes_a_bright_colour_toward_white_the_more_it_is_lit) {
  auto whiteness = [](float gain) {
    float rgb[3] = { 0.1f * gain, 0.9f * gain, 0.2f * gain };
    neutralToneMap(rgb);
    CHECK(rgb[1] <= 1.0f + 1e-6f && rgb[1] >= rgb[0] && rgb[1] >= rgb[2]);
    return rgb[0];  // the weakest channel rising is the colour paling
  };
  CHECK(whiteness(1.5f) < whiteness(3.0f));
  CHECK(whiteness(3.0f) < whiteness(10.0f));
}

TEST(tone_map_with_the_khronos_parameters_is_khronos_neutral) {
  // Neutral compresses from 0.76 and drifts at 0.15: a grey of 1 comes out at 0.88,
  // and one of 0.5 (under the start) is untouched.
  float grey[3] = { 1.0f, 1.0f, 1.0f };
  neutralToneMap(grey, 0.76f, 0.15f);
  CHECK_NEAR(grey[0], 0.88f, 1e-5f);
  float dim[3] = { 0.5f, 0.3f, 0.1f };
  neutralToneMap(dim, 0.76f, 0.15f);
  CHECK(dim[0] == 0.5f && dim[1] == 0.3f && dim[2] == 0.1f);
}

// The mapping of colours outside sRGB or past white. The expected values were taken from canvas' linearRec2020ToSrgb()
// (at 8d747ce), which cuts chroma by bisection: the
// solver here agrees to within an 8-bit level.
TEST(color_maps_gamut_and_range_as_recorded) {
  struct Case { float in[3]; float out[3]; };
  const Case cases[] = {
    {{1.0f, 0.0f, 0.0f}, {1.0f, 0.514541268f, 0.537630022f}},
    {{0.0f, 1.0f, 0.0f}, {1.42467024e-05f, 0.930431128f, 0.49546355f}},
    {{0.0f, 0.0f, 1.0f}, {5.7756904e-07f, 0.321069628f, 0.516946495f}},
    {{0.0f, 1.0f, 1.0f}, {1.71345473e-05f, 0.946032107f, 0.909887254f}},
    {{0.5f, 0.0199999996f, 0.0199999996f}, {0.85447371f, 4.81307495e-07f, 0.190400869f}},
    {{0.200000003f, 0.600000024f, 0.100000001f}, {5.96821292e-06f, 0.821004033f, 0.288753927f}},
    {{1.5f, 1.5f, 1.5f}, {0.99999994f, 0.99999994f, 1.0f}},
    {{2.0f, 0.5f, 0.100000001f}, {1.0f, 0.856233776f, 0.838766515f}},
    {{4.0f, 4.0f, 0.0f}, {1.0f, 0.996258914f, 0.885908365f}},
    {{16.0f, 2.0f, 8.0f}, {1.0f, 0.982219756f, 0.988230646f}},
    {{1000.0f, 1000.0f, 1000.0f}, {1.0f, 1.0f, 1.0f}},
    {{0.00200000009f, 0.0f, 0.0f}, {0.0334605761f, 8.17846768e-09f, 0.000987498206f}},
    {{0.0f, 9.99999975e-05f, 0.0f}, {5.75782921e-10f, 0.00109688181f, 0.000271147204f}},
    {{9.99999997e-07f, 9.99999997e-07f, 0.00200000009f}, {7.33241912e-09f, 0.00218269764f, 0.00602609245f}},
    // The blue bend: red dips below zero on the way to full chroma and is back above it there.
    {{0.0560863f, 0.0f, 1.27232f}, {1.15514e-06f, 0.246883f, 0.976728f}},
    {{1.00000002e+20f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}},
    {{1.00000002e+20f, 9.99999998e+18f, 9.99999984e+17f}, {1.0f, 1.0f, 1.0f}},
  };
  for (const Case & c : cases) {
    auto v = Color::linear(c.in[0], c.in[1], c.in[2]).toSrgbFloat();
    for (size_t i = 0; i < 3; i++) CHECK(std::fabs(v[i] - c.out[i]) <= 1.0f / 255.0f);
  }
}

// Cells are mapped here and pictures on an 8-bit canvas surface by canvas: the two agree. This goes with canvas.
TEST(color_mapping_agrees_with_canvas) {
  const float levels[] = {0.0f, 1e-7f, 1e-4f, 0.002f, 0.02f, 0.18f, 0.5f, 0.999f, 1.0f, 1.001f, 2.0f, 8.0f, 100.0f, 1e6f, 1e20f};
  for (float r : levels)
    for (float g : levels)
      for (float b : levels) {
        const Color c = Color::linear(r, g, b);
        const canvas::Color want = canvas::linearRec2020ToSrgb(canvas::Color(r, g, b, 1.0f));
        const float expected[3] = {want.red, want.green, want.blue};
        auto got = c.toSrgbFloat();
        auto got8 = c.toSrgb8();
        for (size_t i = 0; i < 3; i++) {
          CHECK(std::fabs(got[i] - expected[i]) <= 1.0f / 255.0f);
          CHECK(std::abs(got8[i] - static_cast<int>(std::lround(expected[i] * 255.0f))) <= 1);
        }
      }
}

// The top of float's range stays a colour: white, or for one primary alone its pale core.
TEST(color_mapping_holds_at_the_largest_floats) {
  const float top = std::numeric_limits<float>::max();
  for (const Color & c : {Color::linear(top, top, top), Color::linear(top, 0, 0), Color::linear(0, top, 0), Color::linear(0, 0, top)}) {
    for (float v : c.toSrgbFloat()) CHECK(std::fabs(v - 1.0f) <= 2e-6f);
    for (int v : c.toSrgb8()) CHECK(v == 255);
  }
}

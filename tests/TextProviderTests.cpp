// The text provider, on the installed fonts: one sans that every machine that builds this has (DejaVu Sans, on Windows
// Arial, on macOS Helvetica); a case that needs a colour emoji font says that it was not run where there is none.
#include "TestFramework.h"

#include "text/TextProvider.h"

#include <cellui/ApplicationFonts.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <numeric>
#include <string>
#include <thread>

using namespace cellui::text;

namespace {

std::shared_ptr<const FontSetup> setup() {
  static const auto s = loadFontSetup();
  return s;
}

#ifdef _WIN32
constexpr const char * kSans = "Arial";
#elif defined(__APPLE__)
constexpr const char * kSans = "Helvetica";
#else
constexpr const char * kSans = "DejaVu Sans";
#endif

Font dejavu(double pixels = 20) {
  Font f;
  f.family = kSans;
  f.pixels = pixels;
  return f;
}

Shaped shaped(const std::string & text, const Font & font = dejavu(), const std::vector<Span> & spans = {}) {
  return makeTextProvider(setup())->shape(text, font, spans);
}

long ink(const Coverage & c) { return std::accumulate(c.mask.begin(), c.mask.end(), 0L); }

}  // namespace

TEST(text_provider_kerns) { CHECK(shaped("AV").advance < shaped("A").advance + shaped("V").advance); }

TEST(text_provider_height_is_the_fonts_not_the_texts) {
  const Shaped a = shaped("a"), b = shaped("\xC3\x85g");  // A with a ring, g
  CHECK(a.ascent > 0 && a.descent > 0);
  CHECK(a.ascent == b.ascent && a.descent == b.descent);
  CHECK(b.ink.top < a.ink.top && b.ink.bottom > a.ink.bottom);
}

TEST(text_provider_clusters_follow_graphemes) {
  // e with a combining acute, then x.
  const Shaped line = shaped("e\xCC\x81x");
  CHECK(line.clusters.size() == 2);
  CHECK(line.clusters[0].from == 0 && line.clusters[0].to == 3);
  CHECK(line.caret(0) == 0);
  CHECK(line.caret(1) == 0);  // inside the grapheme
  CHECK(line.caret(3) > 0 && line.caret(3) < line.advance);
  CHECK_NEAR(line.caret(4), line.advance, 1e-9);
  CHECK(line.byteAt(-5) == 0);
  CHECK(line.byteAt(line.caret(3) + 0.1) == 3);
  CHECK(line.byteAt(line.advance + 5) == 4);
}

TEST(text_provider_caret_steps_through_a_ligature) {
  Cluster joined;
  joined.to = 2;
  joined.width = 10;
  joined.graphemes = {0, 1};
  Shaped line;
  line.clusters = {joined};
  CHECK(line.caret(1) == 5);
  CHECK(line.byteAt(6) == 1);
}

TEST(text_provider_sets_right_to_left_text_from_the_right) {
  // abc, space, two Hebrew letters.
  const Shaped line = shaped("abc \xD7\x90\xD7\x91");
  CHECK(line.clusters.size() == 6);
  CHECK(line.clusters[4].rtl && line.clusters[5].rtl);
  CHECK(line.clusters[4].left > line.clusters[5].left);  // the first letter is on the right
  CHECK(line.caret(4) > line.caret(6));
  const Shaped alone = shaped("\xD7\x90\xD7\x91");
  CHECK_NEAR(alone.caret(0), alone.advance, 1e-9);
}

TEST(text_provider_says_what_no_font_has) {
  CHECK(shaped("a\xF4\x8F\xBF\xBD").missing == 1);  // U+10FFFD, private use
  CHECK(shaped("abc").missing == 0);
}

TEST(text_provider_takes_bytes_that_are_no_text) {
  const Shaped line = shaped("a\xFF" "b\t");
  CHECK(line.clusters.size() == 4);
  CHECK(line.clusters.back().to == 4);
  CHECK(shaped("").advance == 0);
}

TEST(text_provider_draws_a_span_in_a_mask_of_its_own) {
  auto p = makeTextProvider(setup());
  const Shaped line = p->shape("mmmm", dejavu(), {Span{2, 4, 700, false, 1}});
  CHECK(line.advance > p->shape("mmmm", dejavu()).advance);
  const Coverage all = p->draw(line, 4, 30), plain = p->draw(line, 4, 30, 0), strong = p->draw(line, 4, 30, 1);
  CHECK(ink(plain) > 0 && ink(strong) > ink(plain));
  CHECK(ink(all) >= ink(strong) && ink(all) <= ink(plain) + ink(strong));
  CHECK(plain.left < strong.left);
}

TEST(text_provider_draws_at_fractions_of_a_pixel_across) {
  auto p = makeTextProvider(setup());
  const Shaped line = p->shape("l", dejavu());
  const Coverage a = p->draw(line, 10, 30), b = p->draw(line, 10.5, 30), c = p->draw(line, 11, 30);
  CHECK(a.mask != b.mask);
  CHECK(a.mask == c.mask && c.left == a.left + 1);
  CHECK(a.colour.empty());
}

TEST(text_provider_ink_bounds_hold_the_drawing) {
  auto p = makeTextProvider(setup());
  Font italic = dejavu(40);
  italic.italic = true;
  const Shaped line = p->shape("fjg", italic);
  const Coverage c = p->draw(line, 100, 100);
  CHECK(c.left >= 100 + line.ink.left - 1.5 && c.left + c.width <= 100 + line.ink.right + 1.5);
  CHECK(c.top >= 100 + line.ink.top - 1.5 && c.top + c.height <= 100 + line.ink.bottom + 1.5);
}

TEST(text_provider_draws_colour_glyphs_apart_from_the_mask) {
  auto p = makeTextProvider(setup());
  const Shaped line = p->shape("\xF0\x9F\x98\x80", dejavu());  // U+1F600
  const Coverage c = p->draw(line, 0, 30);
  if (c.colour.empty()) {
    std::fprintf(stderr, "  not run: no colour emoji font\n");
    return;
  }
  CHECK(ink(c) == 0);
  CHECK(c.width <= static_cast<int>(line.advance) + 3);  // brought to the size asked, not the strike's
  CHECK(std::any_of(c.colour.begin(), c.colour.end(), [](uint8_t v) { return v != 0; }));
}

TEST(text_provider_gives_two_threads_the_same_line) {
  const std::string text = "AVATAR \xD7\x90\xD7\x91 e\xCC\x81 \xE2\x99\xAF";
  Shaped a, b;
  Coverage ca, cb;
  std::thread one([&] {
    auto p = makeTextProvider(setup());
    a = p->shape(text, dejavu(13));
    ca = p->draw(a, 3.25, 20);
  });
  std::thread two([&] {
    auto p = makeTextProvider(setup());
    b = p->shape(text, dejavu(13));
    cb = p->draw(b, 3.25, 20);
  });
  one.join();
  two.join();
  CHECK(a.advance == b.advance && a.faces == b.faces);
  CHECK(ca.mask == cb.mask && ca.left == cb.left && ca.top == cb.top);
  // A line shaped by one provider is drawn by another.
  CHECK(makeTextProvider(setup())->draw(a, 3.25, 20).mask == ca.mask);
}

TEST(text_provider_keeps_to_faces_without_colour_when_asked) {
  Font font = dejavu();
  font.colour = false;
  auto p = makeTextProvider(setup());
#ifdef __APPLE__
  const char * face = "\xE2\x99\xA5";  // U+2665: of the symbols, as no face without colour has U+1F600
#else
  const char * face = "\xF0\x9F\x98\x80";  // U+1F600, which DejaVu Sans has
#endif
  const Coverage c = p->draw(p->shape(face, font), 0, 30);
  CHECK(c.colour.empty() && ink(c) > 0);
}

TEST(text_provider_takes_the_applications_font_for_its_characters) {
  const std::string marks = CELLUI_TEST_DIR "/fixtures/test_marks.ttf";
  CHECK(cellui::addApplicationFont(marks, {{0xE000, 0xE000}}));
  CHECK(cellui::addApplicationFont(marks, {{0xE002, 0xE002}}, cellui::GlyphPlacement::CENTERED));
  const Shaped line = shaped("a\xee\x80\x80");  // U+E000
  CHECK(line.missing == 0 && line.faces.size() == 2 && std::filesystem::equivalent(line.faces.back().file, marks));
  // The line keeps the asked-for font's height, not the application font's tall one.
  CHECK(line.ascent == shaped("a").ascent && line.descent == shaped("a").descent);
#ifndef _WIN32  // the placement of an application's glyphs is the Windows window's own (ApplicationFontRegistry.h)
  // U+E002 is a low box on the baseline in its font; centred, it is off it.
  const Shaped low = shaped("\xee\x80\x82");
  CHECK(low.glyphs.size() == 1 && low.glyphs[0].y < 0 && low.ink.bottom < 0);
#endif
}

TEST(text_provider_puts_the_baseline_on_a_whole_pixel) {
  const Shaped line = shaped("Hx=");
  const auto provider = makeTextProvider(sharedFontSetup());
  const Coverage at = provider->draw(line, 3.25, 20), below = provider->draw(line, 3.25, 20.4), over = provider->draw(line, 3.25, 19.6);
  CHECK(at.top == below.top && at.mask == below.mask && at.top == over.top && at.mask == over.mask);
  CHECK(provider->draw(line, 3.25, 20.6).top == at.top + 1);
}

#ifndef __APPLE__  // Core Text does not hint
// A hyphen is one horizontal bar: hinted, it has a row that is wholly covered. Below 12 pixels it is too short to cover a
// whole pixel across.
TEST(text_provider_hints_horizontal_bars_onto_pixels) {
  const auto provider = makeTextProvider(sharedFontSetup());
  for (int pixels = 12; pixels <= 24; pixels++) {
    Font font;
    font.family = kSans;
    font.pixels = pixels;
    const Coverage c = provider->draw(provider->shape("-", font), 2, 30);
    CHECK(!c.mask.empty() && *std::max_element(c.mask.begin(), c.mask.end()) >= 250);
  }
}
#endif

TEST(text_provider_cuts_a_ligature_whose_letters_are_of_two_groups) {
  auto p = makeTextProvider(setup());
  for (const auto & [from, to] : {std::pair<size_t, size_t>{0, 1}, {1, 2}}) {
    const Shaped line = p->shape("fi", dejavu(40), {Span{from, to, 400, false, 1}});
    CHECK(ink(p->draw(line, 4, 50, 0)) > 0 && ink(p->draw(line, 4, 50, 1)) > 0);
  }
}

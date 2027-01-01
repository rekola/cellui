// Runs trial 1's cases on the candidate it is linked with.
#include "trial.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <thread>

using namespace trial;

namespace {

struct Case { const char * name; const char * text; };
const Case kCases[] = {
  {"latin-kerning", "AVATAR To. Wa"},
  {"cjk", "\u65e5\u672c\u8a9e\u306e\u6587\u7ae0"},
  {"emoji", "\U0001F600"},
  {"emoji-sequences", "\U0001F468\u200D\U0001F469\u200D\U0001F467 \U0001F1EB\U0001F1EE \U0001F44D\U0001F3FD"},
  {"combining", "e\u0301 q\u0323\u0307"},
  {"arabic-mixed", "abc \u0645\u0631\u062D\u0628\u0627 123 def"},
  {"hebrew-mixed", "\u05E9\u05DC\u05D5\u05DD 42 ok"},
  {"fallback", "x \u16A0 \u2801 \U0001D538 y"},
  // synth's note names: sharps, flats, its arrows and the one-glyph accidentals with arrows and quarter tones.
  {"accidentals", "C\u266F\u2191 D\u266D\u2193 E\u266E \U0001D12A\U0001D12B"},
  {"arrowed-glyphs", "\U0001D12C\U0001D12D\U0001D12E\U0001D12F\U0001D130\U0001D131\U0001D132\U0001D133"},
};

struct Drawn { Line line; Image image{1600, 96}; };

Drawn run(Provider & p, const char * text, double px, double x) {
  Drawn d;
  d.line = p.shape(text, px);
  p.draw(d.image, x, 64);
  return d;
}

double ink(Image & i) {
  double sum = 0;
  for (int y = 0; y < i.height; y++)
    for (int x = 0; x < i.width; x++) sum += i.at(x, y)[3] / 255.0;
  return sum;
}

double centre(Image & i) {
  double sum = 0, at = 0;
  for (int y = 0; y < i.height; y++)
    for (int x = 0; x < i.width; x++) { sum += i.at(x, y)[3]; at += i.at(x, y)[3] * double(x); }
  return sum > 0 ? at / sum : 0;
}

bool coloured(Image & i) {
  for (int y = 0; y < i.height; y++)
    for (int x = 0; x < i.width; x++) {
      const unsigned char * p = i.at(x, y);
      if (std::max({p[0], p[1], p[2]}) - std::min({p[0], p[1], p[2]}) > 16) return true;
    }
  return false;
}

}  // namespace

int main(int argc, char ** argv) {
  const double sizes[] = {9, 13, 19.5, 26};
  std::printf("%s\n%-16s %8s %7s %6s %7s %9s %8s  visual order at 13px\n", kName, "case", "advance", "missing", "ink", "colour",
              "shift.25", "threads");
  for (const Case & c : kCases) {
    // Two instances on two threads, as the application's measure and the render worker would be.
    bool same = true;
    for (double px : sizes) {
      Drawn a, b;
      std::thread one([&] { auto p = makeProvider(); for (int i = 0; i < 20; i++) a = run(*p, c.text, px, 10.5); });
      std::thread two([&] { auto p = makeProvider(); for (int i = 0; i < 20; i++) b = run(*p, c.text, px, 10.5); });
      one.join();
      two.join();
      same = same && std::fabs(a.line.advance - b.line.advance) <= 1.0 / 64 && a.line.clusters == b.line.clusters &&
             a.image.rgba == b.image.rgba;
    }
    auto p = makeProvider();
    Drawn whole = run(*p, c.text, 13, 10.0), quarter = run(*p, c.text, 13, 10.25);
    std::string order;
    for (int k : whole.line.clusters) order += std::to_string(k) + " ";
    std::fputs(std::format("{:<16} {:8.2f} {:7} {:6.0f} {:>7} {:9.3f} {:>8}  {}\n", c.name, whole.line.advance,
                           whole.line.missing, ink(whole.image), coloured(whole.image) ? "yes" : "no",
                           centre(quarter.image) - centre(whole.image), same ? "agree" : "DIFFER", order)
                   .c_str(),
               stdout);
  }
  // Kerning, and where the fallback line's width comes from: a line against its parts set one by one.
  auto q = makeProvider();
  for (const char * text : {"AV", "A", "V", " ", "x", "\u16A0", "\u2801", "\U0001D538"})
    std::fputs(std::format("  [{}] {:.2f}", text, q->shape(text, 13).advance).c_str(), stdout);
  std::printf("\n");
  // The pictures, for a look: one PPM of all cases at 26px, on black.
  if (argc > 1) {
    auto p = makeProvider();
    FILE * f = std::fopen(argv[1], "wb");
    if (!f) return 1;
    std::fprintf(f, "P6 520 %d 255\n", 48 * int(std::size(kCases)));
    for (const Case & c : kCases) {
      Image i(520, 48);
      p->shape(c.text, 26);
      p->draw(i, 8, 34);
      for (int k = 0; k < i.width * i.height; k++) std::fwrite(&i.rgba[size_t(k) * 4], 1, 3, f);
    }
    std::fclose(f);
  }
  return 0;
}

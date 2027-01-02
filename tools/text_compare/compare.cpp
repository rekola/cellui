// Sets the same strings with canvas' text (TextRunRasterizer) and with the text provider, and reports where they differ
// (plans/canvas-replacement.md, "Comparing the provider with canvas before the switch"). With a path, writes both as a
// PPM: canvas' line in red, the provider's in green, yellow where they meet.

#include "TextMargin.h"
#include "TextRunRasterizer.h"
#include "text/TextProvider.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <format>
#include <string>
#include <vector>

using namespace cellui;

namespace {

struct Case { const char * name; const char * text; };
const Case kCases[] = {
    {"capitals", "HHHHHHHH"},
    {"prose", "The quick brown fox jumps over the lazy dog"},
    {"kerned", "AVATAR To. Wa Yo."},
    {"figures", "1 234,56 -0.7 % 2027-01-01"},
    {"latin-1", "\xC3\x85ke \xC3\x96sterg\xC3\xA5rd \xC2\xA9 \xE2\x82\xAC"},
    {"cjk", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\xAE\xE6\x96\x87"},
    {"arabic", "abc \xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 123"},
    {"hebrew", "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D 42"},
    {"accidentals", "C\xE2\x99\xAF\xE2\x86\x91 D\xE2\x99\xAD\xE2\x86\x93 \xF0\x9D\x84\xAC"},
    {"emoji", "ok \xF0\x9F\x98\x80"},
};
struct Style { const char * name; int weight; bool italic; };
const Style kStyles[] = {{"regular", 400, false}, {"bold", 700, false}, {"italic", 400, true}};
const int kCells[][2] = {{8, 16}, {10, 20}, {16, 32}, {20, 40}};

struct Ink { int left = 0, top = 0, right = 0, bottom = 0; bool any = false; };

Ink inkOf(const std::vector<uint8_t> & c, int w, int h) {
  Ink ink;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      if (c[static_cast<size_t>(y * w + x)] < 128) continue;  // the 50 % contour
      if (!ink.any) ink = {x, y, x + 1, y + 1, true};
      ink.left = std::min(ink.left, x);
      ink.top = std::min(ink.top, y);
      ink.right = std::max(ink.right, x + 1);
      ink.bottom = std::max(ink.bottom, y + 1);
    }
  return ink;
}

// The provider's line in a box of w x h, placed by canvas' rule. Colour glyphs by their alpha, as canvas' coverage is.
std::vector<uint8_t> provided(text::TextProvider & p, const std::string & s, const text::Font & font, int w, int h, int margin, bool whole) {
  const text::Shaped line = p.shape(s, font);
  const TextRoom room = textRoom(w, line.advance, TextAlign::LEFT, margin);
  const text::Coverage c = p.draw(line, room.left, whole ? std::round(h / 2.0 + (std::ceil(line.ascent) - std::ceil(line.descent)) / 2.0)
                                            : h / 2.0 + (line.ascent - line.descent) / 2.0);
  std::vector<uint8_t> out(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
  for (int y = 0; y < c.height; y++)
    for (int x = 0; x < c.width; x++) {
      const int tx = c.left + x, ty = c.top + y;
      if (tx < 0 || ty < 0 || tx >= w || ty >= h) continue;
      const auto from = static_cast<size_t>(y * c.width + x);
      out[static_cast<size_t>(ty * w + tx)] = std::max(c.mask[from], c.colour.empty() ? uint8_t{0} : c.colour[from * 4 + 3]);
    }
  return out;
}

// The bytes of `s` kept before an ellipsis in `room` pixels, as TextRunRasterizer cuts; the whole size where it fits.
template <class Width>
size_t kept(const std::string & s, double room, Width && width) {
  if (width(s) <= room) return s.size();
  const double left = room - width("\xE2\x80\xA6");
  size_t end = s.size();
  while (end > 0) {
    do end--;
    while (end > 0 && (static_cast<unsigned char>(s[end]) & 0xC0) == 0x80);
    if (width(s.substr(0, end)) <= left) break;
  }
  return end;
}

std::string faces(const text::Shaped & line) {
  std::string out;
  for (const text::Face & f : line.faces) out += (out.empty() ? "" : ", ") + f.file.substr(f.file.rfind('/') + 1);
  return out;
}

void say(const std::string & s) { std::fputs(s.c_str(), stdout); }

}  // namespace

int main(int argc, char ** argv) {
  auto provider = text::makeTextProvider(text::loadFontSetup());
  if (!provider) return 1;
  say(std::format("{:<12} {:<8} {:>4} {:>8} {:>8} {:>7} {:>5} {:>5} {:>5} {:>5} {:>8}\n", "case", "style", "cell", "canvas",
                  "provider", "width%", "left", "top", "right", "base", "cuts"));
  double worst_width = 0;
  int rows = 0, moved = 0, cut = 0, plain = 0, raised = 0, raised_whole = 0;
  const int sheet_w = 900, sheet_row = 40;
  std::vector<uint8_t> sheet;
  for (const auto & cell : kCells) {
    const int cw = cell[0], ch = cell[1];
    auto canvas = TextRunRasterizer::create(cw, ch, "sans-serif", "monospace", 1.0, TextEngine::CANVAS);
    if (!canvas) return 1;
    for (const Style & style : kStyles)
      for (const Case & c : kCases) {
        const std::string s = c.text;
        text::Font font;
        font.family = "sans-serif";
        font.pixels = static_cast<double>(static_cast<float>(ch) * 0.72f);  // TextRunRasterizer's proportional size
        font.weight = style.weight;
        font.italic = style.italic;
        auto old_width = [&](const std::string & t) { return canvas->width(t, style.weight, style.italic, TextFont::PROPORTIONAL); };
        auto new_width = [&](const std::string & t) { return provider->shape(t, font).advance; };
        const double a = old_width(s), b = new_width(s);
        const int cols = static_cast<int>(std::ceil(std::max(a, b) / cw)) + 2, w = cols * cw;

        TextRun run;
        run.text = s;
        run.font = TextFont::PROPORTIONAL;
        run.weight = style.weight;
        run.italic = style.italic;
        std::vector<uint8_t> old_ink, emphasis;
        if (!canvas->draw(run, 1, cols, old_ink, emphasis)) return 1;
        const std::vector<uint8_t> new_ink = provided(*provider, s, font, w, ch, canvas->margin(), false);
        const Ink x = inkOf(old_ink, w, ch), y = inkOf(new_ink, w, ch);
        const Ink z = inkOf(provided(*provider, s, font, w, ch, canvas->margin(), true), w, ch);

        // Where the two cut for an ellipsis, over boxes narrower than the text.
        int differ = 0;
        for (int box = cw * 2; box < w; box += cw)
          differ += kept(s, box - canvas->margin(), old_width) != kept(s, box - canvas->margin(), new_width);

        const double percent = a > 0 ? (b - a) / a * 100.0 : 0;
        worst_width = std::max(worst_width, std::fabs(percent));
        rows++;
        // Of text in one face, how often the baseline differs, as placed and with it on a whole pixel.
        if (provider->shape(s, font).faces.size() == 1 && std::string(c.name) != "cjk") {
          plain++;
          raised += y.bottom != x.bottom;
          raised_whole += z.bottom != x.bottom;
        }
        moved += y.left != x.left || y.bottom != x.bottom;
        cut += differ > 0;
        say(std::format("{:<12} {:<8} {:>4} {:8.2f} {:8.2f} {:+7.2f} {:+5} {:+5} {:+5} {:+5} {:8}\n", c.name, style.name, ch, a,
                        b, percent, y.left - x.left, y.top - x.top, y.right - x.right, y.bottom - x.bottom, differ));

        if (ch == 32 && std::string(style.name) == "regular") {
          const size_t at = sheet.size();
          sheet.resize(at + static_cast<size_t>(sheet_w * sheet_row) * 3, 0);
          for (int row = 0; row < ch; row++)
            for (int col = 0; col < std::min(w, sheet_w); col++) {
              const size_t to = at + static_cast<size_t>(((row + 4) * sheet_w + col) * 3);
              sheet[to] = old_ink[static_cast<size_t>(row * w + col)];
              sheet[to + 1] = new_ink[static_cast<size_t>(row * w + col)];
            }
        }
      }
  }
  text::Font font;
  font.family = "sans-serif";
  font.pixels = static_cast<double>(32 * 0.72f);
  for (const Case & c : kCases) say(std::format("{:<12} {}\n", c.name, faces(provider->shape(c.text, font))));
  say(std::format("one Latin face: {} lines, baseline elsewhere in {}, on a whole pixel in {}\n", plain, raised, raised_whole));
  // canvas' width is that of the ink: what a space is worth.
  auto canvas = TextRunRasterizer::create(16, 32, "sans-serif", "monospace", 1.0, TextEngine::CANVAS);
  for (const char * t : {" ", "ok", "ok ", "  ok"})
    say(std::format("width of \"{}\": canvas {:.2f}, provider {:.2f}\n", t, canvas->width(t, 400, false, TextFont::PROPORTIONAL),
                    provider->shape(t, font).advance * 32 * 0.72 / font.pixels));
  // A space before an emphasised word: the empty columns between "ok" and "HH", as canvas draws it and as one line.
  {
    auto gap = [](const std::vector<uint8_t> & a, const std::vector<uint8_t> & b, int w, int h) {
      int widest = 0, run = 0;
      bool inked = false;
      for (int x = 0; x < w; x++) {
        bool any = false;
        for (int y = 0; y < h; y++)
          any = any || a[static_cast<size_t>(y * w + x)] >= 128 || (!b.empty() && b[static_cast<size_t>(y * w + x)] >= 128);
        if (any) widest = inked ? std::max(widest, run) : 0, inked = true, run = 0;
        else run++;
      }
      return widest;
    };
    TextRun run;
    run.text = "ok HH";
    run.font = TextFont::PROPORTIONAL;
    std::vector<uint8_t> whole, none, plain_part, strong_part;
    if (!canvas->draw(run, 1, 8, whole, none)) return 1;
    run.emphasis = {{3, 5}};
    if (!canvas->draw(run, 1, 8, plain_part, strong_part)) return 1;
    say(std::format("widest gap in \"ok HH\" with canvas: {} px whole, {} px with HH emphasised\n", gap(whole, {}, 128, 32),
                    gap(plain_part, strong_part, 128, 32)));
  }
  say(std::format("{} lines: {} with the left edge or the baseline elsewhere, {} that cut differently, widest difference {:.2f} %\n",
                  rows, moved, cut, worst_width));
  if (argc > 1) {
    FILE * f = std::fopen(argv[1], "wb");
    if (!f) return 1;
    std::fputs(std::format("P6 {} {} 255\n", sheet_w, sheet.size() / static_cast<size_t>(sheet_w * 3)).c_str(), f);
    std::fwrite(sheet.data(), 1, sheet.size(), f);
    std::fclose(f);
  }
  return 0;
}

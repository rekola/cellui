#include <cellui/term/Sgr.h>

#include <cellui/StyleProvider.h>

#include <algorithm>
#include <array>
#include <cstdlib>

namespace cellui::term {

namespace {

bool contains(const std::string & text, const char * part) { return text.find(part) != std::string::npos; }

// The 16 colours a terminal draws as it likes, taken as xterm's: close enough to pick the nearest of.
constexpr std::array<std::array<int, 3>, 16> kAnsi = {{{0, 0, 0},       {205, 0, 0},     {0, 205, 0},     {205, 205, 0},   {0, 0, 238},     {205, 0, 205},
                                                      {0, 205, 205},   {229, 229, 229}, {127, 127, 127}, {255, 0, 0},     {0, 255, 0},     {255, 255, 0},
                                                      {92, 92, 255},   {255, 0, 255},   {0, 255, 255},   {255, 255, 255}}};

int distance(const std::array<int, 3> & a, int r, int g, int b) {
  const int dr = a[0] - r, dg = a[1] - g, db = a[2] - b;
  return dr * dr + dg * dg + db * db;
}

// The nearest of the first `count` ANSI colours.
int nearestAnsi(int r, int g, int b, int count) {
  int best = 0, best_distance = distance(kAnsi[0], r, g, b);
  for (int i = 1; i < count; i++) {
    const int d = distance(kAnsi[static_cast<size_t>(i)], r, g, b);
    if (d < best_distance) {
      best = i;
      best_distance = d;
    }
  }
  return best;
}

// xterm's 6x6x6 cube and 24 greys, the nearer of the cube's colour and the grey.
int nearest256(int r, int g, int b) {
  auto level = [](int v) { return v < 48 ? 0 : v < 115 ? 1 : (v - 35) / 40; };
  constexpr int steps[6] = {0, 95, 135, 175, 215, 255};
  const int cr = level(r), cg = level(g), cb = level(b);
  const int cube = 16 + 36 * cr + 6 * cg + cb;
  const int grey_level = std::min(23, std::max(0, ((r + g + b) / 3 - 8 + 5) / 10));
  const int grey = 8 + 10 * grey_level;
  const int cube_d = distance({steps[cr], steps[cg], steps[cb]}, r, g, b);
  const int grey_d = distance({grey, grey, grey}, r, g, b);
  return grey_d < cube_d ? 232 + grey_level : cube;
}

// The SGR parameter of a foreground colour at a depth, "" for none.
std::string foreground(const Color & color, ColorDepth depth) {
  const auto rgb = color.toSrgb8();
  const int r = rgb[0], g = rgb[1], b = rgb[2];
  switch (depth) {
    case ColorDepth::NONE: return "";
    case ColorDepth::C8: return std::to_string(30 + nearestAnsi(r, g, b, 8));
    case ColorDepth::C16: {
      const int n = nearestAnsi(r, g, b, 16);
      return std::to_string(n < 8 ? 30 + n : 90 + n - 8);
    }
    case ColorDepth::C256: return "38;5;" + std::to_string(nearest256(r, g, b));
    case ColorDepth::TRUECOLOR: return "38;2;" + std::to_string(r) + ";" + std::to_string(g) + ";" + std::to_string(b);
  }
  return "";
}

}  // namespace

ColorDepth colorDepthFromEnvironment(const Environment & env) {
  if (env.colors_override == "none") return ColorDepth::NONE;
  if (env.colors_override == "8") return ColorDepth::C8;
  if (env.colors_override == "16") return ColorDepth::C16;
  if (env.colors_override == "256") return ColorDepth::C256;
  if (env.colors_override == "24bit") return ColorDepth::TRUECOLOR;
  if (env.term.empty() || env.term == "dumb") return ColorDepth::NONE;
  if (env.colorterm == "truecolor" || env.colorterm == "24bit") return ColorDepth::TRUECOLOR;
  if (contains(env.term, "256color") || contains(env.term, "direct")) return ColorDepth::C256;
  // The Linux console and the old ones draw 8 or 16; 16 is what nearly every terminal has had for decades.
  if (env.term == "linux" || env.term == "vt100" || env.term == "vt220") return ColorDepth::C8;
  return ColorDepth::C16;
}

std::string renderSgr(const StyledLine & line, const StyleProvider & styles, ColorDepth depth) {
  if (depth == ColorDepth::NONE) return line.plain();
  std::string out;
  for (const StyledSpan & span : line.spans) {
    const LineLook look = roleLook(span.role, styles);
    std::string codes;
    auto add = [&codes](const std::string & code) {
      if (code.empty()) return;
      codes += codes.empty() ? "" : ";";
      codes += code;
    };
    if (look.bold) add("1");
    if (span.color) add(foreground(*span.color, depth));
    else if (look.has_fg) add(foreground(look.fg, depth));
    if (codes.empty()) out += span.text;
    else out += "\x1b[" + codes + "m" + span.text + "\x1b[0m";
  }
  return out;
}

}  // namespace cellui::term

#pragma once

// Shapes a line of text in the system's fonts and draws its coverage (plans/canvas-replacement.md, "the contract"). It
// knows nothing of cells, windows or an event loop. A provider is used by one thread at a time; two threads have one
// each, sharing only the FontSetup.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace cellui::text {

// The installed fonts as configured when it was loaded. Immutable, so providers of any thread share one; a change of the
// fonts is a new setup. Loading reads the font configuration, which takes a while.
class FontSetup;
std::shared_ptr<const FontSetup> loadFontSetup();
// The one setup of the process, loaded when first asked for.
std::shared_ptr<const FontSetup> sharedFontSetup();

enum class Direction { AUTO, LTR, RTL };  // AUTO: by the first letter with a direction

struct Font {
  std::string family = "sans";
  double pixels = 16;  // the em size, in the target's pixels
  int weight = 400;    // 100 to 900
  bool italic = false;
  std::string language;  // BCP 47, or empty
  bool colour = true;    // false: a face without colour where one has the character, for a caller that only takes a mask
};

// Bytes [from, to) of the text in another weight or slant, as `group`: a number above 0 to draw them by.
struct Span {
  size_t from = 0, to = 0;
  int weight = 400;
  bool italic = false;
  int group = 1;
};

// A face by what any provider can open it from.
struct Face {
  std::string file;
  int index = 0;  // in the file, with a variable font's instance in the high half, as FreeType takes it
  bool embolden = false, slant = false;  // made up where the file has no such face
  bool colour = true;                    // its colour glyphs in their colours (Windows, where a face has both)
  std::string name;                      // its PostScript name, where a face is found by it (macOS, whose files hold many)
  bool operator==(const Face &) const = default;
};

struct Glyph {
  uint32_t id = 0;
  size_t face = 0;  // in Shaped::faces
  int group = 0;
  double x = 0, y = 0;  // from the line's left end and its baseline, y downwards
};

// What one caret step or more goes over: bytes [from, to), at [left, left + width). Several graphemes where a ligature
// joins them.
struct Cluster {
  size_t from = 0, to = 0;
  double left = 0, width = 0;
  bool rtl = false;
  std::vector<size_t> graphemes;  // where each starts, the first at `from`
};

struct Box {
  double left = 0, top = 0, right = 0, bottom = 0;  // as Glyph's x and y
};

struct Shaped {
  double pixels = 0;
  double advance = 0;
  double ascent = 0, descent = 0;  // of the asked-for face, both positive: the same for any text in it
  Box ink;                         // of what is drawn
  int missing = 0;                 // glyphs no font has
  std::vector<Face> faces;
  std::vector<Glyph> glyphs;      // in visual order
  std::vector<Cluster> clusters;  // in the text's order

  // Where a caret before byte `at` stands. Past the end is after the last cluster.
  double caret(size_t at) const;
  // The byte a caret at `x` stands before: of the grapheme edge nearest to it.
  size_t byteAt(double x) const;
};

// Pixels [left, left + width) x [top, top + height) of the target.
struct Coverage {
  int left = 0, top = 0, width = 0, height = 0;
  std::vector<uint8_t> mask;    // linear coverage of the glyphs that take the text's ink, a byte a pixel
  std::vector<uint8_t> colour;  // of colour glyphs, premultiplied sRGB RGBA; empty where there is none
};

class TextProvider {
 public:
  virtual ~TextProvider() = default;
  virtual Shaped shape(std::string_view text, const Font & font, const std::vector<Span> & spans = {},
                       Direction direction = Direction::AUTO) = 0;
  // The line with its left end at x and its baseline at y. A glyph's baseline goes on the nearest whole pixel and its
  // outline is hinted up and down only, so that bars and baselines are sharp; across, it stays where the shaping put it.
  // Of `group` only, when 0 or more (0 is what no span covers).
  virtual Coverage draw(const Shaped & line, double x, double y, int group = -1) = 0;
};

// Null where the font libraries cannot be started.
std::unique_ptr<TextProvider> makeTextProvider(std::shared_ptr<const FontSetup> fonts);
// One on the shared setup for text that canvas set before: null also where the environment says CELLUI_TEXT=canvas.
std::unique_ptr<TextProvider> switchedTextProvider();

}  // namespace cellui::text

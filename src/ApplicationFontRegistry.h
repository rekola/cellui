#pragma once

#include "cellui/ApplicationFonts.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cellui {

struct ApplicationFont {
  std::string path;
  std::vector<CodepointRange> characters;
  std::string family;  // empty on Windows, whose window reads the file itself
  GlyphPlacement placement;
};

// What addApplicationFont() was given, in order. A later font wins over an earlier one.
const std::vector<ApplicationFont> & applicationFonts();

// The application font that draws `cp`, nullptr for none (always on Windows, see above).
const ApplicationFont * applicationFontFor(uint32_t cp);

// The family of the application font that draws `cp`, nullptr for none (always on Windows, see above).
const std::string * applicationFontFamily(uint32_t cp);

// Half the height of a text font's capitals, in em: where CENTERED glyphs have their middles.
inline constexpr float kCapitalMiddle = 0.36f;

// How far above the baseline, in em, the glyph of `cp` is drawn; 0 where its font places it.
float applicationFontRaise(uint32_t cp);

}  // namespace cellui

#pragma once

#include <string>
#include <vector>

namespace cellui {

// Code points `first` to `last`, both included.
struct CodepointRange {
  char32_t first, last;
};

// Where an application font's glyphs go beside text of another font.
enum class GlyphPlacement {
  BASELINE,  // on the text's baseline, as the font draws them
  // Each glyph's ink centred on the middle of the text's capitals: for symbols of a font that places them for another
  // use, as a music font does on a staff.
  CENTERED,
};

// Gives this process a font file and the characters it is for: wherever cellui draws text with fonts of its choosing,
// the file draws those of `characters` that it has, ahead of the font the text asks for and of installed ones, placed as
// `placement` says. A terminal's cells, a line prompt and text in pictures on Windows are drawn with other fonts.
//
// Call it before the Application is made: the registry is read without a lock, and window toolkits read the installed
// fonts once. False where the file cannot be read as a font. The file must stay where it is while the process runs.
bool addApplicationFont(const std::string & path, const std::vector<CodepointRange> & characters,
                        GlyphPlacement placement = GlyphPlacement::BASELINE);

}  // namespace cellui

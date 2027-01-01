#pragma once

#include <string>
#include <vector>

namespace cellui {

// Code points `first` to `last`, both included.
struct CodepointRange {
  char32_t first, last;
};

// Gives this process a font file and the characters it is for: wherever cellui draws text with fonts of its choosing,
// the file draws those of `characters` that it has, ahead of the font the text asks for and of installed ones, on that
// font's baseline. A terminal's cells, a line prompt and text in pictures on Windows are drawn with other fonts.
//
// Call it before the Application is made: the registry is read without a lock, and window toolkits read the installed
// fonts once. False where the file cannot be read as a font. The file must stay where it is while the process runs.
bool addApplicationFont(const std::string & path, const std::vector<CodepointRange> & characters);

}  // namespace cellui

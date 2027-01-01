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
};

// What addApplicationFont() was given, in order. A later font wins over an earlier one.
const std::vector<ApplicationFont> & applicationFonts();

// The family of the application font that draws `cp`, nullptr for none (always on Windows, see above).
const std::string * applicationFontFamily(uint32_t cp);

}  // namespace cellui

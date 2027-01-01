#pragma once

#include "ApplicationFontRegistry.h"

#include "WindowState.h"

#include <dwrite_3.h>

#include <string>
#include <vector>

namespace cellui::win32 {

// The application's font files (ApplicationFonts.h) as DirectWrite knows them: a private collection for each, of the
// font of the file alone. One thread at a time has it, as it has the Painter that holds it.
class ApplicationFontCollections {
 public:
  // Reads the registry. Without Windows 10's font sets there are none.
  void load(IDWriteFactory & factory);
  // Sets the application's fonts over the characters of `layout`, made of `text`, that they are for. True when any is.
  bool apply(IDWriteTextLayout & layout, const std::wstring & text) const;

 private:
  struct Loaded {
    Com<IDWriteFontCollection1> collection;
    Com<IDWriteFont> font;
    std::wstring family;
    std::vector<CodepointRange> characters;
  };
  std::vector<Loaded> fonts_;
};

}  // namespace cellui::win32

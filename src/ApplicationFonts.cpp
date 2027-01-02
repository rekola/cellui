#include "ApplicationFontRegistry.h"

#include <unordered_map>

#if defined(_WIN32)
#include <filesystem>
#elif defined(__APPLE__)
#include <CoreText/CoreText.h>
#else
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <cstring>
#endif

namespace cellui {

namespace {

struct Registry {
  std::vector<ApplicationFont> fonts;
  struct Glyph {
    size_t font;  // index in fonts
    float raise;
  };
  std::unordered_map<uint32_t, Glyph> drawn_by;  // by code point
};

Registry & registry() {
  static Registry r;
  return r;
}

#if !defined(_WIN32)
// Takes in the font: its family and, of the characters asked for, those it has. `middle(cp, em)` says whether it has
// the character, and where the middle of its ink is above the baseline, in em.
template <class Middle>
void add(const std::string & path, const std::vector<CodepointRange> & characters, std::string family, GlyphPlacement placement, Middle middle) {
  Registry & r = registry();
  for (const CodepointRange & range : characters) {
    for (uint32_t cp = range.first; cp <= range.last && cp <= 0x10FFFF; cp++) {
      float at = 0;
      if (middle(cp, at)) r.drawn_by[cp] = {r.fonts.size(), placement == GlyphPlacement::CENTERED ? kCapitalMiddle - at : 0.0f};
    }
  }
  r.fonts.push_back({path, characters, std::move(family), placement});
}
#endif

}  // namespace

const std::vector<ApplicationFont> & applicationFonts() { return registry().fonts; }

const ApplicationFont * applicationFontFor(uint32_t cp) {
  const Registry & r = registry();
  if (r.drawn_by.empty()) return nullptr;
  auto found = r.drawn_by.find(cp);
  return found == r.drawn_by.end() ? nullptr : &r.fonts[found->second.font];
}

const std::string * applicationFontFamily(uint32_t cp) {
  const ApplicationFont * font = applicationFontFor(cp);
  return font ? &font->family : nullptr;
}

float applicationFontRaise(uint32_t cp) {
  const Registry & r = registry();
  auto found = r.drawn_by.find(cp);
  return found == r.drawn_by.end() ? 0.0f : found->second.raise;
}

#if defined(_WIN32)

bool addApplicationFont(const std::string & path, const std::vector<CodepointRange> & characters, GlyphPlacement placement) {
  std::error_code error;
  if (!std::filesystem::is_regular_file(std::filesystem::path(std::u8string(path.begin(), path.end())), error)) return false;
  registry().fonts.push_back({path, characters, {}, placement});
  return true;
}

#elif defined(__APPLE__)

bool addApplicationFont(const std::string & path, const std::vector<CodepointRange> & characters, GlyphPlacement placement) {
  CFURLRef url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(path.c_str()),
                                                         static_cast<CFIndex>(path.size()), false);
  if (!url) return false;
  bool added = false;
  CFArrayRef faces = CTFontManagerCreateFontDescriptorsFromURL(url);
  if (faces && CFArrayGetCount(faces) > 0) {
    // An error here is also "already registered", so the faces read above are what says it is a font.
    CTFontManagerRegisterFontsForURL(url, kCTFontManagerScopeProcess, nullptr);
    CTFontRef font = CTFontCreateWithFontDescriptor(static_cast<CTFontDescriptorRef>(CFArrayGetValueAtIndex(faces, 0)), 1000.0, nullptr);
    CFStringRef name = font ? CTFontCopyFamilyName(font) : nullptr;
    char family[256] = {};
    if (name && CFStringGetCString(name, family, sizeof(family), kCFStringEncodingUTF8)) {
      add(path, characters, family, placement, [&](uint32_t cp, float & middle) {
        UniChar units[2];
        CGGlyph glyphs[2];
        CFIndex count = 1;
        if (cp < 0x10000) {
          units[0] = static_cast<UniChar>(cp);
        } else {
          units[0] = static_cast<UniChar>(0xD800 + ((cp - 0x10000) >> 10));
          units[1] = static_cast<UniChar>(0xDC00 + ((cp - 0x10000) & 0x3FF));
          count = 2;
        }
        if (!CTFontGetGlyphsForCharacters(font, units, glyphs, count) || glyphs[0] == 0) return false;
        const CGRect ink = CTFontGetBoundingRectsForGlyphs(font, kCTFontOrientationHorizontal, glyphs, nullptr, 1);
        middle = static_cast<float>((ink.origin.y + ink.size.height / 2.0) / 1000.0);
        return true;
      });
      added = true;
    }
    if (name) CFRelease(name);
    if (font) CFRelease(font);
  }
  if (faces) CFRelease(faces);
  CFRelease(url);
  return added;
}

#else

bool addApplicationFont(const std::string & path, const std::vector<CodepointRange> & characters, GlyphPlacement placement) {
  const FcChar8 * file = reinterpret_cast<const FcChar8 *>(path.c_str());
  if (!FcInit() || !FcConfigAppFontAddFile(nullptr, file)) return false;
  FcFontSet * fonts = FcConfigGetFonts(nullptr, FcSetApplication);
  for (int i = 0; fonts && i < fonts->nfont; i++) {
    FcChar8 * added = nullptr;
    FcChar8 * family = nullptr;
    FcPattern * font = fonts->fonts[i];
    if (FcPatternGetString(font, FC_FILE, 0, &added) != FcResultMatch || std::strcmp(reinterpret_cast<const char *>(added), path.c_str()) != 0) continue;
    if (FcPatternGetString(font, FC_FAMILY, 0, &family) != FcResultMatch) continue;
    // The glyphs themselves, for which the file has and where their ink is.
    FT_Library library = nullptr;
    FT_Face face = nullptr;
    const bool read = FT_Init_FreeType(&library) == 0 && FT_New_Face(library, path.c_str(), 0, &face) == 0 && face->units_per_EM > 0;
    if (read) {
      add(path, characters, reinterpret_cast<const char *>(family), placement, [&](uint32_t cp, float & middle) {
        const FT_UInt glyph = FT_Get_Char_Index(face, cp);
        if (glyph == 0 || FT_Load_Glyph(face, glyph, FT_LOAD_NO_SCALE) != 0) return false;
        const FT_Glyph_Metrics & metrics = face->glyph->metrics;
        middle = static_cast<float>(metrics.horiBearingY - metrics.height / 2.0) / static_cast<float>(face->units_per_EM);
        return true;
      });
    }
    if (face) FT_Done_Face(face);
    if (library) FT_Done_FreeType(library);
    return read;
  }
  return false;
}

#endif

}  // namespace cellui

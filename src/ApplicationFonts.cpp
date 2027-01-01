#include "ApplicationFontRegistry.h"

#include <unordered_map>

#if defined(_WIN32)
#include <filesystem>
#elif defined(__APPLE__)
#include <CoreText/CoreText.h>
#else
#include <fontconfig/fontconfig.h>
#include <cstring>
#endif

namespace cellui {

namespace {

struct Registry {
  std::vector<ApplicationFont> fonts;
  std::unordered_map<uint32_t, size_t> drawn_by;  // code point to index in fonts
};

Registry & registry() {
  static Registry r;
  return r;
}

#if !defined(_WIN32)
// Takes in the font: its family and, of the characters asked for, those it has.
template <class Has>
void add(const std::string & path, const std::vector<CodepointRange> & characters, std::string family, Has has) {
  Registry & r = registry();
  for (const CodepointRange & range : characters)
    for (uint32_t cp = range.first; cp <= range.last && cp <= 0x10FFFF; cp++)
      if (has(cp)) r.drawn_by[cp] = r.fonts.size();
  r.fonts.push_back({path, characters, std::move(family)});
}
#endif

}  // namespace

const std::vector<ApplicationFont> & applicationFonts() { return registry().fonts; }

const std::string * applicationFontFamily(uint32_t cp) {
  const Registry & r = registry();
  if (r.drawn_by.empty()) return nullptr;
  auto found = r.drawn_by.find(cp);
  return found == r.drawn_by.end() ? nullptr : &r.fonts[found->second].family;
}

#if defined(_WIN32)

bool addApplicationFont(const std::string & path, const std::vector<CodepointRange> & characters) {
  std::error_code error;
  if (!std::filesystem::is_regular_file(std::filesystem::path(std::u8string(path.begin(), path.end())), error)) return false;
  registry().fonts.push_back({path, characters, {}});
  return true;
}

#elif defined(__APPLE__)

bool addApplicationFont(const std::string & path, const std::vector<CodepointRange> & characters) {
  CFURLRef url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(path.c_str()),
                                                         static_cast<CFIndex>(path.size()), false);
  if (!url) return false;
  bool added = false;
  CFArrayRef faces = CTFontManagerCreateFontDescriptorsFromURL(url);
  if (faces && CFArrayGetCount(faces) > 0) {
    // An error here is also "already registered", so the faces read above are what says it is a font.
    CTFontManagerRegisterFontsForURL(url, kCTFontManagerScopeProcess, nullptr);
    CTFontRef font = CTFontCreateWithFontDescriptor(static_cast<CTFontDescriptorRef>(CFArrayGetValueAtIndex(faces, 0)), 12.0, nullptr);
    CFStringRef name = font ? CTFontCopyFamilyName(font) : nullptr;
    char family[256] = {};
    if (name && CFStringGetCString(name, family, sizeof(family), kCFStringEncodingUTF8)) {
      add(path, characters, family, [&](uint32_t cp) {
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
        return CTFontGetGlyphsForCharacters(font, units, glyphs, count) && glyphs[0] != 0;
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

bool addApplicationFont(const std::string & path, const std::vector<CodepointRange> & characters) {
  const FcChar8 * file = reinterpret_cast<const FcChar8 *>(path.c_str());
  if (!FcInit() || !FcConfigAppFontAddFile(nullptr, file)) return false;
  FcFontSet * fonts = FcConfigGetFonts(nullptr, FcSetApplication);
  for (int i = 0; fonts && i < fonts->nfont; i++) {
    FcChar8 * added = nullptr;
    FcChar8 * family = nullptr;
    FcCharSet * set = nullptr;
    FcPattern * font = fonts->fonts[i];
    if (FcPatternGetString(font, FC_FILE, 0, &added) != FcResultMatch || std::strcmp(reinterpret_cast<const char *>(added), path.c_str()) != 0) continue;
    if (FcPatternGetString(font, FC_FAMILY, 0, &family) != FcResultMatch || FcPatternGetCharSet(font, FC_CHARSET, 0, &set) != FcResultMatch) continue;
    add(path, characters, reinterpret_cast<const char *>(family), [&](uint32_t cp) { return FcCharSetHasChar(set, cp) == FcTrue; });
    return true;
  }
  return false;
}

#endif

}  // namespace cellui

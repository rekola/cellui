#pragma once

// Which font draws a character the one asked for lacks. Canvas' text drawing has no fallback of its own, so the
// cells and the runs of text both ask here (fontconfig where there is one; Core Text falls back by itself, and
// Windows has no rasteriser of this kind).

#include <cstdint>
#include <map>
#include <string>

#if !defined(__APPLE__) && !defined(_WIN32)
#include <fontconfig/fontconfig.h>
#endif

namespace cellui {

inline uint32_t firstCodepoint(const std::string & s) {
  if (s.empty()) return 0;
  auto b = [&](size_t i) { return i < s.size() ? static_cast<uint32_t>(static_cast<unsigned char>(s[i])) : 0u; };
  uint32_t c = b(0);
  if (c < 0x80) return c;
  if ((c >> 5) == 6) return ((c & 0x1F) << 6) | (b(1) & 0x3F);
  if ((c >> 4) == 14) return ((c & 0x0F) << 12) | ((b(1) & 0x3F) << 6) | (b(2) & 0x3F);
  return ((c & 0x07) << 18) | ((b(1) & 0x3F) << 12) | ((b(2) & 0x3F) << 6) | (b(3) & 0x3F);
}

#if defined(__APPLE__) || defined(_WIN32)
// Core Text draws a character the font lacks with another font by itself.
class FontFallback {
 public:
  explicit FontFallback(std::string) { }
  const std::string & familyFor(uint32_t) {
    static const std::string kPrimary;
    return kPrimary;
  }
};
#else
// Which font draws a character. The text drawing has no fallback of its own,
// so a character the font asked for lacks (a musical accidental, say) is drawn
// with the best installed font that has it, asked of fontconfig.
class FontFallback {
 public:
  explicit FontFallback(std::string family) : family_(std::move(family)) {
    FcInit();
    primary_ = charsetOf(family_, 0);
  }
  ~FontFallback() {
    if (primary_) FcCharSetDestroy(primary_);
  }
  FontFallback(const FontFallback &) = delete;
  FontFallback & operator=(const FontFallback &) = delete;

  // The family to draw `cp` with: empty for the one asked for.
  const std::string & familyFor(uint32_t cp) {
    static const std::string kPrimary;
    if (cp < 0x80 || !primary_ || FcCharSetHasChar(primary_, cp)) return kPrimary;
    auto found = cache_.find(cp);
    if (found == cache_.end()) found = cache_.emplace(cp, search(cp)).first;
    return found->second;
  }

 private:
  // The best installed font for `family` that has `cp` (any, when 0).
  FcPattern * match(const std::string & family, uint32_t cp) const {
    FcPattern * pattern = FcPatternCreate();
    FcPatternAddString(pattern, FC_FAMILY, reinterpret_cast<const FcChar8 *>(family.c_str()));
    if (cp) {
      FcCharSet * wanted = FcCharSetCreate();
      FcCharSetAddChar(wanted, cp);
      FcPatternAddCharSet(pattern, FC_CHARSET, wanted);
      FcCharSetDestroy(wanted);
    }
    FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
    FcDefaultSubstitute(pattern);
    FcResult result;
    FcPattern * best = FcFontMatch(nullptr, pattern, &result);
    FcPatternDestroy(pattern);
    return best;
  }
  FcCharSet * charsetOf(const std::string & family, uint32_t cp) const {
    FcPattern * best = match(family, cp);
    if (!best) return nullptr;
    FcCharSet * set = nullptr;
    FcCharSet * own = nullptr;
    if (FcPatternGetCharSet(best, FC_CHARSET, 0, &own) == FcResultMatch) set = FcCharSetCopy(own);
    FcPatternDestroy(best);
    return set;
  }
  std::string search(uint32_t cp) const {
    std::string name;
    FcPattern * best = match(family_, cp);
    if (!best) return name;
    FcChar8 * family = nullptr;
    FcCharSet * set = nullptr;
    if (FcPatternGetCharSet(best, FC_CHARSET, 0, &set) == FcResultMatch && FcCharSetHasChar(set, cp) &&
        FcPatternGetString(best, FC_FAMILY, 0, &family) == FcResultMatch)
      name = reinterpret_cast<const char *>(family);
    FcPatternDestroy(best);
    return name;
  }

  std::string family_;
  FcCharSet * primary_ = nullptr;
  std::map<uint32_t, std::string> cache_;
};
#endif

}  // namespace cellui

// Text on macOS with Core Text, which picks faces, orders and shapes, and Core Graphics, which covers the glyphs.

#include "TextProvider.h"

#include "ApplicationFontRegistry.h"
#include "Combine.h"
#include "Utf16.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <utility>

namespace cellui::text {

namespace {

// An object this holds a reference to.
template <class T>
class Ref {
 public:
  Ref() = default;
  explicit Ref(T owned) : value_(owned) {}
  Ref(Ref && other) noexcept : value_(std::exchange(other.value_, nullptr)) {}
  Ref & operator=(Ref && other) noexcept {
    std::swap(value_, other.value_);
    return *this;
  }
  Ref(const Ref &) = delete;
  Ref & operator=(const Ref &) = delete;
  ~Ref() {
    if (value_) CFRelease(value_);
  }
  T get() const { return value_; }
  explicit operator bool() const { return value_ != nullptr; }

 private:
  T value_ = nullptr;
};

// The shear of a made-up italic.
constexpr CGFloat kSlant = 0.2;

// How much wider a made-up bold draws a glyph, in pixels.
double boldBy(double pixels) { return pixels / 24.0; }

std::string utf8Of(CFStringRef string) {
  if (!string) return {};
  std::string out(static_cast<size_t>(CFStringGetMaximumSizeForEncoding(CFStringGetLength(string), kCFStringEncodingUTF8)) + 1, '\0');
  if (!CFStringGetCString(string, out.data(), static_cast<CFIndex>(out.size()), kCFStringEncodingUTF8)) return {};
  out.resize(out.find('\0'));
  return out;
}

Ref<CFStringRef> stringOf(const std::string & utf8) {
  return Ref<CFStringRef>(CFStringCreateWithCString(nullptr, utf8.c_str(), kCFStringEncodingUTF8));
}

Ref<CTFontRef> named(const std::string & name, double pixels) {
  const Ref<CFStringRef> string = stringOf(name);
  return Ref<CTFontRef>(string ? CTFontCreateWithName(string.get(), pixels, nullptr) : nullptr);
}

// The family's face of that weight and slant, as far as it has one: a weight from 600 is its bold.
Ref<CTFontRef> styled(const std::string & family, double pixels, int weight, bool italic) {
  const std::string name = family == "sans" || family == "sans-serif" ? "Helvetica"
                           : family == "monospace"                    ? "Menlo"
                           : family == "serif"                        ? "Times"
                                                                      : family;
  Ref<CTFontRef> font = named(name, pixels);
  const auto bold = static_cast<CTFontSymbolicTraits>(kCTFontTraitBold), slanted = static_cast<CTFontSymbolicTraits>(kCTFontTraitItalic);
  const CTFontSymbolicTraits wanted = (weight >= 600 ? bold : CTFontSymbolicTraits{0}) | (italic ? slanted : CTFontSymbolicTraits{0});
  if (!font || !wanted) return font;
  // Both, else what there is of them: the rest is made up.
  for (const CTFontSymbolicTraits traits : {wanted, static_cast<CTFontSymbolicTraits>(wanted & bold), static_cast<CTFontSymbolicTraits>(wanted & slanted)}) {
    if (!traits) continue;
    if (CTFontRef other = CTFontCreateCopyWithSymbolicTraits(font.get(), pixels, nullptr, traits, traits)) return Ref<CTFontRef>(other);
  }
  return font;
}

bool has(CTFontRef font, const char16_t * units, size_t count) {
  CGGlyph glyphs[2] = {0, 0};
  return CTFontGetGlyphsForCharacters(font, reinterpret_cast<const UniChar *>(units), glyphs, static_cast<CFIndex>(count)) && glyphs[0] != 0;
}

bool coloured(CTFontRef font) { return CTFontGetSymbolicTraits(font) & kCTFontTraitColorGlyphs; }

std::string fileOf(CTFontRef font) {
  const Ref<CFTypeRef> url(CTFontCopyAttribute(font, kCTFontURLAttribute));
  char path[4096];
  if (!url || !CFURLGetFileSystemRepresentation(static_cast<CFURLRef>(url.get()), true, reinterpret_cast<UInt8 *>(path), sizeof(path))) return {};
  return path;
}

}  // namespace

// The fonts the lines of this setup were shaped with, by name: Core Text's objects may be used by any thread, and some
// of its fallback faces cannot be asked for by name again.
class FontSetup {
 public:
  void keep(const std::string & name, CTFontRef font) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    Ref<CTFontRef> & kept = fonts_[name];
    if (!kept) kept = Ref<CTFontRef>(static_cast<CTFontRef>(CFRetain(font)));
  }
  Ref<CTFontRef> at(const std::string & name, double pixels, const CGAffineTransform * matrix) const {
    {
      const std::lock_guard<std::mutex> lock(mutex_);
      const auto found = fonts_.find(name);
      if (found != fonts_.end()) return Ref<CTFontRef>(CTFontCreateCopyWithAttributes(found->second.get(), pixels, matrix, nullptr));
    }
    const Ref<CFStringRef> string = stringOf(name);
    return Ref<CTFontRef>(string ? CTFontCreateWithName(string.get(), pixels, matrix) : nullptr);
  }

 private:
  mutable std::mutex mutex_;
  mutable std::map<std::string, Ref<CTFontRef>> fonts_;
};

std::shared_ptr<const FontSetup> loadFontSetup() { return std::make_shared<const FontSetup>(); }

namespace {

class CoreTextProvider final : public TextProvider {
 public:
  explicit CoreTextProvider(std::shared_ptr<const FontSetup> setup) : setup_(std::move(setup)) {}

  Shaped shape(std::string_view text, const Font & font, const std::vector<Span> & spans, Direction direction) override;
  Coverage draw(const Shaped & line, double x, double y, int group) override;

 private:
  std::shared_ptr<const FontSetup> setup_;
};

Shaped CoreTextProvider::shape(std::string_view text, const Font & font, const std::vector<Span> & spans, Direction direction) {
  Shaped line;
  line.pixels = font.pixels;
  if (!(font.pixels > 0)) return line;

  // The line's height is the asked-for face's, whatever the text is.
  const Ref<CTFontRef> base = styled(font.family, font.pixels, font.weight, font.italic);
  if (!base) return line;
  line.ascent = CTFontGetAscent(base.get());
  line.descent = CTFontGetDescent(base.get());

  const Utf16 code = decode(text);
  if (code.units.empty()) return line;
  const auto units = static_cast<CFIndex>(code.units.size());

  std::vector<int> groups(code.units.size(), 0), weights(code.units.size(), font.weight);
  std::vector<bool> italics(code.units.size(), font.italic);
  for (const Span & s : spans)
    for (size_t u = 0; u < code.units.size(); u++)
      if (code.bytes[u] >= s.from && code.bytes[u] < s.to) groups[u] = s.group, weights[u] = s.weight, italics[u] = s.italic;

  const Ref<CFStringRef> string(CFStringCreateWithCharacters(nullptr, reinterpret_cast<const UniChar *>(code.units.data()), units));
  const Ref<CFMutableAttributedStringRef> attributed(CFAttributedStringCreateMutable(nullptr, 0));
  if (!string || !attributed) return line;
  CFAttributedStringReplaceString(attributed.get(), CFRangeMake(0, 0), string.get());
  auto set = [&](CFRange range, CFStringRef key, CFTypeRef value) { CFAttributedStringSetAttribute(attributed.get(), range, key, value); };
  const CFRange all = CFRangeMake(0, units);
  set(all, kCTFontAttributeName, base.get());

  const bool rtl = direction == Direction::RTL || (direction == Direction::AUTO && rightToLeft(code.points));
  const CTWritingDirection way = rtl ? kCTWritingDirectionRightToLeft : kCTWritingDirectionLeftToRight;
  const CTParagraphStyleSetting setting{kCTParagraphStyleSpecifierBaseWritingDirection, sizeof(way), &way};
  const Ref<CTParagraphStyleRef> paragraph(CTParagraphStyleCreate(&setting, 1));
  set(all, kCTParagraphStyleAttributeName, paragraph.get());
  Ref<CFStringRef> language;
  if (!font.language.empty()) {
    language = stringOf(font.language);
    if (language) set(all, kCTLanguageAttributeName, language.get());
  }

  // A span's units. Ligatures are off where there are spans, so that no glyph is of two groups.
  if (!spans.empty()) {
    const int none = 0;
    const Ref<CFNumberRef> off(CFNumberCreate(nullptr, kCFNumberIntType, &none));
    set(all, kCTLigatureAttributeName, off.get());
    for (size_t u = 0; u < code.units.size(); u++) {
      if (weights[u] == font.weight && italics[u] == font.italic) continue;
      const Ref<CTFontRef> other = styled(font.family, font.pixels, weights[u], italics[u]);
      if (other) set(CFRangeMake(static_cast<CFIndex>(u), 1), kCTFontAttributeName, other.get());
    }
  }

  // The application's fonts over their characters, and for a caller that takes a mask a face of symbols where the
  // asked-for one lacks a character: Core Text's own choice may be the colour one.
  for (size_t u = 0; u < code.units.size();) {
    uint32_t cp = code.units[u];
    size_t count = 1;
    if (cp >= 0xD800 && cp < 0xDC00 && u + 1 < code.units.size()) {
      cp = 0x10000 + ((cp - 0xD800) << 10) + (static_cast<uint32_t>(code.units[u + 1]) - 0xDC00u);
      count = 2;
    }
    const CFRange here = CFRangeMake(static_cast<CFIndex>(u), static_cast<CFIndex>(count));
    if (const ApplicationFont * shipped = applicationFontFor(cp)) {
      const Ref<CTFontRef> own = named(shipped->family, font.pixels);
      if (own) set(here, kCTFontAttributeName, own.get());
    } else if (!font.colour && !has(base.get(), &code.units[u], count)) {
      for (const char * symbols : {"Apple Symbols", "Zapf Dingbats", "Menlo", "Arial Unicode MS"}) {
        const Ref<CTFontRef> other = named(symbols, font.pixels);
        if (!other || !has(other.get(), &code.units[u], count)) continue;
        set(here, kCTFontAttributeName, other.get());
        break;
      }
    }
    u += count;
  }

  const Ref<CTLineRef> set_line(CTLineCreateWithAttributedString(attributed.get()));
  if (!set_line) return line;
  // The runs, in the order they stand.
  const CFArrayRef runs = CTLineGetGlyphRuns(set_line.get());
  bool inked = false;
  for (CFIndex r = 0; r < CFArrayGetCount(runs); r++) {
    const auto run = static_cast<CTRunRef>(CFArrayGetValueAtIndex(runs, r));
    const CFIndex found = CTRunGetGlyphCount(run);
    if (found <= 0) continue;
    const auto n = static_cast<size_t>(found);
    std::vector<CGGlyph> glyphs(n);
    std::vector<CGPoint> positions(n);
    std::vector<CGSize> advances(n);
    std::vector<CFIndex> indices(n);
    const CFRange whole = CFRangeMake(0, 0);
    CTRunGetGlyphs(run, whole, glyphs.data());
    CTRunGetPositions(run, whole, positions.data());
    CTRunGetAdvances(run, whole, advances.data());
    CTRunGetStringIndices(run, whole, indices.data());
    const auto face_font = static_cast<CTFontRef>(CFDictionaryGetValue(CTRunGetAttributes(run), kCTFontAttributeName));
    if (!face_font) continue;
    const Ref<CFStringRef> postscript(CTFontCopyPostScriptName(face_font));
    const std::string name = utf8Of(postscript.get());
    const bool last_resort = name.find("LastResort") != std::string::npos;
    setup_->keep(name, face_font);
    const std::string file = fileOf(face_font);
    const CTFontSymbolicTraits traits = CTFontGetSymbolicTraits(face_font);
    const bool rtl_run = CTRunGetStatus(run) & kCTRunStatusRightToLeft;
    std::vector<CGRect> boxes(n);
    CTFontGetBoundingRectsForGlyphs(face_font, kCTFontOrientationHorizontal, glyphs.data(), boxes.data(), found);

    for (size_t i = 0; i < n; i++) {
      const auto unit = static_cast<size_t>(indices[i]);
      Face face;
      face.file = file;
      face.name = name;
      face.embolden = !coloured(face_font) && weights[unit] >= 600 && !(traits & kCTFontTraitBold);
      face.slant = !coloured(face_font) && italics[unit] && !(traits & kCTFontTraitItalic);
      const auto known = std::find(line.faces.begin(), line.faces.end(), face);
      const auto index = static_cast<size_t>(known - line.faces.begin());
      if (known == line.faces.end()) line.faces.push_back(face);
      const uint32_t cp = code.units[unit];
      const double x = positions[i].x;
      // A symbol font's glyph may be moved off its baseline (GlyphPlacement::CENTERED).
      const double y = -positions[i].y - applicationFontRaise(cp) * font.pixels;
      line.glyphs.push_back({glyphs[i], index, groups[unit], x, y});
      if (last_resort || glyphs[i] == 0) line.missing++;
      line.advance = std::max(line.advance, x + advances[i].width);
      const CGRect & box = boxes[i];
      if (CGRectIsEmpty(box)) continue;
      double left = x + box.origin.x, right = left + box.size.width;
      double top = y - (box.origin.y + box.size.height), bottom = y - box.origin.y;
      if (face.slant) left += std::min(0.0, -bottom) * kSlant, right += std::max(0.0, -top) * kSlant;
      if (face.embolden) {
        const double more = boldBy(font.pixels) / 2.0;
        left -= more, right += more, top -= more, bottom += more;
      }
      if (inked) line.ink = {std::min(line.ink.left, left), std::min(line.ink.top, top), std::max(line.ink.right, right), std::max(line.ink.bottom, bottom)};
      else line.ink = {left, top, right, bottom};
      inked = true;
    }

    // A cluster for each place in the text a glyph of the run starts at, up to the next.
    const CFRange range = CTRunGetStringRange(run);
    std::vector<CFIndex> starts(indices);
    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    starts.push_back(range.location + range.length);
    for (size_t k = 0; k + 1 < starts.size(); k++) {
      double low = 0, high = 0;
      bool first = true;
      for (size_t i = 0; i < n; i++) {
        if (indices[i] != starts[k]) continue;
        const double from = positions[i].x, to = from + advances[i].width;
        low = first ? from : std::min(low, from);
        high = first ? to : std::max(high, to);
        first = false;
      }
      Cluster c;
      c.from = code.bytes[static_cast<size_t>(k == 0 ? range.location : starts[k])];
      c.to = code.bytes[static_cast<size_t>(starts[k + 1])];
      c.left = low, c.width = high - low;
      c.rtl = rtl_run;
      line.clusters.push_back(std::move(c));
    }
  }
  joinGraphemes(line.clusters, code);
  return line;
}

// What is left of a glyph's box once its empty rows and columns are off.
Pixels trimmed(const Pixels & p) {
  const size_t each = p.colour ? 4 : 1;
  int left = p.width, top = p.height, right = 0, bottom = 0;
  for (int y = 0; y < p.height; y++)
    for (int x = 0; x < p.width; x++) {
      if (!p.data[static_cast<size_t>(y * p.width + x) * each + each - 1]) continue;
      left = std::min(left, x), right = std::max(right, x + 1);
      top = std::min(top, y), bottom = std::max(bottom, y + 1);
    }
  Pixels out{p.left, p.top, 0, 0, p.colour, {}};
  if (right <= left) return out;
  out.left += left, out.top += top;
  out.width = right - left, out.height = bottom - top;
  for (int y = top; y < bottom; y++) {
    const auto from = p.data.begin() + static_cast<long>(static_cast<size_t>(y * p.width + left) * each);
    out.data.insert(out.data.end(), from, from + static_cast<long>(static_cast<size_t>(out.width) * each));
  }
  return out;
}

Coverage CoreTextProvider::draw(const Shaped & line, double x, double y, int group) {
  std::vector<Pixels> glyphs;
  const Ref<CGColorSpaceRef> srgb(CGColorSpaceCreateWithName(kCGColorSpaceSRGB));
  for (const Glyph & g : line.glyphs) {
    if (group >= 0 && g.group != group) continue;
    const Face & face = line.faces[g.face];
    const CGAffineTransform slant{1, 0, kSlant, 1, 0, 0};
    const Ref<CTFontRef> font = setup_->at(face.name, line.pixels, face.slant ? &slant : nullptr);
    if (!font) continue;
    const CGGlyph id = static_cast<CGGlyph>(g.id);
    CGRect box;
    CTFontGetBoundingRectsForGlyphs(font.get(), kCTFontOrientationHorizontal, &id, &box, 1);
    if (CGRectIsEmpty(box)) continue;
    const double left = x + g.x, base = std::floor(y + g.y + 0.5);
    const double col = std::floor(left), fraction = left - col;
    // The box in pixels from the glyph's column and baseline, y down, with room for the antialiasing and a made-up bold.
    const double room = 2.0 + (face.embolden ? boldBy(line.pixels) : 0.0);
    const int from_x = static_cast<int>(std::floor(fraction + box.origin.x - room));
    const int to_x = static_cast<int>(std::ceil(fraction + box.origin.x + box.size.width + room));
    const int from_y = static_cast<int>(std::floor(-(box.origin.y + box.size.height) - room));
    const int to_y = static_cast<int>(std::ceil(-box.origin.y + room));
    const bool colour = coloured(font.get());
    Pixels p{static_cast<int>(col) + from_x, static_cast<int>(base) + from_y, to_x - from_x, to_y - from_y, colour, {}};
    const auto width = static_cast<size_t>(p.width), height = static_cast<size_t>(p.height), each = static_cast<size_t>(colour ? 4 : 1);
    p.data.assign(width * height * each, 0);
    const Ref<CGContextRef> context(
        colour ? CGBitmapContextCreate(p.data.data(), width, height, 8, width * 4, srgb.get(),
                                       static_cast<uint32_t>(kCGImageAlphaPremultipliedLast) | static_cast<uint32_t>(kCGBitmapByteOrder32Big))
               : CGBitmapContextCreate(p.data.data(), width, height, 8, width, nullptr, static_cast<uint32_t>(kCGImageAlphaOnly)));
    if (!context) continue;
    CGContextSetShouldAntialias(context.get(), true);
    CGContextSetShouldSmoothFonts(context.get(), false);
    CGContextSetAllowsFontSubpixelPositioning(context.get(), true);
    CGContextSetShouldSubpixelPositionFonts(context.get(), true);
    CGContextSetAllowsFontSubpixelQuantization(context.get(), false);
    CGContextSetShouldSubpixelQuantizeFonts(context.get(), false);
    if (face.embolden) {
      CGContextSetLineWidth(context.get(), boldBy(line.pixels));
      CGContextSetTextDrawingMode(context.get(), kCGTextFillStroke);
    }
    // Core Graphics counts up from the bottom row; the first row of the bytes is the top one.
    const CGPoint at{fraction - from_x, static_cast<CGFloat>(to_y)};
    CTFontDrawGlyphs(font.get(), &id, &at, 1, context.get());
    CGContextFlush(context.get());
    Pixels inked = trimmed(p);
    if (inked.width > 0) glyphs.push_back(std::move(inked));
  }
  return combine(glyphs);
}

}  // namespace

std::unique_ptr<TextProvider> makeTextProvider(std::shared_ptr<const FontSetup> fonts) {
  if (!fonts) return nullptr;
  return std::make_unique<CoreTextProvider>(std::move(fonts));
}

}  // namespace cellui::text

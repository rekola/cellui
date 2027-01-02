// Text on Windows with DirectWrite: its layout shapes, orders and picks faces, and its glyph run analysis covers.

#include "TextProvider.h"

#include "ApplicationFontRegistry.h"
#include "Combine.h"
#include "win32/ApplicationFontCollections.h"

#include <utf8proc.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace cellui::text {

namespace {

using win32::Com;
using win32::narrow;
using win32::widen;

// A box too wide to wrap in: a line is set in one.
constexpr float kRoom = 1.0e7f;

// The line as UTF-16, with the byte each unit's code point starts at, and the text's size after the last.
struct Code {
  std::wstring units;
  std::vector<size_t> bytes;
  std::vector<uint32_t> points;  // of the code points
  std::vector<size_t> starts;    // the byte of each
};

// A byte that is no UTF-8 is one U+FFFD; a control character is a space.
Code decode(std::string_view text) {
  Code code;
  for (size_t i = 0; i < text.size();) {
    utf8proc_int32_t c = 0;
    auto n = utf8proc_iterate(reinterpret_cast<const utf8proc_uint8_t *>(text.data()) + i, static_cast<utf8proc_ssize_t>(text.size() - i), &c);
    if (n <= 0) {
      c = 0xFFFD;
      n = 1;
    }
    if (c < 0x20 || c == 0x7F) c = 0x20;
    code.points.push_back(static_cast<uint32_t>(c));
    code.starts.push_back(i);
    if (c >= 0x10000) {
      code.units.push_back(static_cast<wchar_t>(0xD800 + ((c - 0x10000) >> 10)));
      code.units.push_back(static_cast<wchar_t>(0xDC00 + ((c - 0x10000) & 0x3FF)));
      code.bytes.insert(code.bytes.end(), 2, i);
    } else {
      code.units.push_back(static_cast<wchar_t>(c));
      code.bytes.push_back(i);
    }
    i += static_cast<size_t>(n);
  }
  code.bytes.push_back(text.size());
  return code;
}

bool rightToLeft(const std::vector<uint32_t> & points) {
  for (const uint32_t c : points) {
    const auto direction = utf8proc_get_property(static_cast<utf8proc_int32_t>(c))->bidi_class;
    if (direction == UTF8PROC_BIDI_CLASS_L) return false;
    if (direction == UTF8PROC_BIDI_CLASS_R || direction == UTF8PROC_BIDI_CLASS_AL) return true;
  }
  return false;
}

// One of the layout's glyph runs, kept after the callback that gave it.
struct Run {
  Com<IDWriteFontFace> face;
  float x = 0, y = 0;  // of the baseline's origin: the right end of a run that reads leftwards
  std::vector<UINT16> glyphs;
  std::vector<float> advances;
  std::vector<DWRITE_GLYPH_OFFSET> offsets;
  std::vector<UINT16> clusters;  // for each unit of the run's text, its first glyph
  UINT32 text = 0;               // the run's first unit
  bool rtl = false;
};

// What a layout draws to: it keeps the runs and nothing else. It lives on the stack of the call, so it counts no
// references.
// COM's interfaces have no virtual destructor, and nothing deletes one of these through them.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
class Collector final : public IDWriteTextRenderer {
 public:
  std::vector<Run> runs;

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void ** out) override {
    if (id == __uuidof(IUnknown) || id == __uuidof(IDWritePixelSnapping) || id == __uuidof(IDWriteTextRenderer)) {
      *out = this;
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
  ULONG STDMETHODCALLTYPE Release() override { return 1; }
  HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void *, BOOL * disabled) override {
    *disabled = TRUE;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetCurrentTransform(void *, DWRITE_MATRIX * transform) override {
    *transform = DWRITE_MATRIX{1, 0, 0, 1, 0, 0};
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void *, FLOAT * pixels) override {
    *pixels = 1.0f;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE DrawGlyphRun(void *, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE, const DWRITE_GLYPH_RUN * glyphs,
                                         const DWRITE_GLYPH_RUN_DESCRIPTION * description, IUnknown *) override {
    Run run;
    glyphs->fontFace->AddRef();
    *run.face.put() = glyphs->fontFace;
    run.x = x, run.y = y;
    run.glyphs.assign(glyphs->glyphIndices, glyphs->glyphIndices + glyphs->glyphCount);
    run.advances.assign(glyphs->glyphAdvances, glyphs->glyphAdvances + glyphs->glyphCount);
    if (glyphs->glyphOffsets) run.offsets.assign(glyphs->glyphOffsets, glyphs->glyphOffsets + glyphs->glyphCount);
    else run.offsets.assign(glyphs->glyphCount, DWRITE_GLYPH_OFFSET{});
    run.clusters.assign(description->clusterMap, description->clusterMap + description->stringLength);
    run.text = description->textPosition;
    run.rtl = glyphs->bidiLevel & 1;
    runs.push_back(std::move(run));
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE DrawUnderline(void *, FLOAT, FLOAT, const DWRITE_UNDERLINE *, IUnknown *) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE DrawStrikethrough(void *, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH *, IUnknown *) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE DrawInlineObject(void *, FLOAT, FLOAT, IDWriteInlineObject *, BOOL, BOOL, IUnknown *) override { return S_OK; }
};
#pragma GCC diagnostic pop

}  // namespace

class FontSetup {
 public:
  FontSetup() {
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown **>(shared.put()))) ||
        FAILED(shared->QueryInterface(__uuidof(IDWriteFactory2), reinterpret_cast<void **>(factory.put()))))
      return;
    factory->GetSystemFontCollection(fonts.put(), FALSE);
  }
  Com<IDWriteFactory> shared;
  Com<IDWriteFactory2> factory;  // null where there is no DirectWrite to shape with
  Com<IDWriteFontCollection> fonts;
};

std::shared_ptr<const FontSetup> loadFontSetup() { return std::make_shared<const FontSetup>(); }

namespace {

class DirectWriteProvider final : public TextProvider {
 public:
  explicit DirectWriteProvider(std::shared_ptr<const FontSetup> setup) : setup_(std::move(setup)) {}

  Shaped shape(std::string_view text, const Font & font, const std::vector<Span> & spans, Direction direction) override;
  Coverage draw(const Shaped & line, double x, double y, int group) override;

 private:
  // The installed family that stands for `family`, and its face of that weight and slant.
  std::wstring familyOf(const std::string & family, int weight, bool italic, Com<IDWriteFont> & face) const;
  // Where a face comes from, so that any provider can open it; kept open for this one.
  Face describe(IDWriteFontFace & face);
  IDWriteFontFace * open(const Face & face);
  void rasterise(const DWRITE_GLYPH_RUN & run, double x, double y, std::vector<Pixels> & out) const;

  std::shared_ptr<const FontSetup> setup_;
  win32::ApplicationFontCollections application_;
  size_t registered_ = 0;  // the application's fonts when application_ read them: they are only added to
  std::map<std::pair<std::string, int>, Com<IDWriteFontFace>> open_;  // by file, and index and simulations
};

int faceKey(const Face & face) { return face.index * 4 + (face.embolden ? 1 : 0) + (face.slant ? 2 : 0); }

std::wstring DirectWriteProvider::familyOf(const std::string & family, int weight, bool italic, Com<IDWriteFont> & face) const {
  std::wstring name = family == "sans" || family == "sans-serif" ? L"Segoe UI"
                      : family == "monospace"                    ? L"Consolas"
                      : family == "serif"                        ? L"Times New Roman"
                                                                 : widen(family);
  UINT32 at = 0;
  BOOL found = FALSE;
  for (const wchar_t * other : {static_cast<const wchar_t *>(nullptr), L"Segoe UI", L"Arial", L"Tahoma"}) {
    if (other) name = other;
    if (SUCCEEDED(setup_->fonts->FindFamilyName(name.c_str(), &at, &found)) && found) break;
  }
  if (!found) at = 0;
  Com<IDWriteFontFamily> installed;
  if (SUCCEEDED(setup_->fonts->GetFontFamily(at, installed.put())))
    installed->GetFirstMatchingFont(static_cast<DWRITE_FONT_WEIGHT>(weight), DWRITE_FONT_STRETCH_NORMAL,
                                    italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, face.put());
  return name;
}

Face DirectWriteProvider::describe(IDWriteFontFace & face) {
  Face out;
  UINT32 count = 1;
  IDWriteFontFile * file = nullptr;
  // A face of more than one file (Type 1) takes none here, and is left without a name.
  if (SUCCEEDED(face.GetFiles(&count, &file)) && file) {
    const void * key = nullptr;
    UINT32 size = 0, length = 0;
    Com<IDWriteFontFileLoader> loader;
    Com<IDWriteLocalFontFileLoader> local;
    if (SUCCEEDED(file->GetReferenceKey(&key, &size)) && SUCCEEDED(file->GetLoader(loader.put())) &&
        SUCCEEDED(loader->QueryInterface(__uuidof(IDWriteLocalFontFileLoader), reinterpret_cast<void **>(local.put()))) &&
        SUCCEEDED(local->GetFilePathLengthFromKey(key, size, &length))) {
      std::wstring path(length + 1, L'\0');
      if (SUCCEEDED(local->GetFilePathFromKey(key, size, path.data(), length + 1))) out.file = narrow(path.data(), static_cast<int>(length));
    }
    file->Release();
  }
  out.index = static_cast<int>(face.GetIndex());
  const auto made = face.GetSimulations();
  out.embolden = made & DWRITE_FONT_SIMULATIONS_BOLD;
  out.slant = made & DWRITE_FONT_SIMULATIONS_OBLIQUE;
  Com<IDWriteFontFace> & kept = open_[{out.file, faceKey(out)}];
  if (!kept) {
    face.AddRef();
    *kept.put() = &face;
  }
  return out;
}

IDWriteFontFace * DirectWriteProvider::open(const Face & face) {
  auto [it, fresh] = open_.try_emplace({face.file, faceKey(face)});
  if (fresh) {
    Com<IDWriteFontFile> file;
    BOOL supported = FALSE;
    DWRITE_FONT_FILE_TYPE type;
    DWRITE_FONT_FACE_TYPE kind;
    UINT32 faces = 0;
    if (SUCCEEDED(setup_->factory->CreateFontFileReference(widen(face.file).c_str(), nullptr, file.put())) &&
        SUCCEEDED(file->Analyze(&supported, &type, &kind, &faces)) && supported) {
      IDWriteFontFile * files[] = {file.get()};
      const auto made = static_cast<DWRITE_FONT_SIMULATIONS>((face.embolden ? DWRITE_FONT_SIMULATIONS_BOLD : 0) |
                                                             (face.slant ? DWRITE_FONT_SIMULATIONS_OBLIQUE : 0));
      setup_->factory->CreateFontFace(kind, 1, files, static_cast<UINT32>(face.index), made, it->second.put());
    }
  }
  return it->second.get();
}

Shaped DirectWriteProvider::shape(std::string_view text, const Font & font, const std::vector<Span> & spans, Direction direction) {
  Shaped line;
  line.pixels = font.pixels;
  if (!(font.pixels > 0)) return line;
  const auto pixels = static_cast<float>(font.pixels);

  // The line's height is the asked-for face's, whatever the text is.
  Com<IDWriteFont> primary;
  const std::wstring family = familyOf(font.family, font.weight, font.italic, primary);
  if (primary) {
    DWRITE_FONT_METRICS metrics;
    primary->GetMetrics(&metrics);
    line.ascent = metrics.ascent * font.pixels / metrics.designUnitsPerEm;
    line.descent = metrics.descent * font.pixels / metrics.designUnitsPerEm;
  }

  const Code code = decode(text);
  if (code.units.empty()) return line;
  const auto units = static_cast<UINT32>(code.units.size());

  Com<IDWriteTextFormat> format;
  const std::wstring language = widen(font.language);
  if (FAILED(setup_->factory->CreateTextFormat(family.c_str(), nullptr, static_cast<DWRITE_FONT_WEIGHT>(font.weight),
                                               font.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                                               DWRITE_FONT_STRETCH_NORMAL, pixels, language.c_str(), format.put())))
    return line;
  format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  const bool rtl = direction == Direction::RTL || (direction == Direction::AUTO && rightToLeft(code.points));
  format->SetReadingDirection(rtl ? DWRITE_READING_DIRECTION_RIGHT_TO_LEFT : DWRITE_READING_DIRECTION_LEFT_TO_RIGHT);
  Com<IDWriteTextLayout> layout;
  if (FAILED(setup_->factory->CreateTextLayout(code.units.data(), units, format.get(), kRoom, kRoom, layout.put()))) return line;
  if (applicationFonts().size() != registered_) {
    application_.load(*setup_->factory.get());
    registered_ = applicationFonts().size();
  }
  application_.apply(*layout.get(), code.units);

  // A span's units. Ligatures are off where there are spans, so that no glyph is of two groups.
  std::vector<int> groups(units, 0);
  for (const Span & s : spans) {
    UINT32 from = 0, to = 0;
    while (from < units && code.bytes[from] < s.from) from++;
    for (to = from; to < units && code.bytes[to] < s.to; to++) groups[to] = s.group;
    if (from == to) continue;
    const DWRITE_TEXT_RANGE range{from, to - from};
    layout->SetFontWeight(static_cast<DWRITE_FONT_WEIGHT>(s.weight), range);
    layout->SetFontStyle(s.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, range);
  }
  if (!spans.empty()) {
    Com<IDWriteTypography> typography;
    if (SUCCEEDED(setup_->factory->CreateTypography(typography.put()))) {
      typography->AddFontFeature({DWRITE_FONT_FEATURE_TAG_STANDARD_LIGATURES, 0});
      layout->SetTypography(typography.get(), {0, units});
    }
  }

  // Wide enough to set the line in, then made as narrow as the line: a right-to-left one is set from the box's right end,
  // and a float that far out has no fractions left.
  DWRITE_TEXT_METRICS whole;
  if (FAILED(layout->GetMetrics(&whole)) || FAILED(layout->SetMaxWidth(std::ceil(whole.widthIncludingTrailingWhitespace) + 1.0f))) return line;
  Collector collected;
  if (FAILED(layout->Draw(nullptr, &collected, 0.0f, 0.0f))) return line;
  DWRITE_LINE_METRICS first;
  UINT32 lines = 0;
  if (FAILED(layout->GetMetrics(&whole)) || FAILED(layout->GetLineMetrics(&first, 1, &lines))) return line;
  const double baseline = whole.top + first.baseline;

  // Runs come in the text's order; glyphs are wanted in the order they stand.
  auto leftEnd = [](const Run & r) { return r.rtl ? r.x - std::accumulate(r.advances.begin(), r.advances.end(), 0.0f) : r.x; };
  std::stable_sort(collected.runs.begin(), collected.runs.end(), [&](const Run & a, const Run & b) { return leftEnd(a) < leftEnd(b); });

  const double left = collected.runs.empty() ? 0.0 : leftEnd(collected.runs.front());

  bool inked = false;
  for (Run & run : collected.runs) {
    const Face face = describe(*run.face.get());
    Face shown = face;
    shown.colour = font.colour;
    const auto known = std::find(line.faces.begin(), line.faces.end(), shown);
    const auto index = static_cast<size_t>(known - line.faces.begin());
    if (known == line.faces.end()) line.faces.push_back(shown);

    DWRITE_FONT_METRICS design;
    run.face->GetMetrics(&design);
    const double unit = font.pixels / design.designUnitsPerEm;
    std::vector<DWRITE_GLYPH_METRICS> boxes(run.glyphs.size());
    if (FAILED(run.face->GetDesignGlyphMetrics(run.glyphs.data(), static_cast<UINT32>(run.glyphs.size()), boxes.data(), FALSE)))
      boxes.assign(run.glyphs.size(), DWRITE_GLYPH_METRICS{});

    // Each glyph's stretch of the pen, and its cluster: the units of the run that start with it or before it.
    std::vector<double> from(run.glyphs.size()), to(run.glyphs.size());
    std::vector<int> group(run.glyphs.size(), 0);
    double pen = run.x - left;
    for (size_t i = 0; i < run.glyphs.size(); i++) {
      from[i] = run.rtl ? pen - run.advances[i] : pen;
      to[i] = from[i] + run.advances[i];
      pen += run.rtl ? -run.advances[i] : run.advances[i];
    }
    for (size_t u = 0; u < run.clusters.size();) {
      size_t v = u + 1;
      while (v < run.clusters.size() && run.clusters[v] == run.clusters[u]) v++;
      const size_t glyph = run.clusters[u];
      const size_t after = v < run.clusters.size() ? run.clusters[v] : run.glyphs.size();
      Cluster c;
      c.from = code.bytes[run.text + u];
      c.to = code.bytes[run.text + v];
      c.rtl = run.rtl;
      double low = 0, high = 0;
      for (size_t g = glyph; g < after; g++) {
        low = g == glyph ? from[g] : std::min(low, from[g]);
        high = g == glyph ? to[g] : std::max(high, to[g]);
        group[g] = groups[run.text + u];
      }
      c.left = low, c.width = high - low;
      line.clusters.push_back(std::move(c));
      u = v;
    }

    for (size_t k = 0; k < run.glyphs.size(); k++) {
      const size_t i = run.rtl ? run.glyphs.size() - 1 - k : k;
      const DWRITE_GLYPH_OFFSET & offset = run.offsets[i];
      const double x = from[i] + (run.rtl ? -offset.advanceOffset : offset.advanceOffset);
      const double y = run.y - baseline - offset.ascenderOffset;
      line.glyphs.push_back({run.glyphs[i], index, group[i], x, y});
      if (run.glyphs[i] == 0) line.missing++;
      line.advance += run.advances[i];
      const DWRITE_GLYPH_METRICS & m = boxes[i];
      const double l = x + m.leftSideBearing * unit;
      const double r = x + (static_cast<double>(m.advanceWidth) - m.rightSideBearing) * unit;
      const double t = y - (static_cast<double>(m.verticalOriginY) - m.topSideBearing) * unit;
      const double b = y - (static_cast<double>(m.verticalOriginY) + m.bottomSideBearing - static_cast<double>(m.advanceHeight)) * unit;
      if (!(r > l && b > t)) continue;
      if (inked) line.ink = {std::min(line.ink.left, l), std::min(line.ink.top, t), std::max(line.ink.right, r), std::max(line.ink.bottom, b)};
      else line.ink = {l, t, r, b};
      inked = true;
    }
  }

  // The clusters in the text's order, those inside a grapheme joined to it.
  std::stable_sort(line.clusters.begin(), line.clusters.end(), [](const Cluster & a, const Cluster & b) { return a.from < b.from; });
  std::vector<size_t> graphemes;
  utf8proc_int32_t state = 0;
  for (size_t i = 0; i < code.points.size(); i++)
    if (i == 0 || utf8proc_grapheme_break_stateful(static_cast<utf8proc_int32_t>(code.points[i - 1]),
                                                   static_cast<utf8proc_int32_t>(code.points[i]), &state))
      graphemes.push_back(code.starts[i]);
  std::vector<Cluster> joined;
  for (Cluster & c : line.clusters) {
    if (!joined.empty() && !std::binary_search(graphemes.begin(), graphemes.end(), c.from)) {
      Cluster & last = joined.back();
      const double right = std::max(last.left + last.width, c.left + c.width);
      last.left = std::min(last.left, c.left);
      last.width = right - last.left;
      last.to = c.to;
    } else {
      joined.push_back(std::move(c));
    }
  }
  for (Cluster & c : joined)
    for (const size_t at : graphemes)
      if (at >= c.from && at < c.to) c.graphemes.push_back(at);
  line.clusters = std::move(joined);
  return line;
}

// The coverage of a run of one glyph with its baseline's left end at (x, y): antialiased both ways in grey, and hinted
// only up and down.
void DirectWriteProvider::rasterise(const DWRITE_GLYPH_RUN & run, double x, double y, std::vector<Pixels> & out) const {
  Com<IDWriteGlyphRunAnalysis> analysis;
  if (FAILED(setup_->factory->CreateGlyphRunAnalysis(&run, nullptr, DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC, DWRITE_MEASURING_MODE_NATURAL,
                                                     DWRITE_GRID_FIT_MODE_ENABLED, DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE,
                                                     static_cast<float>(x), static_cast<float>(y), analysis.put())))
    return;
  RECT box{};
  if (FAILED(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &box)) || box.right <= box.left || box.bottom <= box.top) return;
  Pixels p{box.left, box.top, box.right - box.left, box.bottom - box.top, false, {}};
  p.data.resize(static_cast<size_t>(p.width) * static_cast<size_t>(p.height));
  if (FAILED(analysis->CreateAlphaTexture(DWRITE_TEXTURE_ALIASED_1x1, &box, p.data.data(), static_cast<UINT32>(p.data.size())))) return;
  out.push_back(std::move(p));
}

Coverage DirectWriteProvider::draw(const Shaped & line, double x, double y, int group) {
  std::vector<Pixels> glyphs;
  for (const Glyph & g : line.glyphs) {
    if (group >= 0 && g.group != group) continue;
    const Face & face = line.faces[g.face];
    IDWriteFontFace * opened = open(face);
    if (!opened) continue;
    const auto id = static_cast<UINT16>(g.id);
    const float advance = 0;
    const DWRITE_GLYPH_OFFSET offset{};
    const DWRITE_GLYPH_RUN run{opened, static_cast<float>(line.pixels), 1, &id, &advance, &offset, FALSE, 0};
    const double left = x + g.x, base = std::floor(y + g.y + 0.5);

    Com<IDWriteColorGlyphRunEnumerator> layers;
    if (!face.colour || FAILED(setup_->factory->TranslateColorGlyphRun(static_cast<float>(left), static_cast<float>(base), &run, nullptr,
                                                                       DWRITE_MEASURING_MODE_NATURAL, nullptr, 0, layers.put()))) {
      rasterise(run, left, base, glyphs);
      continue;
    }
    // A colour glyph: its layers, each in its own colour, over one another. A layer in the text's ink is left to the mask.
    std::vector<Pixels> coloured;
    for (BOOL more = FALSE; SUCCEEDED(layers->MoveNext(&more)) && more;) {
      const DWRITE_COLOR_GLYPH_RUN * layer = nullptr;
      if (FAILED(layers->GetCurrentRun(&layer))) break;
      std::vector<Pixels> covered;
      rasterise(layer->glyphRun, layer->baselineOriginX, layer->baselineOriginY, covered);
      if (covered.empty()) continue;
      if (layer->paletteIndex == 0xFFFF) {
        glyphs.push_back(std::move(covered.front()));
        continue;
      }
      const Pixels & c = covered.front();
      Pixels rgba{c.left, c.top, c.width, c.height, true, std::vector<uint8_t>(c.data.size() * 4)};
      const float colour[4] = {layer->runColor.r, layer->runColor.g, layer->runColor.b, layer->runColor.a};
      for (size_t i = 0; i < c.data.size(); i++) {
        const float alpha = static_cast<float>(c.data[i]) * std::clamp(colour[3], 0.0f, 1.0f);
        for (size_t k = 0; k < 3; k++) rgba.data[i * 4 + k] = static_cast<uint8_t>(std::lround(alpha * std::clamp(colour[k], 0.0f, 1.0f)));
        rgba.data[i * 4 + 3] = static_cast<uint8_t>(std::lround(alpha));
      }
      coloured.push_back(std::move(rgba));
    }
    if (coloured.empty()) continue;
    Coverage one = combine(coloured);
    glyphs.push_back({one.left, one.top, one.width, one.height, true, std::move(one.colour)});
  }
  return combine(glyphs);
}

}  // namespace

std::unique_ptr<TextProvider> makeTextProvider(std::shared_ptr<const FontSetup> fonts) {
  if (!fonts || !fonts->factory || !fonts->fonts) return nullptr;
  return std::make_unique<DirectWriteProvider>(std::move(fonts));
}

}  // namespace cellui::text

// Before the Windows headers, whose DIFFERENCE macro would break the names in it.
#include "TextParts.h"

#include "TextFormats.h"

#include "TextMargin.h"

#include <algorithm>
#include <utility>

namespace cellui::win32 {

TextFormats::TextFormats(const std::string & font, double points, UINT dpi) : font_(font), points_(points), dpi_(dpi) {
  if (createTextFactory(factory_)) application_fonts_.load(*factory_.get());
}

void TextFormats::setDpi(UINT dpi) {
  if (dpi != std::exchange(dpi_, dpi)) formats_.clear();
}

IDWriteTextFormat * TextFormats::format(TextFont font, int weight, bool italic, double scale) {
  if (!factory_) return nullptr;
  const bool proportional = font == TextFont::PROPORTIONAL;
  Com<IDWriteTextFormat> & slot = formats_[{(weight * 2 + (italic ? 1 : 0)) * 2 + (proportional ? 1 : 0), scale}];
  if (!slot) {
    const std::wstring family = proportional ? std::wstring(L"Segoe UI") : widen(font_);
    factory_->CreateTextFormat(family.c_str(), nullptr, static_cast<DWRITE_FONT_WEIGHT>(weight), italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                               DWRITE_FONT_STRETCH_NORMAL, static_cast<float>(fontPixels(points_, dpi_) * scale), L"", slot.put());
    if (slot) slot->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  }
  return slot.get();
}

bool TextFormats::layout(const std::string & text, IDWriteTextFormat * format, float width, float height, Com<IDWriteTextLayout> & layout) const {
  const std::wstring wide = widen(text);
  if (FAILED(factory_->CreateTextLayout(wide.c_str(), static_cast<UINT32>(wide.size()), format, width, height, layout.put()))) return false;
  applyApplicationFonts(*layout.get(), wide);
  return true;
}

double TextFormats::width(IDWriteTextLayout & layout) {
  DWRITE_TEXT_METRICS metrics;
  return SUCCEEDED(layout.GetMetrics(&metrics)) ? static_cast<double>(metrics.widthIncludingTrailingWhitespace) : 0.0;
}

namespace {

class DirectWriteMeasure : public TextMeasure {
 public:
  DirectWriteMeasure(const std::string & font, double points, UINT dpi, int cell_w)
      : formats_(font, points, dpi), cell_w_(std::max(cell_w, 1)), margin_(textMargin(dpi / 96.0)) { }
  double width(const std::string & text, const TextFace & face) override {
    TextStyle style;
    style.face = face;
    return width(text, style, TextEmphasis{}, 1.0);
  }
  double width(const std::string & text, const TextStyle & style, const TextEmphasis & emphasis, double font_scale) override {
    if (text.empty()) return 0.0;
    const TextRun run = textRunOf(text, style, emphasis);
    IDWriteTextFormat * format = formats_.format(font_scale > 1.0 ? style.font : TextFont::PROPORTIONAL, run.weight, run.italic, font_scale);
    Com<IDWriteTextLayout> layout;
    if (!format || !formats_.layout(text, format, 0.0f, 0.0f, layout)) return TextMeasure::width(text, style.face);
    auto utf16_at = [&](size_t byte) { return static_cast<UINT32>(widen(text.substr(0, byte)).size()); };
    for (const TextPart & p : textParts(run, text)) {
      const DWRITE_TEXT_RANGE range{ utf16_at(p.from), utf16_at(p.to) - utf16_at(p.from) };
      if (p.weight != run.weight) layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, range);
      if (p.italic != run.italic) layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, range);
    }
    const double pixels = TextFormats::width(*layout.get());
    return pixels > 0 ? (pixels + margin_) / cell_w_ : 0.0;
  }

 private:
  TextFormats formats_;
  int cell_w_;
  double margin_;
};

}  // namespace

std::unique_ptr<TextMeasure> textFormatsMeasure(const std::string & font, double points, UINT dpi, int cell_w) {
  return std::make_unique<DirectWriteMeasure>(font, points, dpi, cell_w);
}

}  // namespace cellui::win32

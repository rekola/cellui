#pragma once

#include <cellui/TextMeasure.h>

#include "ApplicationFontCollections.h"
#include "WindowState.h"

#include <map>
#include <memory>
#include <string>

namespace cellui::win32 {

// The DirectWrite formats of one font size: of the font of the cells, and of the system's proportional one. One thread uses
// it, and measuring and drawing each have their own, so that they agree without waiting for each other.
class TextFormats {
 public:
  // `font` is the cells'. False from valid() without DirectWrite or that font.
  TextFormats(const std::string & font, double points, UINT dpi);
  bool valid() { return format(TextFont::MONOSPACE, kWeightNormal, false) != nullptr; }
  void setDpi(UINT dpi);

  IDWriteFactory * factory() const { return factory_.get(); }
  // Made on first use; nullptr where it cannot be. `scale` is a run's font scale.
  IDWriteTextFormat * format(TextFont font, int weight, bool italic, double scale = 1.0);
  // The size of the formats in pixels.
  float size() const { return fontPixels(points_, dpi_); }
  // The application's fonts over the characters of `layout`, made of `text`. True when any.
  bool applyApplicationFonts(IDWriteTextLayout & layout, const std::wstring & text) const { return application_fonts_.apply(layout, text); }
  // `text` in one line, in a box of these pixels, the application's fonts on their characters.
  bool layout(const std::string & text, IDWriteTextFormat * format, float width, float height, Com<IDWriteTextLayout> & layout) const;
  // How wide a layout's text is set, whatever its box: what the margin and the alignment go by.
  static double width(IDWriteTextLayout & layout);

 private:
  Com<IDWriteFactory> factory_;
  ApplicationFontCollections application_fonts_;
  std::string font_;
  double points_;
  UINT dpi_;
  std::map<std::pair<int, double>, Com<IDWriteTextFormat>> formats_;  // by (weight * 2 + italic) * 2 + proportional, and the scale
};

// The TextMeasure of a window at this DPI whose cells are `cell_w` pixels wide.
std::unique_ptr<TextMeasure> textFormatsMeasure(const std::string & font, double points, UINT dpi, int cell_w);

}  // namespace cellui::win32

#include "WindowState.h"

#include <cmath>

namespace cellui::win32 {

bool createTextFactory(Com<IDWriteFactory> & factory) {
  return SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown **>(factory.put())));
}

float fontPixels(double points, UINT dpi) { return static_cast<float>(points * dpi / 72.0); }

CellMetrics measureCell(IDWriteFactory & factory, const std::string & font, double points, UINT dpi) {
  CellMetrics cell;
  Com<IDWriteTextFormat> format;
  if (FAILED(factory.CreateTextFormat(widen(font).c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                      fontPixels(points, dpi), L"", format.put())))
    return cell;
  Com<IDWriteTextLayout> layout;
  if (FAILED(factory.CreateTextLayout(L"M", 1, format.get(), 1000.0f, 1000.0f, layout.put()))) return cell;
  DWRITE_TEXT_METRICS metrics;
  layout->GetMetrics(&metrics);
  DWRITE_LINE_METRICS line;
  UINT32 count = 1;
  layout->GetLineMetrics(&line, 1, &count);
  cell.width = std::max(static_cast<int>(std::ceil(metrics.widthIncludingTrailingWhitespace)), 4);
  cell.height = std::max(static_cast<int>(std::ceil(line.height)), 8);
  cell.baseline = line.baseline;
  return cell;
}

}  // namespace cellui::win32

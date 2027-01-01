#pragma once

#include <cellui/Color.h>

// After cellui's: windows.h has macros by names used there.
#include "Win32Util.h"

#include <dwrite.h>

#include <algorithm>
#include <cstdint>
#include <string>

namespace cellui::win32 {

// The size of a cell in pixels, as a font gives it: the width of an "M" and the line height.
struct CellMetrics {
  int width = 8, height = 16;
  float baseline = 0;  // from a cell's top to the text's baseline
  friend bool operator==(const CellMetrics &, const CellMetrics &) = default;
};

// Each thread that has to do with fonts has its own: the factory behind it is shared, and may be used by any thread.
bool createTextFactory(Com<IDWriteFactory> & factory);
float fontPixels(double points, UINT dpi);
CellMetrics measureCell(IDWriteFactory & factory, const std::string & font, double points, UINT dpi);

// The window as its thread last saw it. The application's thread and the one that makes the frames each have a copy.
struct WindowState {
  UINT dpi = 96;
  CellMetrics cell;
  int width = 0, height = 0;  // the client area in pixels
  Color fg, bg;               // the system theme's
  double refresh_hz = 0;
  uint32_t output = 0;  // another number when the window is on another monitor, or the monitor's mode changed
  bool visible = true;  // neither hidden nor minimised

  int rows() const { return std::max(1, height / cell.height); }
  int cols() const { return std::max(1, width / cell.width); }
  double scale() const { return dpi / 96.0; }
};

}  // namespace cellui::win32

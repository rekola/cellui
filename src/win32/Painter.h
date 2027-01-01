#pragma once

#include <cellui/Backend.h>

#include "ApplicationFontCollections.h"
#include "WindowState.h"

#include <d2d1.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace cellui::win32 {

// Draws frames into a window with Direct2D and DirectWrite, and shows them. One thread at a time has it: the one that makes the
// frames, which need not be the window's. Showing a frame may wait for the display.
class Painter {
 public:
  // nullptr where Direct2D or the font is missing.
  static std::unique_ptr<Painter> create(HWND hwnd, const std::string & font, double font_points, const WindowState & state);

  // The window is so from now on.
  void follow(const WindowState & state);
  void setFrame(const CellBuffer & cells, const CursorRequest & caret, const std::vector<ImagePlacement> & pictures, const FrameInfo * info);
  // Draws the last frame. False when it did not reach the window, and is to be tried again.
  bool paint();
  void forgetPictures() { bitmaps.clear(); }

 private:
  Painter() = default;
  bool createTarget();
  void dropTarget();
  void makeFonts();

  HWND hwnd_ = nullptr;
  std::string font_;
  double font_points_ = 0;
  WindowState state_;
  int cell_h = 0, cell_w = 0;

  Com<ID2D1Factory> d2d;
  Com<IDWriteFactory> dwrite;
  ApplicationFontCollections application_fonts_;
  Com<ID2D1HwndRenderTarget> target;
  Com<IDWriteTextFormat> formats[4];  // by bold | italic << 1
  Com<IDWriteTextFormat> proportional[4];  // the same in the system UI font
  std::map<int, Com<IDWriteTextFormat>> weighted;  // the other weights, by (weight * 2 + italic) * 2 + proportional
  float font_size = 0;
  Com<ID2D1SolidColorBrush> brush;

  // The frame being shown: what lies above the backdrops, and the layers
  // below each of them.
  CellBuffer frame{ 0, 0 };
  CursorRequest cursor;
  std::vector<ImagePlacement> images;
  std::vector<BackdropLayer> layers;
  std::vector<ElevatedArea> elevations;
  std::vector<TextRun> text_runs;

  // The Direct2D bitmaps of pictures, by plane key, kept while the version
  // is the same.
  struct Bitmap {
    uint64_t version = 0;
    Com<ID2D1Bitmap> bitmap;
  };
  std::map<uint64_t, Bitmap> bitmaps;

  // The cells drawing may be limited to (screen cells).
  struct CellRange {
    int row, col, rows, cols;
  };
  // What drawing goes to: the window's target, or an offscreen one while
  // a backdrop blurs what is below it.
  ID2D1RenderTarget * rt_ = nullptr;
  void drawCells(const CellBuffer & cells, bool transparent, int origin_row, int origin_col, double shift_x, double shift_y,
                 const CellRange * only = nullptr);
  // A proportional-text run in the box of `cols` cells at (x, y).
  IDWriteTextFormat * textFormat(bool prop, int weight, bool italic);
  void drawTextRun(const TextRun & run, float x, float y, int box_cols, const Color & fg);
  bool drawBorrowedGlyph(const std::wstring & text, IDWriteTextFormat & format, float x, float y, float room);
  // A blend laid over a region: the target has no blend modes, so what is
  // below is drawn again there with every colour blended (blendRegion()).
  struct Tint {
    D2D1_RECT_F rect;
    BlendMode mode;
    Color color;
    float alpha;
    size_t layer;  // the layer it was laid over; only what is below it is blended
  };
  std::vector<Tint> tints_;
  // Set while drawing again: the colours drawCells() blends, for layer tint_from_.
  bool tinting_ = false;
  size_t tint_from_ = 0;
  Color tinted(const Color & c, float x, float y, float w, float h) const;
  void drawLayerAgain(size_t index, const CellRange & range);
  void blendRegion(size_t index, const D2D1_RECT_F & rect, BlendMode mode, const Color & color, float alpha);
  void drawShadows();
  bool blurring_ = false;  // a backdrop blurs in the frame being drawn
  void drawLayer(size_t i, const CellRange * only);
  void drawLayerDim(size_t i);
  void blurRegion(Com<ID2D1BitmapRenderTarget> & below, const D2D1_RECT_F & region, float radius);
  ID2D1Bitmap * bitmapFor(const ImagePlacement & placement);
};

}  // namespace cellui::win32

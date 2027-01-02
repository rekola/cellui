#pragma once

#include <cellui/CellBuffer.h>
#include <cellui/Color.h>
#include <cellui/Image.h>
#include <cellui/scene/VisualTypes.h>

#include <memory>
#include <string>
#include <vector>

namespace cellui {

// Draws composed cells as pixels, the way a display that shows pixels
// would: each cell's background, its glyph in a font of the system's, and
// the images over the cells marked with them. What a backdrop blurs when the
// display can show it as an image.
class CellRasterizer {
 public:
  virtual ~CellRasterizer() = default;
  // Cells [row, row + rows) x [col, col + cols) of `cells` at `cell_h` x
  // `cell_w` pixels, drawn `scale` times smaller (a picture to be blurred
  // needs no more): an opaque picture of rows * cell_h / scale by
  // cols * cell_w / scale pixels. `images` are what the cells' image marks
  // refer to, and `runs` what their text_run marks refer to: those scaled by a whole number are drawn in their blocks
  // (term/TextBlocks.h), as a terminal with text sizing shows them.
  virtual Image render(const CellBuffer & cells, const std::vector<ImagePlacement> & images, int row, int col, int rows, int cols,
                       int cell_h, int cell_w, int scale, Color default_fg, Color default_bg,
                       const std::vector<TextRun> & runs) = 0;
  // The same of cells with no runs.
  Image render(const CellBuffer & cells, const std::vector<ImagePlacement> & images, int row, int col, int rows, int cols, int cell_h,
               int cell_w, int scale, Color default_fg, Color default_bg) {
    return render(cells, images, row, col, rows, cols, cell_h, cell_w, scale, default_fg, default_bg, {});
  }
};

// A rasterizer drawing with canvas, its glyphs in the font family `family`
// ("monospace": the system's own monospace font). `cell_shapes`: the cells
// may contain geometric Unicode characters, which are then drawn as exact
// shapes rather than font-dependent text. nullptr without a pixel rasterizer.
std::unique_ptr<CellRasterizer> canvasRasterizer(const std::string & family = "monospace", bool cell_shapes = false);

}  // namespace cellui

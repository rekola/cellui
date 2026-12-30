#pragma once

// Glyph coverage, one mask for each distinct (text, weight, slant, underline), drawn once by the system's font through
// canvas (CellRasterizer: the same fonts, fallback and exact block and braille shapes the window's cells use) and kept in
// one sheet of a byte a texel. A glyph's slot is a cell tall and as many cells wide as the text is; what shows it tints
// it with the cell's colour.

#include "AtlasSheet.h"

#include <cellui/CellBuffer.h>
#include <cellui/CellRasterizer.h>

#include <memory>
#include <string>
#include <unordered_map>

namespace cellui {

class GlyphSheet {
 public:
  static std::unique_ptr<GlyphSheet> create(int cell_w, int cell_h, const std::string & family, const AtlasSize & size, std::string * error);

  int cellWidth() const { return cell_w_; }
  int cellHeight() const { return cell_h_; }

  // Whether the cell has anything to draw from the atlas: text that is not a
  // space, or an underline, and that is not covered by a picture or a run of
  // text the display lays out.
  static bool drawn(const CellBuffer::Cell & cell);
  // How many cells wide the glyph is.
  static int cellsWide(const CellBuffer::Cell & cell);

  // The glyph's slot, drawing it first when it is new.
  AtlasResult slot(const CellBuffer::Cell & cell, AtlasSlot & out, std::string * error);

  void beginFrame() { sheet_.beginFrame(); }
  // Forgets every glyph; the slots handed out are no longer good.
  void clear();
  AtlasSheet & sheet() { return sheet_; }
  size_t glyphs() const { return slots_.size(); }

 private:
  GlyphSheet(int cell_w, int cell_h, const AtlasSize & size) : cell_w_(cell_w), cell_h_(cell_h), sheet_(size, 1) { }

  int cell_w_, cell_h_;
  std::unique_ptr<CellRasterizer> rasterizer_;
  AtlasSheet sheet_;
  std::unordered_map<std::string, AtlasSlot> slots_;
};

}  // namespace cellui

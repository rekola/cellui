#pragma once

// Text the display lays out itself (a TextRun in its box of cells): one mask for each distinct run and box, drawn once
// (TextRunRasterizer) and kept in one RGBA sheet. The red is the coverage of the run's own text, the green that of its
// emphasised parts, so what shows it can colour the two differently.

#include "AtlasSheet.h"
#include "TextRunRasterizer.h"

#include <memory>
#include <string>
#include <unordered_map>

namespace cellui {

class TextRunSheet {
 public:
  static std::unique_ptr<TextRunSheet> create(int cell_w, int cell_h, const std::string & proportional_family, const std::string & monospace_family,
                                              const AtlasSize & size, std::string * error, double scale = 1.0);

  int cellWidth() const { return rasterizer_->cellWidth(); }
  int cellHeight() const { return rasterizer_->cellHeight(); }

  // The mask of `run` in a box of `rows` x `cols` cells, drawn first when it is new.
  AtlasResult slot(const TextRun & run, int rows, int cols, AtlasSlot & out, std::string * error);

  void beginFrame() { sheet_.beginFrame(); }
  void clear();
  AtlasSheet & sheet() { return sheet_; }
  size_t runs() const { return slots_.size(); }

 private:
  TextRunSheet(std::unique_ptr<TextRunRasterizer> rasterizer, const AtlasSize & size) : rasterizer_(std::move(rasterizer)), sheet_(size, 4) { }

  std::unique_ptr<TextRunRasterizer> rasterizer_;
  AtlasSheet sheet_;
  std::unordered_map<std::string, AtlasSlot> slots_;
};

}  // namespace cellui

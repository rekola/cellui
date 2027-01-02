#pragma once

// Text the display lays out itself (a TextRun in its box of cells): one mask for each distinct run and box, drawn once
// (TextRunRasterizer) and kept in one RGBA sheet. The red is the coverage of the run's own text, the green that of its
// emphasised parts, so what shows it can colour the two differently.

#include "AtlasSheet.h"
#include "TextRunRasterizer.h"

#include <algorithm>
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

  // The mask of a box is kept in tiles of at most this many rows and columns, counted from the box's corner, so that what
  // it costs follows what shows of it and not how large it is.
  int tileRows() const { return tile_rows_; }
  int tileCols() const { return tile_cols_; }
  // The mask of tile (tile_row, tile_col) of `run` in a box of `rows` x `cols` cells, drawn first when it is new. A tile
  // of a large box with no ink in it gives an empty slot and takes no room.
  AtlasResult slot(const TextRun & run, int rows, int cols, AtlasSlot & out, std::string * error, int tile_row = 0, int tile_col = 0);

  void beginFrame() { sheet_.beginFrame(); }
  void clear();
  AtlasSheet & sheet() { return sheet_; }
  size_t runs() const { return slots_.size(); }

 private:
  static constexpr int kTileRows = 8, kTileCols = 128;

  TextRunSheet(std::unique_ptr<TextRunRasterizer> rasterizer, const AtlasSize & size)
      : rasterizer_(std::move(rasterizer)),
        sheet_(size, 4),
        tile_rows_(std::clamp(size.max_height / rasterizer_->cellHeight(), 1, kTileRows)),
        tile_cols_(std::clamp(size.width / rasterizer_->cellWidth(), 1, kTileCols)) { }

  std::unique_ptr<TextRunRasterizer> rasterizer_;
  AtlasSheet sheet_;
  std::unordered_map<std::string, AtlasSlot> slots_;
  int tile_rows_, tile_cols_;
};

}  // namespace cellui

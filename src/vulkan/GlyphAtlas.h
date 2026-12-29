#pragma once

// Glyph coverage, one mask for each distinct (text, weight, slant, underline),
// drawn once by the system's font through canvas (CellRasterizer: the same
// fonts, fallback and exact block and braille shapes the window's cells use)
// and kept in one R8 texture. A glyph's slot is a cell tall and as many cells
// wide as the text is; the shader tints it with the cell's colour.

#include "Device.h"

#include <cellui/CellBuffer.h>
#include <cellui/CellRasterizer.h>

#include <unordered_map>

namespace cellui::vulkan {

// An atlas that reaches `max_height` is emptied of what earlier frames left in it. One frame that needs more than that
// makes it taller, up to `frame_height` or what the device can do.
struct AtlasSize {
  int width = 1024;
  int initial_height = 512;
  int max_height = 4096;
  int frame_height = 32768;
};

// Where a glyph's mask is in the atlas, in texels.
struct GlyphSlot {
  int x = 0, y = 0, w = 0, h = 0;
};

class GlyphAtlas {
 public:
  static std::unique_ptr<GlyphAtlas> create(const Device & device, int cell_w, int cell_h, const std::string & family, const AtlasSize & size,
                                            std::string * error);

  int cellWidth() const { return cell_w_; }
  int cellHeight() const { return cell_h_; }

  // Whether the cell has anything to draw from the atlas: text that is not a
  // space, or an underline, and that is not covered by a picture or a run of
  // text the display lays out.
  static bool drawn(const CellBuffer::Cell & cell);
  // How many cells wide the glyph is.
  static int cellsWide(const CellBuffer::Cell & cell);

  // The glyph's slot, drawing it first when it is new. False when the atlas is
  // full (clear() it and ask again) or the glyph cannot be drawn, with why in
  // `error` only for the second.
  enum class Result { OK, FULL, FAILED };
  Result slot(const CellBuffer::Cell & cell, GlyphSlot & out, std::string * error);

  // Says that a frame begins: until the next one, the atlas may grow past `max_height` once it has been emptied.
  void beginFrame() { emptied_ = false; }
  // Forgets every glyph; the slots handed out are no longer good.
  void clear();
  // Puts what was drawn since the last call in the texture.
  bool flush(UploadBatch & uploads, std::string * error);
  const Image & image() const { return image_; }
  size_t glyphs() const { return slots_.size(); }
  int height() const { return height_; }

 private:
  GlyphAtlas() = default;
  bool grow(std::string * error);

  const Device * device_ = nullptr;
  std::unique_ptr<CellRasterizer> rasterizer_;
  int cell_w_ = 0, cell_h_ = 0;
  AtlasSize limits_;
  int height_ = 0;
  std::vector<uint8_t> pixels_;
  Image image_;
  int dirty_from_ = 0, dirty_to_ = 0;  // the rows the texture lacks
  bool emptied_ = false;  // in this frame
  int next_x_ = 0, next_y_ = 0;
  std::unordered_map<std::string, GlyphSlot> slots_;
};

}  // namespace cellui::vulkan

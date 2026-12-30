#include "GlyphSheet.h"

#include <cellui/Utf8.h>

#include <algorithm>
#include <cstring>

namespace cellui {

namespace {

std::string keyOf(const CellBuffer::Cell & cell, int wide) {
  std::string key = cell.text;
  key.push_back('\0');
  key.push_back(static_cast<char>('0' + (cell.bold() ? 1 : 0) + (cell.italic ? 2 : 0) + (cell.underline ? 4 : 0)));
  key.push_back(static_cast<char>('0' + wide));
  return key;
}

}  // namespace

bool GlyphSheet::drawn(const CellBuffer::Cell & cell) {
  if (cell.continuation || cell.image > 0 || cell.text_run > 0) return false;
  return cell.underline || (!cell.text.empty() && cell.text != " ");
}

int GlyphSheet::cellsWide(const CellBuffer::Cell & cell) { return std::max(1, utf8::displayWidth(cell.text)); }

std::unique_ptr<GlyphSheet> GlyphSheet::create(int cell_w, int cell_h, const std::string & family, const AtlasSize & size, std::string * error) {
  if (cell_w <= 0 || cell_h <= 0 || size.width < 2 * cell_w || size.initial_height < cell_h || size.max_height < size.initial_height) {
    if (error) *error = "a glyph atlas too small for its cells";
    return nullptr;
  }
  std::unique_ptr<GlyphSheet> sheet(new GlyphSheet(cell_w, cell_h, size));
  sheet->rasterizer_ = canvasRasterizer(family, true);
  if (!sheet->rasterizer_) {
    if (error) *error = "no canvas backend to draw glyphs with";
    return nullptr;
  }
  return sheet;
}

void GlyphSheet::clear() {
  slots_.clear();
  sheet_.clear();
}

AtlasResult GlyphSheet::slot(const CellBuffer::Cell & cell, AtlasSlot & out, std::string * error) {
  const int wide = cellsWide(cell);
  const std::string key = keyOf(cell, wide);
  auto found = slots_.find(key);
  if (found != slots_.end()) {
    out = found->second;
    return AtlasResult::OK;
  }
  const int w = wide * cell_w_;
  const auto place = sheet_.place(w, cell_h_);
  if (!place) return AtlasResult::FULL;

  // The glyph white on black over its own cells: the red of each pixel is how
  // much of it the font covers.
  CellBuffer one(1, wide);
  CellBuffer::Cell lead = cell;
  lead.fg = Color(255, 255, 255);
  lead.bg = Color(0, 0, 0);
  lead.bg_blend = lead.fg_contrast = false;
  lead.image = lead.text_run = 0;
  lead.see_through = false;
  one.put(0, 0, lead);
  for (int i = 1; i < wide; i++) {
    CellBuffer::Cell tail;
    tail.continuation = true;
    tail.bg = Color(0, 0, 0);
    one.put(0, i, tail);
  }
  Image drawn = rasterizer_->render(one, {}, 0, 0, 1, wide, cell_h_, cell_w_, 1, Color(255, 255, 255), Color(0, 0, 0));
  if (drawn.width != w || drawn.height != cell_h_ || drawn.pixels.size() != static_cast<size_t>(w) * static_cast<size_t>(cell_h_)) {
    if (error) *error = "the glyph rasteriser returned a picture of the wrong size";
    return AtlasResult::FAILED;
  }
  for (int row = 0; row < cell_h_; row++) {
    uint8_t * dst = sheet_.row(place->x, place->y + row);
    for (int col = 0; col < w; col++) {
      uint8_t bytes[4];
      std::memcpy(bytes, &drawn.pixels[static_cast<size_t>(row) * static_cast<size_t>(w) + static_cast<size_t>(col)], sizeof bytes);
      dst[col] = bytes[0];  // R
    }
  }
  out = *place;
  slots_.emplace(key, out);
  return AtlasResult::OK;
}

}  // namespace cellui

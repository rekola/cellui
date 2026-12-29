#include "GlyphAtlas.h"

#include <cellui/Utf8.h>

#include <algorithm>
#include <cstring>

namespace cellui::vulkan {

namespace {

std::string keyOf(const CellBuffer::Cell & cell, int wide) {
  std::string key = cell.text;
  key.push_back('\0');
  key.push_back(static_cast<char>('0' + (cell.bold() ? 1 : 0) + (cell.italic ? 2 : 0) + (cell.underline ? 4 : 0)));
  key.push_back(static_cast<char>('0' + wide));
  return key;
}

}  // namespace

bool GlyphAtlas::drawn(const CellBuffer::Cell & cell) {
  if (cell.continuation || cell.image > 0 || cell.text_run > 0) return false;
  return cell.underline || (!cell.text.empty() && cell.text != " ");
}

int GlyphAtlas::cellsWide(const CellBuffer::Cell & cell) { return std::max(1, utf8::displayWidth(cell.text)); }

std::unique_ptr<GlyphAtlas> GlyphAtlas::create(const Device & device, int cell_w, int cell_h, const std::string & family, const AtlasSize & size,
                                               std::string * error) {
  std::unique_ptr<GlyphAtlas> atlas(new GlyphAtlas);
  if (cell_w <= 0 || cell_h <= 0 || size.width < 2 * cell_w || size.initial_height < cell_h || size.max_height < size.initial_height) {
    if (error) *error = "a glyph atlas too small for its cells";
    return nullptr;
  }
  atlas->device_ = &device;
  atlas->cell_w_ = cell_w;
  atlas->cell_h_ = cell_h;
  atlas->limits_ = size;
  atlas->limits_.frame_height = std::max(size.max_height, std::min(size.frame_height, device.maxImageSize()));
  atlas->rasterizer_ = canvasRasterizer(family, true);
  if (!atlas->rasterizer_) {
    if (error) *error = "no canvas backend to draw glyphs with";
    return nullptr;
  }
  atlas->height_ = size.initial_height;
  atlas->pixels_.assign(static_cast<size_t>(size.width) * static_cast<size_t>(atlas->height_), 0);
  ImageDesc desc;
  desc.width = static_cast<uint32_t>(size.width);
  desc.height = static_cast<uint32_t>(atlas->height_);
  desc.format = VK_FORMAT_R8_UNORM;
  desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  atlas->image_ = Image::create(device, desc, error);
  if (!atlas->image_) return nullptr;
  atlas->dirty_to_ = atlas->height_;  // so the first flush puts the texture in a readable layout
  return atlas;
}

void GlyphAtlas::clear() {
  slots_.clear();
  std::fill(pixels_.begin(), pixels_.end(), uint8_t(0));
  next_x_ = next_y_ = 0;
  dirty_from_ = 0;
  dirty_to_ = height_;
  emptied_ = true;
}

bool GlyphAtlas::grow(std::string * error) {
  const int height = std::min(emptied_ ? limits_.frame_height : limits_.max_height, height_ * 2);
  pixels_.resize(static_cast<size_t>(limits_.width) * static_cast<size_t>(height), 0);
  ImageDesc desc;
  desc.width = static_cast<uint32_t>(limits_.width);
  desc.height = static_cast<uint32_t>(height);
  desc.format = VK_FORMAT_R8_UNORM;
  desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  Image bigger = Image::create(*device_, desc, error);
  if (!bigger) return false;
  image_ = std::move(bigger);
  height_ = height;
  dirty_from_ = 0;
  dirty_to_ = height_;
  return true;
}

GlyphAtlas::Result GlyphAtlas::slot(const CellBuffer::Cell & cell, GlyphSlot & out, std::string * error) {
  const int wide = cellsWide(cell);
  const std::string key = keyOf(cell, wide);
  auto found = slots_.find(key);
  if (found != slots_.end()) {
    out = found->second;
    return Result::OK;
  }
  const int w = wide * cell_w_;
  if (w > limits_.width) return Result::FULL;
  int x = next_x_, y = next_y_;
  if (x + w > limits_.width) {
    x = 0;
    y += cell_h_;
  }
  while (y + cell_h_ > height_) {
    if (height_ >= (emptied_ ? limits_.frame_height : limits_.max_height)) return Result::FULL;
    if (!grow(error)) return Result::FAILED;
  }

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
  cellui::Image drawn = rasterizer_->render(one, {}, 0, 0, 1, wide, cell_h_, cell_w_, 1, Color(255, 255, 255), Color(0, 0, 0));
  if (drawn.width != w || drawn.height != cell_h_ || drawn.pixels.size() != static_cast<size_t>(w) * static_cast<size_t>(cell_h_)) {
    if (error) *error = "the glyph rasteriser returned a picture of the wrong size";
    return Result::FAILED;
  }
  for (int row = 0; row < cell_h_; row++) {
    for (int col = 0; col < w; col++) {
      uint8_t bytes[4];
      std::memcpy(bytes, &drawn.pixels[static_cast<size_t>(row) * static_cast<size_t>(w) + static_cast<size_t>(col)], sizeof bytes);
      pixels_[static_cast<size_t>(y + row) * static_cast<size_t>(limits_.width) + static_cast<size_t>(x + col)] = bytes[0];  // R
    }
  }
  out = {x, y, w, cell_h_};
  slots_.emplace(key, out);
  next_x_ = x + w;
  next_y_ = y;
  dirty_from_ = dirty_to_ > dirty_from_ ? std::min(dirty_from_, y) : y;
  dirty_to_ = std::max(dirty_to_, y + cell_h_);
  return Result::OK;
}

bool GlyphAtlas::flush(UploadBatch & uploads, std::string * error) {
  if (dirty_to_ <= dirty_from_) return true;
  void * staged = uploads.stage(*device_, image_, dirty_from_, dirty_to_ - dirty_from_, error);
  if (!staged) return false;
  const size_t row_bytes = static_cast<size_t>(limits_.width);
  std::memcpy(staged, pixels_.data() + static_cast<size_t>(dirty_from_) * row_bytes, static_cast<size_t>(dirty_to_ - dirty_from_) * row_bytes);
  dirty_from_ = dirty_to_ = 0;
  return true;
}

}  // namespace cellui::vulkan

#include "AtlasSheet.h"

namespace cellui {

AtlasSheet::AtlasSheet(const AtlasSize & size, int channels) : limits_(size), channels_(channels), height_(size.initial_height) {
  limits_.frame_height = std::max(limits_.frame_height, limits_.max_height);
  pixels_.assign(static_cast<size_t>(height_) * rowBytes(), 0);
  changed_to_ = height_;
}

std::optional<AtlasSlot> AtlasSheet::place(int w, int h) {
  if (w <= 0 || h <= 0 || w > limits_.width || h > limits_.frame_height) return std::nullopt;
  // A shelf as tall as the tallest box on it.
  int x = next_x_, y = next_y_, shelf = std::max(shelf_h_, h);
  if (x + w > limits_.width) {
    x = 0;
    y += shelf_h_;
    shelf = h;
  }
  const int limit = emptied_ ? limits_.frame_height : limits_.max_height;
  int height = height_;
  while (y + h > height) {
    if (height >= limit) return std::nullopt;
    height = std::min(limit, height * 2);
  }
  if (height != height_) {
    height_ = height;
    pixels_.resize(static_cast<size_t>(height_) * rowBytes(), 0);
  }
  next_x_ = x + w;
  next_y_ = y;
  shelf_h_ = shelf;
  changed_from_ = changed_to_ > changed_from_ ? std::min(changed_from_, y) : y;
  changed_to_ = std::max(changed_to_, y + h);
  return AtlasSlot{x, y, w, h};
}

void AtlasSheet::clear() {
  std::fill(pixels_.begin(), pixels_.end(), uint8_t(0));
  next_x_ = next_y_ = shelf_h_ = 0;
  changed_from_ = 0;
  changed_to_ = height_;
  emptied_ = true;
}

}  // namespace cellui

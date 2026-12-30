#pragma once

// The pixels of an atlas, in memory: boxes packed on shelves in one picture, which grows downwards. What shows it
// (a texture, or a renderer that draws in memory) reads the pixels, and the rows that changed.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace cellui {

// An atlas that reaches `max_height` is emptied of what earlier frames left in it. One frame that needs more than that
// makes it taller, up to `frame_height`.
struct AtlasSize {
  int width = 1024;
  int initial_height = 512;
  int max_height = 4096;
  int frame_height = 32768;
};

// Where a mask is in the atlas, in texels.
struct AtlasSlot {
  int x = 0, y = 0, w = 0, h = 0;
};

class AtlasSheet {
 public:
  AtlasSheet(const AtlasSize & size, int channels);

  int width() const { return limits_.width; }
  int height() const { return height_; }
  int channels() const { return channels_; }  // bytes a texel
  const uint8_t * pixels() const { return pixels_.data(); }
  size_t rowBytes() const { return static_cast<size_t>(limits_.width) * static_cast<size_t>(channels_); }
  uint8_t * row(int x, int y) { return &pixels_[static_cast<size_t>(y) * rowBytes() + static_cast<size_t>(x) * static_cast<size_t>(channels_)]; }

  // Room for a box, whose rows then count as changed; none when the atlas is full (clear() it and ask again).
  std::optional<AtlasSlot> place(int w, int h);

  // Says that a frame begins: until the next one, the atlas may grow past `max_height` once it has been emptied.
  void beginFrame() { emptied_ = false; }
  // Forgets every box; the slots handed out are no longer good.
  void clear();

  // The rows [first, second) that changed since clean(). All of them in a new sheet.
  std::pair<int, int> changedRows() const { return {changed_from_, changed_to_}; }
  void clean() { changed_from_ = changed_to_ = 0; }

 private:
  AtlasSize limits_;
  int channels_;
  int height_;
  std::vector<uint8_t> pixels_;
  int changed_from_ = 0, changed_to_ = 0;
  bool emptied_ = false;  // in this frame
  int next_x_ = 0, next_y_ = 0, shelf_h_ = 0;
};

// What asking an atlas for a mask came to: FULL asks for a clear() and another try, FAILED has why in the error.
enum class AtlasResult { OK, FULL, FAILED };

}  // namespace cellui

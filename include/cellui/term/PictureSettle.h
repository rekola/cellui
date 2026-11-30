#pragma once

#include <cellui/CellBuffer.h>
#include <cellui/Image.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace cellui::term {

// Sixel redraws a picture by sending all of it, so while pictures move (a table scrolling) the link cannot
// keep up. The pictures that move are hidden for as long as any does, and come back once none has moved for
// kSettleDelay. A picture stretched over its cells (a blurred backdrop) is never hidden. The application
// knows nothing of this: it draws its pictures as always.
class PictureSettle {
 public:
  using TimePoint = std::chrono::steady_clock::time_point;
  static constexpr std::chrono::milliseconds kSettleDelay{250};

  // Notes where this frame puts each picture; true when the pictures are to be hidden from this frame.
  bool update(const std::vector<ImagePlacement> & images, TimePoint now);
  // Hides them: their placements lose their image and the cells they marked lose the mark.
  static void hide(CellBuffer & frame, std::vector<ImagePlacement> & images);
  // When the pictures come back, if they are hidden now.
  std::optional<TimePoint> deadline() const;
  bool due(TimePoint now) const { return moved_ && now >= *moved_ + kSettleDelay; }

 private:
  std::unordered_map<uint64_t, std::pair<int, int>> where_;
  std::optional<TimePoint> moved_;  // the last frame a picture moved in
};

}  // namespace cellui::term

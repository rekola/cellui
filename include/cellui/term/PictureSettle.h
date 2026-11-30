#pragma once

#include <cellui/CellBuffer.h>
#include <cellui/Image.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cellui::term {

// Sixel redraws a picture by sending all of it, so while pictures move continuously (a table scrolling) a
// slow link cannot keep up. Hiding starts at the second move within kSettleDelay of the previous one (a
// single step or a page jump hides nothing), and only when the caller says the link is slow. Then the pictures
// that moved, and those that appeared meanwhile, are hidden until none has moved for kSettleDelay; a picture
// that stayed put is left alone. A picture stretched over its cells (a blurred backdrop) is never hidden.
// The application knows nothing of this: it draws its pictures as always.
class PictureSettle {
 public:
  using TimePoint = std::chrono::steady_clock::time_point;
  static constexpr std::chrono::milliseconds kSettleDelay{250};

  // Notes where this frame puts each picture; true when some are to be hidden from this frame.
  bool update(const std::vector<ImagePlacement> & images, TimePoint now, bool slow_link);
  // Hides them: their placements lose their image and the cells they marked lose the mark.
  void hide(CellBuffer & frame, std::vector<ImagePlacement> & images) const;
  // When the hidden pictures come back, if any are hidden now.
  std::optional<TimePoint> deadline() const;
  bool due(TimePoint now) const { return running_ && now >= last_move_ + kSettleDelay; }

 private:
  std::unordered_map<uint64_t, std::pair<int, int>> where_;
  std::unordered_set<uint64_t> hidden_;  // the keys hidden during this run of moves
  TimePoint last_move_{};
  bool running_ = false;  // moves are continuing: a second came within the delay of the first
};

}  // namespace cellui::term

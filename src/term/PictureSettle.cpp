#include <cellui/term/PictureSettle.h>

namespace cellui::term {

namespace {
// A fitted picture (a table icon) is stretched over its cells too; the blurred backdrop is made after this.
bool hidable(const ImagePlacement & p) { return p.image != nullptr; }
}  // namespace

bool PictureSettle::update(const std::vector<ImagePlacement> & images, TimePoint now) {
  std::unordered_map<uint64_t, std::pair<int, int>> next;
  std::vector<uint64_t> moved, appeared;
  for (const ImagePlacement & p : images) {
    if (!hidable(p)) continue;
    const std::pair<int, int> at{p.row, p.col};
    auto it = where_.find(p.key);
    if (it == where_.end()) appeared.push_back(p.key);
    else if (it->second != at) moved.push_back(p.key);
    next[p.key] = at;
  }
  where_ = std::move(next);
  if (!moved.empty()) {
    // A second move soon after the first is continuous scrolling; one alone is drawn as it is.
    const auto gap = last_move_ == TimePoint{} ? std::chrono::milliseconds::max() : std::chrono::duration_cast<std::chrono::milliseconds>(now - last_move_);
    if (gap < kMaxMoveGap) {
      running_ = true;
      gap_ = gap;
    }
    last_move_ = now;
  } else if (running_ && now >= last_move_ + quiet()) {
    running_ = false;
    hidden_.clear();
  }
  if (!running_) {
    hidden_.clear();
    return false;
  }
  hidden_.insert(moved.begin(), moved.end());
  hidden_.insert(appeared.begin(), appeared.end());
  // What is gone from the screen is not to be remembered.
  for (auto it = hidden_.begin(); it != hidden_.end();) it = where_.count(*it) ? std::next(it) : hidden_.erase(it);
  return !hidden_.empty();
}

void PictureSettle::hide(CellBuffer & frame, std::vector<ImagePlacement> & images) const {
  auto hiding = [&](const ImagePlacement & p) { return hidable(p) && hidden_.count(p.key); };
  for (int r = 0; r < frame.rows(); r++) {
    for (int c = 0; c < frame.cols(); c++) {
      const CellBuffer::Cell & cell = frame.at(r, c);
      if (cell.image <= 0 || static_cast<size_t>(cell.image) > images.size() || !hiding(images[static_cast<size_t>(cell.image - 1)])) continue;
      CellBuffer::Cell blank = cell;
      blank.image = 0;
      frame.put(r, c, blank);
    }
  }
  for (ImagePlacement & p : images) {
    if (hiding(p)) p.image = nullptr;
  }
}

std::optional<PictureSettle::TimePoint> PictureSettle::deadline() const {
  if (!running_) return std::nullopt;
  return last_move_ + quiet();
}

}  // namespace cellui::term

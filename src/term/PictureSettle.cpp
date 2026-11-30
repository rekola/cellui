#include <cellui/term/PictureSettle.h>

namespace cellui::term {

namespace {
bool hidable(const ImagePlacement & p) { return p.image && !p.image->stretched(); }
}  // namespace

bool PictureSettle::update(const std::vector<ImagePlacement> & images, TimePoint now) {
  std::unordered_map<uint64_t, std::pair<int, int>> next;
  for (const ImagePlacement & p : images) {
    if (!hidable(p)) continue;
    const std::pair<int, int> at{p.row, p.col};
    auto it = where_.find(p.key);
    if (it != where_.end() && it->second != at) moved_ = now;
    next[p.key] = at;
  }
  where_ = std::move(next);
  if (moved_ && now >= *moved_ + kSettleDelay) moved_.reset();
  return moved_.has_value();
}

void PictureSettle::hide(CellBuffer & frame, std::vector<ImagePlacement> & images) {
  for (int r = 0; r < frame.rows(); r++) {
    for (int c = 0; c < frame.cols(); c++) {
      const CellBuffer::Cell & cell = frame.at(r, c);
      if (cell.image <= 0 || static_cast<size_t>(cell.image) > images.size() || !hidable(images[static_cast<size_t>(cell.image - 1)])) continue;
      CellBuffer::Cell blank = cell;
      blank.image = 0;
      frame.put(r, c, blank);
    }
  }
  for (ImagePlacement & p : images) {
    if (hidable(p)) p.image = nullptr;
  }
}

std::optional<PictureSettle::TimePoint> PictureSettle::deadline() const {
  if (!moved_) return std::nullopt;
  return *moved_ + kSettleDelay;
}

}  // namespace cellui::term

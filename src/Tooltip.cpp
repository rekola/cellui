#include <cellui/Tooltip.h>

#include <algorithm>
#include <cmath>

namespace cellui {

namespace {
constexpr int kGap = 2;  // cells between columns
}

void Tooltip::hide() {
  plane_.reset();
  cells_.clear();
  place_ = {};
}

void Tooltip::show(int row, int col, const Cells & cells, int heading_rows, const std::vector<TextAlign> & align) {
  if (cells.empty()) return hide();
  const auto [screen_rows, screen_cols] = screen_.getDim();
  const size_t columns = std::max_element(cells.begin(), cells.end(), [](const auto & a, const auto & b) { return a.size() < b.size(); })->size();
  auto faceOf = [&](size_t r) { return static_cast<int>(r) < heading_rows ? kBoldFace : kPlainFace; };
  // Each column is as wide as the display sets its widest cell, in whole cells.
  std::vector<int> widths(columns, 0);
  for (size_t r = 0; r < cells.size(); r++)
    for (size_t c = 0; c < cells[r].size(); c++)
      widths[c] = std::max(widths[c], static_cast<int>(std::ceil(screen_.textWidth(cells[r][c], faceOf(r)))));
  int content = std::max(0, static_cast<int>(columns) - 1) * kGap;
  for (int w : widths) content += w;
  const int height = std::min(static_cast<int>(cells.size()), std::max(1, screen_rows));
  const int width = std::min(content + 4, screen_cols);  // a cell of margin and a cell of breathing room either side, as a menu has
  const int y = row + 1 + height <= screen_rows ? row + 1 : std::max(0, row - height);
  const int x = std::clamp(col, 0, std::max(0, screen_cols - width));
  const Place place{y, x, height, width};
  if (plane_ && cells == cells_ && heading_rows == heading_rows_ && align == align_ && place.row == place_.row && place.col == place_.col &&
      place.height == place_.height && place.width == place_.width)
    return;  // as it is
  cells_ = cells;
  heading_rows_ = heading_rows;
  align_ = align;
  if (!plane_) {
    plane_ = screen_.createChild();
    plane_->setMouseCursor(MouseCursor::DEFAULT);
    plane_->setElevation(plane_->getStyles().theme.elevation.overlay);
    plane_->setCornerRadius(plane_->getStyles().theme.dialog_radius_px / 2);
  }
  plane_->resize(height, width);
  plane_->setPanelBorder();
  const StyleProvider & styles = plane_->getStyles();
  for (int i = 0; i < height; i++) {
    // Glass where the display blurs, else the opaque picker colour.
    if (!plane_->setFrosted(styles.picker_bg_color)) {
      plane_->clearFrosted();
      plane_->setBgColor(styles.picker_bg_color);
    }
    const bool heading = i < heading_rows;
    plane_->setFgColor(heading ? styles.theme.text_secondary : styles.window_fg_color);
    plane_->putstr(i, 0, std::string(static_cast<size_t>(width), ' '));
    int at = 2;
    for (size_t c = 0; c < cells_[static_cast<size_t>(i)].size() && at < width; c++) {
      const TextAlign a = c < align_.size() ? align_[c] : TextAlign::LEFT;
      const int room = std::min(widths[c], width - at);
      plane_->putText(i, at, room, cells_[static_cast<size_t>(i)][c], TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, heading ? kBoldFace : kPlainFace, a});
      at += widths[c] + kGap;
    }
  }
  const auto [origin_row, origin_col] = screen_.childOrigin();
  plane_->move(origin_row + y, origin_col + x);
  plane_->moveToTop();
  place_ = place;
}

}  // namespace cellui

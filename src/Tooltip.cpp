#include <cellui/Tooltip.h>

#include <cellui/Utf8.h>

#include <algorithm>

namespace cellui {

void Tooltip::hide() {
  plane_.reset();
  lines_.clear();
  place_ = {};
}

void Tooltip::show(int row, int col, const std::vector<std::string> & lines, int heading_lines) {
  if (lines.empty()) return hide();
  const auto [screen_rows, screen_cols] = screen_.getDim();
  const int height = std::min(static_cast<int>(lines.size()), std::max(1, screen_rows));
  int content = 0;
  for (const std::string & line : lines) content = std::max(content, utf8::displayWidth(line));
  const int width = std::min(content + 4, screen_cols);  // a cell of margin and a cell of breathing room either side, as a menu has
  const int y = row + 1 + height <= screen_rows ? row + 1 : std::max(0, row - height);
  const int x = std::clamp(col, 0, std::max(0, screen_cols - width));
  const Place place{y, x, height, width};
  if (plane_ && lines == lines_ && heading_lines == heading_lines_ && place.row == place_.row && place.col == place_.col && place.height == place_.height &&
      place.width == place_.width)
    return;  // as it is
  lines_ = lines;
  heading_lines_ = heading_lines;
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
    plane_->setFgColor(i < heading_lines ? styles.theme.text_secondary : styles.window_fg_color);
    plane_->putstr(i, 0, std::string(static_cast<size_t>(width), ' '));
    plane_->putstr(i, 2, lines_[static_cast<size_t>(i)]);
  }
  const auto [origin_row, origin_col] = screen_.childOrigin();
  plane_->move(origin_row + y, origin_col + x);
  plane_->moveToTop();
  place_ = place;
}

}  // namespace cellui

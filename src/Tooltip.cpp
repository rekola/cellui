#include <cellui/Tooltip.h>

#include <algorithm>
#include <cmath>

namespace cellui {

namespace {
// How much of the tooltip's glass is its own colour; the rest is the blurred planes below.
constexpr float kGlassTint = 0.8f;
constexpr int kGap = 2;  // cells between the columns of a table
}

void Tooltip::hide() {
  plane_.reset();
  content_.reset();
  place_ = {};
}

void Tooltip::show(int row, int col, std::unique_ptr<TooltipContent> content) {
  if (!content) return hide();
  const auto [screen_rows, screen_cols] = screen_.getDim();
  const auto [want_rows, want_cols] = content->size(screen_);
  const int height = std::clamp(want_rows, 1, std::max(1, screen_rows));
  const int width = std::min(want_cols + 4, screen_cols);  // a cell of margin and a cell of breathing room either side, as a menu has
  const int y = row + 1 + height <= screen_rows ? row + 1 : std::max(0, row - height);
  const int x = std::clamp(col, 0, std::max(0, screen_cols - width));
  const Place place{y, x, height, width};
  if (plane_ && content_ && content->sameAs(*content_) && place.row == place_.row && place.col == place_.col && place.height == place_.height &&
      place.width == place_.width)
    return;  // as it is
  content_ = std::move(content);
  if (!plane_) {
    plane_ = screen_.createChild();
    plane_->setMouseCursor(MouseCursor::DEFAULT);
    plane_->setElevation(elevation_ >= 0 ? elevation_ : plane_->getStyles().theme.elevation.overlay);
    plane_->setCornerRadius(plane_->getStyles().theme.dialog_radius_px / 2);
  }
  plane_->resize(height, width);
  plane_->setPanelBorder();
  const StyleProvider & styles = plane_->getStyles();
  for (int i = 0; i < height; i++) {
    // Glass where the display blurs, else the note's own colour. The tint is strong (the standard glass lets
    // a dark table under a light tint through as a mid tone no ink stands out on), so the ink keeps its contrast.
    if (!plane_->setFrosted(styles.tooltip_bg_color, kGlassTint)) {
      plane_->clearFrosted();
      plane_->setBgColor(styles.tooltip_bg_color);
    }
    plane_->setFgColor(styles.tooltip_fg_color);
    plane_->putstr(i, 0, std::string(static_cast<size_t>(width), ' '));
  }
  content_->paint(*plane_, 0, 2, height, std::max(0, width - 4));
  screen_.placeChild(*plane_, y, x);
  plane_->moveToTop();
  place_ = place;
}

std::vector<int> TooltipTable::widths(const Plane & screen) const {
  size_t columns = 0;
  for (const auto & r : cells_) columns = std::max(columns, r.size());
  // Each column is as wide as the display sets its widest cell, in whole cells.
  std::vector<int> out(columns, 0);
  for (size_t r = 0; r < cells_.size(); r++)
    for (size_t c = 0; c < cells_[r].size(); c++) out[c] = std::max(out[c], static_cast<int>(std::ceil(screen.textWidth(cells_[r][c], faceOf(r)))));
  return out;
}

std::pair<int, int> TooltipTable::size(const Plane & screen) const {
  const std::vector<int> w = widths(screen);
  int cols = std::max(0, static_cast<int>(w.size()) - 1) * kGap;
  for (int x : w) cols += x;
  return {static_cast<int>(cells_.size()), cols};
}

void TooltipTable::paint(Plane & plane, int row, int col, int rows, int cols) const {
  const std::vector<int> w = widths(plane);
  const StyleProvider & styles = plane.getStyles();
  for (int i = 0; i < rows && i < static_cast<int>(cells_.size()); i++) {
    const size_t r = static_cast<size_t>(i);
    const TooltipInk ink = static_cast<int>(r) < heading_rows_ ? TooltipInk::Quiet : inkOf(r);
    plane.setFgColor(ink == TooltipInk::Quiet ? styles.tooltip_fg_color.blend(kQuietInk, styles.tooltip_bg_color)
                     : ink == TooltipInk::Emphasis ? styles.tooltip_emphasis_color
                                                   : styles.tooltip_fg_color);
    int at = col;
    for (size_t c = 0; c < cells_[r].size() && at < col + cols; c++) {
      const TextAlign a = c < align_.size() ? align_[c] : TextAlign::LEFT;
      plane.putText(row + i, at, std::min(w[c], col + cols - at), cells_[r][c], TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, faceOf(r), a});
      at += w[c] + kGap;
    }
  }
}

bool TooltipTable::sameAs(const TooltipContent & other) const {
  const auto * o = dynamic_cast<const TooltipTable *>(&other);
  if (!o || cells_ != o->cells_ || heading_rows_ != o->heading_rows_ || align_ != o->align_) return false;
  for (size_t r = 0; r < cells_.size(); r++)
    if (inkOf(r) != o->inkOf(r)) return false;
  return true;
}

}  // namespace cellui

#include <cellui/TreeView.h>
#include <cellui/StageStats.h>

#include <cellui/Input.h>
#include <cellui/Utf8.h>

#include <algorithm>
#include <cmath>

namespace cellui {

TreeView::TreeView(Plane & parent) : parent_(parent), plane_(parent.createChild()) { }

bool TreeView::setRows(std::vector<TreeRow> rows) {
  if (rows == rows_) return false;
  rows_ = std::move(rows);
  // A heading is named by the labels of the headings above it.
  paths_.assign(rows_.size(), "");
  has_children_.assign(rows_.size(), false);
  std::vector<std::string> names;
  for (size_t i = 0; i < rows_.size(); i++) {
    names.resize(static_cast<size_t>(std::max(0, rows_[i].level)));
    names.push_back(rows_[i].label);
    for (auto & name : names) paths_[i] += "/" + name;
    has_children_[i] = i + 1 < rows_.size() && rows_[i + 1].level > rows_[i].level;
  }
  applyOpen();
  dirty_ = true;
  return true;
}

void TreeView::setClosedByDefault(std::set<std::string> paths) {
  closed_by_default_ = std::move(paths);
  applyOpen();
  dirty_ = true;
}

// Works out which rows are closed headings and which rows they hide.
void TreeView::applyOpen() {
  closed_.assign(rows_.size(), false);
  shown_.clear();
  scroll_.rowsChanged();
  int hidden_below = -1;
  for (size_t i = 0; i < rows_.size(); i++) {
    if (hidden_below >= 0 && rows_[i].level > hidden_below) continue;
    closed_[i] = has_children_[i] && (closed_by_default_.count(paths_[i]) > 0) != (toggled_.count(paths_[i]) > 0);
    hidden_below = closed_[i] ? rows_[i].level : -1;
    shown_.push_back(static_cast<int>(i));
  }
  if (cursor_ >= count()) cursor_ = count() - 1;
  if (pressed_ >= count()) pressed_ = -1;
  syncViewport();
}

int TreeView::shownIndex(int source) const {
  auto found = std::lower_bound(shown_.begin(), shown_.end(), source);
  return found != shown_.end() && *found == source ? static_cast<int>(found - shown_.begin()) : -1;
}

bool TreeView::hasChildren(int index) const {
  auto source = sourceIndex(index);
  return source >= 0 && has_children_[static_cast<size_t>(source)];
}

bool TreeView::collapsed(int index) const {
  auto source = sourceIndex(index);
  return source >= 0 && closed_[static_cast<size_t>(source)];
}

std::string TreeView::path(int index) const {
  auto source = sourceIndex(index);
  return source >= 0 ? paths_[static_cast<size_t>(source)] : std::string();
}

int TreeView::parentOf(int index) const {
  if (index < 0 || index >= count()) return index;
  for (int i = index - 1; i >= 0; i--) {
    if (row(i).level < row(index).level) return i;
  }
  return index;
}

void TreeView::toggle(int index) {
  if (!hasChildren(index)) return;
  auto key = path(index);
  if (!toggled_.erase(key)) toggled_.insert(key);
  applyOpen();
  dirty_ = true;
}

void TreeView::setCursor(int index, bool snap) {
  if (count() == 0) {
    cursor_ = -1;
    return;
  }
  cursor_ = std::clamp(index, 0, count() - 1);
  if (snap) snap_cursor_ = true;
  // Kept above the rows the owner can draw over.
  syncViewport();
  viewport_.rows.reveal(cursor_, 0, bottom_inset_);
}

void TreeView::ensureCursor() {
  if (cursor_ < 0 && count() > 0) cursor_ = std::min(viewport_.rows.offset(), count() - 1);
}

void TreeView::setArea(int y, int x, int rows, int cols) {
  area_y_ = y;
  area_x_ = x;
  area_rows_ = std::max(0, rows);
  area_cols_ = std::max(0, cols);
  syncViewport();
}

void TreeView::setBottomInset(int rows) {
  bottom_inset_ = std::max(0, rows);
  syncViewport();
}

void TreeView::setVisible(bool visible) { plane_->setVisible(visible); }

int TreeView::widest() const {
  int widest = 0;
  for (auto & row : rows_) widest = std::max(widest, row.level * kIndentPerLevel + kChevronWidth + utf8::displayWidth(row.label));
  return widest;
}

void TreeView::syncViewport() {
  // The last rows can scroll up out from under what the owner draws over them.
  viewport_.setExtent(count() + bottom_inset_, widest(), area_rows_, area_cols_);
}

int TreeView::cursorRows() const { return std::max(1, area_rows_ - bottom_inset_); }

void TreeView::moveCursorBy(int delta) {
  if (count() == 0) return;
  setCursor(std::clamp(cursor_ + delta, 0, count() - 1));
}

double TreeView::cursorTargetY() const { return static_cast<double>(cursor_ - viewport_.rows.offset()); }

void TreeView::tickCursor(double seconds) {
  auto target = cursorTargetY();
  auto last = static_cast<double>(std::max(0, area_rows_ - 1));
  // A cursor outside the view (the wheel scrolled it away) is not shown; it joins the view from the nearer edge.
  if (target < 0 || target > last) {
    cursor_y_ = std::clamp(target, -1.0, last + 1.0);
    cursor_glide_ = Glide::rest(cursor_y_);
    return;
  }
  if (!viewport_.rows.smooth() || snap_cursor_) {
    snap_cursor_ = false;
    cursor_y_ = target;
    cursor_glide_ = Glide::rest(target);
    return;
  }
  if (viewport_.rows.timed()) {
    const auto now = plane_->uiNow();
    if (cursor_glide_.to != target || cursor_y_ < 0 || cursor_y_ > last) cursor_glide_ = {std::clamp(cursor_y_, 0.0, last), target, now};
    cursor_y_ = cursor_glide_.at(now);
    return;
  }
  cursor_y_ += (target - cursor_y_) * (1.0 - std::exp(-std::max(0.0, seconds) / ScrollAxis::kSettleSeconds));
  if (std::abs(target - cursor_y_) < ScrollAxis::kSnap) cursor_y_ = target;
  cursor_y_ = std::clamp(cursor_y_, 0.0, last);
}

bool TreeView::animating() const {
  return viewport_.animating() || (cursor_ >= 0 && cursorTargetY() >= 0 && cursorTargetY() <= std::max(0, area_rows_ - 1) && cursor_y_ != cursorTargetY());
}

bool TreeView::render(const StyleProvider & styles, bool focused) {
  StageTimer easing(Stage::SCROLL_EASING, !dirty_ && focused == drawn_focused_ && animating() && !styles.reducedMotion());
  // The rows may have narrowed since the last scroll.
  const bool smooth = plane_->smoothScroll() && !styles.reducedMotion();
  if (viewport_.rows.smooth() != smooth || viewport_.cols.smooth() != smooth) dirty_ = true;
  viewport_.setSmooth(smooth);
  syncViewport();
  auto now = plane_->uiNow();
  auto seconds = was_idle_ ? 0.0 : std::min(0.1, std::chrono::duration<double>(now - last_tick_).count());
  scroll_.advance(*plane_, viewport_.rows, seconds);
  viewport_.cols.tick(seconds);
  tickCursor(seconds);
  last_tick_ = now;
  was_idle_ = !animating();

  if (viewport_.rows.shown() != drawn_rows_shown_ || viewport_.cols.shown() != drawn_cols_shown_ || focused != drawn_focused_ ||
      cursor_y_ != drawn_cursor_y_) {
    dirty_ = true;
  }
  if (!dirty_) return false;
  dirty_ = false;
  drawn_rows_shown_ = viewport_.rows.shown();
  drawn_cols_shown_ = viewport_.cols.shown();
  drawn_first_col_ = viewport_.cols.firstShown();
  drawn_focused_ = focused;
  drawn_cursor_y_ = cursor_y_;

  parent_.placeChild(*plane_, area_y_, area_x_);
  // One column more than fits too, for the plane to shift into view.
  plane_->resize(area_rows_, area_cols_ + (viewport_.cols.smooth() ? 1 : 0));
  // With the rows that come into view as it moves.
  const auto drawn = scroll_.place(*plane_, viewport_.rows, viewport_.cols.fraction());
  plane_->erase();
  for (int i = 0; i < drawn.count; i++) drawRow(styles, i, i + drawn.first);
  drawCursor(styles, focused);
  return true;
}

void TreeView::drawRow(const StyleProvider & styles, int display_row, int index) {
  auto width = area_cols_ + (viewport_.cols.smooth() ? 1 : 0);
  bool pressed = pressed_ >= 0 && pressed_ == index;
  auto fg = pressed ? styles.highlight_fg_color : styles.window_fg_color;
  auto bg = pressed ? styles.row_pressed_bg_color : styles.window_bg_color;
  plane_->setFgColor(fg);
  plane_->setBgColor(bg);
  // The row's colour spans the tree, as the cursor's band does; the extra column kept for the smooth scroll has the
  // plain one.
  auto panel_width = std::min(width, area_cols_);
  plane_->putstr(display_row, 0, std::string(static_cast<size_t>(std::max(0, panel_width)), ' '));
  if (width > panel_width) {
    plane_->setBgColor(styles.window_bg_color);
    plane_->putstr(display_row, panel_width, std::string(static_cast<size_t>(width - panel_width), ' '));
    plane_->setBgColor(bg);
  }
  if (index < 0 || index >= count()) return;

  auto & data = row(index);
  // A chevron where the row has children; every label sits one chevron further in, so a leaf lines up with its
  // siblings' names.
  auto chevron_x = data.level * kIndentPerLevel - drawn_first_col_;
  auto x = chevron_x + kChevronWidth;
  if (hasChildren(index) && chevron_x >= 0) plane_->putstr(display_row, chevron_x, collapsed(index) ? "▸" : "▾");
  // A heading in the bright text and a heavier weight, the rest quiet.
  if (data.heading && !pressed) plane_->setFgColor(styles.window_accent_fg_color);
  TextFace face{data.heading ? 600 : kWeightNormal};
  if (x < 0) {
    // Scrolled partly off to the left: whole cells, cut at the edge.
    plane_->putstr(display_row, 0, utf8::truncateToWidth(utf8::dropLeadingColumns(data.label, -x), width), face);
  } else if (width > x) {
    plane_->putText(display_row, x, width - x, data.label, TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, face});
  }
}

void TreeView::drawCursor(const StyleProvider & styles, bool focused) {
  auto last = static_cast<double>(std::max(0, area_rows_ - 1));
  // A tree that is not the focus shows no cursor.
  bool show = styles.window_focused && focused && cursor_ >= 0 && cursor_ < count() && cursor_y_ >= 0 && cursor_y_ <= last;
  if (!show) {
    plane_->clearBand();
    return;
  }
  // A translucent band over the rows, so the row shows through; it moves by parts of a row independently of the
  // content.
  Band band{cursor_y_, 1.0, 0.0, static_cast<double>(area_cols_), styles.highlight_bg_color, 0.45f, BlendMode::NORMAL, styles.theme.elevation.card};
  if (viewport_.rows.timed() && viewport_.rows.smooth()) band.row_glide = cursor_glide_;
  plane_->setBand(band);
}

void TreeView::first() {
  if (count() > 0) setCursor(0);
}

void TreeView::last() {
  if (count() > 0) setCursor(count() - 1);
}

void TreeView::closeOrUp() {
  if (cursor_ < 0 || cursor_ >= count()) return;
  if (hasChildren(cursor_) && !collapsed(cursor_))
    toggle(cursor_);
  else
    moveCursorBy(parentOf(cursor_) - cursor_);
}

void TreeView::openOrIn() {
  if (cursor_ < 0 || cursor_ >= count()) return;
  if (hasChildren(cursor_) && collapsed(cursor_))
    toggle(cursor_);
  else if (hasChildren(cursor_))
    moveCursorBy(1);
}

void TreeView::toggleOrActivate() {
  if (cursor_ < 0 || cursor_ >= count()) return;
  if (hasChildren(cursor_))
    toggle(cursor_);
  else
    activated.emit(cursor_);
}

bool TreeView::keyDown(const KeyDown & e) {
  if (e.mods.ctrl || e.mods.alt || e.mods.meta) return false;
  switch (e.key) {
  case Key::Up: previous(); return true;
  case Key::Down: next(); return true;
  case Key::PageUp: pageUp(); return true;
  case Key::PageDown: pageDown(); return true;
  case Key::Home: first(); return true;
  case Key::End: last(); return true;
  case Key::Left: closeOrUp(); return true;
  case Key::Right: openOrIn(); return true;
  case Key::Enter: toggleOrActivate(); return true;
  default: return false;
  }
}

bool TreeView::wheel(const Wheel & e) {
  // The wheel scrolls the view, not the cursor; Shift or a sideways wheel scrolls sideways.
  syncViewport();
  int direction = e.dy > 0 ? -1 : 1;
  if (e.dx != 0)
    viewport_.cols.scrollBy(e.dx * kColumnScrollStep);
  else if (e.mods.shift)
    viewport_.cols.scrollBy(direction * kColumnScrollStep);
  else
    viewport_.rows.scrollBy(direction * wheel_acceleration_.step(kWheelRows, plane_->uiNow()));
  return true;
}

int TreeView::rowAt(int screen_y, int screen_x) const {
  const auto [top, left] = parent_.screenPosition();
  auto y = screen_y - top - area_y_, x = screen_x - left - area_x_;
  if (y < 0 || y >= area_rows_ || x < 0 || x >= area_cols_) return -1;
  const int index = scroll_.indexAt(*plane_, viewport_.rows, y).value_or(-1);
  return index >= 0 && index < count() ? index : -1;
}

void TreeView::stopAt(int screen_y) { scroll_.pressAt(*plane_, viewport_.rows, screen_y - parent_.screenPosition().first - area_y_); }

void TreeView::setPressed(int index) {
  index = index >= 0 && index < count() ? index : -1;
  if (index == pressed_) return;
  pressed_ = index;
  dirty_ = true;
}

void TreeView::click(int index) {
  if (index < 0 || index >= count()) return;
  // The row already showed where it lands, so the cursor appears there. The row is on screen by definition, so the
  // view does not scroll.
  cursor_ = index;
  snap_cursor_ = true;
  toggle(index);
}

}  // namespace cellui

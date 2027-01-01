#include <cellui/CardView.h>
#include <cellui/StageStats.h>

#include <cellui/Input.h>

#include <algorithm>
#include <cmath>

namespace cellui {

CardView::CardView(Plane & parent, const Charts & charts) : parent_(parent), charts_(charts), plane_(parent.createChild()), bar_plane_(parent.createChild()) {}

int CardView::cardCount() const {
  int count = 0;
  for (const CardSection & section : sections_) count += static_cast<int>(section.cards.size());
  return count;
}

namespace {
// The cards of the first block and of the second (the section's `break_at`).
std::pair<int, int> blocks(const CardSection & section) {
  const int n = static_cast<int>(section.cards.size());
  const int first = section.break_at > 0 ? std::min(section.break_at, n) : n;
  return {first, n - first};
}
}  // namespace

int CardView::rowsOfCards(int section) const {
  const auto [a, b] = blocks(sections_[static_cast<size_t>(section)]);
  return (a + columns_ - 1) / columns_ + (b + columns_ - 1) / columns_;
}

CardView::RowCol CardView::rowColOf(CardPos pos) const {
  const auto [a, b] = blocks(sections_[static_cast<size_t>(pos.section)]);
  (void)b;
  if (pos.index < a) return {pos.index / columns_, pos.index % columns_};
  const int j = pos.index - a;
  return {(a + columns_ - 1) / columns_ + j / columns_, j % columns_};
}

int CardView::indexAt(int section, int row, int col, bool clamp) const {
  const CardSection & s = sections_[static_cast<size_t>(section)];
  const auto [a, b] = blocks(s);
  const int rows_a = (a + columns_ - 1) / columns_;
  int index, last;  // the card asked for, and the last of its row
  if (row < rows_a) {
    index = row * columns_ + col;
    last = std::min(a, (row + 1) * columns_) - 1;
  } else {
    const int j = (row - rows_a) * columns_ + col;
    index = a + j;
    last = a + std::min(b, (row - rows_a + 1) * columns_) - 1;
  }
  if (row < 0 || col < 0 || last < 0) return -1;
  if (index > last) return clamp ? last : -1;
  return index;
}

// The places of the sections down the page, from the width the cards have to be in rows of.
void CardView::layout() {
  columns_ = columnsFor(area_cols_);
  section_top_.assign(sections_.size(), 0);
  int row = 0;
  for (size_t s = 0; s < sections_.size(); s++) {
    section_top_[s] = row;
    const int rows = rowsOfCards(static_cast<int>(s));
    row += 1 + (rows > 0 ? kHeadingGap + rows * kCardRows + (rows - 1) * kGapRows : 0);
    content_rows_ = row;
    row += kSectionGap;
  }
  if (sections_.empty()) content_rows_ = 0;
  viewport_.setExtent(content_rows_, 0, area_rows_, 0);
}

CardView::Place CardView::placeOf(CardPos pos) const {
  const auto [row, column] = rowColOf(pos);
  const int usable = usableCols();
  Place place;
  place.top = section_top_[static_cast<size_t>(pos.section)] + 1 + kHeadingGap + row * (kCardRows + kGapRows);
  place.x = column * (usable + kGapCols) / columns_;
  place.cols = (column + 1) * (usable + kGapCols) / columns_ - kGapCols - place.x;
  return place;
}

bool CardView::setSections(std::vector<CardSection> sections) {
  if (sections == sections_) return false;
  sections_ = std::move(sections);
  scroll_.rowsChanged();
  layout();
  // The cursor stays on its place, or comes to the nearest card.
  if (cursor_.valid()) {
    CardPos moved;
    if (!sections_.empty()) {
      const int last = static_cast<int>(sections_.size()) - 1;
      int s = std::min(cursor_.section, last);
      for (int t = s; t <= last && !moved.valid(); t++)
        if (!sections_[static_cast<size_t>(t)].cards.empty()) moved = {t, t == cursor_.section ? std::min(cursor_.index, static_cast<int>(sections_[static_cast<size_t>(t)].cards.size()) - 1) : 0};
      for (int t = s; t >= 0 && !moved.valid(); t--)
        if (!sections_[static_cast<size_t>(t)].cards.empty()) moved = {t, static_cast<int>(sections_[static_cast<size_t>(t)].cards.size()) - 1};
    }
    cursor_ = moved;
  }
  if (pressed_ && (pressed_->section >= static_cast<int>(sections_.size()) || pressed_->index >= static_cast<int>(sections_[static_cast<size_t>(pressed_->section)].cards.size()))) pressed_.reset();
  dirty_ = true;
  return true;
}

void CardView::setArea(int y, int x, int rows, int cols) {
  area_y_ = y;
  area_x_ = x;
  area_rows_ = std::max(0, rows);
  area_cols_ = std::max(0, cols);
  const int before = columns_;
  layout();
  if (columns_ != before) dirty_ = true;
  dirty_ = true;
}

void CardView::setVisible(bool visible) {
  plane_->setVisible(visible);
  bar_plane_->setVisible(visible);
}

void CardView::reveal(CardPos pos) {
  if (!pos.valid()) return;
  const Place place = placeOf(pos);
  // A card of the first row brings its heading with it.
  const int top = rowColOf(pos).row == 0 ? headingRow(pos.section) : place.top;
  viewport_.rows.reveal(place.top + kCardRows - 1, 0, 0);
  viewport_.rows.reveal(top, 0, 0);
  viewport_.attach();
}

void CardView::setCursor(CardPos pos) {
  if (pos.section < 0 || pos.section >= static_cast<int>(sections_.size()) || pos.index < 0 ||
      pos.index >= static_cast<int>(sections_[static_cast<size_t>(pos.section)].cards.size()))
    return;
  cursor_ = pos;
  dirty_ = true;
  reveal(pos);
}

void CardView::ensureCursor() {
  if (cursor_.valid()) return;
  CardPos first;
  for (int s = 0; s < static_cast<int>(sections_.size()); s++) {
    for (int i = 0; i < static_cast<int>(sections_[static_cast<size_t>(s)].cards.size()); i++) {
      if (!first.valid()) first = {s, i};
      if (placeOf({s, i}).top >= viewport_.rows.offset()) {
        cursor_ = {s, i};
        dirty_ = true;
        return;
      }
    }
  }
  cursor_ = first;
  dirty_ = true;
}

void CardView::reset() {
  cursor_ = {};
  pressed_.reset();
  viewport_.rows.jumpTo(0);
  dirty_ = true;
}

// The card `delta` places on, in reading order across the sections, kept to the first and the last.
CardPos CardView::step(CardPos from, int delta) const {
  int flat = 0;
  for (int s = 0; s < from.section; s++) flat += static_cast<int>(sections_[static_cast<size_t>(s)].cards.size());
  flat += from.index;
  const int total = std::max(1, cardCount());
  flat = std::clamp(flat + delta, 0, total - 1);
  for (int s = 0; s < static_cast<int>(sections_.size()); s++) {
    const int n = static_cast<int>(sections_[static_cast<size_t>(s)].cards.size());
    if (flat < n) return {s, flat};
    flat -= n;
  }
  return from;
}

// One row down (+1) or up (-1) in the same column; from the last row of a section on to the next one's first row, and the other way.
CardPos CardView::vertical(CardPos from, int rows) const {
  const auto [row, column] = rowColOf(from);
  if (rows > 0) {
    if (row + 1 < rowsOfCards(from.section)) return {from.section, indexAt(from.section, row + 1, column, true)};
    for (int s = from.section + 1; s < static_cast<int>(sections_.size()); s++)
      if (!sections_[static_cast<size_t>(s)].cards.empty()) return {s, indexAt(s, 0, column, true)};
    return from;
  }
  if (row > 0) return {from.section, indexAt(from.section, row - 1, column, true)};
  for (int s = from.section - 1; s >= 0; s--)
    if (!sections_[static_cast<size_t>(s)].cards.empty()) return {s, indexAt(s, rowsOfCards(s) - 1, column, true)};
  return from;
}

bool CardView::moveTo(CardPos pos) {
  if (!pos.valid()) return false;
  setCursor(pos);
  return true;
}

bool CardView::keyDown(const KeyDown & e) {
  if (cardCount() == 0) return e.key == Key::Up || e.key == Key::Down || e.key == Key::Left || e.key == Key::Right || e.key == Key::Home ||
                                e.key == Key::End || e.key == Key::PageUp || e.key == Key::PageDown || e.key == Key::Enter;
  const bool moves = e.key == Key::Up || e.key == Key::Down || e.key == Key::Left || e.key == Key::Right || e.key == Key::Home || e.key == Key::End ||
                     e.key == Key::PageUp || e.key == Key::PageDown;
  // The first key only shows where the cursor starts.
  if (moves && !cursor_.valid()) {
    ensureCursor();
    reveal(cursor_);
    return true;
  }
  const int page = std::max(1, area_rows_ / (kCardRows + kGapRows));
  switch (e.key) {
  case Key::Left: moveTo(step(cursor_, -1)); return true;
  case Key::Right: moveTo(step(cursor_, 1)); return true;
  case Key::Up: moveTo(vertical(cursor_, -1)); return true;
  case Key::Down: moveTo(vertical(cursor_, 1)); return true;
  case Key::Home: moveTo(step(cursor_, -cardCount())); return true;
  case Key::End: moveTo(step(cursor_, cardCount())); return true;
  case Key::PageUp:
  case Key::PageDown: {
    CardPos at = cursor_;
    for (int i = 0; i < page; i++) at = vertical(at, e.key == Key::PageDown ? 1 : -1);
    moveTo(at);
    return true;
  }
  case Key::Enter:
    if (cursor_.valid()) activated.emit(cursor_.section, cursor_.index);
    return true;
  default: return false;
  }
}

bool CardView::wheel(const Wheel & e) {
  viewport_.setExtent(content_rows_, 0, area_rows_, 0);
  const int direction = e.dy > 0 ? -1 : 1;
  viewport_.wheel(direction, false, wheel_acceleration_.step(kWheelRows, e, plane_->uiNow()));
  dirty_ = true;
  return true;
}

std::optional<CardPos> CardView::cardAt(int screen_y, int screen_x) const {
  const auto [top, left] = parent_.screenPosition();
  const int y = screen_y - top - area_y_, x = screen_x - left - area_x_;
  if (y < 0 || y >= area_rows_ || x < 0 || x >= usableCols()) return std::nullopt;
  const auto at = scroll_.indexAt(*plane_, viewport_.rows, y);
  if (!at) return std::nullopt;
  const int row = *at;
  for (int s = 0; s < static_cast<int>(sections_.size()); s++) {
    const int rows = rowsOfCards(s);
    const int first = headingRow(s) + 1 + kHeadingGap;
    if (row < first || row >= first + (rows > 0 ? rows * kCardRows + (rows - 1) * kGapRows : 0)) continue;
    const int into = row - first;
    if (into % (kCardRows + kGapRows) >= kCardRows) return std::nullopt;  // the gap between two rows of cards
    for (int column = 0; column < columns_; column++) {
      const int index = indexAt(s, into / (kCardRows + kGapRows), column, false);
      if (index < 0) break;
      const Place place = placeOf({s, index});
      if (x >= place.x && x < place.x + place.cols) return CardPos{s, index};
    }
    return std::nullopt;
  }
  return std::nullopt;
}

void CardView::stopAt(int screen_y) { scroll_.pressAt(*plane_, viewport_.rows, screen_y - parent_.screenPosition().first - area_y_); }

void CardView::setPressed(std::optional<CardPos> pos) {
  if (pos == pressed_) return;
  pressed_ = pos;
  dirty_ = true;
}

void CardView::click(CardPos pos) {
  setPressed(std::nullopt);
  if (pos.section < 0 || pos.section >= static_cast<int>(sections_.size()) || pos.index < 0 ||
      pos.index >= static_cast<int>(sections_[static_cast<size_t>(pos.section)].cards.size()))
    return;
  // The card is on screen by definition (it was clicked), so the view does not scroll.
  cursor_ = pos;
  dirty_ = true;
  activated.emit(pos.section, pos.index);
}

bool CardView::onBar(int screen_y, int screen_x) const {
  const auto [top, left] = parent_.screenPosition();
  return screen_x == left + area_x_ + usableCols() && screen_y >= top + area_y_ && screen_y < top + area_y_ + area_rows_ && content_rows_ > area_rows_;
}

bool CardView::press(int screen_y, int screen_x) {
  if (!onBar(screen_y, screen_x)) return false;
  auto jump = drag_.begin(area_rows_, content_rows_, area_rows_, viewport_.rows.shown(), screen_y - parent_.screenPosition().first - area_y_);
  if (jump) viewport_.rows.jumpTo(std::round(*jump));
  viewport_.wheel(0, false, 0);  // detached: the view follows the bar, not the cursor
  dirty_ = true;
  return drag_.active();
}

bool CardView::drag(int screen_y, int) {
  if (!drag_.active()) return false;
  viewport_.rows.jumpTo(drag_.offset(area_rows_, content_rows_, area_rows_, screen_y - parent_.screenPosition().first - area_y_));
  dirty_ = true;
  return true;
}

bool CardView::release(int screen_y, int screen_x) {
  if (!drag_.active()) return false;
  drag(screen_y, screen_x);
  drag_.end();
  return true;
}

bool CardView::render(const StyleProvider & styles, bool focused) {
  StageTimer easing(Stage::SCROLL_EASING, !dirty_ && focused == drawn_focused_ && animating() && !styles.reducedMotion());
  const bool smooth = plane_->smoothScroll() && !styles.reducedMotion();
  if (viewport_.rows.smooth() != smooth) dirty_ = true;
  viewport_.setSmooth(smooth);
  viewport_.setExtent(content_rows_, 0, area_rows_, 0);
  const auto now = plane_->uiNow();
  if (last_tick_ == std::chrono::steady_clock::time_point{}) last_tick_ = now;
  const double seconds = std::min(0.1, std::chrono::duration<double>(now - last_tick_).count());
  scroll_.advance(*plane_, viewport_.rows, seconds);
  last_tick_ = now;
  // A movement the display makes is told to it before it shows.
  if (viewport_.rows.timed() && viewport_.animating()) dirty_ = true;
  if (viewport_.rows.shown() != drawn_shown_ || focused != drawn_focused_) dirty_ = true;
  if (!dirty_) return false;
  dirty_ = false;
  drawn_shown_ = viewport_.rows.shown();
  drawn_focused_ = focused;

  const int usable = usableCols();
  parent_.placeChild(*plane_, area_y_, area_x_);
  plane_->resize(area_rows_, usable);
  const auto [first, drawn] = scroll_.place(*plane_, viewport_.rows);
  plane_->erase();
  plane_->setFgColor(styles.window_fg_color);
  plane_->setBgColor(styles.window_bg_color);
  const std::string blank(static_cast<size_t>(usable), ' ');
  for (int r = 0; r < drawn; r++) plane_->putstr(r, 0, blank);

  const bool show_cursor = styles.window_focused && focused;
  for (int s = 0; s < static_cast<int>(sections_.size()); s++) {
    const CardSection & section = sections_[static_cast<size_t>(s)];
    const int heading = headingRow(s) - first;
    if (heading >= 0 && heading < drawn) {
      const int note_cols = section.note.empty() ? 0 : std::min(usable / 2, static_cast<int>(std::ceil(plane_->textWidth(section.note, kPlainFace))));
      // Inverted: dark text on a bright row across the whole width.
      plane_->setBgColor(styles.window_fg_color);
      plane_->setFgColor(styles.window_bg_color);
      plane_->putstr(heading, 0, blank);
      plane_->putText(heading, 0, std::max(0, usable - note_cols - (note_cols ? 1 : 0)), section.heading,
                      TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, TextFace{600}});
      if (note_cols > 0)
        plane_->putText(heading, usable - note_cols, note_cols, section.note,
                        TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, TextAlign::RIGHT});
      plane_->setBgColor(styles.window_bg_color);
      plane_->setFgColor(styles.window_fg_color);
    }
    for (int i = 0; i < static_cast<int>(section.cards.size()); i++) {
      const Place place = placeOf({s, i});
      const int row = place.top - first;
      if (row + kCardRows <= 0 || row >= drawn) continue;
      CardState state;
      state.selected = show_cursor && cursor_ == CardPos{s, i};
      state.pressed = pressed_ == CardPos{s, i};
      state.focused = focused;
      drawCard(*plane_, charts_, styles, row, place.x, place.cols, section.cards[static_cast<size_t>(i)], state, drawn,
               static_cast<uint64_t>(s + 1) * 100000 + static_cast<uint64_t>(i) + 1);
    }
  }

  // The scrollbar stays where it is while the page moves under it.
  parent_.placeChild(*bar_plane_, area_y_, area_x_ + usable);
  bar_plane_->resize(area_rows_, area_cols_ > 0 ? 1 : 0);
  bar_plane_->erase();
  bar_plane_->setFgColor(styles.window_fg_color);
  bar_plane_->setBgColor(styles.window_bg_color);
  for (int r = 0; r < area_rows_; r++) bar_plane_->putstr(r, 0, " ");
  drawScrollbar(*bar_plane_, 0, 0, area_rows_, content_rows_, area_rows_, viewport_.rows.shown(), styles.window_bg_color,
                styles.theme.text_secondary, styles.window_accent_fg_color);
  return true;
}

}  // namespace cellui

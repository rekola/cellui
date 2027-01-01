#include <cellui/Table.h>

#include "PngPixels.h"

#include <cellui/Scrollbar.h>
#include <cellui/Utf8.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace cellui {

namespace {

constexpr int kGap = 1;          // cells between columns
constexpr int kMinFlexWidth = 4;
constexpr int kWheelStep = 1;    // rows per isolated wheel notch, more in a quick spin

std::string lower(std::string s) {
  for (char & c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

TextAlign textAlign(Align align) {
  switch (align) {
    case Align::RIGHT: return TextAlign::RIGHT;
    case Align::CENTER: return TextAlign::CENTER;
    default: return TextAlign::LEFT;
  }
}

}  // namespace

int TableModel::compare(int a, int b, int column) const {
  std::optional<double> na = number(a, column), nb = number(b, column);
  if (na && nb) return *na < *nb ? -1 : *na > *nb ? 1 : 0;
  return lower(text(a, column)).compare(lower(text(b, column)));
}

Table::Table(Plane & parent, const Charts & charts) : Widget(parent), charts_(charts) { init(); }

Table::Table(ChildOf parent, const Charts & charts) : Widget(parent), charts_(charts) { init(); }

void Table::init() {
  setFocusable(true);
  handle<StylesChanged>([this](const StylesChanged &, EventContext &) {
    render();
    return Handled::no;
  });
  handle<MouseDown>([this](const MouseDown & e, EventContext &) {
    if (e.button != 1) return Handled::no;
    if (beginThumbDrag(e.row, e.col, e.y)) return Handled::yes;
    int heading = -1, position = -1;
    const int line = localCell(e.row, e.col).first - 1;
    // A press on rows that are moving, or moved as it was made, stops them and does nothing else.
    if (body_ && line >= 0 && line / row_height_ < visibleRows() && !scroll_.pressAt(*body_, rows_, line / row_height_)) {
      render();
      return Handled::yes;
    }
    hitAt(e.row, e.col, heading, position);
    pressing_ = true;
    press_on_heading_ = heading >= 0;
    press_position_ = position;
    press_button_ = position >= 0 ? buttonAt(localCell(e.row, e.col).second, order_[static_cast<size_t>(position)]) : std::pair<int, int>{-1, -1};
    setPressed(heading, position);
    return Handled::yes;
  });
  // The pointer is grabbed from the press to the release, so a drag is still ours: the pressed look moves with it.
  handle<MouseMove>([this](const MouseMove & e, EventContext &) {
    if (!e.buttons && !thumb_drag_.active()) hoverAt(e.row, e.col);
    else hoverAt(-1, -1);  // a drag is not a rest on a cell
    if (thumb_drag_.active()) {
      if (e.buttons & 1) dragThumb(e.row, e.y);
      return Handled::yes;
    }
    if (!pressing_ || !(e.buttons & 1)) return Handled::no;
    if (press_on_heading_) {
      int heading = -1, position = -1;
      hitAt(e.row, e.col, heading, position);
      setPressed(heading, -1);  // among the headings; over none, nothing is pressed
    } else {
      // Among the rows, whatever the column; past the first or last the view scrolls (a move at a time).
      setPressed(-1, dragPosition(e.row, true));
    }
    return Handled::yes;
  });
  handle<Leave>([this](const Leave &, EventContext &) {
    hoverAt(-1, -1);
    return Handled::no;
  });
  handle<MouseUp>([this](const MouseUp & e, EventContext &) {
    if (e.button == 1 && thumb_drag_.active()) {
      dragThumb(e.row, e.y);
      thumb_drag_.end();
      return Handled::yes;
    }
    if (e.button != 1 || !pressing_) return Handled::no;
    int heading = -1, position = -1;
    hitAt(e.row, e.col, heading, position);
    if (!press_on_heading_) position = dragPosition(e.row, false);
    const int pressed = pressed_position_;
    pressing_ = false;
    setPressed(-1, -1);
    if (press_on_heading_) {
      if (heading >= 0) toggleSort(heading);
    } else if (press_button_.first >= 0) {
      // A press on a button acts only if it is released on the same button of the same row.
      int under = -1, over = -1;
      hitAt(e.row, e.col, under, over);
      if (over >= 0 && over == pressed && buttonAt(localCell(e.row, e.col).second, order_[static_cast<size_t>(over)]) == press_button_) {
        button_clicked.emit(order_[static_cast<size_t>(over)], press_button_.first, press_button_.second);
      }
    } else if (position >= 0) {
      const int column = columnAt(localCell(e.row, e.col).second);
      const bool plain_cell = column >= 0 && columns_[static_cast<size_t>(column)].buttons.empty();
      if (plain_cell) {
        cursor_column_ = column;
        cursor_button_ = 0;
      }
      selectPosition(position);
      render();
      // Pressed and released on the same row: a click, not the end of a drag across rows.
      if (plain_cell && position == press_position_) cell_clicked.emit(order_[static_cast<size_t>(position)], column);
    }
    return Handled::yes;
  });
  handle<Wheel>([this](const Wheel & e, EventContext &) {
    if (e.dy == 0) return Handled::no;
    rows_.setExtent(static_cast<int>(order_.size()), visibleRows());
    rows_.scrollBy(-e.dy * wheel_pace_.step(kWheelStep, e, uiNow()));
    drawLater();
    return Handled::yes;
  });
  handle<KeyDown>([this](const KeyDown & e, EventContext &) { return key(e) ? Handled::yes : Handled::no; });
  handle<FrameStarted>([this](const FrameStarted &, EventContext &) {
    if (draw_due_) render();
    return Handled::no;
  });
  handle<FocusIn>([this](const FocusIn &, EventContext &) {
    focused_ = true;
    render();
    return Handled::no;
  });
  handle<FocusOut>([this](const FocusOut &, EventContext &) {
    focused_ = false;
    render();
    return Handled::no;
  });
}

void Table::setColumns(std::vector<TableColumn> columns) {
  columns_ = std::move(columns);
  for (TableColumn & column : columns_)
    if (!column.buttons.empty()) column.sortable = false;
  if (sort_column_ >= static_cast<int>(columns_.size())) {
    sort_column_ = -1;
    sort_order_ = SortOrder::NONE;
  }
  resort();
  render();
}

void Table::setModel(std::shared_ptr<TableModel> model) {
  model_ = std::move(model);
  const int before = selected_;
  setSelected(-1);
  rows_ = ScrollAxis();
  resort();
  render();
  if (before >= 0) selection_changed.emit(selected_);
}

void Table::setSelected(int model_row) {
  selected_ = model_row;
  selected_key_ = model_ && model_row >= 0 ? model_->rowKey(model_row) : std::nullopt;
}

void Table::modelChanged() {
  const int before = selected_;
  if (selected_ >= 0) {
    int found = -1;
    if (model_ && selected_key_) {
      for (int row = 0; row < model_->rowCount() && found < 0; row++) {
        if (model_->rowKey(row) == selected_key_) found = row;
      }
    } else if (model_ && selected_ < model_->rowCount()) {
      found = selected_;
    }
    setSelected(found);
  }
  resort();
  render();
  if (selected_ != before) selection_changed.emit(selected_);
}

void Table::setFont(TextFont font) {
  font_ = font;
  render();
}

void Table::setRowHeight(int cells) {
  row_height_ = std::max(1, cells);
  render();
}

void Table::onResize() { render(); }

void Table::drawLater() {
  // One in no tree hears of no frames.
  if (!parent()) return render();
  draw_due_ = true;
  invalidate();
}

int Table::visibleRows() const {
  int rows = getDim().first - 1;  // the heading
  return std::max(0, rows / row_height_);
}

// The scrollbar takes the last column only while the rows do not all fit; otherwise the rows reach the edge.
bool Table::scrollable() const { return static_cast<int>(order_.size()) > visibleRows(); }

void Table::resort() {
  int n = model_ ? model_->rowCount() : 0;
  order_.resize(static_cast<size_t>(n));
  for (int i = 0; i < n; i++) order_[static_cast<size_t>(i)] = i;
  if (model_ && sort_column_ >= 0 && sort_order_ != SortOrder::NONE) {
    const int column = sort_column_;
    const bool down = sort_order_ == SortOrder::DESCENDING;
    std::stable_sort(order_.begin(), order_.end(), [&](int a, int b) { return down ? model_->compare(b, a, column) < 0 : model_->compare(a, b, column) < 0; });
  }
  rows_.setExtent(n, visibleRows());
}

void Table::sortBy(int column, SortOrder order) {
  if (column < 0 || column >= static_cast<int>(columns_.size()) || order == SortOrder::NONE) {
    column = -1;
    order = SortOrder::NONE;
  }
  sort_column_ = column;
  sort_order_ = order;
  resort();
  if (selected_ >= 0) rows_.reveal(selectedPosition());
  render();
  sort_changed.emit(sort_column_, sort_order_);
}

void Table::toggleSort(int column) {
  if (column < 0 || column >= static_cast<int>(columns_.size()) || !columns_[static_cast<size_t>(column)].sortable) return;
  if (column != sort_column_) sortBy(column, SortOrder::ASCENDING);
  else if (sort_order_ == SortOrder::ASCENDING) sortBy(column, SortOrder::DESCENDING);
  else sortBy(-1, SortOrder::NONE);
}

int Table::selectedPosition() const {
  if (selected_ < 0) return -1;
  auto it = std::find(order_.begin(), order_.end(), selected_);
  return it == order_.end() ? -1 : static_cast<int>(it - order_.begin());
}

void Table::reselect(int model_row) {
  if (!model_ || model_row < 0 || model_row >= model_->rowCount()) model_row = -1;
  if (model_row == selected_) return;
  setSelected(model_row);
  render();
  selection_changed.emit(selected_);
}

void Table::select(int model_row) {
  if (!model_ || model_row < 0 || model_row >= model_->rowCount()) model_row = -1;
  if (model_row == selected_) return;
  setSelected(model_row);
  rows_.setExtent(static_cast<int>(order_.size()), visibleRows());
  if (selected_ >= 0) rows_.reveal(selectedPosition());
  drawLater();
  selection_changed.emit(selected_);
}

void Table::selectPosition(int position) {
  if (order_.empty()) return;
  select(order_[static_cast<size_t>(std::clamp(position, 0, static_cast<int>(order_.size()) - 1))]);
}

void Table::moveSelection(int delta) {
  int at = selectedPosition();
  selectPosition(at < 0 ? (delta > 0 ? 0 : static_cast<int>(order_.size()) - 1) : at + delta);
}

void Table::hitAt(int screen_row, int screen_col, int & heading, int & position) const {
  heading = position = -1;
  auto [py, px] = screenPosition();
  int y = screen_row - py, x = screen_col - px;
  if (y < 0 || y >= getDim().first || x < 0 || x >= getDim().second) return;
  if (y == 0) {
    int c = columnAt(x);
    if (c >= 0 && columns_[static_cast<size_t>(c)].sortable) heading = c;
    return;
  }
  // The row under the middle of the cell, as the view moves.
  const int at = positionAt((y - 1) / row_height_).value_or(-1);
  if ((y - 1) / row_height_ < visibleRows() && at >= 0 && at < static_cast<int>(order_.size())) position = at;
}

std::optional<int> Table::positionAt(int line) const { return body_ ? scroll_.indexAt(*body_, rows_, line) : rows_.indexAt(line); }

Table::CellHit Table::cellAt(int screen_row, int screen_col) const {
  auto [py, px] = screenPosition();
  const int y = screen_row - py, x = screen_col - px;
  if (y < 0 || y >= getDim().first || x < 0 || x >= getDim().second) return {};
  if (scrollable() && x == getDim().second - 1) return {};  // the scrollbar's column
  const int column = columnAt(x);
  if (column < 0) return {};
  const Layout l = layout();
  if (x >= l.x[static_cast<size_t>(column)] + l.width[static_cast<size_t>(column)]) return {};  // the gap after it
  if (y == 0) return {-1, column};
  const int line = (y - 1) / row_height_;
  if (line >= visibleRows()) return {};
  const int at = positionAt(line).value_or(-1);
  if (at < 0 || at >= static_cast<int>(order_.size())) return {};
  return {order_[static_cast<size_t>(at)], column};
}

std::pair<int, int> Table::columnSpan(int column) const {
  if (column < 0 || column >= static_cast<int>(columns_.size()) || !shown(static_cast<size_t>(column))) return {0, 0};
  const Layout l = layout();
  return {screenPosition().second + l.x[static_cast<size_t>(column)], l.width[static_cast<size_t>(column)]};
}

void Table::hoverAt(int screen_row, int screen_col) {
  const CellHit hit = screen_row < 0 ? CellHit{} : cellAt(screen_row, screen_col);
  if (hit == hover_) return;
  hover_ = hit;
  cell_hovered.emit(hit.row, hit.column);
}

// A press on the scrollbar's column below the heading takes the thumb (or jumps it to the pointer).
bool Table::beginThumbDrag(int screen_row, int screen_col, float pointer_y) {
  auto [py, px] = screenPosition();
  int y = screen_row - py, x = screen_col - px;
  const int track = std::max(0, getDim().first - 1), count = static_cast<int>(order_.size());
  if (!scrollable() || x != getDim().second - 1 || y < 1 || y > track) return false;
  rows_.setExtent(count, visibleRows());
  auto jump = thumb_drag_.begin(track, count, visibleRows(), rows_.shown(), trackPosition(screen_row, pointer_y));
  if (!thumb_drag_.active()) return false;
  if (jump) {
    putThumb(*jump);
    render();
  }
  return true;
}

// How far down the scrollbar's track the pointer is, with the part of a cell where the display says it.
double Table::trackPosition(int screen_row, float pointer_y) const {
  return localCell(screen_row, 0).first - 1 + (static_cast<double>(pointer_y) - screen_row);
}

// The thumb stays where the pointer put it, though rows that stay whole are at the nearest one.
void Table::putThumb(double position) {
  rows_.jumpTo(position);
  thumb_at_ = position;
  thumb_rows_ = rows_.shown();
}

double Table::thumbPosition() const { return rows_.shown() == thumb_rows_ ? thumb_at_ : rows_.shown(); }

void Table::dragThumb(int screen_row, float pointer_y) {
  const int track = std::max(0, getDim().first - 1), count = static_cast<int>(order_.size());
  rows_.setExtent(count, visibleRows());
  const double before = rows_.shown(), thumb = thumbPosition();
  putThumb(thumb_drag_.position(track, count, visibleRows(), trackPosition(screen_row, pointer_y)));
  // The pointer may be reported more finely than anything here moves, and a redraw that shows the same only delays the next.
  if (thumbPosition() == thumb) return;
  // Where the rows' plane holds the same rows as before, only it and the thumb move.
  bool same = rows_.shown() == before;
  if (!same && rows_.smooth() && body_) {
    const auto drawn = placeRows(count);
    same = drawn.first == drawn_first_ && drawn.count * row_height_ == drawn_rows_;
  }
  if (same) {
    drawScrollbar(layout(), getPlane().getStyles());
    invalidate();
  } else {
    render();
  }
}

PlaneScroll::Rows Table::placeRows(int count) {
  return scroll_.place(*body_, rows_, count, [this](int position) {
    const int row = order_[static_cast<size_t>(position)];
    return model_->rowKey(row).value_or(static_cast<uint64_t>(row));
  });
}

int Table::dragPosition(int screen_row, bool scroll) {
  const int count = static_cast<int>(order_.size());
  if (count == 0) return -1;
  rows_.setExtent(count, visibleRows());
  const int y = localCell(screen_row, 0).first;
  if (y < 1 || (y - 1) / row_height_ < 0) {
    if (scroll && rows_.offset() > 0) {
      rows_.scrollBy(-1);
      render();
    }
    return rows_.offset();
  }
  if ((y - 1) / row_height_ >= visibleRows()) {
    if (scroll && !rows_.atEnd()) {
      rows_.scrollBy(1);
      render();
    }
    return std::min(count - 1, rows_.offset() + visibleRows() - 1);
  }
  const auto at = positionAt((y - 1) / row_height_);
  return at ? std::clamp(*at, 0, count - 1) : -1;
}

void Table::setPressed(int heading, int position) {
  if (heading == pressed_heading_ && position == pressed_position_) return;
  pressed_heading_ = heading;
  pressed_position_ = position;
  render();
}

int Table::columnWidth(size_t c) const {
  const TableColumn & column = columns_[c];
  if (column.buttons.empty()) return column.width;
  int w = static_cast<int>(column.buttons.size()) - 1;  // one cell between buttons
  for (const ButtonFace & face : column.buttons) w += face.width();
  return w;
}

std::pair<int, int> Table::buttonAt(int local_col, int model_row) const {
  const int c = columnAt(local_col);
  if (c < 0 || columns_[static_cast<size_t>(c)].buttons.empty()) return {-1, -1};
  int x = layout().x[static_cast<size_t>(c)];
  for (size_t i = 0; i < columns_[static_cast<size_t>(c)].buttons.size(); i++) {
    const int w = columns_[static_cast<size_t>(c)].buttons[i].width();
    if (local_col >= x && local_col < x + w) {
      if (model_row >= 0 && model_ && !model_->buttonShown(model_row, c, static_cast<int>(i))) return {-1, -1};
      return {c, static_cast<int>(i)};
    }
    x += w + 1;
  }
  return {-1, -1};
}

int Table::columnAt(int local_col) const {
  Layout l = layout();
  int found = -1;
  for (size_t i = 0; i < l.x.size(); i++) {
    if (l.width[i] == 0 && columns_[i].icon) continue;  // not shown
    if (local_col >= l.x[i]) found = static_cast<int>(i);
  }
  if (found >= 0 && local_col >= l.x[static_cast<size_t>(found)] + l.width[static_cast<size_t>(found)] + kGap) return -1;
  return found;
}

bool Table::key(const KeyDown & e) {
  if (e.mods.alt || e.mods.meta) return false;
  const int page = std::max(1, visibleRows() - 1);
  if (e.mods.ctrl) {
    if (e.mods.shift) return false;  // Ctrl+Shift+P is the command palette's, not Ctrl+P
    if (e.key == 'n') moveSelection(1);
    else if (e.key == 'p') moveSelection(-1);
    else if (e.key == 'b') moveCursor(-1);
    else if (e.key == 'f') moveCursor(1);
    else return false;
    return true;
  }
  if (e.key == Key::Down) moveSelection(1);
  else if (e.key == Key::Up) moveSelection(-1);
  else if (e.key == Key::PageDown) moveSelection(page);
  else if (e.key == Key::PageUp) moveSelection(-page);
  else if (e.key == Key::Home) selectPosition(0);
  else if (e.key == Key::End) selectPosition(static_cast<int>(order_.size()) - 1);
  else if (e.key == Key::Left) moveCursor(-1);
  else if (e.key == Key::Right) moveCursor(1);
  else if (e.key == Key::Enter) {
    if (selected_ >= 0) {
      const auto [column, button] = cursorStop();
      if (column >= 0 && !columns_[static_cast<size_t>(column)].buttons.empty()) {
        button_clicked.emit(selected_, column, button);
      } else {
        if (column >= 0) cell_activated.emit(selected_, column);
        activated.emit(selected_);
      }
    }
  } else {
    return false;
  }
  return true;
}

std::vector<std::pair<int, int>> Table::stops() const {
  std::vector<std::pair<int, int>> out;
  for (size_t c = 0; c < columns_.size(); c++) {
    if (!shown(c)) continue;
    const int n = std::max<int>(1, static_cast<int>(columns_[c].buttons.size()));
    for (int i = 0; i < n; i++) {
      if (!columns_[c].buttons.empty() && selected_ >= 0 && model_ && !model_->buttonShown(selected_, static_cast<int>(c), i)) continue;
      out.push_back({static_cast<int>(c), i});
    }
  }
  return out;
}

std::pair<int, int> Table::cursorStop() const {
  const auto all = stops();
  if (all.empty()) return {-1, -1};
  for (const auto & stop : all)
    if (stop >= std::pair<int, int>{cursor_column_, cursor_button_}) return stop;
  return all.back();
}

void Table::scrollToPosition(int position) {
  rows_.setExtent(static_cast<int>(order_.size()), visibleRows());
  rows_.jumpTo(position);  // a view put back as it was, not a scroll the person asked for: no easing
  render();
}

int Table::cursorColumn() const { return cursorStop().first; }
int Table::cursorButton() const { return cursorStop().second; }

void Table::setCursor(int column, int button) {
  if (column < 0 || column >= static_cast<int>(columns_.size())) return;
  cursor_column_ = column;
  cursor_button_ = std::max(0, button);
  render();
}

void Table::moveCursor(int delta) {
  const auto all = stops();
  if (all.empty()) return;
  const auto at = std::find(all.begin(), all.end(), cursorStop());
  const int i = std::clamp(static_cast<int>(at - all.begin()) + delta, 0, static_cast<int>(all.size()) - 1);
  cursor_column_ = all[static_cast<size_t>(i)].first;
  cursor_button_ = all[static_cast<size_t>(i)].second;
  drawLater();
}

void Table::cursorSpan(const Layout & l, std::pair<int, int> stop, int & x, int & width) const {
  const size_t c = static_cast<size_t>(stop.first);
  x = l.x[c];
  width = l.width[c];
  if (columns_[c].buttons.empty()) return;
  for (int i = 0; i < stop.second; i++) x += columns_[c].buttons[static_cast<size_t>(i)].width() + 1;
  width = columns_[c].buttons[static_cast<size_t>(stop.second)].width();
}

Table::Layout Table::layout() const {
  Layout l;
  const int cols = getDim().second;
  const int usable = scrollable() ? std::max(0, cols - 1) : cols;  // the last column is the scrollbar, if there is one
  int fixed = 0, flex = 0, count = 0;
  for (size_t i = 0; i < columns_.size(); i++) {
    if (!shown(i)) continue;
    count++;
    if (columnWidth(i) > 0) fixed += columnWidth(i);
    else flex++;
  }
  int gaps = count == 0 ? 0 : kGap * (count - 1);
  int left = std::max(0, usable - fixed - gaps);
  int share = flex ? std::max(kMinFlexWidth, left / flex) : 0;
  int x = 0;
  for (size_t i = 0; i < columns_.size(); i++) {
    if (!shown(i)) {
      l.x.push_back(x);
      l.width.push_back(0);
      continue;
    }
    int w = columnWidth(i) > 0 ? columnWidth(i) : share;
    l.x.push_back(x);
    l.width.push_back(w);
    x += w + kGap;
  }
  l.scrollbar_x = scrollable() ? cols - 1 : -1;
  return l;
}

bool Table::shown(size_t c) const {
  if (!columns_[c].icon || columns_[c].icon_fallback) return true;
  int h = 0, w = 0;
  return getPlane().cellPixelSize(h, w) && h > 0 && w > 0;
}

bool Table::animating() const { return rows_.animating(); }

bool Table::tick(double seconds) {
  if (!rows_.animating()) return false;
  if (body_) scroll_.advance(*body_, rows_, seconds);
  render();
  return rows_.animating();
}

void Table::render() {
  draw_due_ = false;
  if (!hasPlane()) return;
  auto [rows, cols] = getDim();
  if (rows <= 0 || cols <= 0) return;
  const StyleProvider & styles = getPlane().getStyles();
  const int count = static_cast<int>(order_.size()), view = visibleRows();
  const bool smooth = getPlane().smoothScroll() && !styles.reducedMotion() && row_height_ == 1;
  rows_.setSmooth(smooth);
  rows_.setExtent(count, view);
  getPlane().erase();
  setFgColor(styles.window_fg_color);
  setBgColor(styles.window_bg_color);
  fill();
  Layout l = layout();
  drawHeading(l, styles);
  drawScrollbar(l, styles);

  // The rows are on a plane of their own under the heading, beside the scrollbar's column.
  if (!body_) {
    body_ = getPlane().createChild();
    body_->setVisible(shown_);
  }
  getPlane().placeChild(*body_, 1, 0);
  body_->resize(view * row_height_, l.scrollbar_x < 0 ? cols : std::max(0, cols - 1));
  const auto drawn = placeRows(count);
  body_->erase();
  swapPlane(body_);  // the drawing helpers now draw on the rows' plane; body_ holds the table's own
  setFgColor(styles.window_fg_color);
  setBgColor(styles.window_bg_color);
  drawn_first_ = drawn.first;
  drawn_rows_ = drawn.count * row_height_;
  for (int i = 0; i < drawn.count && drawn.first + i < count; i++) drawRow(l, styles, drawn.first + i, i * row_height_);
  swapPlane(body_);
  setFgColor(styles.window_fg_color);
  setBgColor(styles.window_bg_color);
}

Table & Table::setVisible(bool visible) {
  shown_ = visible;
  Widget::setVisible(visible);
  if (body_) body_->setVisible(visible);
  return *this;
}

void Table::drawHeading(const Layout & l, const StyleProvider & styles) {
  const int cols = getDim().second;
  setFgColor(styles.window_accent_fg_color);
  setBgColor(styles.heading_bg_color);
  putstr(0, 0, std::string(static_cast<size_t>(cols), ' '));
  for (size_t i = 0; i < columns_.size(); i++) {
    if (l.width[i] == 0) continue;
    std::string title = columns_[i].title;
    if (static_cast<int>(i) == sort_column_) title += sort_order_ == SortOrder::DESCENDING ? " ▼" : " ▲";
    // A heading that does not fit loses its end, but keeps the arrow: the sorted column must say so.
    if (utf8::displayWidth(title) > l.width[i] && static_cast<int>(i) == sort_column_) {
      std::string arrow = sort_order_ == SortOrder::DESCENDING ? " ▼" : " ▲";
      title = Plane::cutToCells(columns_[i].title, std::max(0, l.width[i] - 2), TextOverflow::CLIP) + arrow;
    }
    const bool pressed = static_cast<int>(i) == pressed_heading_;
    if (pressed) setBgColor(styles.button_pressed_bg_color);
    putText(0, l.x[i], l.width[i], title, TextStyle{font_, TextOverflow::ELLIPSIS, kBoldFace, textAlign(columns_[i].align)});
    if (pressed) setBgColor(styles.heading_bg_color);
  }
}

// Icons are made for the window's background: light ink on a dark window, dark on a light one.
static bool lightIcons(const StyleProvider & styles) {
  const std::array<uint8_t, 3> w = styles.window_bg_color.toSrgb8();
  return 0.2126f * static_cast<float>(w[0]) + 0.7152f * static_cast<float>(w[1]) + 0.0722f * static_cast<float>(w[2]) < 127.5f;
}

void Table::drawRow(const Layout & l, const StyleProvider & styles, int position, int y) {
  const int cols = getDim().second;
  const int model_row = order_[static_cast<size_t>(position)];
  const bool selected = model_row == selected_;
  const bool pressed = position == pressed_position_;
  // The selected row is tinted (as a pressed one is); the cursor's cell on it is the bar.
  Color bg = pressed ? styles.row_pressed_bg_color : selected ? styles.row_selected_bg_color : styles.window_bg_color;
  Color fg = pressed ? styles.window_accent_fg_color : styles.window_fg_color;
  const Color bar_bg = focused_ ? styles.highlight_bg_color : styles.highlight_unfocused_bg_color;
  const Color bar_fg = focused_ ? styles.highlight_fg_color : styles.window_fg_color;
  setBgColor(bg);
  setFgColor(fg);
  for (int r = 0; r < row_height_; r++) putstr(y + r, 0, std::string(static_cast<size_t>(cols), ' '));
  const auto stop = cursorStop();
  auto paintCursorCell = [&](int x, int width) {
    setBgColor(bar_bg);
    setFgColor(bar_fg);
    for (int r = 0; r < row_height_; r++) putstr(y + r, x, std::string(static_cast<size_t>(width), ' '));
  };
  for (size_t c = 0; c < columns_.size(); c++) {
    const int col = static_cast<int>(c);
    if (l.width[c] == 0) continue;
    const bool cursor_here = selected && stop.first == col;
    setBgColor(bg);
    setFgColor(fg);
    if (columns_[c].icon) {
      if (cursor_here) paintCursorCell(l.x[c], l.width[c]);
      int ph = 0, pw = 0;
      const auto picture = getPlane().cellPixelSize(ph, pw) && ph > 0 && pw > 0 ? model_->icon(model_row, col) : nullptr;
      if (picture) {
        drawIcon(y, l.x[c], l.width[c], picture, cursor_here && focused_, styles.highlight_bg_color, styles.highlight_fg_color, lightIcons(styles));
      } else if (columns_[c].icon_fallback) {
        const std::string symbol = model_->iconFallback(model_row, col);
        if (!symbol.empty()) {
          if (const auto symbol_color = cursor_here ? std::nullopt : model_->iconFallbackColor(model_row, col)) setFgColor(*symbol_color);
          putstr(y, l.x[c], symbol);
        }
      }
      continue;
    }
    if (!columns_[c].buttons.empty()) {
      int x = l.x[c];
      for (size_t i = 0; i < columns_[c].buttons.size(); i++) {
        const ButtonFace & face = columns_[c].buttons[i];
        if (!model_->buttonShown(model_row, col, static_cast<int>(i))) {
          x += face.width() + 1;  // not on this row: its place stays empty
          continue;
        }
        const bool here = cursor_here && stop.second == static_cast<int>(i);
        if (here) paintCursorCell(x, face.width());
        else {
          setBgColor(bg);
          setFgColor(pressed ? fg : styles.window_accent_fg_color);
        }
        putstr(y + row_height_ / 2, x, face.glyph);
        x += face.width() + 1;
      }
      continue;
    }
    const Color cell_bg = cursor_here ? bar_bg : bg;
    const Color cell_fg = cursor_here ? bar_fg : fg;
    if (cursor_here) paintCursorCell(l.x[c], l.width[c]);
    std::optional<Color> color = model_->color(model_row, col);
    if (columns_[c].trace) {
      // The area under the line is filled in the line's colour, whether or not the row has a trend colour.
      const Color line = color.value_or(cell_fg);
      TraceLook look{cell_bg, line, line, 4.0f, model_->traceLight(model_row, col)};
      uint64_t id = (static_cast<uint64_t>(model_row) + 1) * 64 + static_cast<uint64_t>(c) + 1;
      // A series that covers part of the span is that part of the cell, at the right end.
      const double span = std::clamp(model_->traceSpan(model_row, col), 0.0, 1.0);
      const int width = l.width[c];
      const int shown = span >= 1.0 ? width : std::clamp(static_cast<int>(std::lround(span * width)), 1, width);
      charts_.drawTrace(getPlane(), y, l.x[c] + (width - shown), row_height_, shown, model_->trace(model_row, col), look, 0, drawn_rows_, id);
      setBgColor(bg);
    } else {
      setBgColor(cell_bg);
      setFgColor(cursor_here || pressed ? cell_fg : color.value_or(cell_fg));
      putText(y + row_height_ / 2, l.x[c], l.width[c], model_->text(model_row, col), TextStyle{font_, TextOverflow::ELLIPSIS, kPlainFace, textAlign(columns_[c].align)});
    }
  }
}

// The display fits the picture into the cell's box, as large as it goes with its proportions kept. On the focused
// selection the picture is desaturated and recoloured as a duotone between the highlight's background and its
// foreground (`paper`, `ink`), alpha kept, so a logo keeps its detail on the highlight whatever the highlight's
// colours are (tinting by the foreground alone makes every pixel black where the foreground is). The picture's own
// ink is taken to be what stands out from the window's background, so it becomes the highlight's foreground: the
// inversion, where the highlight's polarity differs from the window's. It has a key of its own, so the plain picture
// stays shared.
void Table::drawIcon(int y, int x, int width, const std::shared_ptr<const TableIcon> & icon, bool inverted, const Color & paper, const Color & ink,
                     bool light_ink) {
  if (!icon || (!icon->pixels && !icon->png) || icon->width <= 0 || icon->height <= 0) return;
  const std::array<uint8_t, 3> pa = paper.toSrgb8(), in = ink.toSrgb8();
  auto render = [icon, inverted, pa, in, light_ink] {
    auto pixels = icon->pixels ? *icon->pixels : pngPixels(*icon->png, icon->width, icon->height);
    if (inverted) {
      for (uint32_t & p : pixels) {
        auto * b = reinterpret_cast<unsigned char *>(&p);  // bytes R, G, B, A in memory
        const float gray = (0.2126f * static_cast<float>(b[0]) + 0.7152f * static_cast<float>(b[1]) + 0.0722f * static_cast<float>(b[2])) / 255.0f;
        const float t = light_ink ? gray : 1.0f - gray;  // how much of the picture's ink is here
        for (size_t k = 0; k < 3; k++) b[k] = static_cast<unsigned char>(std::lround(static_cast<float>(pa[k]) + t * (static_cast<float>(in[k]) - static_cast<float>(pa[k]))));
      }
    }
    return pixels;
  };
  getPlane().drawSharedImageFitted(y, x, row_height_, width, ImageKey{inverted ? "icon-inverted" : "icon", icon->id}, icon->width, icon->height, render, 0,
                                   drawn_rows_, inverted ? nullptr : icon->png);
}

void Table::drawScrollbar(const Layout & l, const StyleProvider & styles) {
  if (l.scrollbar_x < 0) return;
  cellui::drawScrollbar(getPlane(), 1, l.scrollbar_x, std::max(0, getDim().first - 1), static_cast<int>(order_.size()), visibleRows(), thumbPosition(),
                        styles.window_bg_color, styles.theme.surface_overlay, styles.window_accent_fg_color);
}

}  // namespace cellui

namespace cellui {

namespace {

std::string rowId(const TableModel & model, int row) {
  if (auto key = model.rowKey(row)) return "k" + std::to_string(*key);
  return "r" + std::to_string(row);
}

}  // namespace

SemanticInfo Table::semantics() const { return semanticInfo(Role::Table); }

std::vector<SemanticPart> Table::semanticParts() const {
  std::vector<SemanticPart> parts;
  for (size_t c = 0; c < columns_.size(); c++) {
    SemanticPart header;
    header.id = "h" + std::to_string(c);
    header.role = Role::ColumnHeader;
    header.name = columns_[c].title;
    const bool sorted = sort_column_ == static_cast<int>(c) && sort_order_ != SortOrder::NONE;
    header.state.selected = sorted;
    header.value = sorted ? std::string(sort_order_ == SortOrder::ASCENDING ? "ascending" : "descending") : std::string();
    if (columns_[c].sortable && columns_[c].buttons.empty()) header.actions.push_back(Action::Press);
    parts.push_back(std::move(header));
  }
  if (!model_) return parts;
  size_t name_column = 0;
  while (name_column < columns_.size() && (columns_[name_column].trace || columns_[name_column].icon || !columns_[name_column].buttons.empty())) name_column++;
  for (int row : order_) {
    SemanticPart part;
    part.id = rowId(*model_, row);
    part.role = Role::Row;
    if (name_column < columns_.size()) part.name = model_->text(row, static_cast<int>(name_column));
    part.state.selected = row == selected_;
    part.actions = {Action::Select, Action::Press};
    for (size_t c = 0; c < columns_.size(); c++) {
      SemanticPart cell;
      cell.id = part.id + "/c" + std::to_string(c);
      cell.role = Role::Cell;
      cell.name = columns_[c].title;
      const bool data = !columns_[c].trace && !columns_[c].icon && columns_[c].buttons.empty();
      if (data) {
        if (auto number = model_->number(row, static_cast<int>(c))) cell.value = *number;
        else cell.value = model_->text(row, static_cast<int>(c));
      }
      cell.state.selected = part.state.selected && cursorColumn() == static_cast<int>(c);
      part.children.push_back(std::move(cell));
    }
    parts.push_back(std::move(part));
  }
  return parts;
}

ActionResult Table::performPart(const std::string & id, const ActionRequest & request) {
  if (!semanticActionAvailable()) return ActionResult::Unavailable;
  if (!id.empty() && id[0] == 'h') {
    const int column = std::atoi(id.c_str() + 1);
    if (request.action != Action::Press) return ActionResult::Unsupported;
    if (column < 0 || column >= static_cast<int>(columns_.size()) || !columns_[static_cast<size_t>(column)].sortable) return ActionResult::Unavailable;
    toggleSort(column);
    return ActionResult::Applied;
  }
  if (!model_) return ActionResult::Unavailable;
  for (int row : order_) {
    if (rowId(*model_, row) != id) continue;
    if (request.action == Action::Select) {
      select(row);
      return ActionResult::Applied;
    }
    if (request.action == Action::Press) {
      select(row);
      activated.emit(row);
      return ActionResult::Applied;
    }
    return ActionResult::Unsupported;
  }
  return ActionResult::Unavailable;
}

}  // namespace cellui

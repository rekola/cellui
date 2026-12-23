#include <cellui/ChartModal.h>

#include <cellui/Input.h>
#include <cellui/Utf8.h>

#include <format>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace cellui {

namespace {

// The chart takes this much of the screen, at most so many cells, and keeps a margin of cells round what it draws.
constexpr int kMaxCols = 110, kMaxRows = 30;
constexpr int kMarginCols = 3, kMarginRows = 1;
constexpr float kLineWidth = 2.0f;
constexpr double kBorderWidth = 1.0;  // logical pixels
constexpr float kBorderAlpha = 0.35f;  // faint: the line is what the eye is meant to go to
constexpr int kMinChartRows = 3;

// A short number: five significant digits, a point whatever the locale (std::format never consults it).
std::string shortNumber(float v) { return std::format("{:.5g}", static_cast<double>(v)); }

const TextStyle kLeft{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, TextAlign::LEFT};
const TextStyle kRight{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, TextAlign::RIGHT};
const TextStyle kTitle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kBoldFace, TextAlign::LEFT};

}  // namespace

ChartModal::ChartModal(Widget & root, Plane & screen, EventLoop & loop, const Charts & charts, ChartData data)
    : ModalDialog(root, screen, loop), charts_(charts) {
  assign(std::move(data));
}

void ChartModal::assign(ChartData data) {
  title_ = std::move(data.title);
  format_ = std::move(data.format);
  color_ = data.color;
  values_.clear();
  labels_.clear();
  notes_.clear();
  light_.clear();
  at_.clear();
  broken_.clear();
  status_ = std::move(data.status);
  domain_.reset();
  // A place for each value, in order: else the values are spaced evenly.
  bool timed = data.at.size() == data.values.size() && !data.at.empty();
  for (size_t i = 0; timed && i < data.at.size(); i++) timed = std::isfinite(data.at[i]) && (i == 0 || data.at[i] >= data.at[i - 1]);
  const bool marked = data.broken.size() == data.values.size();
  if (timed && data.domain && std::isfinite(data.domain->first) && std::isfinite(data.domain->second) && data.domain->second > data.domain->first) domain_ = data.domain;
  const bool labelled = data.labels.size() == data.values.size(), lit = data.light.size() == data.values.size(), noted = data.notes.size() == data.values.size();
  bool carried = false;
  for (size_t i = 0; i < data.values.size(); i++) {
    if (!std::isfinite(data.values[i])) {
      carried = carried || (marked && i > 0 && data.broken[i]);
      continue;
    }
    values_.push_back(data.values[i]);
    if (labelled) labels_.push_back(std::move(data.labels[i]));
    if (noted) notes_.push_back(std::move(data.notes[i]));
    if (lit) light_.push_back(data.light[i]);
    if (timed) at_.push_back(data.at[i]);
    // A stretch to a value that is left out is the stretch to the next one that stays: it is not solid either.
    if (marked) {
      broken_.push_back(static_cast<uint8_t>(data.broken[i] || carried));
      carried = false;
    }
  }
  cursor_ = values_.empty() ? 0 : values_.size() - 1;
}

bool ChartModal::placed(double & left, double & right) const {
  if (at_.size() < 2 || at_.size() != values_.size()) return false;
  left = domain_ ? domain_->first : at_.front();
  right = domain_ ? domain_->second : at_.back();
  return right > left;
}

size_t ChartModal::nearest(double x) const {
  if (values_.empty()) return 0;
  double left, right;
  if (!placed(left, right)) return static_cast<size_t>(std::clamp<long>(std::lround(std::clamp(x, 0.0, 1.0) * static_cast<double>(values_.size() - 1)), 0, static_cast<long>(values_.size()) - 1));
  const auto after = std::lower_bound(at_.begin(), at_.end(), x);
  if (after == at_.begin()) return 0;
  if (after == at_.end()) return at_.size() - 1;
  const size_t i = static_cast<size_t>(after - at_.begin());
  return x - at_[i - 1] <= at_[i] - x ? i - 1 : i;  // the earlier of two equally near
}

void ChartModal::update(ChartData data) {
  const bool latest = values_.empty() || cursor_ + 1 >= values_.size();
  double left, right, was = 0;
  const bool timed = placed(left, right);
  if (timed) was = at_[cursor_];
  const double along = values_.size() > 1 ? static_cast<double>(cursor_) / static_cast<double>(values_.size() - 1) : 1.0;
  assign(std::move(data));
  if (values_.empty()) cursor_ = 0;
  else if (latest) cursor_ = values_.size() - 1;
  else cursor_ = placed(left, right) && timed ? nearest(was) : nearest(along);
  relayout();
}

void ChartModal::setData(ChartData data) {
  // The cursor stays where it is along the chart, whatever the length of the new series, unless the pointer is over the chart: the
  // cursor is under it, as if it had just moved there (the line may start elsewhere, with other value labels).
  const double along = values_.size() > 1 ? static_cast<double>(cursor_) / static_cast<double>(values_.size() - 1) : 1.0;
  assign(std::move(data));
  if (values_.size() > 1) cursor_ = static_cast<size_t>(std::lround(along * static_cast<double>(values_.size() - 1)));
  relayout();
  if (pointer_known_ && !pointer_away_) {
    if (const int i = indexAt(pointer_row_, pointer_col_, pointer_x_); i >= 0) setCursor(static_cast<size_t>(i));
  }
}

std::string ChartModal::formatted(float v) const { return format_ ? format_(v) : shortNumber(v); }

void ChartModal::setCursor(size_t index) {
  if (values_.empty()) return;
  index = std::min(index, values_.size() - 1);
  if (index == cursor_) return;
  cursor_ = index;
  relayout();
}

std::string ChartModal::reading() const {
  if (values_.empty()) return {};
  std::string text = formatted(values_[cursor_]);
  if (!labels_.empty() && !labels_[cursor_].empty()) text = labels_[cursor_] + "  " + text;
  if (!notes_.empty() && !notes_[cursor_].empty()) text += "  " + notes_[cursor_];
  return text;
}

bool ChartModal::inside(int screen_row, int screen_col) const {
  return screen_row >= top_ && screen_row < top_ + rows_ && screen_col >= left_ && screen_col < left_ + cols_;
}

int ChartModal::indexAt(int screen_row, int screen_col, float screen_x) const {
  const int row = screen_row - top_, col = screen_col - left_;
  if (values_.empty() || row < chart_row_ || row >= chart_row_ + chart_rows_ || col < chart_col_ || col >= chart_col_ + chart_cols_) return -1;
  // The pointer's own position, not its cell's: with a fraction (where the display has a precise pointer) the points are told
  // apart by less than a cell. A whole x is the pointer somewhere in its cell: take the middle.
  double x = static_cast<double>(screen_x) - left_;
  if (x == std::floor(x)) x += 0.5;
  const double f = std::clamp((x - chart_col_) / static_cast<double>(chart_cols_), 0.0, 1.0);
  // Where the values have places the pointer is at a place: the value nearest to it, whatever the gaps between values.
  if (double left, right; placed(left, right)) return static_cast<int>(nearest(left + f * (right - left)));
  return static_cast<int>(nearest(f));
}

void ChartModal::layout(Plane & screen, int rows, int cols) {
  rows_ = std::min(std::min(std::max(rows * 7 / 10, 10), kMaxRows), rows);
  cols_ = std::min(std::min(std::max(cols * 3 / 4, 30), kMaxCols), cols);
  if (!plane_) {
    plane_ = screen.createChild();
    plane_->setMouseCursor(MouseCursor::DEFAULT);
    // Over the scrim, with no raised area of its own (no shadow): only the chart, in a box with rounded corners and a thin border in
    // the line's colour where the display draws them (the window; a terminal shows neither).
    plane_->setElevation(screen.getStyles().theme.elevation.modal);
    plane_->setElevationArea(false);
    plane_->setCornerRadius(screen.getStyles().theme.dialog_radius_px);
    plane_->setBorder(color_.value_or(screen.getStyles().line_high_color), kBorderWidth, kBorderAlpha);
  }
  plane_->resize(rows_, cols_);
  // Everything is drawn again, the picture included: a series with wider value labels starts the line further right, and a picture
  // left at its old place would stay under or over the new one. (The same picture drawn again is not sent again.)
  plane_->erase();
  const StyleProvider & styles = plane_->getStyles();
  const Color bg = styles.window_bg_color, fg = styles.window_fg_color, strong = styles.window_accent_fg_color, quiet = styles.theme.text_secondary;
  plane_->setFgColor(fg);
  plane_->setBgColor(bg);
  for (int y = 0; y < rows_; y++) plane_->putstr(y, 0, std::string(static_cast<size_t>(cols_), ' '));

  // The title and the reading on the top row, the chart under them with its value labels at the left, the first and the last
  // label of the x axis on the bottom row.
  const int inner = cols_ - 2 * kMarginCols;
  const std::string text = reading();
  const int reading_cols = std::min(inner / 2, utf8::displayWidth(text) + 2);
  plane_->setFgColor(strong);
  plane_->putText(kMarginRows, kMarginCols, std::max(1, inner - reading_cols - 1), title_, kTitle);
  plane_->setFgColor(fg);
  plane_->putText(kMarginRows, cols_ - kMarginCols - reading_cols, reading_cols, text, kRight);

  chart_row_ = kMarginRows + 1;
  chart_rows_ = std::max(kMinChartRows, rows_ - 2 * kMarginRows - 2);
  const int axis_row = chart_row_ + chart_rows_;  // the x labels, under the chart
  if (values_.empty()) {
    chart_cols_ = 0;
    // No values: what the owner says of it ("Loading history...") in the middle, quietly.
    if (!status_.empty()) {
      plane_->setFgColor(quiet);
      plane_->putText(chart_row_ + chart_rows_ / 2, kMarginCols, std::max(1, inner), status_, TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, TextAlign::CENTER});
    }
  } else {
    float low = values_[0], high = values_[0];
    for (float v : values_) {
      low = std::min(low, v);
      high = std::max(high, v);
    }
    std::string top = formatted(high), bottom = formatted(low), middle = formatted(low + (high - low) / 2);
    const bool flat = !(high > low);
    int gutter = std::max(utf8::displayWidth(top), utf8::displayWidth(bottom));
    if (flat) gutter = utf8::displayWidth(top);
    gutter = std::min(gutter + 1, inner / 3);
    chart_col_ = kMarginCols + gutter + 1;
    chart_cols_ = std::max(1, cols_ - kMarginCols - chart_col_);

    plane_->setFgColor(quiet);
    if (flat) {
      plane_->putText(chart_row_ + chart_rows_ / 2, kMarginCols, gutter, top, kRight);
    } else {
      plane_->putText(chart_row_, kMarginCols, gutter, top, kRight);
      if (chart_rows_ >= 7) plane_->putText(chart_row_ + chart_rows_ / 2, kMarginCols, gutter, middle, kRight);
      plane_->putText(chart_row_ + chart_rows_ - 1, kMarginCols, gutter, bottom, kRight);
    }
    TraceLook look{bg, color_.value_or(styles.line_high_color), color_.value_or(styles.line_high_color)};
    look.light = light_;
    look.line_width = kLineWidth;
    look.at = at_;
    look.domain = domain_;
    look.broken = broken_;
    if (pointer_away_) look.cursor.reset();
    else look.cursor = trace_image::placeOf(values_, look, cursor_);

    // The x labels stand under the places of their values: the first where the line starts and the last where it ends (the
    // edges, where the line fills the width). The status, if there is one, between them.
    if (!labels_.empty()) {
      const auto column = [&](size_t index) { return static_cast<int>(std::lround(trace_image::placeOf(values_, look, index) * static_cast<float>(std::max(1, chart_cols_ - 1)))); };
      const int start = values_.size() > 1 ? column(0) : 0, end = values_.size() > 1 ? column(values_.size() - 1) : chart_cols_ - 1;
      const int half = std::max(1, chart_cols_ / 2);
      const int first_cols = std::max(1, std::min(half, chart_cols_ - start));
      plane_->putText(axis_row, chart_col_ + start, first_cols, labels_.front(), kLeft);
      if (values_.size() > 1) {
        const int last_cols = std::max(1, std::min(half, end + 1));
        plane_->putText(axis_row, chart_col_ + end + 1 - last_cols, last_cols, labels_.back(), kRight);
      }
    }
    if (!status_.empty()) {
      const int taken = labels_.empty() ? 0 : std::min(chart_cols_ / 3, std::max(utf8::displayWidth(labels_.front()), utf8::displayWidth(labels_.back())) + 1);
      const int room = chart_cols_ - 2 * taken;
      if (room >= 8) plane_->putText(axis_row, chart_col_ + taken, room, status_, TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, TextAlign::CENTER});
    }
    charts_.drawTrace(*plane_, chart_row_, chart_col_, chart_rows_, chart_cols_, values_, look, 0, rows_, 1);
  }

  top_ = (rows - rows_) / 2;
  left_ = (cols - cols_) / 2;
  plane_->move(top_, left_);
  plane_->moveToTop();
}

void ChartModal::keyDown(const KeyDown & e) {
  // Up and Down are the owner's and say nothing of the cursor: it is not drawn again where the pointer is not.
  if (e.key == Key::Up || e.key == Key::Down) {
    if (onStep) onStep(e.key == Key::Up ? -1 : 1);
    return;
  }
  showCursor();
  const bool plain = !e.mods.alt && !e.mods.meta;
  if (e.key == Key::Escape || e.key == Key::Enter || (plain && !e.mods.ctrl && e.key == 'q') || (e.mods.ctrl && e.key == 'g')) {
    done(0);
    return;
  }
  const long last = static_cast<long>(values_.size()) - 1;
  const long page = std::max<long>(1, static_cast<long>(values_.size()) / 10);
  long to = static_cast<long>(cursor_);
  if (e.key == Key::Left || (e.mods.ctrl && e.key == 'b')) to -= 1;
  else if (e.key == Key::Right || (e.mods.ctrl && e.key == 'f')) to += 1;
  else if (e.key == Key::PageUp) to -= page;
  else if (e.key == Key::PageDown) to += page;
  else if (e.key == Key::Home) to = 0;
  else if (e.key == Key::End) to = last;
  else return;
  setCursor(static_cast<size_t>(std::clamp<long>(to, 0, std::max<long>(0, last))));
}

void ChartModal::mouseDown(const MouseDown & e) {
  if (e.button != 1) return;
  pointer_known_ = true;
  pointer_row_ = e.row;
  pointer_col_ = e.col;
  pointer_x_ = e.x;
  if (inside(e.row, e.col)) showCursor();
  if (const int i = indexAt(e.row, e.col, e.x); i >= 0) setCursor(static_cast<size_t>(i));
  else if (!inside(e.row, e.col)) done(0);  // a click away from the chart puts it away
}

void ChartModal::mouseMove(const MouseMove & e) {
  pointer_known_ = true;
  pointer_row_ = e.row;
  pointer_col_ = e.col;
  pointer_x_ = e.x;
  // The cursor is drawn while the pointer is over the box; away from it only the reading stays.
  if (inside(e.row, e.col)) showCursor();
  else if (!pointer_away_) {
    pointer_away_ = true;
    relayout();
  }
  if (const int i = indexAt(e.row, e.col, e.x); i >= 0) setCursor(static_cast<size_t>(i));
}

void ChartModal::showCursor() {
  if (!pointer_away_) return;
  pointer_away_ = false;
  relayout();
}

}  // namespace cellui

namespace cellui {

SemanticInfo ChartModal::semantics() const {
  SemanticInfo info;
  info.role = Role::Dialog;
  info.name = title_;
  info.description = status_;
  return info;
}

std::vector<SemanticPart> ChartModal::semanticParts() const {
  std::vector<SemanticPart> parts;
  if (!values_.empty()) {
    SemanticPart cursor;
    cursor.id = "cursor";
    cursor.role = Role::SpinButton;
    cursor.name = "Cursor";
    cursor.value = RangeValue{static_cast<double>(cursor_), 0.0, static_cast<double>(values_.size() - 1), 1.0};
    cursor.actions = {Action::SetValue};
    parts.push_back(std::move(cursor));
    SemanticPart reading;
    reading.id = "reading";
    reading.role = Role::Text;
    reading.name = "Reading";
    reading.value = this->reading();
    parts.push_back(std::move(reading));
  }
  SemanticPart close;
  close.id = "close";
  close.role = Role::Button;
  close.name = "Close";
  close.actions = {Action::Press};
  parts.push_back(std::move(close));
  return parts;
}

ActionResult ChartModal::performPart(const std::string & id, const ActionRequest & request) {
  if (id == "close") {
    if (request.action != Action::Press) return ActionResult::Unsupported;
    done(0);
    return ActionResult::Applied;
  }
  if (id == "cursor" && !values_.empty()) {
    if (request.action != Action::SetValue) return ActionResult::Unsupported;
    double n;
    if (const auto * i = std::get_if<int64_t>(&request.argument)) n = static_cast<double>(*i);
    else if (const auto * d = std::get_if<double>(&request.argument)) n = *d;
    else return ActionResult::InvalidArgument;
    if (n < 0 || n >= static_cast<double>(values_.size())) return ActionResult::InvalidArgument;
    setCursor(static_cast<size_t>(n));
    return ActionResult::Applied;
  }
  return ActionResult::Unavailable;
}

}  // namespace cellui

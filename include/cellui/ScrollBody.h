#pragma once

#include <cellui/Color.h>
#include <cellui/Plane.h>
#include <cellui/PlaneScroll.h>
#include <cellui/Scrollbar.h>
#include <cellui/Viewport.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <vector>

namespace cellui {

// The scrolling body of a dialog: a column of lines on a plane of its own over the dialog's box, with a
// scrollbar in the box's last column. It is everything a list needs to scroll as the choice dialog and the palette
// do, so a dialog that draws lines and does not want a cursor gets it by owning one: the display's smooth scrolling
// (the lines ease by parts of a row), a draggable scrollbar, and the wheel that moves the view. The dialog draws the
// lines it is told to (lineCount() of them, from firstLine(), each at rowOf()) in the display's proportional face, and
// passes it the keys and pointer events as plain values. The lines are one row each (setCount()) or each of its own
// height (setHeights()); what scrolls is rows either way.
class ScrollBody {
 public:
  // The number of lines there are, each one row high.
  void setCount(int count) {
    count_ = count < 0 ? 0 : count;
    starts_.clear();
  }
  // The same of lines of these heights, in rows; one below 1 counts as 1.
  void setHeights(const std::vector<int> & heights);
  int count() const { return count_; }

  // Places the body over `box` (a plane of the dialog, at `box_row`, `box_col` of the screen), `rows` lines high from
  // row `top` of the box, `cols` wide; the scrollbar is in column `cols` of the box. Eases the view by the time since
  // the last call, erases the body and leaves it with `foreground` set, on `background` or, over a dialog box that is glass, on no background of its own (dialog::ink()), for the dialog to draw into
  // with plane(): each of the lineCount() lines from firstLine() at its rowOf(). A new body starts at the top.
  void layout(Plane & screen, Plane & box, int box_row, int box_col, int top, int rows, int cols, const Color & background,
              const Color & foreground, const Color & track, const Color & thumb);
  Plane & plane() { return *plane_; }
  // The line on the first row drawn, and how many there are to draw.
  int firstLine() const { return lineAt(drawn_.first); }
  int lineCount() const;
  // The row of plane() a line begins on: below 0 for a first line that is partly above the view, which is then written
  // there all the same and clipped.
  int rowOf(int line) const { return startOf(line) - drawn_.first; }
  // The rows drawn: more than shown where the display scrolls smoothly.
  int drawnRows() const { return drawn_.count; }

  // Scrolling, by rows; the wheel is the dialog's to scale.
  void scrollBy(int delta) { axis_.scrollBy(delta); }
  void home() { axis_.scrollTo(0); }
  void end() { axis_.scrollTo(axis_.maxOffset()); }
  int page() const { return axis_.view() > 1 ? axis_.view() - 1 : 1; }

  // The left button at a screen cell: whether it is the scrollbar's, which the body then follows until release().
  bool press(int row, int col);
  bool drag(int row, int col);
  bool release(int row, int col);
  bool dragging() const { return drag_.active(); }

  // Whether it is still easing, so another layout is due.
  bool animating() const { return plane_ && axis_.animating(); }
  void close() { plane_.reset(); }

 private:
  bool onBar(int row, int col) const;
  int track(int row) const { return row - bar_row_; }
  int totalRows() const { return starts_.empty() ? count_ : starts_.back(); }
  int startOf(int line) const { return starts_.empty() ? line : starts_[static_cast<size_t>(std::clamp(line, 0, count_))]; }
  int lineAt(int row) const;

  int count_ = 0;
  std::vector<int> starts_;  // with heights, each line's first row and then the total
  ScrollAxis axis_;
  PlaneScroll scroll_;
  PlaneScroll::Rows drawn_;
  ScrollbarDrag drag_;
  std::unique_ptr<Plane> plane_;
  std::chrono::steady_clock::time_point last_tick_;
  bool fresh_ = true;
  // Where the scrollbar is on the screen.
  int bar_row_ = 0, bar_col_ = 0, bar_rows_ = 0;
};

}  // namespace cellui

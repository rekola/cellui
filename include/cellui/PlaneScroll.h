#pragma once

#include <cellui/Plane.h>
#include <cellui/Viewport.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <vector>

namespace cellui {

// Shows a list's rows on a plane of their own, scrolled to where a ScrollAxis is, and tells which row a pointer is on. Where
// the display moves planes by itself (Plane::glides()) it does so without the application: the plane then holds the
// rows a movement passes, for as far as it may go until the next drawing, and a click is matched with what was on
// the screen when it was made. The rows are one cell high. For each drawing: advance(), then place(), then the rows it says.
class PlaneScroll {
 public:
  struct Rows {
    int first = 0, count = 0;  // row `first` of the list goes on row 0 of the plane
  };
  struct Cells {
    Rows rows;
    int first_col = 0, cols = 0;  // the same for the columns
  };
  // Names a row by something that stays with it when the rows are sorted or others come between.
  using Key = std::function<uint64_t(int row)>;

  // Moves the axis on, `seconds` after the last time where the display does not do it.
  void advance(const Plane & plane, ScrollAxis & axis, double seconds);
  // Scrolls the plane, which has its size, and says what to draw on it. With `key`, and for the `rows` there are, a click finds a row that
  // was moved since it was shown; without, rowsChanged() says that rows were.
  Rows place(Plane & plane, ScrollAxis & axis, int rows = 0, const Key & key = {});
  // The same for a view that scrolls sideways too.
  Cells place(Plane & plane, Viewport & viewport);
  void rowsChanged() { revision_++; }

  // The row under the middle of a cell of the plane, which may be past the last. Unset where it is in doubt, which only a moving or
  // changed list is: nothing may be activated then.
  std::optional<int> indexAt(const Plane & plane, const ScrollAxis & axis, int cell) const;
  // The same for a press, which stops a movement it is in doubt about.
  std::optional<int> pressAt(const Plane & plane, ScrollAxis & axis, int cell) const;

 private:
  struct Keys {
    uint64_t revision = 0;
    int first = 0;
    std::vector<uint64_t> keys;
  };
  // The cells of one axis that are held for a movement.
  struct Reach {
    int first = 0, last = -1;
    int count(int view) const { return last - first + view + 1; }
    ScrollGlide::Axis follow(ScrollAxis & axis, Glide::TimePoint now);
  };
  std::optional<int> nowAt(const ShownScroll & shown, int cell) const;

  uint64_t revision_ = 1;
  std::deque<Keys> keys_;  // the latest last
  Reach rows_, cols_;
};

}  // namespace cellui

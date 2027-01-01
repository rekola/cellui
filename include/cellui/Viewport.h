#pragma once

#include <algorithm>
#include <cmath>

#include <cellui/Glide.h>

// Which part of a larger content a widget shows, and the rules every
// scrolling widget shares: the offset stays inside the content, the wheel
// moves the view and not the cursor (Shift: sideways) and leaves it
// detached from the cursor until the cursor moves, and a cursor is kept a
// margin from the edges. A widget states its content size and its own size
// and draws the part it is given; where a widget is special (the pattern
// editor's sideways scrolling) it keeps that policy and only uses the axis.
//
// The offset a widget reasons with - what scrollTo(), reveal() and the
// wheel move, and what a click is resolved against - is a whole number of
// cells. Where the display scrolls smoothly the view follows it with an
// animation: shown() is the position now, the widget draws from firstShown()
// with one cell more than the view holds, and the plane shifts that by
// fraction() (Plane::setScrollOffset()). Where it does not, shown() is the
// offset itself and fraction() is 0.
namespace cellui {

// One dimension.
class ScrollAxis {
 public:
  int offset() const { return offset_; }
  int content() const { return content_; }
  int view() const { return view_; }
  // How far the content can scroll: its overhang past the view.
  int maxOffset() const { return std::max(0, content_ - view_); }
  // The offset after the last cell of the content is in view.
  bool atEnd() const { return offset_ >= maxOffset(); }

  // The content and the view have a size (cells); the offset is brought
  // back inside the content, so a shrunk content never leaves a stale one.
  void setExtent(int content, int view) {
    content_ = std::max(0, content);
    view_ = std::max(0, view);
    offset_ = std::clamp(offset_, 0, maxOffset());
    shown_ = std::clamp(shown_, 0.0, static_cast<double>(maxOffset()));
    if (!smooth_) shown_ = offset_;
  }

  // A view over content with no ends, such as a canvas that is panned freely: the offset may be anything, below 0 too.
  void setUnbounded(int view) {
    unbounded_ = true;
    view_ = std::max(0, view);
  }

  void scrollTo(int offset) { moveTo(inside(offset)); }
  void scrollBy(int delta) { scrollTo(offset_ + delta); }
  // To a position with no easing, though the view is smooth: what follows the pointer (a dragged scrollbar) must
  // not lag behind it. A smooth view rests between two cells where it is put there, its offset the nearer one, until
  // something else moves it; one that is not goes to that cell.
  void jumpTo(double position) {
    shown_ = unbounded_ ? position : std::clamp(position, 0.0, static_cast<double>(maxOffset()));
    if (!smooth_) shown_ = std::round(shown_);
    offset_ = static_cast<int>(std::lround(shown_));
    resting_ = true;
    restHere();
  }
  // The view moves with the content that is dragged by `delta` cells, by parts of one where it is smooth, eased or not: it follows a
  // hand. Its offset is the nearest cell, where tick() takes it once it is let go; not eased, it rests where it is. Returns how far it moved: the caller keeps the rest for the next move.
  double dragBy(double delta) {
    if (!animating()) moving_ = false;
    const double before = shown_;
    resting_ = false;
    shown_ = smooth_ ? shown_ + delta : std::round(shown_ + delta);
    if (!unbounded_) shown_ = std::clamp(shown_, 0.0, static_cast<double>(maxOffset()));
    offset_ = static_cast<int>(std::lround(shown_));
    restHere();
    return shown_ - before;
  }

  // Slides the view just far enough that `index` is at least `margin` cells
  // from both edges, and no further, so it only moves when the cursor
  // pushed it out. The margin is capped to what the view can hold, and an
  // end of the content stops the slide.
  void reveal(int index, int margin = 0) {
    margin = std::clamp(margin, 0, std::max(0, (view_ - 1) / 2));
    reveal(index, margin, margin);
  }
  // The same by page: once `index` leaves the view (less `margin` cells at each end) the view jumps
  // so that it comes to the far end, and stays still for a page of cells; a slow link repaints once a page.
  void revealByPage(int index, int margin = 0) {
    margin = std::clamp(margin, 0, std::max(0, (view_ - 1) / 2));
    if (view_ <= 0) return;
    int to = offset_;
    if (index - margin < to) to = index - (view_ - 1 - margin);
    else if (index + margin >= to + view_) to = index - margin;
    moveTo(inside(to));
  }
  // The same with different margins at the two ends, for a widget that draws
  // over the last rows of its view (a button bar): `before` cells above
  // `index` and `after` below it stay in view, cut down together to what
  // the view can hold.
  void reveal(int index, int before, int after) {
    if (view_ <= 0) return;
    before = std::clamp(before, 0, view_ - 1);
    after = std::clamp(after, 0, view_ - 1 - before);
    int to = offset_;
    if (index - before < to) to = index - before;
    if (index + after >= to + view_) to = index + after - view_ + 1;
    moveTo(inside(to));
  }

  // Whether the view can stand between two cells, and whether it then follows the offset with an animation or jumps to it
  // (reduced motion).
  void setSmooth(bool smooth, bool eased = true) {
    eased = eased && smooth;
    if (!smooth || (eased_ && !eased)) shown_ = offset_;
    smooth_ = smooth;
    eased_ = eased;
  }
  bool smooth() const { return smooth_; }
  // Where the view is now, in cells; the first cell it shows and how far
  // into it the view is (0 up to, not including, 1).
  double shown() const { return shown_; }
  int firstShown() const { return static_cast<int>(std::floor(shown_)); }
  double fraction() const { return shown_ - std::floor(shown_); }
  bool animating() const { return eased_ && !resting_ && shown_ != static_cast<double>(offset_); }
  // Moves the view toward the offset by `seconds` of the animation: it
  // closes the distance exponentially, so it starts fast and settles, with a
  // time constant of kSettleSeconds. The first tick of a movement counts for a frame at most: the seconds a caller has
  // are since its last frame, and the view may have rested for most of them.
  void tick(double seconds) {
    if (timed_ || !animating()) return;
    double distance = offset_ - shown_;
    if (!moving_) seconds = std::min(seconds, kFirstTickSeconds);
    moving_ = true;
    shown_ += distance * (1.0 - std::exp(-std::max(0.0, seconds) / kSettleSeconds));
    if (std::abs(offset_ - shown_) < kSnap) shown_ = offset_;
  }
  static constexpr double kSettleSeconds = Glide::kSettleSeconds;
  static constexpr double kSnap = Glide::kSnap;

  // Where the display moves the view by itself, the position follows from the time and not from tick(): see PlaneScroll.
  void setTimed(bool timed) {
    if (timed == timed_) return;
    timed_ = timed;
    glide_ = Glide::rest(shown_);
    followed_ = shown_;
  }
  bool timed() const { return timed_; }
  const Glide & glide() const { return glide_; }
  // Brings shown() up to date and begins the movement to an offset set since; not timed, it is tick().
  void advance(Glide::TimePoint now, double seconds) {
    if (!timed_) {
      tick(seconds);
      return;
    }
    if (shown_ == followed_) {  // nothing has put it elsewhere since
      shown_ = glide_.at(now);
      // The display went no further than it had rows for, if this took long.
      if (now - advanced_ > kLate) shown_ = std::clamp(shown_, std::min(first_, shown_from_), std::max(last_, shown_from_));
    }
    const double end = eased_ && !resting_ ? offset_ : shown_;
    if (end != glide_.to || shown_ != glide_.at(now)) glide_ = {shown_, end, now};
    followed_ = shown_from_ = shown_;
    advanced_ = now;
  }
  // The positions the display can show without another drawing.
  void setReach(double first, double last) {
    first_ = first;
    last_ = last;
  }

  // The index of the cell shown `cell` cells from the top of the view: the
  // one under the middle of that cell, which is what a click is on while the
  // view moves.
  int indexAt(int cell) const { return static_cast<int>(std::floor(shown_ + cell + 0.5)); }

  // Whether `index` is inside the view.
  bool shows(int index) const { return index >= offset_ && index < offset_ + view_; }

 private:
  // One that is not eased and stays at its offset stays where a drag left it.
  void moveTo(int offset) {
    if (!animating()) moving_ = false;
    if (!eased_ && (offset != offset_ || resting_)) shown_ = offset;
    offset_ = offset;
    resting_ = false;
  }
  // It was put where it is: a movement the display makes by itself ends here too.
  void restHere() {
    glide_ = Glide::rest(shown_);
    followed_ = shown_from_ = shown_;
  }
  static constexpr double kFirstTickSeconds = 1.0 / 60;
  bool moving_ = false;  // the movement has had its first tick
  int inside(int offset) const { return unbounded_ ? offset : std::clamp(offset, 0, maxOffset()); }

  int offset_ = 0;
  int content_ = 0;
  int view_ = 0;
  double shown_ = 0;
  bool smooth_ = false, eased_ = false;
  bool unbounded_ = false;
  bool resting_ = false;  // put between cells by jumpTo()

  static constexpr std::chrono::milliseconds kLate{100};
  bool timed_ = false;
  Glide glide_;
  double followed_ = 0, shown_from_ = 0;
  double first_ = 0, last_ = 0;
  Glide::TimePoint advanced_{};
};

// Two dimensions, with the detached state the wheel sets.
class Viewport {
 public:
  ScrollAxis rows;
  ScrollAxis cols;

  void setExtent(int content_rows, int content_cols, int view_rows, int view_cols) {
    rows.setExtent(content_rows, view_rows);
    cols.setExtent(content_cols, view_cols);
  }

  // The mouse wheel: `direction` is -1 (up) or 1 (down), in steps of the
  // given size. It moves the view and detaches it, and never the cursor.
  void wheel(int direction, bool sideways, int step = 1) {
    if (sideways) cols.scrollBy(direction * step);
    else rows.scrollBy(direction * step);
    detached_ = true;
  }

  // Whether the view was scrolled by hand and so follows neither the cursor
  // nor a playhead; attach() when the cursor next moves.
  bool detached() const { return detached_; }
  void attach() { detached_ = false; }

  void setSmooth(bool smooth, bool eased = true) {
    rows.setSmooth(smooth, eased);
    cols.setSmooth(smooth, eased);
  }
  void tick(double seconds) {
    rows.tick(seconds);
    cols.tick(seconds);
  }
  bool animating() const { return rows.animating() || cols.animating(); }

 private:
  bool detached_ = false;
};

}  // namespace cellui

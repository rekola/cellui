#pragma once

#include <cellui/InputEvents.h>
#include <cellui/Plane.h>
#include <cellui/PlaneScroll.h>
#include <cellui/Signal.h>
#include <cellui/StyleProvider.h>
#include <cellui/Viewport.h>
#include <cellui/WheelAcceleration.h>

#include <chrono>
#include <memory>
#include <set>
#include <string>
#include <vector>

// An indented tree of rows whose headings open and close: a chevron (▾ open, ▸ closed) in front of a row that has
// rows under it, the names in the display's proportional face, headings heavier. Like ScrollBody it is not a widget
// but a part of one: it has a plane of its own over the owner's, which scrolls by parts of a row where the display
// does, and the owner passes it keys, the wheel and the pointer as plain values and decides what they mean outside
// the tree (a heading above it, a button bar over its last rows, a dialog with the details of a row).
//
// The rows are given whole, in order, each with its level; a row has children when the next one is deeper. What
// is open is the tree's own: a heading is named by the path of labels down to it ("/Library/Instruments"), and the
// ones that start closed are given by those names (setClosedByDefault()), the rest of the choices being kept as the
// person made them while the rows change under it. A row's index is its place in the rows shown; sourceIndex() says
// which of the rows given it is.
//
// Keys (keyDown(); Tree binds them as commands): Up and Down move the cursor, PageUp and PageDown a page, Home and
// End go to the first and last row; Left closes an open heading, else goes up to the
// heading the row is under; Right opens a closed heading, else goes down into an open one; Enter toggles a
// heading, and on any other row says `activated`. The wheel scrolls the view and never the cursor (Shift or a
// sideways wheel scrolls sideways, for a name wider than the tree). A press on a row is shown pressed until the
// release, which puts the cursor there (click()) and toggles a heading.
namespace cellui {

struct TreeRow {
  int level = 0;
  std::string label;
  // A heading is set apart: the primary text colour and a heavier weight.
  bool heading = false;
  bool operator==(const TreeRow &) const = default;
};

class TreeView {
 public:
  // The tree's plane is made as a child of `parent` and shown on it.
  explicit TreeView(Plane & parent);

  // --- The rows.
  // Replaces the rows; returns whether they differ from what was set before (so a caller may set them every
  // frame). The cursor stays on its index, brought back inside the rows.
  bool setRows(std::vector<TreeRow> rows);
  // The headings that start closed, by path, until the person opens them.
  void setClosedByDefault(std::set<std::string> paths);
  // The rows shown: those not under a closed heading.
  int count() const { return static_cast<int>(shown_.size()); }
  const TreeRow & row(int index) const { return rows_[static_cast<size_t>(shown_[static_cast<size_t>(index)])]; }
  // The place in the rows given to setRows() of a shown row, and the shown row of one of those (-1 where it is hidden).
  int sourceIndex(int index) const { return index >= 0 && index < count() ? shown_[static_cast<size_t>(index)] : -1; }
  int shownIndex(int source) const;
  bool hasChildren(int index) const;
  bool collapsed(int index) const;
  // The path that names a shown row, as setClosedByDefault() does.
  std::string path(int index) const;
  // The heading a row is under, or the row itself at the top.
  int parentOf(int index) const;
  // Opens or closes a heading (nothing for a row with no children).
  void toggle(int index);

  // --- The cursor: -1 until it is put somewhere.
  int cursor() const { return cursor_; }
  // Moves the cursor and brings it into view. With `snap` it appears there instead of easing from where it was.
  void setCursor(int index, bool snap = false);
  // The cursor on the first row in view, if it is not anywhere yet.
  void ensureCursor();

  // --- Where and how it is drawn.
  // The tree's place in the parent's own cells. Call it before render() whenever the owner has been laid out.
  void setArea(int y, int x, int rows, int cols);
  // Rows at the bottom the owner draws over (a button bar): the last rows can scroll up out from under it, the cursor
  // is kept above it, and a page is what is left.
  void setBottomInset(int rows);
  void setVisible(bool visible);
  // Draws what changed since the last call; returns whether it did. `focused` shows the cursor.
  bool render(const StyleProvider & styles, bool focused);
  // Draws again at the next render().
  void invalidate() { dirty_ = true; }
  // The row at the top of the view, between whole rows while it eases.
  double scrollPosition() const { return viewport_.rows.shown(); }
  // The view or the cursor is still moving, so another frame is due.
  bool animating() const;

  // --- Input.
  // The moves a key makes, for an owner that binds its own keys. Each does nothing on an empty tree.
  void previous() { moveCursorBy(-1); }
  void next() { moveCursorBy(1); }
  void pageUp() { moveCursorBy(-cursorRows()); }
  void pageDown() { moveCursorBy(cursorRows()); }
  void first();
  void last();
  // Closes an open heading, else goes up to the one the row is under.
  void closeOrUp();
  // Opens a closed heading, else goes down into an open one.
  void openOrIn();
  // Toggles a heading; on any other row says `activated`.
  void toggleOrActivate();
  // The plain arrows, Page Up/Down, Home/End and Enter as those moves, for an owner of a bare TreeView; a stroke with
  // Ctrl, Alt or Meta held is not its own. Tree has named commands instead.
  bool keyDown(const KeyDown & e);
  bool wheel(const Wheel & e);
  // The shown row at a screen position, or -1 (outside the tree, or below the last row).
  int rowAt(int screen_y, int screen_x) const;
  // The row held down by the pointer, drawn pressed; -1 for none.
  int pressed() const { return pressed_; }
  void setPressed(int index);
  // A press that rowAt() finds no row for, as the rows were moving under it: they stop.
  void stopAt(int screen_y);
  // The release over a row: the cursor goes there, and a heading opens or closes.
  void click(int index);

  // Enter on a row with no children: its shown index.
  Signal<int> activated;

  static constexpr int kIndentPerLevel = 2;
  static constexpr int kChevronWidth = 2;  // the chevron and the space after it
  static constexpr int kColumnScrollStep = 2;
  static constexpr int kWheelRows = 1;  // rows one wheel notch scrolls, before acceleration

 private:
  void applyOpen();
  void moveCursorBy(int delta);
  void syncViewport();
  int cursorRows() const;
  double cursorTargetY() const;
  void tickCursor(double seconds);
  void drawRow(const StyleProvider & styles, int display_row, int index);
  void drawCursor(const StyleProvider & styles, bool focused);

  Plane & parent_;
  std::unique_ptr<Plane> plane_;
  std::vector<TreeRow> rows_;             // as given
  std::vector<std::string> paths_;        // of rows_
  std::vector<bool> has_children_;        // of rows_
  std::vector<int> shown_;                // the rows_ indices not hidden
  std::vector<bool> closed_;              // of rows_ (a heading with rows under it, closed)
  std::set<std::string> closed_by_default_;
  std::set<std::string> toggled_;         // paths opened or closed from how they start

  int area_y_ = 0, area_x_ = 0, area_rows_ = 0, area_cols_ = 0;
  int bottom_inset_ = 0;
  Viewport viewport_;
  WheelAcceleration wheel_acceleration_;
  int cursor_ = -1;
  int pressed_ = -1;
  double cursor_y_ = 0;  // the cursor's row in the view, a whole number except while it eases
  Glide cursor_glide_;   // the same where the display moves it by itself
  PlaneScroll scroll_;
  bool snap_cursor_ = false;
  std::chrono::steady_clock::time_point last_tick_ = std::chrono::steady_clock::now();
  bool was_idle_ = true;  // nothing moved at the last render, so the time since is not time spent moving

  int widest_ = 0;  // the cells the widest row takes

  // What the last draw showed.
  bool dirty_ = true;
  double drawn_rows_shown_ = -1, drawn_cols_shown_ = -1, drawn_cursor_y_ = -1;
  bool drawn_focused_ = false;
  int drawn_first_col_ = 0, drawn_cols_ = 0;
};

}  // namespace cellui

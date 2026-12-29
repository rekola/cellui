#pragma once

#include <cellui/ModalDialog.h>
#include <cellui/Scrollbar.h>
#include <cellui/Viewport.h>

#include <memory>
#include <string>
#include <vector>

namespace cellui {

// A context menu: a plain list of items that opens in place, under (or, where there is no room, over) the cell it is opened from,
// on a raised panel with a shadow and a border, with no dimming and no blur of what lies behind. It is modal only in that it takes
// the input while it is up, as a menu of an operating system does: Up and Down (and Ctrl+P, Ctrl+N) move the highlight, past
// separators and disabled items and round the ends, Home and End go to the first and last, Enter or Space chooses, Escape (or q,
// Ctrl+G) closes; the pointer highlights the item under it and a click on an item chooses it; a click anywhere else closes it
// (and goes no further). The wheel never moves the highlight by itself: a menu taller than the
// screen scrolls (by the wheel, by its scrollbar, and to keep a highlight moved by key in view), and one that fits ignores it. showModal() invokes a chosen item's named command after the menu has closed, then returns
// its index (or kClosed if cancelled). Named items show their effective shortcuts; items without a command simply return their index.
class PopupMenu : public ModalDialog {
 public:
  struct Item {
    std::string label;  // empty with `separator`
    bool separator = false;
    bool enabled = true;
    Command command{};  // application command, or empty for a choice by index
  };

  PopupMenu(Widget & root, Plane & screen, EventLoop & loop, std::vector<Item> items);
  // Plain items, all enabled.
  PopupMenu(Widget & root, Plane & screen, EventLoop & loop, const std::vector<std::string> & labels);

  // The screen cell it opens from (the button that was pressed): the menu's right edge lines up with that column where there is
  // room, and it goes below the row, or above where it does not fit below. Without one it opens at the top left.
  void setAnchor(int row, int col) {
    anchor_row_ = row;
    anchor_col_ = col;
    setOrigin(CellRect{row, col, 1, 1});
  }

  // Starts with this item highlighted (the one in use), where it can be chosen.
  void setSelected(int i) {
    if (choosable(i)) selected_ = i;
  }
  // The height the menu floats at, where the theme's overlay height is too low: a menu opened from a modal dialog has to float
  // above it (Theme::elevation.modal and then the overlay's step more).
  void setElevation(float elevation) { elevation_ = elevation; }
  // The highlighted item, -1 for none.
  int selected() const { return selected_; }

  // A Menu with a MenuItem for each item that is not a separator (the highlighted one selected; a disabled one has no
  // actions). Select moves the highlight, Press chooses, as Enter does. The id is the item's index.
  SemanticInfo semantics() const override;
  std::vector<SemanticPart> semanticParts() const override;
  ActionResult performPart(const std::string & id, const ActionRequest & request) override;

 protected:
  bool dimsScreen() const override { return false; }
  // It hangs from the cell it was opened from: the edge nearest that cell stays at it.
  std::pair<double, double> growAnchor() const override;
  void layout(Plane & screen, int rows, int cols) override;
  void keyDown(const KeyDown & e) override;
  void mouseDown(const MouseDown & e) override;
  void mouseMove(const MouseMove & e) override;
  void mouseUp(const MouseUp & e) override;
  void wheel(const Wheel & e) override;
  void close() override { plane_.reset(); }
  void finished(int result) override;

 private:
  void init();
  bool choosable(int i) const { return i >= 0 && i < static_cast<int>(items_.size()) && !items_[static_cast<size_t>(i)].separator && items_[static_cast<size_t>(i)].enabled; }
  // The next item to land on from `from` in `step` (+1 or -1), round the ends; -1 where there is none.
  int step(int from, int step) const;
  // The item under a screen cell, -1 for none (a separator or the margin counts as none).
  int indexAt(int row, int col) const;
  bool inside(int row, int col) const { return row >= y_ && row < y_ + rows_ && col >= x_ && col < x_ + width_; }
  void select(int i);
  // Scrolls the list (a wheel or a scrollbar drag), the highlight following the item that comes under the pointer.
  void scrollTo(int offset, int row, int col);
  bool overflows() const { return rows_ < static_cast<int>(items_.size()); }

  std::vector<Item> items_;
  int anchor_row_ = -1, anchor_col_ = 0;
  int selected_ = -1;
  float elevation_ = -1;  // negative: the theme's overlay height
  int x_ = 0, y_ = 0, rows_ = 0, width_ = 0;
  bool pressed_inside_ = false;
  ScrollAxis list_;
  ScrollbarDrag drag_;
  std::unique_ptr<Plane> plane_;
};

}  // namespace cellui

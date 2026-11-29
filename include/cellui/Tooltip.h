#pragma once

#include <cellui/Plane.h>
#include <cellui/TextStyle.h>

#include <memory>
#include <string>
#include <vector>

namespace cellui {

// A small table in a panel that opens where the pointer rests (a table's cell, say) and takes no input, so the pointer
// is still what it was over: it floats at the overlay height over everything below, on glass where the display has it
// (as `PopupMenu` is), under the cell it is shown from, or over it where there is no room under. The cells are set in the
// display's proportional face (a terminal, which has none, in its cells), each column as wide as its widest cell and
// aligned as asked; the heading rows are bold in the quiet text colour, so they read as a heading and not as data.
// Hiding is the owner's: on the pointer leaving the cell, a press, a key.
class Tooltip {
 public:
  using Cells = std::vector<std::vector<std::string>>;

  explicit Tooltip(Plane & screen) : screen_(screen) {}

  // Shows `cells` (rows of columns) under the screen cell (row, col): its left edge at `col`, moved left where it would go off the
  // screen. The first `heading_rows` rows are the heading. `align` is the alignment of each column (left where it says nothing).
  // Shown again with the same cells in the same place, nothing is redrawn. No rows hides it.
  void show(int row, int col, const Cells & cells, int heading_rows = 0, const std::vector<TextAlign> & align = {});
  void hide();
  bool visible() const { return plane_ != nullptr; }
  const Cells & cells() const { return cells_; }

  // Where it is on the screen, zeros where it is hidden.
  struct Place {
    int row = 0, col = 0, height = 0, width = 0;
  };
  Place place() const { return place_; }

 private:
  Plane & screen_;
  std::unique_ptr<Plane> plane_;
  Cells cells_;
  int heading_rows_ = 0;
  std::vector<TextAlign> align_;
  Place place_;
};

}  // namespace cellui

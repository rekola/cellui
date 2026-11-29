#pragma once

#include <cellui/Plane.h>

#include <memory>
#include <string>
#include <vector>

namespace cellui {

// A small panel of text lines that opens where the pointer rests (a table's cell, say) and takes no input, so the pointer
// is still what it was over: it floats at the overlay height over everything below, on glass where the display has it
// (as `PopupMenu` is), under the cell it is shown from, or over it where there is no room under. The lines are set in
// the cells' own face (so columns written with spaces line up); the first `heading_lines` are in the quiet text colour.
// Hiding is the owner's: on the pointer leaving the cell, a press, a key.
class Tooltip {
 public:
  explicit Tooltip(Plane & screen) : screen_(screen) {}

  // Shows `lines` under the screen cell (row, col) (its left edge at `col`, moved left where it would go off the screen).
  // Shown again with the same lines in the same place, nothing is redrawn. No lines hides it.
  void show(int row, int col, const std::vector<std::string> & lines, int heading_lines = 0);
  void hide();
  bool visible() const { return plane_ != nullptr; }
  const std::vector<std::string> & lines() const { return lines_; }

  // Where it is on the screen, zeros where it is hidden.
  struct Place {
    int row = 0, col = 0, height = 0, width = 0;
  };
  Place place() const { return place_; }

 private:
  Plane & screen_;
  std::unique_ptr<Plane> plane_;
  std::vector<std::string> lines_;
  int heading_lines_ = 0;
  Place place_;
};

}  // namespace cellui

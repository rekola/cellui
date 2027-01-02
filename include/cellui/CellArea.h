#pragma once

namespace cellui {

// A rectangle of the screen's cells; with no rows or columns, none of them.
struct CellArea {
  int row = 0, col = 0, rows = 0, cols = 0;
  bool contains(int r, int c) const { return r >= row && r < row + rows && c >= col && c < col + cols; }
  bool operator==(const CellArea &) const = default;
};

}  // namespace cellui

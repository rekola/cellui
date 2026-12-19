#pragma once

#include <cellui/CellBuffer.h>

#include <algorithm>
#include <stdexcept>

namespace cellui::detail {

// Validate a dense cell grid before multiplying its dimensions.
inline size_t checkedCellCount(int rows, int cols) {
  const size_t r = static_cast<size_t>(std::max(0, rows));
  const size_t c = static_cast<size_t>(std::max(0, cols));
  constexpr size_t limit = CellBuffer::kMaxCells;
  if (r > limit || c > limit || (r != 0 && c > limit / r))
    throw std::length_error("cell grid exceeds CellBuffer::kMaxCells");
  return r * c;
}

}  // namespace cellui::detail

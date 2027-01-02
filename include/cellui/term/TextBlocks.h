#pragma once

#include <cellui/CellBuffer.h>
#include <cellui/scene/VisualTypes.h>

#include <string>
#include <vector>

namespace cellui::term {

// One cluster of a scaled run: `scale` rows high and `cells` wide, drawn by kitty's text sizing protocol as one block.
struct TextBlock {
  int row = 0, col = 0;  // the top left cell, which may be off the screen
  int scale = 1;
  int cells = 1;         // scale * width
  int width = 1;         // the cluster's own cells
  std::string text;
  CellBuffer::Cell pen;  // the fg, weight, italic and underline of its part of the run; no background
};

// The largest scale the protocol has.
inline constexpr int kMaxBlockScale = 7;

// The scale `run` is drawn in blocks at: 0 unless its font scale is a whole number from 2 to kMaxBlockScale.
int blockScale(const TextRun & run);

// The run's text as blocks of `scale`, cut and aligned in its box, in the middle of the box's rows. At scale 1 the
// same on one row of cells. Control characters are left out.
std::vector<TextBlock> textBlocks(const TextRun & run, int scale);

}  // namespace cellui::term

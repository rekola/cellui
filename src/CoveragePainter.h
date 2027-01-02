#pragma once

// Draws the commands of a Graphics recording without canvas: coverage from the path rasteriser and the text provider,
// composited in premultiplied linear Rec.2020 light (plans/canvas-replacement.md).

#include <cellui/Graphics.h>

namespace cellui::graphics {

// width x height pixels of four floats each, premultiplied.
struct LinearTarget {
  float * pixels;
  int width, height;
};

// Whether paintCommand() draws it: not an image or a trace, and text only where there is a text provider for it, which
// an application's font has none.
bool canPaint(const Command & command);

// Draws `command`, its coordinates times `scale`, over what the target holds. False for what canPaint() refuses, the
// target untouched.
bool paintCommand(const Command & command, double scale, const LinearTarget & target);

}  // namespace cellui::graphics

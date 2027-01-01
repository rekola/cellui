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

// Draws `command`, its coordinates times `scale`, over what the target holds. False for a command this cannot draw,
// the target untouched: an image, a trace, and text where there is no text provider or it needs an application's font.
bool paintCommand(const Command & command, double scale, const LinearTarget & target);

}  // namespace cellui::graphics

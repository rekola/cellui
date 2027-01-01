#pragma once

#include <cellui/scene/CellGraphicsRenderer.h>

namespace cellui::term {

// Replay images, simple filled rectangles and text above them as terminal
// cells. The terminal alone chooses the block glyphs.
CellGraphicsRenderer cellGraphicsRenderer(bool sextants);

}  // namespace cellui::term

#pragma once

#include <cellui/CellBuffer.h>

#include <functional>
#include <optional>

namespace cellui {

class Graphics;

// A backend which cannot show a picture may render a recording as cells.
// Cell dimensions are in the recording's pixel coordinate space (nominal
// dimensions when the display has no pixels). An unsupported recording
// returns no grid. The callable is owned by the presenter, not a widget.
using CellGraphicsRenderer = std::function<std::optional<CellBuffer>(const Graphics &, int cell_width, int cell_height, const Color & background)>;

}  // namespace cellui

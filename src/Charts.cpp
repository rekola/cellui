#include <cellui/Charts.h>
#include <cellui/Backend.h>

#include <cellui/CellRasterizer.h>

namespace cellui {

std::unique_ptr<Charts> Backend::createCharts() const { return pixelCharts(); }

#ifndef CELLUI_PIXEL_SCOPES
std::unique_ptr<Charts> pixelCharts() { return nullptr; }
#endif
// Windows draws its cells itself and has no cell rasterizer.
#ifndef CELLUI_CANVAS_RASTERIZER
std::unique_ptr<CellRasterizer> canvasRasterizer(const std::string &, bool) { return nullptr; }
#endif

}  // namespace cellui

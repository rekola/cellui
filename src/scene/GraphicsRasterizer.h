#pragma once

#include <cellui/PictureData.h>
#include <cellui/Graphics.h>
#include <cellui/OptionalFeature.h>
#include <cellui/scene/CellGraphicsRenderer.h>

#include <optional>

namespace cellui {

// What draws a recording. ENVIRONMENT is COVERAGE, unless the environment says CELLUI_RASTER=canvas.
enum class RasterEngine { ENVIRONMENT, CANVAS, COVERAGE };

// The transitional CPU adapter. All contexts live on the calling thread;
// the scene compositor calls this on its render/presentation thread.
// The feature, when present, attributes rasterization to its frame budget.
Picture rasterizeGraphics(const Graphics & graphics, bool hdr, std::optional<OptionalFeature> feature = {},
                          RasterEngine engine = RasterEngine::ENVIRONMENT);
// A backend's cell rendering of a recording, attributed the same way.
std::optional<CellBuffer> renderGraphicsCells(const CellGraphicsRenderer & renderer, const Graphics & graphics, int cell_width, int cell_height,
                                              const Color & background, std::optional<OptionalFeature> feature = {});

}  // namespace cellui

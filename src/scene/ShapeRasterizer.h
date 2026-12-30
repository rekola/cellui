#pragma once

#include <cellui/Picture.h>
#include <cellui/Shapes.h>

namespace cellui {

// The transitional CPU adapter. All contexts live on the calling thread;
// the scene compositor calls this on its render/presentation thread.
Picture rasterizeShapes(const ShapeList & shapes, bool hdr);

}  // namespace cellui

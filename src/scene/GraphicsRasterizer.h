#pragma once

#include <cellui/PictureData.h>
#include <cellui/Graphics.h>

namespace cellui {

// The transitional CPU adapter. All contexts live on the calling thread;
// the scene compositor calls this on its render/presentation thread.
Picture rasterizeGraphics(const Graphics & graphics, bool hdr);

}  // namespace cellui

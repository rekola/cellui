#pragma once

#include <cellui/Graphics.h>
#include <cellui/PictureData.h>

namespace cellui {
Picture rasterizePlainTrace(const graphics::PlainTrace & trace, unsigned width, unsigned height, float scale, bool hdr);
}

#pragma once

#include <cellui/ImageLoader.h>

namespace cellui {

// Same preflight as decodeImage, without allocating a pixel buffer.
bool imageSize(std::span<const unsigned char> bytes, ImageLimits limits, int & width, int & height);

}  // namespace cellui

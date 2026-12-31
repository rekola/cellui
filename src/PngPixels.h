#pragma once

#include <cellui/ImageLoader.h>

#include <string>
#include <utility>

namespace cellui {

// Never trust a size supplied by a placement to describe a different file.
inline std::vector<uint32_t> pngPixels(const std::string & png, int width, int height) {
  auto picture = decodeImage({reinterpret_cast<const unsigned char *>(png.data()), png.size()}, {width, height});
  if (picture.width != width || picture.height != height) return {};
  return std::move(picture.pixels);
}

}  // namespace cellui

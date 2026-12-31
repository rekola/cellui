#pragma once

#include <cellui/PictureData.h>

#include <cstddef>
#include <filesystem>
#include <span>

namespace cellui {

struct ImageLimits {
  int max_width = 16384;
  int max_height = 16384;
  std::size_t max_bytes = 256u * 1024 * 1024;  // RGBA output, excluding input and decoder workspace
};

// Synchronous and safe on concurrent threads. Returns an empty Picture on failure.
// Top row first, straight RGBA8. PNG, JPEG, BMP, GIF (first frame), TGA, PSD, PIC and binary PNM.
// Limits may lower the 16384 per-axis ceiling. Encoded input is limited to 256 MiB.
Picture decodeImage(std::span<const unsigned char> bytes, ImageLimits limits = {});
Picture loadImage(const std::filesystem::path & path, ImageLimits limits = {});

}  // namespace cellui

#include "ImageInfo.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <memory>

// Keep even the configuration functions local. No setters are called. Disabling
// failure strings also removes stb's shared buffer for unknown PNG chunk names.
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_FAILURE_STRINGS
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_MAX_DIMENSIONS 16384
#include <stb_image.h>

namespace cellui {
namespace {

constexpr std::size_t max_input = 256u * 1024 * 1024;

bool fits(int w, int h, ImageLimits limits) {
  return w > 0 && h > 0 && w <= limits.max_width && h <= limits.max_height &&
         w <= STBI_MAX_DIMENSIONS && h <= STBI_MAX_DIMENSIONS &&
         static_cast<std::size_t>(w) <= limits.max_bytes / 4 / static_cast<std::size_t>(h);
}

// stb can return a partial JPEG or skip a missing final PNG checksum.
bool complete(std::span<const unsigned char> bytes) {
  if (bytes[0] == 0xff && bytes[1] == 0xd8) {
    constexpr unsigned char end[] = {0xff, 0xd9};
    return std::search(bytes.begin() + 2, bytes.end(), std::begin(end), std::end(end)) != bytes.end();
  }
  if (bytes[0] == 137 && bytes[1] == 'P') {
    constexpr unsigned char end[] = {'I', 'E', 'N', 'D', 174, 66, 96, 130};
    return std::search(bytes.begin(), bytes.end(), std::begin(end), std::end(end)) != bytes.end();
  }
  return true;
}

}  // namespace

bool imageSize(std::span<const unsigned char> bytes, ImageLimits limits, int & width, int & height) {
  if (bytes.size() < 2 || bytes.size() > max_input || !complete(bytes)) return false;
  int channels;
  return stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width, &height, &channels) &&
         fits(width, height, limits);
}

Picture decodeImage(std::span<const unsigned char> bytes, ImageLimits limits) try {
  int w, h, channels;
  if (!imageSize(bytes, limits, w, h)) return {};
  const int length = static_cast<int>(bytes.size());
  int width, height;
  std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> rgba(
      stbi_load_from_memory(bytes.data(), length, &width, &height, &channels, STBI_rgb_alpha), stbi_image_free);
  if (!rgba || width != w || height != h) return {};
  Picture picture;
  picture.width = w;
  picture.height = h;
  picture.pixels.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
  std::memcpy(picture.pixels.data(), rgba.get(), picture.pixels.size() * 4);
  return picture;
} catch (const std::bad_alloc &) {
  return {};
}

Picture loadImage(const std::filesystem::path & path, ImageLimits limits) try {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  const std::streamoff size = file.tellg();
  if (size <= 0 || size > static_cast<std::streamoff>(max_input)) return {};
  std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
  if (!file.seekg(0).read(reinterpret_cast<char *>(bytes.data()), size)) return {};
  return decodeImage(bytes, limits);
} catch (const std::bad_alloc &) {
  return {};
}

}  // namespace cellui

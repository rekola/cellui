#include <cellui/Table.h>

#include "Crc32.h"
#include "ImageInfo.h"

#include <cstring>
#include <string_view>

namespace cellui {
namespace {

uint32_t bigEndian(const unsigned char * p) {
  return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3];
}

// Check framing and checksums without inflating the image. Animated PNGs
// need the decoder's first-frame behaviour. Never forward trailing data.
enum class PngFile { INVALID, DECODE, DIRECT };

PngFile checkPng(std::span<const unsigned char> bytes) {
  if (bytes.size() < 8 || std::memcmp(bytes.data(), "\x89PNG\r\n\x1a\n", 8)) return PngFile::DECODE;
  bytes = bytes.subspan(8);
  bool header = false, data = false, animated = false;
  while (bytes.size() >= 12) {
    const size_t n = bigEndian(bytes.data());
    if (n > bytes.size() - 12 || detail::crc32(bytes.data() + 4, n + 4) != bigEndian(bytes.data() + 8 + n))
      return PngFile::INVALID;
    const std::string_view type(reinterpret_cast<const char *>(bytes.data() + 4), 4);
    if (!header) {
      if (type != "IHDR" || n != 13) return PngFile::INVALID;
      header = true;
    } else if (type == "IHDR") return PngFile::INVALID;
    if (type == "acTL") animated = true;
    if (type == "IDAT" && n) data = true;
    if (type == "IEND") {
      if (n || !data) return PngFile::INVALID;
      return animated || bytes.size() != 12 ? PngFile::DECODE : PngFile::DIRECT;
    }
    bytes = bytes.subspan(12 + n);
  }
  return PngFile::INVALID;
}

}  // namespace

std::shared_ptr<const TableIcon> TableIcon::fromEncoded(uint64_t id, std::shared_ptr<const std::string> file, ImageLimits limits) {
  if (!file) return {};
  const std::span bytes(reinterpret_cast<const unsigned char *>(file->data()), file->size());
  auto icon = std::make_shared<TableIcon>();
  icon->id = id;
  if (!imageSize(bytes, limits, icon->width, icon->height)) return {};
  const auto format = checkPng(bytes);
  if (format == PngFile::INVALID) return {};
  if (format == PngFile::DIRECT) {
    icon->png = std::move(file);
  } else {
    auto picture = decodeImage(bytes, limits);
    if (picture.pixels.empty()) return {};
    icon->pixels = std::make_shared<const std::vector<uint32_t>>(std::move(picture.pixels));
  }
  return icon;
}

}  // namespace cellui

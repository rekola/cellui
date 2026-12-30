#include "AtlasImage.h"

#include <cstring>

namespace cellui::vulkan {

bool AtlasImage::sync(const Device & device, AtlasSheet & sheet, UploadBatch & uploads, std::string * error) {
  auto [from, to] = sheet.changedRows();
  const auto width = static_cast<uint32_t>(sheet.width()), height = static_cast<uint32_t>(sheet.height());
  const VkFormat format = sheet.channels() == 1 ? VK_FORMAT_R8_UNORM : VK_FORMAT_R8G8B8A8_UNORM;
  if (!image_ || image_.width() != width || image_.height() != height) {
    ImageDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = format;
    desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    Image made = Image::create(device, desc, error);
    if (!made) return false;
    image_ = std::move(made);
    from = 0;
    to = sheet.height();
  }
  if (to <= from) return true;
  void * staged = uploads.stage(device, image_, from, to - from, error);
  if (!staged) return false;
  std::memcpy(staged, sheet.pixels() + static_cast<size_t>(from) * sheet.rowBytes(), static_cast<size_t>(to - from) * sheet.rowBytes());
  sheet.clean();
  return true;
}

}  // namespace cellui::vulkan

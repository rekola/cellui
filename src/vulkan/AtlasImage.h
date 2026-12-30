#pragma once

#include "Device.h"

#include "AtlasSheet.h"

namespace cellui::vulkan {

// The texture of an atlas: follows the sheet's size and takes the rows of it that changed.
class AtlasImage {
 public:
  // Puts what changed in `sheet` in the texture with the next submission. The texture is a new one when the sheet has grown.
  bool sync(const Device & device, AtlasSheet & sheet, UploadBatch & uploads, std::string * error);
  const Image & image() const { return image_; }
  void reset() { image_ = Image(); }

 private:
  Image image_;
};

}  // namespace cellui::vulkan

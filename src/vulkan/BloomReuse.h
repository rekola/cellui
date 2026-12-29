#pragma once

#include "Device.h"
#include "LitRegions.h"

namespace cellui::vulkan {

// Retain the last extracted light and let the GPU compare it with the next
// frame. A comparison writes an indirect draw's instance count: zero leaves
// both previous blur images untouched. Optional on devices without compute
// on the drawing queue, or when memory for the cache is unavailable.
class BloomReuse {
 public:
  static std::unique_ptr<BloomReuse> create(const Device & device);
  ~BloomReuse();

  // Before recording: size the retained image, and check whether comparing
  // is worthwhile. Known changes in HDR pictures can bypass the comparison, and
  // blurs kept for other `regions` are of no use.
  bool prepare(const Image & current, const Sampler & sampler, float core_sigma, float halo_sigma,
               const std::vector<uint64_t> & hdr_versions, const std::vector<PixelRect> & regions);
  void invalidate() { valid_ = false; }
  void compare(VkCommandBuffer commands) const;
  void draw(VkCommandBuffer commands) const;

  // After the existing synchronous submission. On success, remember this
  // frame's light for future comparisons and report an actual reuse.
  bool finish(Image & current, bool compared, bool ok);

 private:
  explicit BloomReuse(const Device & device) : device_(device) {}
  const Device & device_;
  VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  VkDescriptorSet set_ = VK_NULL_HANDLE;
  VkPipelineLayout layout_ = VK_NULL_HANDLE;
  VkPipeline pipeline_ = VK_NULL_HANDLE;
  Buffer indirect_, readback_;
  Image previous_;
  bool valid_ = false;
  uint32_t attempted_width_ = 0, attempted_height_ = 0;
  float core_sigma_ = 0, halo_sigma_ = 0;
  std::vector<uint64_t> hdr_versions_;
  std::vector<PixelRect> regions_;
};

}  // namespace cellui::vulkan

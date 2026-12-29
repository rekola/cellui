#include "BloomReuse.h"
#include "bloom_compare.comp.h"

#include <cstring>
#include <utility>

namespace cellui::vulkan {
namespace {

void bufferBarrier(VkCommandBuffer commands, const Buffer & buffer, VkPipelineStageFlags2 from, VkAccessFlags2 from_access,
                   VkPipelineStageFlags2 to, VkAccessFlags2 to_access) {
  VkBufferMemoryBarrier2 barrier{};
  barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
  barrier.srcStageMask = from;
  barrier.srcAccessMask = from_access;
  barrier.dstStageMask = to;
  barrier.dstAccessMask = to_access;
  barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.buffer = buffer.vk();
  barrier.size = VK_WHOLE_SIZE;
  VkDependencyInfo dependency{};
  dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
  dependency.bufferMemoryBarrierCount = 1;
  dependency.pBufferMemoryBarriers = &barrier;
  vkCmdPipelineBarrier2(commands, &dependency);
}

}  // namespace

std::unique_ptr<BloomReuse> BloomReuse::create(const Device & device) {
  uint32_t count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(device.physical(), &count, nullptr);
  std::vector<VkQueueFamilyProperties> families(count);
  vkGetPhysicalDeviceQueueFamilyProperties(device.physical(), &count, families.data());
  if (device.queueFamily() >= count || !(families[device.queueFamily()].queueFlags & VK_QUEUE_COMPUTE_BIT)) return nullptr;
  std::unique_ptr<BloomReuse> reuse(new BloomReuse(device));
  const VkDescriptorSetLayoutBinding bindings[] = {
    {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
  };
  VkDescriptorSetLayoutCreateInfo set_info{};
  set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  set_info.bindingCount = 3;
  set_info.pBindings = bindings;
  if (vkCreateDescriptorSetLayout(device.vk(), &set_info, nullptr, &reuse->set_layout_) != VK_SUCCESS) return nullptr;

  const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}};
  VkDescriptorPoolCreateInfo pool_info{};
  pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  pool_info.maxSets = 1;
  pool_info.poolSizeCount = 2;
  pool_info.pPoolSizes = sizes;
  if (vkCreateDescriptorPool(device.vk(), &pool_info, nullptr, &reuse->pool_) != VK_SUCCESS) return nullptr;
  VkDescriptorSetAllocateInfo alloc{};
  alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  alloc.descriptorPool = reuse->pool_;
  alloc.descriptorSetCount = 1;
  alloc.pSetLayouts = &reuse->set_layout_;
  if (vkAllocateDescriptorSets(device.vk(), &alloc, &reuse->set_) != VK_SUCCESS) return nullptr;

  VkPipelineLayoutCreateInfo layout_info{};
  layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  layout_info.setLayoutCount = 1;
  layout_info.pSetLayouts = &reuse->set_layout_;
  const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PixelRect)};
  layout_info.pushConstantRangeCount = 1;
  layout_info.pPushConstantRanges = &push;
  if (vkCreatePipelineLayout(device.vk(), &layout_info, nullptr, &reuse->layout_) != VK_SUCCESS) return nullptr;
  VkShaderModuleCreateInfo module_info{};
  module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  module_info.codeSize = sizeof bloom_compare_comp_spv;
  module_info.pCode = bloom_compare_comp_spv;
  VkShaderModule module = VK_NULL_HANDLE;
  if (vkCreateShaderModule(device.vk(), &module_info, nullptr, &module) != VK_SUCCESS) return nullptr;
  VkComputePipelineCreateInfo pipeline_info{};
  pipeline_info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
  pipeline_info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  pipeline_info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
  pipeline_info.stage.module = module;
  pipeline_info.stage.pName = "main";
  pipeline_info.layout = reuse->layout_;
  const VkResult made = vkCreateComputePipelines(device.vk(), VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &reuse->pipeline_);
  vkDestroyShaderModule(device.vk(), module, nullptr);
  if (made != VK_SUCCESS) return nullptr;

  reuse->indirect_ = Buffer::create(device, sizeof(VkDrawIndirectCommand),
      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
      Access::DEVICE, nullptr);
  reuse->readback_ = Buffer::create(device, sizeof(VkDrawIndirectCommand), VK_BUFFER_USAGE_TRANSFER_DST_BIT, Access::READBACK, nullptr);
  if (!reuse->indirect_ || !reuse->readback_) return nullptr;
  return reuse;
}

BloomReuse::~BloomReuse() {
  if (pipeline_) vkDestroyPipeline(device_.vk(), pipeline_, nullptr);
  if (layout_) vkDestroyPipelineLayout(device_.vk(), layout_, nullptr);
  if (pool_) vkDestroyDescriptorPool(device_.vk(), pool_, nullptr);
  if (set_layout_) vkDestroyDescriptorSetLayout(device_.vk(), set_layout_, nullptr);
}

bool BloomReuse::prepare(const Image & current, const Sampler & sampler, float core_sigma, float halo_sigma,
                         const std::vector<uint64_t> & hdr_versions, const std::vector<PixelRect> & regions) {
  if (attempted_width_ != current.width() || attempted_height_ != current.height()) {
    valid_ = false;
    previous_ = {};
    attempted_width_ = current.width();
    attempted_height_ = current.height();
    constexpr uint64_t max_bytes = 128ull * 1024 * 1024;
    if (static_cast<uint64_t>(current.width()) * current.height() * pixelBytes(current.format()) <= max_bytes) {
      previous_ = Image::create(device_, {current.width(), current.height(), current.format(),
          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT}, nullptr);
    }
  }
  const bool compare_now = previous_ && valid_ && core_sigma_ == core_sigma && halo_sigma_ == halo_sigma && hdr_versions_ == hdr_versions &&
                           regions_ == regions;
  core_sigma_ = core_sigma;
  halo_sigma_ = halo_sigma;
  hdr_versions_ = hdr_versions;
  regions_ = regions;
  valid_ = false;  // only a completed submission establishes a valid pair of blurs
  if (!compare_now) return false;

  const VkDescriptorImageInfo images[] = {{sampler.vk(), current.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                         {sampler.vk(), previous_.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
  const VkDescriptorBufferInfo buffer{indirect_.vk(), 0, sizeof(VkDrawIndirectCommand)};
  VkWriteDescriptorSet writes[3]{};
  for (uint32_t i = 0; i < 3; i++) {
    writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[i].dstSet = set_;
    writes[i].dstBinding = i;
    writes[i].descriptorCount = 1;
    writes[i].descriptorType = i < 2 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    if (i < 2) writes[i].pImageInfo = &images[i];
    else writes[i].pBufferInfo = &buffer;
  }
  vkUpdateDescriptorSets(device_.vk(), 3, writes, 0, nullptr);
  return true;
}

void BloomReuse::compare(VkCommandBuffer commands) const {
  const VkDrawIndirectCommand initial{4, 0, 0, 0};
  vkCmdUpdateBuffer(commands, indirect_.vk(), 0, sizeof initial, &initial);
  bufferBarrier(commands, indirect_, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 1, &set_, 0, nullptr);
  for (const PixelRect & r : regions_) {
    vkCmdPushConstants(commands, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof r, &r);
    vkCmdDispatch(commands, static_cast<uint32_t>(r.x1 - r.x0 + 7) / 8, static_cast<uint32_t>(r.y1 - r.y0 + 7) / 8, 1);
  }
  bufferBarrier(commands, indirect_, VK_PIPELINE_STAGE_2_TRANSFER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT);
  const VkBufferCopy copy{0, 0, sizeof(VkDrawIndirectCommand)};
  vkCmdCopyBuffer(commands, indirect_.vk(), readback_.vk(), 1, &copy);
  bufferBarrier(commands, readback_, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
}

void BloomReuse::draw(VkCommandBuffer commands) const {
  vkCmdDrawIndirect(commands, indirect_.vk(), 0, 1, sizeof(VkDrawIndirectCommand));
}

bool BloomReuse::finish(Image & current, bool compared, bool ok) {
  if (!ok || !previous_) return false;
  std::swap(previous_, current);
  valid_ = true;
  if (!compared || !readback_.invalidate(nullptr)) return false;
  VkDrawIndirectCommand result{};
  std::memcpy(&result, readback_.data(), sizeof result);
  return result.instanceCount == 0;
}

}  // namespace cellui::vulkan

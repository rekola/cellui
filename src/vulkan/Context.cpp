#include <cellui/vulkan/Context.h>

#include "Device.h"

#include <cmath>
#include <cstring>

// SPIR-V compiled from shaders/ at build time (glslang's C header form).
#include "solid.frag.h"
#include "solid.vert.h"

namespace cellui::vulkan {

namespace {

constexpr VkFormat kTargetFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

float halfToFloat(uint16_t h) {
  uint32_t sign = (h >> 15) & 1u, exponent = (h >> 10) & 0x1fu, mantissa = h & 0x3ffu;
  float value;
  if (exponent == 0) value = std::ldexp(static_cast<float>(mantissa), -24);
  else if (exponent == 31) value = mantissa ? std::nanf("") : INFINITY;
  else value = std::ldexp(static_cast<float>(mantissa | 0x400u), static_cast<int>(exponent) - 25);
  return sign ? -value : value;
}

}  // namespace

struct Context::Impl {
  std::unique_ptr<Device> device;
  Pipeline additive;
};

Context::Context() : impl_(new Impl) { }
Context::~Context() = default;

const DeviceInfo & Context::device() const { return impl_->device->info(); }

std::unique_ptr<Context> Context::create(bool allow_cpu, std::string * error) {
  std::unique_ptr<Context> context(new Context);
  Impl & s = *context->impl_;
  s.device = Device::create(allow_cpu, error);
  if (!s.device) return nullptr;
  PipelineDesc desc;
  desc.vert = solid_vert_spv;
  desc.vert_bytes = sizeof solid_vert_spv;
  desc.frag = solid_frag_spv;
  desc.frag_bytes = sizeof solid_frag_spv;
  desc.color_format = kTargetFormat;
  desc.blend = PipelineDesc::Blend::ADDITIVE;
  desc.push_bytes = sizeof(float) * 4;
  s.additive = Pipeline::create(*s.device, desc, error);
  if (!s.additive) return nullptr;
  return context;
}

bool Context::renderAdditive(int width, int height, const std::vector<std::array<float, 4>> & colours, std::vector<float> & rgba,
                             std::string * error) {
  Impl & s = *impl_;
  if (width <= 0 || height <= 0) {
    if (error) *error = "an empty target";
    return false;
  }
  ImageDesc desc;
  desc.width = static_cast<uint32_t>(width);
  desc.height = static_cast<uint32_t>(height);
  desc.format = kTargetFormat;
  desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  Image target = Image::create(*s.device, desc, error);
  if (!target) return false;
  bool ok = s.device->submitAndWait(
      [&](VkCommandBuffer commands) {
        target.beginRendering(commands, true);
        s.additive.bind(commands);
        for (const auto & colour : colours) {
          s.additive.push(commands, colour.data(), sizeof colour);
          vkCmdDraw(commands, 3, 1, 0, 0);
        }
        Image::endRendering(commands);
      },
      error);
  std::vector<uint8_t> bytes;
  if (!ok || !s.device->download(target, bytes, error)) return false;
  const size_t count = bytes.size() / 2;
  rgba.resize(count);
  for (size_t i = 0; i < count; i++) {
    uint16_t half;
    std::memcpy(&half, &bytes[i * 2], sizeof half);
    rgba[i] = halfToFloat(half);
  }
  return true;
}

}  // namespace cellui::vulkan

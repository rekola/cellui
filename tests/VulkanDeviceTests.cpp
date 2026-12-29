#include "TestFramework.h"
#include "VulkanFixtureSkip.h"

#include "Device.h"
#include "sample.frag.h"
#include "solid.frag.h"
#include "solid.vert.h"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace cellui::vulkan;

namespace {

std::unique_ptr<Device> makeDevice() {
  std::string error;
  auto device = Device::create(true, &error);
  if (!device) vulkanFixtureUnavailable("no Vulkan device", error.c_str());
  return device;
}

float halfToFloat(uint16_t h) {
  uint32_t sign = (h >> 15) & 1u, exponent = (h >> 10) & 0x1fu, mantissa = h & 0x3ffu;
  float value;
  if (exponent == 0) value = std::ldexp(static_cast<float>(mantissa), -24);
  else if (exponent == 31) value = INFINITY;
  else value = std::ldexp(static_cast<float>(mantissa | 0x400u), static_cast<int>(exponent) - 25);
  return sign ? -value : value;
}

float halfAt(const std::vector<uint8_t> & bytes, size_t index) {
  uint16_t h;
  std::memcpy(&h, &bytes[index * 2], sizeof h);
  return halfToFloat(h);
}

constexpr VkImageUsageFlags kReadWrite = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

}  // namespace

TEST(vulkan_pixel_sizes) {
  CHECK(pixelBytes(VK_FORMAT_R8G8B8A8_UNORM) == 4);
  CHECK(pixelBytes(VK_FORMAT_R16G16B16A16_SFLOAT) == 8);
  CHECK(pixelBytes(VK_FORMAT_UNDEFINED) == 0);
}

TEST(vulkan_buffers_carry_bytes_to_the_gpu_and_back) {
  auto device = makeDevice();
  if (!device) return;
  std::string error;
  Buffer up = Buffer::create(*device, 256, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, Access::UPLOAD, &error);
  Buffer down = Buffer::create(*device, 256, VK_BUFFER_USAGE_TRANSFER_DST_BIT, Access::READBACK, &error);
  CHECK(up);
  CHECK(down);
  if (!up || !down) return;
  CHECK(up.data() != nullptr);
  auto * in = static_cast<uint8_t *>(up.data());
  for (int i = 0; i < 256; i++) in[i] = static_cast<uint8_t>(i * 7);
  CHECK(up.flush(&error));
  CHECK(device->submitAndWait(
      [&](VkCommandBuffer commands) {
        VkBufferCopy copy{0, 0, 256};
        vkCmdCopyBuffer(commands, up.vk(), down.vk(), 1, &copy);
      },
      &error));
  CHECK(down.invalidate(&error));
  const auto * out = static_cast<const uint8_t *>(down.data());
  bool same = true;
  for (int i = 0; i < 256; i++) same = same && out[i] == static_cast<uint8_t>(i * 7);
  CHECK(same);
  CHECK(!Buffer::create(*device, 0, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, Access::UPLOAD, &error));
}

TEST(vulkan_image_upload_and_download_round_trip) {
  auto device = makeDevice();
  if (!device) return;
  std::string error;
  ImageDesc desc;
  desc.width = 5;
  desc.height = 3;
  desc.format = VK_FORMAT_R8G8B8A8_UNORM;
  desc.usage = kReadWrite;
  Image image = Image::create(*device, desc, &error);
  CHECK(image);
  if (!image) return;
  std::vector<uint8_t> pixels(5 * 3 * 4);
  for (size_t i = 0; i < pixels.size(); i++) pixels[i] = static_cast<uint8_t>(i * 13 + 5);
  CHECK(device->upload(image, pixels.data(), pixels.size(), &error));
  CHECK(image.layout() == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  std::vector<uint8_t> back;
  CHECK(device->download(image, back, &error));
  CHECK(image.layout() == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  CHECK(back == pixels);
  // The wrong amount of data is refused, and says so.
  CHECK(!device->upload(image, pixels.data(), pixels.size() - 1, &error));
  CHECK(!error.empty());
}

TEST(vulkan_sampler_sets_refuse_more_than_they_were_made_for) {
  auto device = makeDevice();
  if (!device) return;
  std::string error;
  SamplerSets sets = SamplerSets::create(*device, 1, 2, &error);
  CHECK(sets.allocate(&error) != VK_NULL_HANDLE);
  CHECK(sets.allocate(&error) != VK_NULL_HANDLE);
  CHECK(error.empty());
  CHECK(sets.allocate(&error) == VK_NULL_HANDLE);
  CHECK(!error.empty());
}

TEST(vulkan_a_sampled_texture_reaches_the_target) {
  auto device = makeDevice();
  if (!device) return;
  std::string error;
  ImageDesc texture_desc;
  texture_desc.width = 4;
  texture_desc.height = 4;
  texture_desc.format = VK_FORMAT_R8G8B8A8_UNORM;
  texture_desc.usage = kReadWrite;
  Image texture = Image::create(*device, texture_desc, &error);
  ImageDesc target_desc;
  target_desc.width = 4;
  target_desc.height = 4;
  target_desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  Image target = Image::create(*device, target_desc, &error);
  Sampler sampler = Sampler::create(*device, false, &error);
  SamplerSets sets = SamplerSets::create(*device, 1, 2, &error);
  CHECK(texture);
  CHECK(target);
  CHECK(sampler);
  CHECK(sets);
  if (!texture || !target || !sampler || !sets) return;
  // Opaque texels whose red is the column and green the row.
  std::vector<uint8_t> pixels(4 * 4 * 4);
  for (int y = 0; y < 4; y++)
    for (int x = 0; x < 4; x++) {
      uint8_t * p = &pixels[static_cast<size_t>(y * 4 + x) * 4];
      p[0] = static_cast<uint8_t>(x * 60);
      p[1] = static_cast<uint8_t>(y * 60);
      p[2] = 7;
      p[3] = 255;
    }
  CHECK(device->upload(texture, pixels.data(), pixels.size(), &error));
  VkDescriptorSet set = sets.allocate(&error);
  CHECK(set != VK_NULL_HANDLE);
  sets.write(set, 0, texture, sampler);
  PipelineDesc desc;
  desc.vert = solid_vert_spv;
  desc.vert_bytes = sizeof solid_vert_spv;
  desc.frag = sample_frag_spv;
  desc.frag_bytes = sizeof sample_frag_spv;
  desc.blend = PipelineDesc::Blend::OVER;
  desc.set_layout = sets.layout();
  Pipeline pipeline = Pipeline::create(*device, desc, &error);
  CHECK(pipeline);
  if (!pipeline) return;
  CHECK(device->submitAndWait(
      [&](VkCommandBuffer commands) {
        target.beginRendering(commands, true);
        pipeline.bind(commands);
        pipeline.bindSet(commands, set);
        vkCmdDraw(commands, 3, 1, 0, 0);
        Image::endRendering(commands);
      },
      &error));
  std::vector<uint8_t> out;
  CHECK(device->download(target, out, &error));
  CHECK(out.size() == 4 * 4 * 8);
  if (out.size() != 4 * 4 * 8) return;
  bool same = true;
  for (size_t i = 0; i < 16; i++)
    for (size_t c = 0; c < 4; c++) same = same && std::fabs(halfAt(out, i * 4 + c) - static_cast<float>(pixels[i * 4 + c]) / 255.0f) < 2e-3f;
  CHECK(same);
}

TEST(vulkan_a_pipeline_that_cannot_be_built_says_why) {
  auto device = makeDevice();
  if (!device) return;
  std::string error;
  PipelineDesc desc;  // no shaders
  Pipeline pipeline = Pipeline::create(*device, desc, &error);
  CHECK(!pipeline);
  CHECK(!error.empty());
}

TEST(vulkan_frames_in_flight_are_reused_in_turn) {
  auto device = makeDevice();
  if (!device) return;
  std::string error;
  FrameRing ring = FrameRing::create(*device, 2, &error);
  CHECK(ring);
  if (!ring) return;
  ImageDesc desc;
  desc.width = 3;
  desc.height = 2;
  desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  Image images[2] = {Image::create(*device, desc, &error), Image::create(*device, desc, &error)};
  CHECK(images[0] && images[1]);
  if (!images[0] || !images[1]) return;
  for (uint32_t i = 0; i < 6; i++) {
    FrameRing::Frame frame;
    CHECK(ring.begin(frame, &error));
    CHECK(frame.index == i % 2);
    images[frame.index].beginRendering(frame.commands, true, {static_cast<float>(i), 0, 0, 1});
    Image::endRendering(frame.commands);
    // Something that must outlive the frame, as a staging buffer does.
    ring.keepAlive(frame, Buffer::create(*device, 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, Access::UPLOAD, &error));
    CHECK(ring.submit(frame, &error));
  }
  CHECK(ring.waitIdle(&error));
  // Each image holds the last frame that drew in it: 4 and 5.
  for (uint32_t k = 0; k < 2; k++) {
    std::vector<uint8_t> out;
    CHECK(device->download(images[k], out, &error));
    CHECK_NEAR(halfAt(out, 0), static_cast<float>(4 + k), 1e-3f);
  }
}

TEST(vulkan_timestamps_measure_gpu_time_or_say_they_cannot) {
  auto device = makeDevice();
  if (!device) return;
  std::string error;
  Timestamps stamps = Timestamps::create(*device, 2, &error);
  if (!stamps) {
    CHECK(device->timestampBits() == 0 || !error.empty());
    std::printf("note: no timestamps on this queue (%s)\n", error.c_str());
    return;
  }
  ImageDesc desc;
  desc.width = desc.height = 64;
  desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  Image image = Image::create(*device, desc, &error);
  CHECK(image);
  if (!image) return;
  double ms = -1;
  CHECK(!stamps.elapsedMs(0, 1, ms));  // nothing written yet
  CHECK(device->submitAndWait(
      [&](VkCommandBuffer commands) {
        stamps.reset(commands);
        stamps.write(commands, 0);
        image.beginRendering(commands, true);
        Image::endRendering(commands);
        stamps.write(commands, 1);
      },
      &error));
  CHECK(stamps.elapsedMs(0, 1, ms));
  CHECK(ms >= 0.0);
  CHECK(ms < 10000.0);
}

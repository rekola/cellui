#pragma once

// The thin layer the renderer is built on: a device, and the handful of
// objects every pass needs (buffers, images, a sampler and descriptors, a
// pipeline, frames in flight, timestamps). Nothing here knows what a cell is,
// and nothing but Vulkan concepts appears, so a Direct3D 12 version could sit
// behind the same shapes. Every call that can fail says why in `error`.
//
// The objects are move-only and each must be destroyed before the Device that
// made it.

#include <chrono>
#include <cellui/vulkan/Context.h>

#include <volk.h>
#include <vk_mem_alloc.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace cellui::vulkan {

std::string failure(const char * what, VkResult r);

class Device;

// How the host reaches a buffer's memory.
enum class Access {
  DEVICE,    // the GPU's own; filled by a copy
  UPLOAD,    // mapped, written by the CPU, read by the GPU
  READBACK,  // mapped, written by the GPU, read by the CPU
};

class Buffer {
 public:
  Buffer() = default;
  Buffer(Buffer && other) noexcept { *this = std::move(other); }
  Buffer & operator=(Buffer && other) noexcept;
  ~Buffer() { reset(); }
  Buffer(const Buffer &) = delete;
  Buffer & operator=(const Buffer &) = delete;

  static Buffer create(const Device & device, VkDeviceSize size, VkBufferUsageFlags usage, Access access, std::string * error);

  explicit operator bool() const { return buffer_ != VK_NULL_HANDLE; }
  VkBuffer vk() const { return buffer_; }
  VkDeviceSize size() const { return size_; }
  // The mapped bytes of an UPLOAD or READBACK buffer; null for DEVICE.
  void * data() const { return mapped_; }
  // Make what the CPU wrote visible to the GPU, or what the GPU wrote visible
  // to the CPU, for memory that is not coherent. Always safe to call.
  bool flush(std::string * error) const;
  bool invalidate(std::string * error) const;

 private:
  void reset();
  VmaAllocator allocator_ = VK_NULL_HANDLE;
  VkBuffer buffer_ = VK_NULL_HANDLE;
  VmaAllocation allocation_ = VK_NULL_HANDLE;
  VkDeviceSize size_ = 0;
  void * mapped_ = nullptr;
};

struct ImageDesc {
  uint32_t width = 0, height = 0;
  VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT;
  VkImageUsageFlags usage = 0;
};

// A 2D image, its view, and the layout it is in as far as the commands
// recorded so far leave it: transition() uses that as the old layout, so
// commands must be recorded and submitted in the order they are written.
class Image {
 public:
  Image() = default;
  Image(Image && other) noexcept { *this = std::move(other); }
  Image & operator=(Image && other) noexcept;
  ~Image() { reset(); }
  Image(const Image &) = delete;
  Image & operator=(const Image &) = delete;

  static Image create(const Device & device, const ImageDesc & desc, std::string * error);

  explicit operator bool() const { return image_ != VK_NULL_HANDLE; }
  VkImage vk() const { return image_; }
  VkImageView view() const { return view_; }
  uint32_t width() const { return width_; }
  uint32_t height() const { return height_; }
  VkFormat format() const { return format_; }
  VkImageLayout layout() const { return layout_; }

  // Records a barrier to `to` (every stage and access on both sides: correct
  // first, narrowed where a measurement asks) unless the image is there.
  void transition(VkCommandBuffer commands, VkImageLayout to);
  // Commands that were recorded never ran: the image is still in `layout`.
  void restoreLayout(VkImageLayout layout) { layout_ = layout; }

  // Starts rendering into the image (a transition included) with the viewport
  // and scissor over all of it; `clear` fills it with `colour`, else what is
  // there is kept.
  void beginRendering(VkCommandBuffer commands, bool clear, const std::array<float, 4> & colour = {0, 0, 0, 0});
  static void endRendering(VkCommandBuffer commands);

 private:
  void reset();
  VkDevice device_ = VK_NULL_HANDLE;
  VmaAllocator allocator_ = VK_NULL_HANDLE;
  VkImage image_ = VK_NULL_HANDLE;
  VkImageView view_ = VK_NULL_HANDLE;
  VmaAllocation allocation_ = VK_NULL_HANDLE;
  uint32_t width_ = 0, height_ = 0;
  VkFormat format_ = VK_FORMAT_UNDEFINED;
  VkImageLayout layout_ = VK_IMAGE_LAYOUT_UNDEFINED;
};

// Pixels on their way into images, recorded together at the head of a submission that uses them, so an upload costs no
// wait of its own. The images must stay where they are until record(), the batch as it is until the work is over.
class UploadBatch {
 public:
  // Where to write rows [first, first + rows) of `image`; null with why in `error`. The bytes are its rows, packed.
  void * stage(const Device & device, Image & image, int first, int rows, std::string * error);
  bool empty() const { return pending_.empty(); }
  bool flush(std::string * error) const;  // before the submission
  void record(VkCommandBuffer commands);  // leaves the images to be read by shaders
  void clear() { pending_.clear(); }

 private:
  struct Pending {
    Buffer staging;
    Image * image;
    int first, rows;
  };
  std::vector<Pending> pending_;
};

// Bytes in one pixel of a format the renderer uses; 0 for any other.
uint32_t pixelBytes(VkFormat format);

class Sampler {
 public:
  Sampler() = default;
  Sampler(Sampler && other) noexcept { *this = std::move(other); }
  Sampler & operator=(Sampler && other) noexcept;
  ~Sampler() { reset(); }
  Sampler(const Sampler &) = delete;
  Sampler & operator=(const Sampler &) = delete;

  // Clamped to the edge; `linear` filters, else the nearest texel.
  static Sampler create(const Device & device, bool linear, std::string * error);
  VkSampler vk() const { return sampler_; }
  explicit operator bool() const { return sampler_ != VK_NULL_HANDLE; }

 private:
  void reset();
  VkDevice device_ = VK_NULL_HANDLE;
  VkSampler sampler_ = VK_NULL_HANDLE;
};

// A layout of `bindings` combined image samplers (binding 0, 1, ...), and a
// pool to take sets of it from. Sets live as long as this does.
class SamplerSets {
 public:
  SamplerSets() = default;
  SamplerSets(SamplerSets && other) noexcept { *this = std::move(other); }
  SamplerSets & operator=(SamplerSets && other) noexcept;
  ~SamplerSets() { reset(); }
  SamplerSets(const SamplerSets &) = delete;
  SamplerSets & operator=(const SamplerSets &) = delete;

  static SamplerSets create(const Device & device, uint32_t bindings, uint32_t max_sets, std::string * error);
  VkDescriptorSetLayout layout() const { return layout_; }
  explicit operator bool() const { return layout_ != VK_NULL_HANDLE; }
  // Null past `max_sets` on every driver: some only refuse the set their memory has no room for.
  VkDescriptorSet allocate(std::string * error);
  // The image must be in SHADER_READ_ONLY_OPTIMAL when the set is used.
  void write(VkDescriptorSet set, uint32_t binding, const Image & image, const Sampler & sampler) const;

 private:
  void reset();
  VkDevice device_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  uint32_t left_ = 0;
};

struct PipelineDesc {
  // SPIR-V of the two stages, as the build embeds them.
  const uint32_t * vert = nullptr;
  size_t vert_bytes = 0;
  const uint32_t * frag = nullptr;
  size_t frag_bytes = 0;
  VkFormat color_format = VK_FORMAT_R16G16B16A16_SFLOAT;
  enum class Blend {
    NONE,      // replace
    ADDITIVE,  // src + dst: light adds up, values above 1 survive
    OVER,      // premultiplied: src + dst * (1 - src alpha)
  };
  Blend blend = Blend::NONE;
  uint32_t push_bytes = 0;
  VkShaderStageFlags push_stages = VK_SHADER_STAGE_FRAGMENT_BIT;
  VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;  // set 0, if any
  std::vector<VkVertexInputBindingDescription> bindings;
  std::vector<VkVertexInputAttributeDescription> attributes;
  VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
};

// A graphics pipeline for dynamic rendering into one colour target, with the
// viewport and scissor left to the command buffer.
class Pipeline {
 public:
  Pipeline() = default;
  Pipeline(Pipeline && other) noexcept { *this = std::move(other); }
  Pipeline & operator=(Pipeline && other) noexcept;
  ~Pipeline() { reset(); }
  Pipeline(const Pipeline &) = delete;
  Pipeline & operator=(const Pipeline &) = delete;

  static Pipeline create(const Device & device, const PipelineDesc & desc, std::string * error);
  explicit operator bool() const { return pipeline_ != VK_NULL_HANDLE; }
  VkPipelineLayout layout() const { return layout_; }
  void bind(VkCommandBuffer commands) const;
  void push(VkCommandBuffer commands, const void * data, uint32_t bytes) const;
  void bindSet(VkCommandBuffer commands, VkDescriptorSet set) const;

 private:
  void reset();
  VkDevice device_ = VK_NULL_HANDLE;
  VkPipeline pipeline_ = VK_NULL_HANDLE;
  VkPipelineLayout layout_ = VK_NULL_HANDLE;
  VkShaderStageFlags push_stages_ = 0;
};

// Timestamps written by the GPU in a command buffer, read back as time.
class Timestamps {
 public:
  Timestamps() = default;
  Timestamps(Timestamps && other) noexcept { *this = std::move(other); }
  Timestamps & operator=(Timestamps && other) noexcept;
  ~Timestamps() { reset(); }
  Timestamps(const Timestamps &) = delete;
  Timestamps & operator=(const Timestamps &) = delete;

  // Null (and `error` says so) on a queue that cannot write timestamps.
  static Timestamps create(const Device & device, uint32_t count, std::string * error);
  explicit operator bool() const { return pool_ != VK_NULL_HANDLE; }
  uint32_t count() const { return count_; }
  // Record before the first write of a frame, outside a render pass.
  void reset(VkCommandBuffer commands) const;
  void write(VkCommandBuffer commands, uint32_t index, VkPipelineStageFlags2 stage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT) const;
  // Milliseconds from query `from` to query `to`, once the work has finished;
  // false while it has not, or if either was never written.
  bool elapsedMs(uint32_t from, uint32_t to, double & ms) const;

 private:
  void reset();
  VkDevice device_ = VK_NULL_HANDLE;
  VkQueryPool pool_ = VK_NULL_HANDLE;
  uint32_t count_ = 0;
  double period_ns_ = 0;
  uint64_t mask_ = ~uint64_t(0);
};

// N frames in flight: a command buffer and a fence each, and things that must
// outlive the frame that used them (a staging buffer) handed over with
// keepAlive() and released when that frame's slot comes round again.
class FrameRing {
 public:
  struct Frame {
    VkCommandBuffer commands = VK_NULL_HANDLE;
    uint32_t index = 0;
  };

  FrameRing() = default;
  FrameRing(FrameRing && other) noexcept { *this = std::move(other); }
  FrameRing & operator=(FrameRing && other) noexcept;
  ~FrameRing() { reset(); }
  FrameRing(const FrameRing &) = delete;
  FrameRing & operator=(const FrameRing &) = delete;

  static FrameRing create(const Device & device, uint32_t frames, std::string * error);
  explicit operator bool() const { return !slots_.empty(); }
  uint32_t frames() const { return static_cast<uint32_t>(slots_.size()); }

  // Waits until the slot to use next is free, frees what it kept alive, and
  // starts its command buffer.
  bool begin(Frame & frame, std::string * error);
  void keepAlive(const Frame & frame, Buffer buffer);
  // Ends the command buffer and submits it, optionally waiting for a semaphore
  // (a swap chain image) before the colour output and signalling another.
  bool submit(const Frame & frame, std::string * error, VkSemaphore wait = VK_NULL_HANDLE, VkSemaphore signal = VK_NULL_HANDLE);
  // Waits for every frame in flight.
  bool waitIdle(std::string * error);

 private:
  struct Slot {
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    std::vector<Buffer> kept;
  };
  void reset();
  VkDevice device_ = VK_NULL_HANDLE;
  VkQueue queue_ = VK_NULL_HANDLE;
  VkCommandPool pool_ = VK_NULL_HANDLE;
  std::vector<Slot> slots_;
  uint32_t next_ = 0;
};

// The Vulkan instance. Listing the devices of a new one opens every GPU of the machine, which can take seconds where one
// has to wake up, so a start makes a single instance and asks it everything.
struct Instance {
  VkInstance handle = VK_NULL_HANDLE;
  bool colorspace = false;  // VK_EXT_swapchain_colorspace is there
  std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
  double devices_ms = 0;    // from `started` until its devices were first listed

  Instance() = default;
  Instance(const Instance &) = delete;
  Instance & operator=(const Instance &) = delete;
  ~Instance();
  static std::shared_ptr<Instance> create(const std::vector<std::string> & extensions, std::string * error);
  // Whether a device can run the renderer, a CPU rasteriser only where `allow_cpu`; says why not.
  bool hasDevice(bool allow_cpu, std::string * error);
  void listed();  // its devices were listed: keeps the time of the first
};

// What a window gives the device so frames can be shown: the instance extensions its surface needs, and how to make
// and free the surface on the instance the device makes.
struct SurfaceProvider {
  std::vector<std::string> instance_extensions;
  std::shared_ptr<Instance> instance;  // made beforehand with those extensions; without it the device makes one
  std::function<VkSurfaceKHR(VkInstance, std::string *)> create;
  std::function<void(VkInstance, VkSurfaceKHR)> destroy;
};

class Device {
 public:
  ~Device();
  // With a `surface`, the device is one that can present to it (a queue that draws and presents, and swap chains).
  static std::unique_ptr<Device> create(bool allow_cpu, std::string * error, const SurfaceProvider * surface = nullptr);

  const DeviceInfo & info() const { return info_; }
  // The names of the devices that were not taken, in the system's order.
  const std::vector<std::string> & otherDevices() const { return other_devices_; }
  VkInstance instance() const { return instance_->handle; }
  const Instance & instanceInfo() const { return *instance_; }
  VkPhysicalDevice physical() const { return physical_; }
  // The longest side a 2D image can have.
  int maxImageSize() const { return max_image_size_; }
  VkDevice vk() const { return device_; }
  VmaAllocator allocator() const { return allocator_; }
  VkQueue queue() const { return queue_; }
  // The window's surface, null where there is none.
  VkSurfaceKHR surface() const { return surface_; }
  bool hasExtendedColorSpaces() const { return extended_colorspaces_; }
  bool hasDisplayTiming() const { return google_display_timing_; }
  VkCommandPool commandPool() const { return pool_; }
  uint32_t queueFamily() const { return queue_family_; }
  // Nanoseconds a timestamp tick is, and how many of its bits mean something;
  // 0 bits when the queue writes none.
  double timestampPeriodNs() const { return timestamp_period_ns_; }
  // Zero for a driver older than Vulkan 1.2.
  VkDriverId driverId() const { return driver_id_; }
  uint32_t timestampBits() const { return timestamp_bits_; }

  // Runs `record` in a command buffer of its own and waits for it to finish.
  bool submitAndWait(const std::function<void(VkCommandBuffer)> & record, std::string * error) const;

  // Copies `bytes` (width * height * pixelBytes) into the image through a
  // staging buffer, leaving it in SHADER_READ_ONLY_OPTIMAL. The image needs
  // TRANSFER_DST and SAMPLED usage.
  bool upload(Image & image, const void * pixels, size_t bytes, std::string * error) const;
  // The same for `rows` whole rows from `first` on, leaving the others as they are.
  bool uploadRows(Image & image, int first, int rows, const void * pixels, size_t bytes, std::string * error) const;
  // Copies the image into `pixels` (width * height * pixelBytes), leaving it in
  // TRANSFER_SRC_OPTIMAL. The image needs TRANSFER_SRC usage.
  bool download(Image & image, std::vector<uint8_t> & pixels, std::string * error) const;

  bool waitIdle(std::string * error) const;

 private:
  Device() = default;
  std::shared_ptr<Instance> instance_;
  VkSurfaceKHR surface_ = VK_NULL_HANDLE;
  bool google_display_timing_ = false;
  bool extended_colorspaces_ = false;
  std::function<void(VkInstance, VkSurfaceKHR)> destroy_surface_;
  VkPhysicalDevice physical_ = VK_NULL_HANDLE;
  int max_image_size_ = 4096;
  VkDevice device_ = VK_NULL_HANDLE;
  VmaAllocator allocator_ = VK_NULL_HANDLE;
  VkQueue queue_ = VK_NULL_HANDLE;
  VkCommandPool pool_ = VK_NULL_HANDLE;
  uint32_t queue_family_ = 0;
  double timestamp_period_ns_ = 0;
  VkDriverId driver_id_{};
  uint32_t timestamp_bits_ = 0;
  DeviceInfo info_;
  std::vector<std::string> other_devices_;
};

}  // namespace cellui::vulkan

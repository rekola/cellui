#include "Device.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string_view>
#include <utility>

namespace cellui::vulkan {

namespace {

// What the renderer's target must be able to do (the probe checks it).
constexpr VkFormat kTargetFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

bool hasExtension(const std::vector<VkExtensionProperties> & list, const char * name) {
  for (const auto & e : list)
    if (std::strcmp(e.extensionName, name) == 0) return true;
  return false;
}

DeviceInfo::Type typeOf(VkPhysicalDeviceType t) {
  switch (t) {
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return DeviceInfo::Type::INTEGRATED;
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return DeviceInfo::Type::DISCRETE;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return DeviceInfo::Type::VIRTUAL;
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return DeviceInfo::Type::CPU;
    default: return DeviceInfo::Type::OTHER;
  }
}

// Whether CELLUI_VULKAN_DEVICE, part of a device's name in any case, leaves the device to be used; unset it leaves all.
bool wantedDevice(const DeviceInfo & info) {
  const char * wanted = std::getenv("CELLUI_VULKAN_DEVICE");
  if (!wanted || !*wanted) return true;
  const std::string_view part = wanted;
  const auto same = [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); };
  return std::search(info.name.begin(), info.name.end(), part.begin(), part.end(), same) != info.name.end();
}

// The first usable device in the system's order, which puts the one that drives the display first where it knows it (and
// the one a person asks for by environment). Its type says nothing of that. A CPU rasteriser only when nothing else is.
template <typename Devices, typename InfoOf>
auto preferred(const Devices & all, bool allow_cpu, InfoOf infoOf) -> decltype(all.data()) {
  for (const bool cpu : {false, true}) {
    if (cpu && !allow_cpu) break;
    for (const auto & d : all) {
      const DeviceInfo & info = infoOf(d);
      if (info.usable && info.hardware() != cpu && wantedDevice(info)) return &d;
    }
  }
  return nullptr;
}

// An instance, and the device that is to be used on it.
struct Candidate {
  VkPhysicalDevice device = VK_NULL_HANDLE;
  uint32_t queue_family = 0;
  int max_image_size = 0;
  double timestamp_period_ns = 0;
  VkDriverId driver_id{};
  uint32_t timestamp_bits = 0;
  DeviceInfo info;
  bool google_display_timing = false;
};

// Loads the Vulkan loader once; false, with why, where the machine has none.
bool loadLoader(std::string * error) {
  static std::once_flag once;
  static VkResult result = VK_ERROR_INITIALIZATION_FAILED;
  std::call_once(once, [] { result = volkInitialize(); });
  if (result != VK_SUCCESS && error) *error = "no Vulkan loader";
  return result == VK_SUCCESS;
}

bool createInstance(VkInstance & instance, uint32_t & version, bool & colorspace, std::string * error, const std::vector<std::string> & wanted = {}) {
  if (!loadLoader(error)) return false;
  version = VK_API_VERSION_1_0;
  if (auto enumerate = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion")))
    enumerate(&version);
  uint32_t count = 0;
  vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
  std::vector<VkExtensionProperties> extensions(count);
  vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data());
  colorspace = hasExtension(extensions, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
  VkApplicationInfo app{};
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.pApplicationName = "cellui";
  app.apiVersion = std::min(version, VK_API_VERSION_1_3);
  std::vector<const char *> names;
  for (const std::string & name : wanted) names.push_back(name.c_str());
  if (colorspace && !wanted.empty() &&
      std::find(wanted.begin(), wanted.end(), VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME) == wanted.end())
    names.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
  // Mesa puts the X display's own device first only for an instance that has the XCB extension, whatever draws the window.
  const auto has = [&](const char * name) { return std::find(wanted.begin(), wanted.end(), name) != wanted.end(); };
  if (has("VK_KHR_xlib_surface") && !has("VK_KHR_xcb_surface") && hasExtension(extensions, "VK_KHR_xcb_surface")) names.push_back("VK_KHR_xcb_surface");
  VkInstanceCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  info.pApplicationInfo = &app;
  info.enabledExtensionCount = static_cast<uint32_t>(names.size());
  info.ppEnabledExtensionNames = names.data();
  VkResult r = vkCreateInstance(&info, nullptr, &instance);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkCreateInstance", r);
    return false;
  }
  volkLoadInstanceOnly(instance);
  return true;
}

std::vector<Candidate> gather(VkInstance instance, VkSurfaceKHR surface = VK_NULL_HANDLE) {
  std::vector<Candidate> out;
  uint32_t count = 0;
  vkEnumeratePhysicalDevices(instance, &count, nullptr);
  std::vector<VkPhysicalDevice> devices(count);
  vkEnumeratePhysicalDevices(instance, &count, devices.data());
  for (VkPhysicalDevice pd : devices) {
    Candidate c;
    c.device = pd;
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(pd, &props);
    c.info.name = props.deviceName;
    c.info.type = typeOf(props.deviceType);
    c.info.api_version = props.apiVersion;
    if (props.apiVersion >= VK_API_VERSION_1_2) {
      VkPhysicalDeviceVulkan12Properties driver{};
      driver.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES;
      VkPhysicalDeviceProperties2 more{};
      more.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
      more.pNext = &driver;
      vkGetPhysicalDeviceProperties2(pd, &more);
      c.info.driver = driver.driverName;
      c.driver_id = driver.driverID;
      if (driver.driverInfo[0]) c.info.driver += std::string(c.info.driver.empty() ? "" : " ") + driver.driverInfo;
    }
    c.max_image_size = static_cast<int>(props.limits.maxImageDimension2D);
    c.timestamp_period_ns = static_cast<double>(props.limits.timestampPeriod);

    uint32_t ext_count = 0;
    vkEnumerateDeviceExtensionProperties(pd, nullptr, &ext_count, nullptr);
    std::vector<VkExtensionProperties> extensions(ext_count);
    vkEnumerateDeviceExtensionProperties(pd, nullptr, &ext_count, extensions.data());
    c.info.dmabuf_export = hasExtension(extensions, VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME) &&
                           hasExtension(extensions, VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME);
    c.info.hdr_metadata = hasExtension(extensions, VK_EXT_HDR_METADATA_EXTENSION_NAME);
    c.google_display_timing = hasExtension(extensions, VK_GOOGLE_DISPLAY_TIMING_EXTENSION_NAME);

    if (props.apiVersion < VK_API_VERSION_1_3) {
      c.info.reason = "Vulkan 1.3 is needed";
    } else {
      VkPhysicalDeviceVulkan13Features f13{};
      f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
      VkPhysicalDeviceFeatures2 features{};
      features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
      features.pNext = &f13;
      vkGetPhysicalDeviceFeatures2(pd, &features);
      VkFormatProperties format;
      vkGetPhysicalDeviceFormatProperties(pd, kTargetFormat, &format);
      const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
                                        VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
      uint32_t families = 0;
      vkGetPhysicalDeviceQueueFamilyProperties(pd, &families, nullptr);
      std::vector<VkQueueFamilyProperties> queues(families);
      vkGetPhysicalDeviceQueueFamilyProperties(pd, &families, queues.data());
      bool found = false;
      for (uint32_t i = 0; i < families && !found; i++) {
        VkBool32 presents = VK_TRUE;
        if (surface) vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, surface, &presents);
        if ((queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && presents) {
          c.queue_family = i;
          c.timestamp_bits = queues[i].timestampValidBits;
          found = true;
        }
      }
      if (surface && !hasExtension(extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) c.info.reason = "no swap chains";
      else if (!f13.dynamicRendering) c.info.reason = "no dynamic rendering";
      else if (!f13.synchronization2) c.info.reason = "no synchronization2";
      else if (!f13.shaderDemoteToHelperInvocation) c.info.reason = "no demote to helper invocation";
      else if ((format.optimalTilingFeatures & need) != need) c.info.reason = "FP16 colour targets cannot be blended into, sampled and read back";
      else if (!found) c.info.reason = surface ? "no queue that draws and presents to the window" : "no graphics queue";
      else c.info.usable = true;
    }
    out.push_back(std::move(c));
  }
  return out;
}

const Candidate * pick(const std::vector<Candidate> & all, bool allow_cpu) {
  return preferred(all, allow_cpu, [](const Candidate & c) -> const DeviceInfo & { return c.info; });
}

std::string noDevice(const std::vector<Candidate> & all, bool allow_cpu) {
  std::string text = all.empty() ? "no Vulkan device" : "no usable " + std::string(allow_cpu ? "" : "hardware ") + "Vulkan device";
  for (const Candidate & c : all)
    text += "; " + c.info.name + ": " + (!wantedDevice(c.info) ? "not the one CELLUI_VULKAN_DEVICE names" : c.info.usable ? "a CPU rasteriser" : c.info.reason);
  return text;
}

VkShaderModule makeShader(VkDevice device, const uint32_t * code, size_t bytes, std::string * error) {
  VkShaderModuleCreateInfo module_info{};
  module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  module_info.codeSize = bytes;
  module_info.pCode = code;
  VkShaderModule module = VK_NULL_HANDLE;
  VkResult r = vkCreateShaderModule(device, &module_info, nullptr, &module);
  if (r != VK_SUCCESS && error) *error = failure("vkCreateShaderModule", r);
  return r == VK_SUCCESS ? module : VK_NULL_HANDLE;
}

}  // namespace

std::string failure(const char * what, VkResult r) { return std::string(what) + " failed (VkResult " + std::to_string(static_cast<int>(r)) + ")"; }

uint32_t pixelBytes(VkFormat format) {
  switch (format) {
    case VK_FORMAT_R8_UNORM: return 1;
    case VK_FORMAT_R8G8B8A8_UNORM:
    case VK_FORMAT_R8G8B8A8_SRGB:
    case VK_FORMAT_B8G8R8A8_UNORM:
    case VK_FORMAT_B8G8R8A8_SRGB:
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32: return 4;
    case VK_FORMAT_R16G16B16A16_SFLOAT: return 8;
    case VK_FORMAT_R32G32B32A32_SFLOAT: return 16;
    default: return 0;
  }
}

// ---------------------------------------------------------------- capabilities

const DeviceInfo * Capabilities::best(bool allow_cpu) const {
  return preferred(devices, allow_cpu, [](const DeviceInfo & d) -> const DeviceInfo & { return d; });
}

Capabilities query() {
  Capabilities caps;
  VkInstance instance = VK_NULL_HANDLE;
  if (!createInstance(instance, caps.instance_version, caps.swapchain_colorspace, &caps.error)) return caps;
  caps.loader = true;
  for (Candidate & c : gather(instance)) caps.devices.push_back(std::move(c.info));
  vkDestroyInstance(instance, nullptr);
  return caps;
}

// -------------------------------------------------------------------- Instance

Instance::~Instance() {
  if (handle) vkDestroyInstance(handle, nullptr);
}

std::shared_ptr<Instance> Instance::create(const std::vector<std::string> & extensions, std::string * error) {
  auto instance = std::make_shared<Instance>();
  uint32_t version = 0;
  if (!createInstance(instance->handle, version, instance->colorspace, error, extensions)) return nullptr;
  return instance;
}

void Instance::listed() {
  if (devices_ms == 0) devices_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
}

bool Instance::hasDevice(bool allow_cpu, std::string * error) {
  const std::vector<Candidate> all = gather(handle);
  listed();
  if (pick(all, allow_cpu)) return true;
  if (error) *error = noDevice(all, allow_cpu);
  return false;
}

// ---------------------------------------------------------------------- Device

Device::~Device() {
  if (device_) {
    vkDeviceWaitIdle(device_);
    if (pool_) vkDestroyCommandPool(device_, pool_, nullptr);
    if (allocator_) vmaDestroyAllocator(allocator_);
    vkDestroyDevice(device_, nullptr);
  }
  if (surface_ && destroy_surface_) destroy_surface_(instance_->handle, surface_);
}

std::unique_ptr<Device> Device::create(bool allow_cpu, std::string * error, const SurfaceProvider * provider) {
  std::unique_ptr<Device> device(new Device);
  Device & s = *device;
  s.instance_ = provider && provider->instance ? provider->instance
                                               : Instance::create(provider ? provider->instance_extensions : std::vector<std::string>{}, error);
  if (!s.instance_) return nullptr;
  s.extended_colorspaces_ = provider && s.instance_->colorspace && !provider->instance_extensions.empty();
  if (provider) {
    s.surface_ = provider->create(s.instance_->handle, error);
    if (!s.surface_) return nullptr;
    s.destroy_surface_ = provider->destroy;
  }
  auto candidates = gather(s.instance_->handle, s.surface_);
  s.instance_->listed();
  const Candidate * chosen = pick(candidates, allow_cpu);
  if (!chosen) {
    if (error) *error = noDevice(candidates, allow_cpu);
    return nullptr;
  }
  s.physical_ = chosen->device;
  s.max_image_size_ = chosen->max_image_size;
  s.queue_family_ = chosen->queue_family;
  s.timestamp_period_ns_ = chosen->timestamp_period_ns;
  s.driver_id_ = chosen->driver_id;
  s.timestamp_bits_ = chosen->timestamp_bits;
  s.info_ = chosen->info;
  for (const Candidate & c : candidates)
    if (&c != chosen) s.other_devices_.push_back(c.info.name);

  float priority = 1.0f;
  VkDeviceQueueCreateInfo queue_info{};
  queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  queue_info.queueFamilyIndex = s.queue_family_;
  queue_info.queueCount = 1;
  queue_info.pQueuePriorities = &priority;
  VkPhysicalDeviceVulkan13Features f13{};
  f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
  f13.dynamicRendering = VK_TRUE;
  f13.synchronization2 = VK_TRUE;
  f13.shaderDemoteToHelperInvocation = VK_TRUE;  // newer glslang turns `discard` into it
  std::vector<const char *> device_extensions;
  if (s.surface_) {
    device_extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    if (chosen->google_display_timing) {
      device_extensions.push_back(VK_GOOGLE_DISPLAY_TIMING_EXTENSION_NAME);
      s.google_display_timing_ = true;
    }
  }
  VkDeviceCreateInfo device_info{};
  device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  device_info.pNext = &f13;
  device_info.enabledExtensionCount = static_cast<uint32_t>(device_extensions.size());
  device_info.ppEnabledExtensionNames = device_extensions.data();
  device_info.queueCreateInfoCount = 1;
  device_info.pQueueCreateInfos = &queue_info;
  VkResult r = vkCreateDevice(s.physical_, &device_info, nullptr, &s.device_);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkCreateDevice", r);
    return nullptr;
  }
  volkLoadDevice(s.device_);
  s.google_display_timing_ = s.google_display_timing_ && vkGetPastPresentationTimingGOOGLE && vkGetRefreshCycleDurationGOOGLE;
  VmaVulkanFunctions functions{};
  functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
  functions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
  VmaAllocatorCreateInfo allocator_info{};
  allocator_info.physicalDevice = s.physical_;
  allocator_info.device = s.device_;
  allocator_info.instance = s.instance_->handle;
  allocator_info.vulkanApiVersion = VK_API_VERSION_1_3;
  allocator_info.pVulkanFunctions = &functions;
  r = vmaCreateAllocator(&allocator_info, &s.allocator_);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vmaCreateAllocator", r);
    return nullptr;
  }
  vkGetDeviceQueue(s.device_, s.queue_family_, 0, &s.queue_);
  VkCommandPoolCreateInfo pool_info{};
  pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  pool_info.queueFamilyIndex = s.queue_family_;
  r = vkCreateCommandPool(s.device_, &pool_info, nullptr, &s.pool_);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkCreateCommandPool", r);
    return nullptr;
  }
  return device;
}

bool Device::waitIdle(std::string * error) const {
  VkResult r = vkDeviceWaitIdle(device_);
  if (r != VK_SUCCESS && error) *error = failure("vkDeviceWaitIdle", r);
  return r == VK_SUCCESS;
}

bool Device::submitAndWait(const std::function<void(VkCommandBuffer)> & record, std::string * error) const {
  VkCommandBuffer commands = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  std::string why;
  bool ok = false;
  do {
    VkCommandBufferAllocateInfo command_info{};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    command_info.commandPool = pool_;
    command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command_info.commandBufferCount = 1;
    VkResult r = vkAllocateCommandBuffers(device_, &command_info, &commands);
    if (r != VK_SUCCESS) { why = failure("vkAllocateCommandBuffers", r); break; }
    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    r = vkCreateFence(device_, &fence_info, nullptr, &fence);
    if (r != VK_SUCCESS) { why = failure("vkCreateFence", r); break; }
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    r = vkBeginCommandBuffer(commands, &begin);
    if (r != VK_SUCCESS) { why = failure("vkBeginCommandBuffer", r); break; }
    record(commands);
    r = vkEndCommandBuffer(commands);
    if (r != VK_SUCCESS) { why = failure("vkEndCommandBuffer", r); break; }
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands;
    r = vkQueueSubmit(queue_, 1, &submit, fence);
    if (r != VK_SUCCESS) { why = failure("vkQueueSubmit", r); break; }
    r = vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX);
    if (r != VK_SUCCESS) { why = failure("vkWaitForFences", r); break; }
    ok = true;
  } while (false);
  if (fence) vkDestroyFence(device_, fence, nullptr);
  if (commands) vkFreeCommandBuffers(device_, pool_, 1, &commands);
  if (!ok && error) *error = why;
  return ok;
}

bool Device::upload(Image & image, const void * pixels, size_t bytes, std::string * error) const {
  return uploadRows(image, 0, static_cast<int>(image.height()), pixels, bytes, error);
}

bool Device::uploadRows(Image & image, int first, int rows, const void * pixels, size_t bytes, std::string * error) const {
  const size_t expected = static_cast<size_t>(image.width()) * static_cast<size_t>(std::max(rows, 0)) * pixelBytes(image.format());
  if (expected == 0 || bytes != expected) {
    if (error) *error = "upload: " + std::to_string(bytes) + " bytes for an image of " + std::to_string(expected);
    return false;
  }
  UploadBatch batch;
  void * staged = batch.stage(*this, image, first, rows, error);
  if (!staged) return false;
  std::memcpy(staged, pixels, bytes);
  return batch.flush(error) && submitAndWait([&](VkCommandBuffer commands) { batch.record(commands); }, error);
}

void * UploadBatch::stage(const Device & device, Image & image, int first, int rows, std::string * error) {
  if (first < 0 || rows <= 0 || static_cast<uint32_t>(first) + static_cast<uint32_t>(rows) > image.height()) {
    if (error) *error = "upload: rows the image does not have";
    return nullptr;
  }
  const size_t bytes = static_cast<size_t>(image.width()) * static_cast<size_t>(rows) * pixelBytes(image.format());
  Buffer staging = Buffer::create(device, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, Access::UPLOAD, error);
  if (!staging) return nullptr;
  pending_.push_back({std::move(staging), &image, first, rows});
  return pending_.back().staging.data();
}

bool UploadBatch::flush(std::string * error) const {
  for (const Pending & p : pending_)
    if (!p.staging.flush(error)) return false;
  return true;
}

void UploadBatch::record(VkCommandBuffer commands) {
  for (Pending & p : pending_) {
    p.image->transition(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageOffset = {0, p.first, 0};
    copy.imageExtent = {p.image->width(), static_cast<uint32_t>(p.rows), 1};
    vkCmdCopyBufferToImage(commands, p.staging.vk(), p.image->vk(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    p.image->transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  }
}

bool Device::download(Image & image, std::vector<uint8_t> & pixels, std::string * error) const {
  const size_t bytes = static_cast<size_t>(image.width()) * image.height() * pixelBytes(image.format());
  if (bytes == 0) {
    if (error) *error = "download: a format with no known size";
    return false;
  }
  Buffer readback = Buffer::create(*this, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, Access::READBACK, error);
  if (!readback) return false;
  bool ok = submitAndWait(
      [&](VkCommandBuffer commands) {
        image.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {image.width(), image.height(), 1};
        vkCmdCopyImageToBuffer(commands, image.vk(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.vk(), 1, &copy);
      },
      error);
  if (!ok || !readback.invalidate(error)) return false;
  pixels.assign(static_cast<const uint8_t *>(readback.data()), static_cast<const uint8_t *>(readback.data()) + bytes);
  return true;
}

// ---------------------------------------------------------------------- Buffer

Buffer & Buffer::operator=(Buffer && other) noexcept {
  if (this != &other) {
    reset();
    allocator_ = std::exchange(other.allocator_, VK_NULL_HANDLE);
    buffer_ = std::exchange(other.buffer_, VK_NULL_HANDLE);
    allocation_ = std::exchange(other.allocation_, VK_NULL_HANDLE);
    size_ = std::exchange(other.size_, 0);
    mapped_ = std::exchange(other.mapped_, nullptr);
  }
  return *this;
}

void Buffer::reset() {
  if (buffer_) vmaDestroyBuffer(allocator_, buffer_, allocation_);
  buffer_ = VK_NULL_HANDLE;
  allocation_ = VK_NULL_HANDLE;
  mapped_ = nullptr;
}

Buffer Buffer::create(const Device & device, VkDeviceSize size, VkBufferUsageFlags usage, Access access, std::string * error) {
  Buffer b;
  if (size == 0) {
    if (error) *error = "an empty buffer";
    return b;
  }
  VkBufferCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  info.size = size;
  info.usage = usage;
  VmaAllocationCreateInfo memory{};
  memory.usage = VMA_MEMORY_USAGE_AUTO;
  if (access == Access::UPLOAD) memory.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  if (access == Access::READBACK) memory.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  if (access == Access::DEVICE) memory.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  VmaAllocationInfo allocated{};
  VkResult r = vmaCreateBuffer(device.allocator(), &info, &memory, &b.buffer_, &b.allocation_, &allocated);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vmaCreateBuffer", r);
    b.buffer_ = VK_NULL_HANDLE;
    return b;
  }
  b.allocator_ = device.allocator();
  b.size_ = size;
  b.mapped_ = allocated.pMappedData;
  return b;
}

bool Buffer::flush(std::string * error) const {
  VkResult r = vmaFlushAllocation(allocator_, allocation_, 0, VK_WHOLE_SIZE);
  if (r != VK_SUCCESS && error) *error = failure("vmaFlushAllocation", r);
  return r == VK_SUCCESS;
}

bool Buffer::invalidate(std::string * error) const {
  VkResult r = vmaInvalidateAllocation(allocator_, allocation_, 0, VK_WHOLE_SIZE);
  if (r != VK_SUCCESS && error) *error = failure("vmaInvalidateAllocation", r);
  return r == VK_SUCCESS;
}

// ----------------------------------------------------------------------- Image

Image & Image::operator=(Image && other) noexcept {
  if (this != &other) {
    reset();
    device_ = std::exchange(other.device_, VK_NULL_HANDLE);
    allocator_ = std::exchange(other.allocator_, VK_NULL_HANDLE);
    image_ = std::exchange(other.image_, VK_NULL_HANDLE);
    view_ = std::exchange(other.view_, VK_NULL_HANDLE);
    allocation_ = std::exchange(other.allocation_, VK_NULL_HANDLE);
    width_ = std::exchange(other.width_, 0);
    height_ = std::exchange(other.height_, 0);
    format_ = std::exchange(other.format_, VK_FORMAT_UNDEFINED);
    layout_ = std::exchange(other.layout_, VK_IMAGE_LAYOUT_UNDEFINED);
  }
  return *this;
}

void Image::reset() {
  if (view_) vkDestroyImageView(device_, view_, nullptr);
  if (image_) vmaDestroyImage(allocator_, image_, allocation_);
  view_ = VK_NULL_HANDLE;
  image_ = VK_NULL_HANDLE;
  allocation_ = VK_NULL_HANDLE;
}

Image Image::create(const Device & device, const ImageDesc & desc, std::string * error) {
  Image image;
  if (desc.width == 0 || desc.height == 0) {
    if (error) *error = "an empty image";
    return image;
  }
  VkImageCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  info.imageType = VK_IMAGE_TYPE_2D;
  info.format = desc.format;
  info.extent = {desc.width, desc.height, 1};
  info.mipLevels = info.arrayLayers = 1;
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = desc.usage;
  info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VmaAllocationCreateInfo memory{};
  memory.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  VkResult r = vmaCreateImage(device.allocator(), &info, &memory, &image.image_, &image.allocation_, nullptr);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vmaCreateImage", r);
    image.image_ = VK_NULL_HANDLE;
    return image;
  }
  image.device_ = device.vk();
  image.allocator_ = device.allocator();
  VkImageViewCreateInfo view_info{};
  view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  view_info.image = image.image_;
  view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
  view_info.format = desc.format;
  view_info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  r = vkCreateImageView(device.vk(), &view_info, nullptr, &image.view_);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkCreateImageView", r);
    image.reset();
    return image;
  }
  image.width_ = desc.width;
  image.height_ = desc.height;
  image.format_ = desc.format;
  return image;
}

void Image::transition(VkCommandBuffer commands, VkImageLayout to) {
  if (layout_ == to) return;
  VkImageMemoryBarrier2 barrier{};
  barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
  barrier.srcStageMask = barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
  barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
  barrier.oldLayout = layout_;
  barrier.newLayout = to;
  barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = image_;
  barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  VkDependencyInfo dependency{};
  dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
  dependency.imageMemoryBarrierCount = 1;
  dependency.pImageMemoryBarriers = &barrier;
  vkCmdPipelineBarrier2(commands, &dependency);
  layout_ = to;
}

void Image::beginRendering(VkCommandBuffer commands, bool clear, const std::array<float, 4> & colour) {
  transition(commands, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  VkRenderingAttachmentInfo attachment{};
  attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
  attachment.imageView = view_;
  attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  attachment.loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
  attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  attachment.clearValue.color = {{colour[0], colour[1], colour[2], colour[3]}};
  VkRenderingInfo rendering{};
  rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
  rendering.renderArea = {{0, 0}, {width_, height_}};
  rendering.layerCount = 1;
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachments = &attachment;
  vkCmdBeginRendering(commands, &rendering);
  VkViewport viewport{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f};
  VkRect2D scissor{{0, 0}, {width_, height_}};
  vkCmdSetViewport(commands, 0, 1, &viewport);
  vkCmdSetScissor(commands, 0, 1, &scissor);
}

void Image::endRendering(VkCommandBuffer commands) { vkCmdEndRendering(commands); }

// --------------------------------------------------------------------- Sampler

Sampler & Sampler::operator=(Sampler && other) noexcept {
  if (this != &other) {
    reset();
    device_ = std::exchange(other.device_, VK_NULL_HANDLE);
    sampler_ = std::exchange(other.sampler_, VK_NULL_HANDLE);
  }
  return *this;
}

void Sampler::reset() {
  if (sampler_) vkDestroySampler(device_, sampler_, nullptr);
  sampler_ = VK_NULL_HANDLE;
}

Sampler Sampler::create(const Device & device, bool linear, std::string * error) {
  Sampler s;
  VkSamplerCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  info.magFilter = info.minFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
  info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
  info.addressModeU = info.addressModeV = info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  info.maxLod = 0.0f;
  VkResult r = vkCreateSampler(device.vk(), &info, nullptr, &s.sampler_);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkCreateSampler", r);
    s.sampler_ = VK_NULL_HANDLE;
    return s;
  }
  s.device_ = device.vk();
  return s;
}

// ----------------------------------------------------------------- SamplerSets

SamplerSets & SamplerSets::operator=(SamplerSets && other) noexcept {
  if (this != &other) {
    reset();
    device_ = std::exchange(other.device_, VK_NULL_HANDLE);
    layout_ = std::exchange(other.layout_, VK_NULL_HANDLE);
    pool_ = std::exchange(other.pool_, VK_NULL_HANDLE);
    left_ = std::exchange(other.left_, 0);
  }
  return *this;
}

void SamplerSets::reset() {
  if (pool_) vkDestroyDescriptorPool(device_, pool_, nullptr);
  if (layout_) vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
  pool_ = VK_NULL_HANDLE;
  layout_ = VK_NULL_HANDLE;
}

SamplerSets SamplerSets::create(const Device & device, uint32_t bindings, uint32_t max_sets, std::string * error) {
  SamplerSets sets;
  std::vector<VkDescriptorSetLayoutBinding> list(bindings);
  for (uint32_t i = 0; i < bindings; i++) {
    list[i] = {};
    list[i].binding = i;
    list[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    list[i].descriptorCount = 1;
    list[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_VERTEX_BIT;
  }
  VkDescriptorSetLayoutCreateInfo layout_info{};
  layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  layout_info.bindingCount = bindings;
  layout_info.pBindings = list.data();
  VkResult r = vkCreateDescriptorSetLayout(device.vk(), &layout_info, nullptr, &sets.layout_);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkCreateDescriptorSetLayout", r);
    sets.layout_ = VK_NULL_HANDLE;
    return sets;
  }
  sets.device_ = device.vk();
  VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, bindings * max_sets};
  VkDescriptorPoolCreateInfo pool_info{};
  pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  pool_info.maxSets = max_sets;
  pool_info.poolSizeCount = 1;
  pool_info.pPoolSizes = &size;
  r = vkCreateDescriptorPool(device.vk(), &pool_info, nullptr, &sets.pool_);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkCreateDescriptorPool", r);
    sets.reset();
    return sets;
  }
  sets.left_ = max_sets;
  return sets;
}

VkDescriptorSet SamplerSets::allocate(std::string * error) {
  if (left_ == 0) {
    if (error) *error = "more descriptor sets than the pool was made for";
    return VK_NULL_HANDLE;
  }
  VkDescriptorSetAllocateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  info.descriptorPool = pool_;
  info.descriptorSetCount = 1;
  info.pSetLayouts = &layout_;
  VkDescriptorSet set = VK_NULL_HANDLE;
  VkResult r = vkAllocateDescriptorSets(device_, &info, &set);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkAllocateDescriptorSets", r);
    return VK_NULL_HANDLE;
  }
  left_--;
  return set;
}

void SamplerSets::write(VkDescriptorSet set, uint32_t binding, const Image & image, const Sampler & sampler) const {
  VkDescriptorImageInfo info{sampler.vk(), image.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet write{};
  write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  write.dstSet = set;
  write.dstBinding = binding;
  write.descriptorCount = 1;
  write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  write.pImageInfo = &info;
  vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
}

// -------------------------------------------------------------------- Pipeline

Pipeline & Pipeline::operator=(Pipeline && other) noexcept {
  if (this != &other) {
    reset();
    device_ = std::exchange(other.device_, VK_NULL_HANDLE);
    pipeline_ = std::exchange(other.pipeline_, VK_NULL_HANDLE);
    layout_ = std::exchange(other.layout_, VK_NULL_HANDLE);
    push_stages_ = std::exchange(other.push_stages_, 0);
  }
  return *this;
}

void Pipeline::reset() {
  if (pipeline_) vkDestroyPipeline(device_, pipeline_, nullptr);
  if (layout_) vkDestroyPipelineLayout(device_, layout_, nullptr);
  pipeline_ = VK_NULL_HANDLE;
  layout_ = VK_NULL_HANDLE;
}

void Pipeline::bind(VkCommandBuffer commands) const { vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_); }

void Pipeline::push(VkCommandBuffer commands, const void * data, uint32_t bytes) const {
  vkCmdPushConstants(commands, layout_, push_stages_, 0, bytes, data);
}

void Pipeline::bindSet(VkCommandBuffer commands, VkDescriptorSet set) const {
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &set, 0, nullptr);
}

Pipeline Pipeline::create(const Device & device, const PipelineDesc & desc, std::string * error) {
  Pipeline p;
  if (!desc.vert || !desc.vert_bytes || !desc.frag || !desc.frag_bytes) {
    if (error) *error = "a pipeline needs a vertex and a fragment shader";
    return p;
  }
  VkShaderModule vert = makeShader(device.vk(), desc.vert, desc.vert_bytes, error);
  VkShaderModule frag = vert ? makeShader(device.vk(), desc.frag, desc.frag_bytes, error) : VK_NULL_HANDLE;
  auto cleanup = [&] {
    if (vert) vkDestroyShaderModule(device.vk(), vert, nullptr);
    if (frag) vkDestroyShaderModule(device.vk(), frag, nullptr);
  };
  if (!vert || !frag) {
    cleanup();
    return p;
  }
  VkPushConstantRange push{desc.push_stages, 0, desc.push_bytes};
  VkPipelineLayoutCreateInfo layout_info{};
  layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  if (desc.push_bytes) {
    layout_info.pushConstantRangeCount = 1;
    layout_info.pPushConstantRanges = &push;
  }
  if (desc.set_layout) {
    layout_info.setLayoutCount = 1;
    layout_info.pSetLayouts = &desc.set_layout;
  }
  VkResult r = vkCreatePipelineLayout(device.vk(), &layout_info, nullptr, &p.layout_);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkCreatePipelineLayout", r);
    p.layout_ = VK_NULL_HANDLE;
    cleanup();
    return p;
  }
  p.device_ = device.vk();
  p.push_stages_ = desc.push_stages;

  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = vert;
  stages[0].pName = "main";
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = frag;
  stages[1].pName = "main";
  VkPipelineVertexInputStateCreateInfo vertex_input{};
  vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  vertex_input.vertexBindingDescriptionCount = static_cast<uint32_t>(desc.bindings.size());
  vertex_input.pVertexBindingDescriptions = desc.bindings.data();
  vertex_input.vertexAttributeDescriptionCount = static_cast<uint32_t>(desc.attributes.size());
  vertex_input.pVertexAttributeDescriptions = desc.attributes.data();
  VkPipelineInputAssemblyStateCreateInfo assembly{};
  assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  assembly.topology = desc.topology;
  VkPipelineViewportStateCreateInfo viewport{};
  viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  viewport.viewportCount = viewport.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo raster{};
  raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  raster.polygonMode = VK_POLYGON_MODE_FILL;
  raster.cullMode = VK_CULL_MODE_NONE;
  raster.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo multisample{};
  multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState attachment{};
  attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  if (desc.blend != PipelineDesc::Blend::NONE) {
    attachment.blendEnable = VK_TRUE;
    attachment.srcColorBlendFactor = attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    attachment.dstColorBlendFactor = attachment.dstAlphaBlendFactor =
        desc.blend == PipelineDesc::Blend::ADDITIVE ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    attachment.colorBlendOp = attachment.alphaBlendOp = VK_BLEND_OP_ADD;
  }
  VkPipelineColorBlendStateCreateInfo blend{};
  blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  blend.attachmentCount = 1;
  blend.pAttachments = &attachment;
  const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{};
  dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = dynamic_states;
  VkFormat format = desc.color_format;
  VkPipelineRenderingCreateInfo rendering{};
  rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachmentFormats = &format;
  VkGraphicsPipelineCreateInfo pipeline_info{};
  pipeline_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  pipeline_info.pNext = &rendering;
  pipeline_info.stageCount = 2;
  pipeline_info.pStages = stages;
  pipeline_info.pVertexInputState = &vertex_input;
  pipeline_info.pInputAssemblyState = &assembly;
  pipeline_info.pViewportState = &viewport;
  pipeline_info.pRasterizationState = &raster;
  pipeline_info.pMultisampleState = &multisample;
  pipeline_info.pColorBlendState = &blend;
  pipeline_info.pDynamicState = &dynamic;
  pipeline_info.layout = p.layout_;
  r = vkCreateGraphicsPipelines(device.vk(), VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &p.pipeline_);
  cleanup();
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkCreateGraphicsPipelines", r);
    p.pipeline_ = VK_NULL_HANDLE;
    p.reset();
  }
  return p;
}

// ------------------------------------------------------------------ Timestamps

Timestamps & Timestamps::operator=(Timestamps && other) noexcept {
  if (this != &other) {
    reset();
    device_ = std::exchange(other.device_, VK_NULL_HANDLE);
    pool_ = std::exchange(other.pool_, VK_NULL_HANDLE);
    count_ = std::exchange(other.count_, 0);
    period_ns_ = std::exchange(other.period_ns_, 0.0);
    mask_ = std::exchange(other.mask_, ~uint64_t(0));
  }
  return *this;
}

void Timestamps::reset() {
  if (pool_) vkDestroyQueryPool(device_, pool_, nullptr);
  pool_ = VK_NULL_HANDLE;
}

Timestamps Timestamps::create(const Device & device, uint32_t count, std::string * error) {
  Timestamps t;
  if (device.timestampBits() == 0 || device.timestampPeriodNs() <= 0) {
    if (error) *error = "the queue writes no timestamps";
    return t;
  }
  VkQueryPoolCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
  info.queryType = VK_QUERY_TYPE_TIMESTAMP;
  info.queryCount = count;
  VkResult r = vkCreateQueryPool(device.vk(), &info, nullptr, &t.pool_);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkCreateQueryPool", r);
    t.pool_ = VK_NULL_HANDLE;
    return t;
  }
  t.device_ = device.vk();
  // A query may be read only after a reset, so reset them all now: elapsedMs()
  // before anything is written is then "not ready", not an error.
  if (!device.submitAndWait([&](VkCommandBuffer commands) { vkCmdResetQueryPool(commands, t.pool_, 0, count); }, error)) {
    t.reset();
    return t;
  }
  t.count_ = count;
  t.period_ns_ = device.timestampPeriodNs();
  t.mask_ = device.timestampBits() >= 64 ? ~uint64_t(0) : (uint64_t(1) << device.timestampBits()) - 1;
  return t;
}

void Timestamps::reset(VkCommandBuffer commands) const { vkCmdResetQueryPool(commands, pool_, 0, count_); }

void Timestamps::write(VkCommandBuffer commands, uint32_t index, VkPipelineStageFlags2 stage) const {
  vkCmdWriteTimestamp2(commands, stage, pool_, index);
}

bool Timestamps::elapsedMs(uint32_t from, uint32_t to, double & ms) const {
  if (from >= count_ || to >= count_) return false;
  uint64_t a = 0, b = 0;
  if (vkGetQueryPoolResults(device_, pool_, from, 1, sizeof a, &a, sizeof a, VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) return false;
  if (vkGetQueryPoolResults(device_, pool_, to, 1, sizeof b, &b, sizeof b, VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) return false;
  ms = static_cast<double>((b - a) & mask_) * period_ns_ * 1e-6;
  return true;
}

// ------------------------------------------------------------------- FrameRing

FrameRing & FrameRing::operator=(FrameRing && other) noexcept {
  if (this != &other) {
    reset();
    device_ = std::exchange(other.device_, VK_NULL_HANDLE);
    queue_ = std::exchange(other.queue_, VK_NULL_HANDLE);
    pool_ = std::exchange(other.pool_, VK_NULL_HANDLE);
    slots_ = std::move(other.slots_);
    other.slots_.clear();
    next_ = std::exchange(other.next_, 0);
  }
  return *this;
}

void FrameRing::reset() {
  if (device_) {
    // Nothing may still be using them.
    for (Slot & s : slots_) {
      if (s.fence) vkWaitForFences(device_, 1, &s.fence, VK_TRUE, UINT64_MAX);
    }
    for (Slot & s : slots_) {
      s.kept.clear();
      if (s.fence) vkDestroyFence(device_, s.fence, nullptr);
      if (s.commands) vkFreeCommandBuffers(device_, pool_, 1, &s.commands);
    }
  }
  slots_.clear();
}

FrameRing FrameRing::create(const Device & device, uint32_t frames, std::string * error) {
  FrameRing ring;
  if (frames == 0) {
    if (error) *error = "no frames in flight";
    return ring;
  }
  ring.device_ = device.vk();
  ring.queue_ = device.queue();
  ring.pool_ = device.commandPool();
  ring.slots_.resize(frames);
  for (Slot & s : ring.slots_) {
    VkCommandBufferAllocateInfo command_info{};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    command_info.commandPool = ring.pool_;
    command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command_info.commandBufferCount = 1;
    VkResult r = vkAllocateCommandBuffers(ring.device_, &command_info, &s.commands);
    if (r != VK_SUCCESS) {
      if (error) *error = failure("vkAllocateCommandBuffers", r);
      s.commands = VK_NULL_HANDLE;
      ring.reset();
      return ring;
    }
    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;  // nothing is in flight yet
    r = vkCreateFence(ring.device_, &fence_info, nullptr, &s.fence);
    if (r != VK_SUCCESS) {
      if (error) *error = failure("vkCreateFence", r);
      s.fence = VK_NULL_HANDLE;
      ring.reset();
      return ring;
    }
  }
  return ring;
}

bool FrameRing::begin(Frame & frame, std::string * error) {
  Slot & s = slots_[next_];
  VkResult r = vkWaitForFences(device_, 1, &s.fence, VK_TRUE, UINT64_MAX);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkWaitForFences", r);
    return false;
  }
  s.kept.clear();
  vkResetCommandBuffer(s.commands, 0);
  VkCommandBufferBeginInfo begin{};
  begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  r = vkBeginCommandBuffer(s.commands, &begin);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkBeginCommandBuffer", r);
    return false;
  }
  frame.commands = s.commands;
  frame.index = next_;
  next_ = (next_ + 1) % frames();
  return true;
}

void FrameRing::keepAlive(const Frame & frame, Buffer buffer) { slots_[frame.index].kept.push_back(std::move(buffer)); }

bool FrameRing::submit(const Frame & frame, std::string * error, VkSemaphore wait, VkSemaphore signal) {
  Slot & s = slots_[frame.index];
  VkResult r = vkEndCommandBuffer(s.commands);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkEndCommandBuffer", r);
    return false;
  }
  VkCommandBufferSubmitInfo command{};
  command.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
  command.commandBuffer = s.commands;
  VkSemaphoreSubmitInfo wait_info{};
  wait_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
  wait_info.semaphore = wait;
  wait_info.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
  VkSemaphoreSubmitInfo signal_info{};
  signal_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
  signal_info.semaphore = signal;
  signal_info.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  VkSubmitInfo2 submit{};
  submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
  submit.commandBufferInfoCount = 1;
  submit.pCommandBufferInfos = &command;
  if (wait) {
    submit.waitSemaphoreInfoCount = 1;
    submit.pWaitSemaphoreInfos = &wait_info;
  }
  if (signal) {
    submit.signalSemaphoreInfoCount = 1;
    submit.pSignalSemaphoreInfos = &signal_info;
  }
  // Reset only now that the frame is certain to be submitted, so a frame that
  // was begun and dropped leaves its fence signalled.
  vkResetFences(device_, 1, &s.fence);
  r = vkQueueSubmit2(queue_, 1, &submit, s.fence);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkQueueSubmit2", r);
    // The fence was reset and will never signal: put it back.
    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    VkFence fresh = VK_NULL_HANDLE;
    if (vkCreateFence(device_, &fence_info, nullptr, &fresh) == VK_SUCCESS) {
      vkDestroyFence(device_, s.fence, nullptr);
      s.fence = fresh;
    }
    return false;
  }
  return true;
}

bool FrameRing::waitIdle(std::string * error) {
  for (Slot & s : slots_) {
    VkResult r = vkWaitForFences(device_, 1, &s.fence, VK_TRUE, UINT64_MAX);
    if (r != VK_SUCCESS) {
      if (error) *error = failure("vkWaitForFences", r);
      return false;
    }
  }
  return true;
}

}  // namespace cellui::vulkan

// Whether a Vulkan driver that waits on another thread holds up the thread that has SDL and the application's own
// descriptors. See README.md.

#include <xcb/xcb.h>
#define VK_USE_PLATFORM_XCB_KHR
#include <vulkan/vulkan.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>
#include <SDL3/SDL_vulkan.h>
#include <X11/Xlib.h>
#include <wayland-client.h>

#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

template <class... Args>
void print(std::format_string<Args...> text, Args &&... args) {
  std::fputs(std::format(text, std::forward<Args>(args)...).c_str(), stdout);
}

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

int64_t nowNs() { return Clock::now().time_since_epoch() / std::chrono::nanoseconds(1); }
double msSince(int64_t ns) { return static_cast<double>(nowNs() - ns) / 1e6; }
bool flag(const char * name) { return std::getenv(name) != nullptr; }

SDL_Window * main_window = nullptr;  // the main thread's
std::atomic<bool> failed{false};
thread_local bool on_worker = false;

// Ends the process while the driver may still be using the window. Hiding it first withdraws what SDL has exported of it
// (xdg-foreign): mutter 46.2 uses freed memory, and may take the session with it, when a client goes without.
[[noreturn]] void leave(int status) {
  std::fflush(stdout);
  if (main_window) {
    SDL_HideWindow(main_window);
    const SDL_PropertiesID props = SDL_GetWindowProperties(main_window);
    if (void * w = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr)) wl_display_roundtrip(static_cast<wl_display *>(w));
  }
  std::_Exit(status);
}

[[noreturn]] void die(const std::string & what) {
  std::fprintf(stderr, "driver-wait: %s\n", what.c_str());
  if (on_worker) {
    failed = true;  // the main thread leaves
    for (;;) pause();
  }
  leave(1);
}
void check(VkResult r, const char * what) {
  if (r != VK_SUCCESS) die(std::string(what) + " returned " + std::to_string(r));
}

struct Samples {
  std::vector<double> ms;
  void add(double v) { ms.push_back(v); }
  double at(double share) {
    if (ms.empty()) return 0;
    std::sort(ms.begin(), ms.end());
    return ms[std::min(ms.size() - 1, static_cast<size_t>(std::ceil(share * static_cast<double>(ms.size()))) - (share > 0 ? 1 : 0))];
  }
};

enum class Mode { IDLE, STANDIN, VISIBLE, HIDDEN, MINIMISED, COVERED, BUSY, BUSY_DONE, RESIZE, COVER };
struct ModeInfo {
  Mode mode;
  const char * name;
  const char * about;
};
constexpr ModeInfo kModes[] = {
    {Mode::IDLE, "idle", "one frame, then the driver does nothing: what to compare with"},
    {Mode::STANDIN, "stand-in", "a thread announces a read of the connection and calls it off after 100 ms (Wayland): has to be HELD UP"},
    {Mode::VISIBLE, "visible", "a frame each refresh"},
    {Mode::HIDDEN, "hidden", "the same with the window hidden"},
    {Mode::MINIMISED, "minimised", "the same with the window minimised"},
    {Mode::COVERED, "covered", "the same behind a full screen window"},
    {Mode::BUSY, "busy", "frames that take the GPU about 100 ms, so the wait is for the fence"},
    {Mode::BUSY_DONE, "busy-done", "the same, but each is presented once the GPU has finished it"},
    {Mode::RESIZE, "resize", "a worker that takes 100 ms a frame while the size changes, then stays"},
};

// The worker's side: a swap chain, and frames that are only a colour.
class Driver {
 public:
  enum Stage : int { NOTHING, FENCE, ACQUIRE, SUBMIT, PRESENT, SWAPCHAIN, kStages };
  static constexpr const char * kStageNames[] = {"-", "fence", "acquire", "submit", "present", "swapchain"};

  Driver(SDL_Window * window, bool x11) : window_(window), x11_(x11) {
    makeInstance();
    makeSurface();
    pickDevice();
    pickMode();
    makeDevice();
  }

  // Everything below is called on the worker's thread, or before it starts and after it ends.
  void frame(Mode mode) {
    Slot & slot = slots_[next_];
    timed(FENCE, [&] { return vkWaitForFences(device_, 1, &slot.done, VK_TRUE, UINT64_MAX); });
    const uint64_t size = wanted.load();
    if (!swapchain_ || size != made_for_ || dirty_) {
      if (!makeSwapchain(size)) {
        std::this_thread::sleep_for(milliseconds(5));
        return;
      }
    }
    uint32_t index = 0;
    const VkResult got = timed(ACQUIRE, [&] { return vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, slot.acquired, VK_NULL_HANDLE, &index); });
    if (got == VK_ERROR_OUT_OF_DATE_KHR) {
      dirty_ = true;
      return;
    }
    if (got != VK_SUBOPTIMAL_KHR) check(got, "vkAcquireNextImageKHR");
    if (mode == Mode::RESIZE) std::this_thread::sleep_for(milliseconds(100));
    record(slot, index, mode == Mode::BUSY || mode == Mode::BUSY_DONE ? fills_ : 0);
    vkResetFences(device_, 1, &slot.done);
    const VkPipelineStageFlags at = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.waitSemaphoreCount = submit.commandBufferCount = submit.signalSemaphoreCount = 1;
    submit.pWaitSemaphores = &slot.acquired;
    submit.pWaitDstStageMask = &at;
    submit.pCommandBuffers = &slot.commands;
    submit.pSignalSemaphores = &drawn_[index];
    check(timed(SUBMIT, [&] { return vkQueueSubmit(queue_, 1, &submit, slot.done); }), "vkQueueSubmit");
    if (mode == Mode::BUSY_DONE) timed(FENCE, [&] { return vkWaitForFences(device_, 1, &slot.done, VK_TRUE, UINT64_MAX); });
    VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    present.waitSemaphoreCount = present.swapchainCount = 1;
    present.pWaitSemaphores = &drawn_[index];
    present.pSwapchains = &swapchain_;
    present.pImageIndices = &index;
    const VkResult shown = timed(PRESENT, [&] { return vkQueuePresentKHR(queue_, &present); });
    if (shown == VK_ERROR_OUT_OF_DATE_KHR) dirty_ = true;
    else if (shown != VK_SUBOPTIMAL_KHR) check(shown, "vkQueuePresentKHR");
    next_ = (next_ + 1) % slots_.size();
    if (shown == VK_ERROR_OUT_OF_DATE_KHR) return;
    frames++;
    if (const int64_t before = last_present.exchange(nowNs()); before) raise(longest_gap_ns, nowNs() - before);
    presented.store(size);
    presented_at.store(nowNs());
  }

  // How many fills take the GPU 100 ms.
  void calibrate() {
    Slot & slot = slots_[0];
    fills_ = 1;
    for (;;) {
      begin(slot);
      fill(slot, fills_);
      check(vkEndCommandBuffer(slot.commands), "vkEndCommandBuffer");
      vkResetFences(device_, 1, &slot.done);
      VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
      submit.commandBufferCount = 1;
      submit.pCommandBuffers = &slot.commands;
      const int64_t begun = nowNs();
      check(vkQueueSubmit(queue_, 1, &submit, slot.done), "vkQueueSubmit");
      check(vkWaitForFences(device_, 1, &slot.done, VK_TRUE, UINT64_MAX), "vkWaitForFences");
      const double took = msSince(begun);
      if (took >= 80 || fills_ > 200000) return;
      fills_ = took < 5 ? fills_ * 4 : static_cast<uint32_t>(static_cast<double>(fills_) * 100 / took) + 1;
    }
  }

  void destroy() {
    vkDeviceWaitIdle(device_);
    dropSwapchainParts();
    if (swapchain_) vkDestroySwapchainKHR(device_, swapchain_, nullptr);
    for (Slot & slot : slots_) {
      vkDestroyFence(device_, slot.done, nullptr);
      vkDestroySemaphore(device_, slot.acquired, nullptr);
    }
    vkDestroyCommandPool(device_, pool_, nullptr);
    vkDestroyBuffer(device_, buffer_, nullptr);
    vkFreeMemory(device_, memory_, nullptr);
    vkDestroyDevice(device_, nullptr);
    vkDestroySurfaceKHR(instance_, surface_, nullptr);
    vkDestroyInstance(instance_, nullptr);
    if (connection_) xcb_disconnect(connection_);
  }

  void beginMeasuring() {
    for (auto & l : longest_ns) l = 0;
    longest_gap_ns = 0;
    last_present = nowNs();
    frames = 0;
  }
  // The longest one of a stage, the one going on included.
  double longestMs(int s) const {
    int64_t ns = longest_ns[static_cast<size_t>(s)];
    if (stage == s) ns = std::max(ns, nowNs() - std::max(stage_since.load(), measured_from.load()));
    return static_cast<double>(ns) / 1e6;
  }
  double longestGapMs() const { return static_cast<double>(std::max(longest_gap_ns.load(), nowNs() - last_present.load())) / 1e6; }

  std::string name, driver;
  std::atomic<uint64_t> wanted{0}, presented{0};  // sizes: width << 32 | height
  std::atomic<int64_t> presented_at{0}, last_present{0}, longest_gap_ns{0}, stage_since{0}, measured_from{0};
  std::atomic<int> stage{NOTHING}, frames{0};
  std::array<std::atomic<int64_t>, kStages> longest_ns{};

 private:
  struct Slot {
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkFence done = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
  };

  static void raise(std::atomic<int64_t> & to, int64_t v) {
    if (v > to) to = v;
  }
  template <class F>
  VkResult timed(Stage s, F call) {
    const int64_t begun = nowNs();
    stage_since = begun;
    stage = s;
    const VkResult r = call();
    stage = NOTHING;
    raise(longest_ns[s], nowNs() - std::max(begun, measured_from.load()));
    return r;
  }

  void makeInstance() {
    uint32_t count = 0;
    const char * const * needed = SDL_Vulkan_GetInstanceExtensions(&count);
    if (!needed) die(SDL_GetError());
    std::vector<const char *> extensions(needed, needed + count);
    if (x11_ && std::none_of(extensions.begin(), extensions.end(), [](const char * e) { return !std::strcmp(e, VK_KHR_XCB_SURFACE_EXTENSION_NAME); }))
      extensions.push_back(VK_KHR_XCB_SURFACE_EXTENSION_NAME);
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    info.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    check(vkCreateInstance(&info, nullptr, &instance_), "vkCreateInstance");
  }

  // On X11 on a connection of the driver's own, as cellui does; with SHARED on SDL's.
  void makeSurface() {
    if (!x11_ || flag("SHARED")) {
      if (!SDL_Vulkan_CreateSurface(window_, instance_, nullptr, &surface_)) die(SDL_GetError());
      return;
    }
    const SDL_PropertiesID props = SDL_GetWindowProperties(window_);
    auto * display = static_cast<Display *>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr));
    XSync(display, False);
    connection_ = xcb_connect(XDisplayString(display), nullptr);
    if (xcb_connection_has_error(connection_)) die("no second connection to the X server");
    VkXcbSurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR};
    info.connection = connection_;
    info.window = static_cast<xcb_window_t>(SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
    auto make = reinterpret_cast<PFN_vkCreateXcbSurfaceKHR>(vkGetInstanceProcAddr(instance_, "vkCreateXcbSurfaceKHR"));
    if (!make) die("no vkCreateXcbSurfaceKHR");
    check(make(instance_, &info, nullptr, &surface_), "vkCreateXcbSurfaceKHR");
  }

  void pickDevice() {
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance_, &count, nullptr);
    std::vector<VkPhysicalDevice> all(count);
    vkEnumeratePhysicalDevices(instance_, &count, all.data());
    const char * wanted_name = std::getenv("GPU");
    int best = -1;
    std::string seen;
    for (VkPhysicalDevice d : all) {
      VkPhysicalDeviceDriverProperties driver_info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
      VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &driver_info, {}};
      vkGetPhysicalDeviceProperties2(d, &properties);
      const std::string device_name = properties.properties.deviceName;
      seen += "\n  " + device_name;
      if (wanted_name && device_name.find(wanted_name) == std::string::npos) continue;
      uint32_t families = 0;
      vkGetPhysicalDeviceQueueFamilyProperties(d, &families, nullptr);
      std::vector<VkQueueFamilyProperties> family(families);
      vkGetPhysicalDeviceQueueFamilyProperties(d, &families, family.data());
      for (uint32_t i = 0; i < families; i++) {
        VkBool32 can = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(d, i, surface_, &can);
        if (!can || !(family[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
        const int score = properties.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? 0 : 1;
        if (score > best) {
          best = score;
          physical_ = d;
          family_ = i;
          name = device_name;
          driver = std::string(driver_info.driverName) + " " + driver_info.driverInfo;
        }
        break;
      }
    }
    if (best < 0) die("no such GPU that can show in this window; there are:" + seen);
  }

  void pickMode() {
    if (!flag("MAILBOX")) return;
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(physical_, surface_, &count, nullptr);
    std::vector<VkPresentModeKHR> modes(count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(physical_, surface_, &count, modes.data());
    if (std::find(modes.begin(), modes.end(), VK_PRESENT_MODE_MAILBOX_KHR) == modes.end()) die("the driver has no mailbox mode here");
    mode_ = VK_PRESENT_MODE_MAILBOX_KHR;
  }

  void makeDevice() {
    const float priority = 1;
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue.queueFamilyIndex = family_;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    const char * extension = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    info.queueCreateInfoCount = info.enabledExtensionCount = 1;
    info.pQueueCreateInfos = &queue;
    info.ppEnabledExtensionNames = &extension;
    check(vkCreateDevice(physical_, &info, nullptr, &device_), "vkCreateDevice");
    vkGetDeviceQueue(device_, family_, 0, &queue_);

    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool.queueFamilyIndex = family_;
    check(vkCreateCommandPool(device_, &pool, nullptr, &pool_), "vkCreateCommandPool");
    for (Slot & slot : slots_) {
      VkCommandBufferAllocateInfo buffer{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
      buffer.commandPool = pool_;
      buffer.commandBufferCount = 1;
      check(vkAllocateCommandBuffers(device_, &buffer, &slot.commands), "vkAllocateCommandBuffers");
      VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
      check(vkCreateFence(device_, &fence, nullptr, &slot.done), "vkCreateFence");
      slot.acquired = semaphore();
    }

    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.size = kFillBytes;
    buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    check(vkCreateBuffer(device_, &buffer, nullptr, &buffer_), "vkCreateBuffer");
    VkMemoryRequirements needs;
    vkGetBufferMemoryRequirements(device_, buffer_, &needs);
    VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    memory.allocationSize = needs.size;
    memory.memoryTypeIndex = static_cast<uint32_t>(__builtin_ctz(needs.memoryTypeBits));
    check(vkAllocateMemory(device_, &memory, nullptr, &memory_), "vkAllocateMemory");
    check(vkBindBufferMemory(device_, buffer_, memory_, 0), "vkBindBufferMemory");
  }

  VkSemaphore semaphore() {
    VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkSemaphore s;
    check(vkCreateSemaphore(device_, &info, nullptr, &s), "vkCreateSemaphore");
    return s;
  }

  void dropSwapchainParts() {
    for (VkSemaphore s : drawn_) vkDestroySemaphore(device_, s, nullptr);
    drawn_.clear();
  }

  bool makeSwapchain(uint64_t size) {
    VkSurfaceCapabilitiesKHR caps;
    check(timed(SWAPCHAIN, [&] { return vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, surface_, &caps); }), "surface capabilities");
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) extent = {static_cast<uint32_t>(size >> 32), static_cast<uint32_t>(size)};
    if (!extent.width || !extent.height) return false;
    uint32_t count = 0;
    check(vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &count, nullptr), "surface formats");
    std::vector<VkSurfaceFormatKHR> formats(count);
    check(vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &count, formats.data()), "surface formats");
    if (formats.empty()) die("no surface format");
    timed(FENCE, [&] { return vkDeviceWaitIdle(device_); });
    dropSwapchainParts();
    VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.surface = surface_;
    info.minImageCount = std::max(caps.minImageCount, 3u);
    if (caps.maxImageCount) info.minImageCount = std::min(info.minImageCount, caps.maxImageCount);
    info.imageFormat = formats[0].format;
    info.imageColorSpace = formats[0].colorSpace;
    info.imageExtent = extent;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.preTransform = caps.currentTransform;
    info.compositeAlpha = caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                                                                                            : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    info.presentMode = mode_;
    info.clipped = VK_TRUE;
    info.oldSwapchain = swapchain_;
    VkSwapchainKHR made = VK_NULL_HANDLE;
    check(timed(SWAPCHAIN, [&] { return vkCreateSwapchainKHR(device_, &info, nullptr, &made); }), "vkCreateSwapchainKHR");
    if (swapchain_) vkDestroySwapchainKHR(device_, swapchain_, nullptr);
    swapchain_ = made;
    vkGetSwapchainImagesKHR(device_, swapchain_, &count, nullptr);
    images_.resize(count);
    vkGetSwapchainImagesKHR(device_, swapchain_, &count, images_.data());
    for (uint32_t i = 0; i < count; i++) drawn_.push_back(semaphore());
    made_for_ = size;
    dirty_ = false;
    return true;
  }

  void begin(Slot & slot) {
    VkCommandBufferBeginInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    check(vkBeginCommandBuffer(slot.commands, &info), "vkBeginCommandBuffer");
  }
  void fill(Slot & slot, uint32_t times) {
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
    for (uint32_t i = 0; i < times; i++) {
      vkCmdFillBuffer(slot.commands, buffer_, 0, VK_WHOLE_SIZE, i);
      vkCmdPipelineBarrier(slot.commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
    }
  }
  void record(Slot & slot, uint32_t index, uint32_t fills) {
    begin(slot);
    fill(slot, fills);
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = images_[index];
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(slot.commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    const float level = 0.2f + 0.1f * static_cast<float>(std::sin(static_cast<double>(drawn_frames_++) * 0.05));
    const VkClearColorValue colour{{level, level, 0.3f, 1}};
    vkCmdClearColorImage(slot.commands, images_[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &colour, 1, &barrier.subresourceRange);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = 0;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    vkCmdPipelineBarrier(slot.commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    check(vkEndCommandBuffer(slot.commands), "vkEndCommandBuffer");
  }

  static constexpr VkDeviceSize kFillBytes = 32 << 20;
  SDL_Window * window_;
  bool x11_;
  xcb_connection_t * connection_ = nullptr;
  VkInstance instance_ = VK_NULL_HANDLE;
  VkSurfaceKHR surface_ = VK_NULL_HANDLE;
  VkPhysicalDevice physical_ = VK_NULL_HANDLE;
  uint32_t family_ = 0;
  VkDevice device_ = VK_NULL_HANDLE;
  VkQueue queue_ = VK_NULL_HANDLE;
  VkCommandPool pool_ = VK_NULL_HANDLE;
  VkBuffer buffer_ = VK_NULL_HANDLE;
  VkDeviceMemory memory_ = VK_NULL_HANDLE;
  std::array<Slot, 2> slots_;
  size_t next_ = 0;
  VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
  std::vector<VkImage> images_;
  std::vector<VkSemaphore> drawn_;
  uint64_t made_for_ = 0, drawn_frames_ = 0;
  bool dirty_ = false;
  uint32_t fills_ = 0;
  VkPresentModeKHR mode_ = VK_PRESENT_MODE_FIFO_KHR;
};

// What the main thread waits for beside the pipe, and events of the server's whose way can be timed.
struct Server {
  wl_display * wayland = nullptr;
  wl_event_queue * queue = nullptr;
  wl_proxy * wrapper = nullptr;
  Display * x11 = nullptr;
  int fd = -1;
  Samples events;
  bool measuring = false;
  bool asked = false;
  int64_t asked_at = 0;

  explicit Server(SDL_Window * window) {
    const SDL_PropertiesID props = SDL_GetWindowProperties(window);
    x11 = static_cast<Display *>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr));
    wayland = static_cast<wl_display *>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr));
    if (x11) {
      fd = XConnectionNumber(x11);
      SDL_SetX11EventHook(
          [](void * self, XEvent * event) {
            if (event->type == ClientMessage && event->xclient.format == 32 && event->xclient.data.l[0] == kMark)
              static_cast<Server *>(self)->arrived(static_cast<int64_t>(event->xclient.data.l[1]) << 30 | event->xclient.data.l[2]);
            return true;
          },
          this);
    } else if (wayland) {
      fd = wl_display_get_fd(wayland);
      queue = wl_display_create_queue(wayland);
      wrapper = static_cast<wl_proxy *>(wl_proxy_create_wrapper(wayland));
      wl_proxy_set_queue(wrapper, queue);
    } else {
      die("neither X11 nor Wayland");
    }
  }
  static constexpr long kMark = 0x5a17;

  void arrived(int64_t sent) {
    if (measuring) events.add(msSince(sent));
  }
  // An answer that has to come over the connection. On Wayland only; on X11 the ticker sends messages to the window.
  void ask() {
    if (!wayland || asked) return;
    static const wl_callback_listener listener{[](void * self, wl_callback * callback, uint32_t) {
      auto & s = *static_cast<Server *>(self);
      wl_callback_destroy(callback);
      s.asked = false;
      s.arrived(s.asked_at);
    }};
    asked = true;
    asked_at = nowNs();
    wl_callback * callback = wl_display_sync(reinterpret_cast<wl_display *>(wrapper));
    wl_callback_add_listener(callback, &listener, this);
    wl_display_flush(wayland);
  }
};

struct Result {
  double pipe[3], server[3], pump[2], read_max;
};

int run(Mode mode, const char * name, int seconds) {
  if (!SDL_Init(SDL_INIT_VIDEO)) die(SDL_GetError());
  const bool x11 = !std::strcmp(SDL_GetCurrentVideoDriver(), "x11");
  if (mode == Mode::STANDIN && x11) return 0;
  SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
  if (mode == Mode::COVER) flags |= SDL_WINDOW_FULLSCREEN;
  SDL_Window * window = SDL_CreateWindow((std::string("driver-wait ") + name).c_str(), 900, 576, flags);
  if (!window) die(SDL_GetError());
  main_window = window;
  SDL_SyncWindow(window);
  Server server(window);
  Driver driver(window, x11);
  auto tellSize = [&] {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    driver.wanted = static_cast<uint64_t>(w) << 32 | static_cast<uint32_t>(h);
  };
  tellSize();
  if (mode == Mode::BUSY || mode == Mode::BUSY_DONE) driver.calibrate();

  std::atomic<bool> stop{false}, ended{false};
  const bool animates = mode != Mode::IDLE && mode != Mode::STANDIN && mode != Mode::COVER;
  std::thread worker([&] {
    on_worker = true;
    // Mailbox paces nothing, so the frames go by a clock, as they do in cellui.
    const bool clocked = flag("MAILBOX");
    auto next = Clock::now();
    while (!stop && (animates || driver.frames < 1)) {
      if (clocked) std::this_thread::sleep_until(next = std::max(next + std::chrono::microseconds(16667), Clock::now()));
      driver.frame(mode);
    }
    ended = true;
  });
  std::thread stand_in;
  if (mode == Mode::STANDIN) {
    stand_in = std::thread([&] {
      wl_event_queue * own = wl_display_create_queue(server.wayland);
      while (!stop) {
        if (wl_display_prepare_read_queue(server.wayland, own) == 0) {
          std::this_thread::sleep_for(milliseconds(100));
          wl_display_cancel_read(server.wayland);
        }
        std::this_thread::sleep_for(milliseconds(20));
      }
      wl_event_queue_destroy(own);
    });
  }
  // A descriptor of the application's, with the time of each write, and on X11 messages to the window.
  int pipe_fds[2];
  if (pipe(pipe_fds)) die("pipe");
  std::thread ticker([&] {
    Display * own = x11 ? XOpenDisplay(XDisplayString(server.x11)) : nullptr;
    const auto id = static_cast<Window>(SDL_GetNumberProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
    for (unsigned i = 0; !stop; i++) {
      std::this_thread::sleep_for(milliseconds(15 + i * 7 % 23));
      const int64_t at = nowNs();
      if (write(pipe_fds[1], &at, sizeof at) != sizeof at) break;
      if (!own) continue;
      std::this_thread::sleep_for(milliseconds(10));
      XEvent event{};
      event.xclient.type = ClientMessage;
      event.xclient.window = id;
      event.xclient.message_type = XInternAtom(own, "DRIVER_WAIT", False);
      event.xclient.format = 32;
      const int64_t sent = nowNs();
      event.xclient.data.l[0] = Server::kMark;
      event.xclient.data.l[1] = static_cast<long>(sent >> 30);
      event.xclient.data.l[2] = static_cast<long>(sent & ((1 << 30) - 1));
      XSendEvent(own, id, False, NoEventMask, &event);
      XFlush(own);
    }
    if (own) XCloseDisplay(own);
  });

  Samples pipe_ms, pump_ms, read_ms;
  bool measuring = false, over = false;
  pid_t cover = 0;
  int64_t last_size_change = 0, next_size = 0;
  bool small = false;

  // One turn of a loop such as cellui's: take in, then one wait for everything.
  auto turn = [&](int timeout_ms) {
    if (failed) leave(1);
    int64_t begun = nowNs();
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
      if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
        tellSize();
        last_size_change = nowNs();
      }
      if (event.type == SDL_EVENT_QUIT) over = true;
    }
    if (measuring) pump_ms.add(msSince(begun));
    pollfd fds[2] = {{pipe_fds[0], POLLIN, 0}, {server.fd, POLLIN, 0}};
    bool announced = false;
    if (server.wayland) {
      announced = wl_display_prepare_read(server.wayland) == 0;
      wl_display_dispatch_queue_pending(server.wayland, server.queue);
      wl_display_flush(server.wayland);
    } else {
      XFlush(server.x11);
    }
    poll(fds, 2, server.wayland && !announced ? 0 : timeout_ms);
    if (announced) {
      if (fds[1].revents & POLLIN) {
        begun = nowNs();
        wl_display_read_events(server.wayland);
        if (measuring) read_ms.add(msSince(begun));
        wl_display_dispatch_queue_pending(server.wayland, server.queue);
      } else {
        wl_display_cancel_read(server.wayland);
      }
    }
    if (server.wayland && wl_display_get_error(server.wayland)) die("the Wayland connection failed: " + std::to_string(wl_display_get_error(server.wayland)));
    if (fds[0].revents & POLLIN) {
      int64_t sent[64];
      const ssize_t got = read(pipe_fds[0], sent, sizeof sent);
      for (ssize_t i = 0; i < got / static_cast<ssize_t>(sizeof sent[0]); i++) if (measuring) pipe_ms.add(msSince(sent[i]));
      server.ask();
    }
  };
  auto runFor = [&](double ms, auto each) {
    const int64_t begun = nowNs();
    while (msSince(begun) < ms && !over) {
      turn(1000);
      each(msSince(begun));
    }
  };

  // What compositors do when a window opens is over after this.
  runFor(1000, [](double) { });
  if (mode == Mode::HIDDEN) SDL_HideWindow(window);
  if (mode == Mode::MINIMISED) SDL_MinimizeWindow(window);
  if (mode == Mode::COVERED) {
    const std::string time = std::to_string(seconds + 2);
    cover = fork();
    if (cover == 0) {
      execl("/proc/self/exe", "driver-wait", "cover", time.c_str(), nullptr);
      std::_Exit(127);
    }
  }
  if (mode == Mode::COVERED) runFor(1000, [](double) { });
  measuring = server.measuring = true;
  driver.measured_from = nowNs();
  driver.beginMeasuring();
  const double whole = seconds * 1000.0;
  runFor(whole, [&](double at) {
    // The last quarter is for the picture to catch up.
    if (mode != Mode::RESIZE || at > whole * 3 / 4 || nowNs() < next_size) return;
    next_size = nowNs() + 40'000'000;
    small = !small;
    SDL_SetWindowSize(window, small ? 700 : 900, small ? 450 : 576);
  });
  measuring = server.measuring = false;
  const int frames = driver.frames;
  double longest[Driver::kStages];
  for (int s = 0; s < Driver::kStages; s++) longest[s] = driver.longestMs(s);
  const double gap = animates ? driver.longestGapMs() : 0;
  const bool caught_up = driver.presented == driver.wanted && driver.presented_at > last_size_change;

  // Ends the way a program does: the worker has to come out of the driver, whatever the window is doing.
  if (cover) waitpid(cover, nullptr, 0);
  stop = true;
  const int64_t ending = nowNs();
  bool by_itself = true;
  while (!ended && msSince(ending) < 2000) turn(20);
  if (!ended) {
    by_itself = false;
    SDL_ShowWindow(window);
    SDL_RestoreWindow(window);
    while (!ended && msSince(ending) < 7000) turn(20);
  }
  const double end_ms = msSince(ending);

  const Result r{{pipe_ms.at(.5), pipe_ms.at(.99), pipe_ms.at(1)},
                 {server.events.at(.5), server.events.at(.99), server.events.at(1)},
                 {pump_ms.at(.99), pump_ms.at(1)},
                 read_ms.at(1)};
  const bool cover_only = mode == Mode::COVER;
  const bool held = r.pipe[1] > 20 || r.server[1] > 20;
  if (!cover_only) print("{:<10} {:5} | {:8.1f} {:8.1f} {:8.1f} {:8.1f} {:8.1f} | {:6.2f} {:7.2f} {:7.2f} | {:6.2f} {:7.2f} {:7.2f} | {:7.2f} {:7.2f} | {}", name, frames,
              longest[Driver::FENCE], longest[Driver::ACQUIRE], longest[Driver::PRESENT], longest[Driver::SWAPCHAIN], gap, r.pipe[0], r.pipe[1], r.pipe[2],
              r.server[0], r.server[1], r.server[2], r.pump[1], r.read_max, held ? "HELD UP" : "free");
  if (!cover_only && (pipe_ms.ms.size() < 50 || server.events.ms.size() < 50)) std::printf(", FEW SAMPLES (%zu, %zu)", pipe_ms.ms.size(), server.events.ms.size());
  if (mode == Mode::RESIZE) std::printf(", last size %s", caught_up ? "shown" : "NOT SHOWN");
  if (animates && !by_itself) std::printf(", worker did not end while the window was like this");
  if (!ended) {
    std::printf(", STUCK in %s\n", Driver::kStageNames[driver.stage]);
    leave(3);
  }
  if (!cover_only && end_ms > 100) print(", ended after {:.0f} ms", end_ms);
  if (!cover_only) std::printf("\n");
  std::fflush(stdout);
  worker.join();
  ticker.join();
  if (stand_in.joinable()) stand_in.join();
  driver.destroy();
  if (server.queue) {
    // An answer still on its way belongs to the queue.
    while (server.asked && wl_display_roundtrip_queue(server.wayland, server.queue) >= 0) { }
    wl_proxy_wrapper_destroy(server.wrapper);
    wl_event_queue_destroy(server.queue);
  }
  main_window = nullptr;
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}

// What the numbers belong to.
void describe() {
  if (!SDL_Init(SDL_INIT_VIDEO)) die(SDL_GetError());
  SDL_Window * window = SDL_CreateWindow("driver-wait", 300, 200, SDL_WINDOW_VULKAN);
  if (!window) die(SDL_GetError());
  const std::string video = SDL_GetCurrentVideoDriver();
  const int version = SDL_GetVersion();
  const char * desktop = std::getenv("XDG_CURRENT_DESKTOP");
  const SDL_DisplayMode * display = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
  main_window = window;
  Driver driver(window, video == "x11");
  print("{}, {}, {}\n{}{} on {}, SDL {}.{}.{}, {:.2f} Hz\n\n", driver.name.c_str(), driver.driver.c_str(), flag("MAILBOX") ? "mailbox" : "FIFO", video.c_str(),
              video == "x11" ? (flag("SHARED") ? " (surface on SDL's connection)" : " (surface on a connection of its own)") : "",
              desktop ? desktop : "an unnamed desktop", SDL_VERSIONNUM_MAJOR(version), SDL_VERSIONNUM_MINOR(version), SDL_VERSIONNUM_MICRO(version),
              display ? static_cast<double>(display->refresh_rate) : 0);
  driver.destroy();
  main_window = nullptr;
  SDL_DestroyWindow(window);
  SDL_Quit();
  std::printf("%-16s | %44s | %-22s | %-22s | main thread's\n", "ms", "longest in the driver, and between presents", "application's own fd", "server's events");
  std::printf("%-10s %5s | %8s %8s %8s %8s %8s | %6s %7s %7s | %6s %7s %7s | %7s %7s |\n", "", "shown", "fence", "acquire", "present", "swapch.", "gap", "p50",
              "p99", "max", "p50", "p99", "max", "pump", "read");
  std::fflush(stdout);
}

int start(const char * mode, const char * seconds) {
  const pid_t child = fork();
  if (child == 0) {
    execl("/proc/self/exe", "driver-wait", mode, seconds, nullptr);
    std::_Exit(127);
  }
  int status = 0;
  waitpid(child, &status, 0);
  if (WIFSIGNALED(status)) std::printf("%-10s ended by signal %d\n", mode, WTERMSIG(status));
  return status;
}

}  // namespace

int main(int argc, char ** argv) {
  const std::string mode = argc > 1 ? argv[1] : "all";
  const char * time = argc > 2 ? argv[2] : "8";
  const int seconds = static_cast<int>(SDL_strtol(time, nullptr, 10));
  if (mode == "cover") return run(Mode::COVER, "cover", seconds);
  if (mode == "describe") return describe(), 0;
  for (const ModeInfo & m : kModes) if (mode == m.name) return run(m.mode, m.name, seconds);
  if (mode != "all" || seconds <= 0) {
    std::fprintf(stderr, "usage: driver-wait [all|MODE] [SECONDS]\n");
    for (const ModeInfo & m : kModes) std::fprintf(stderr, "  %-10s %s\n", m.name, m.about);
    return 2;
  }
  if (start("describe", time)) return 1;
  int bad = 0;
  for (const ModeInfo & m : kModes) bad += start(m.name, time) != 0;
  return bad ? 1 : 0;
}

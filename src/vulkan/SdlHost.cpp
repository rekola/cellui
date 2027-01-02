#include "SdlHost.h"
#include "Output.h"

#include <cellui/CadenceBudget.h>

#include <utility>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <chrono>
#include <ctime>
#include <limits>
#include <mutex>
#include <ostream>
#include <set>
#include <thread>
#include <type_traits>

#include <dlfcn.h>

namespace cellui::vulkan {

namespace {

// One cell in points at scale 1: the renderer fits its glyphs to whatever cell it is given.
constexpr int kCellW = 9, kCellH = 18;
constexpr int kStartCols = 100, kStartRows = 32;
// The least margin round the cells of a window that does not fill the screen, in points at scale 1 and in the cells' own
// background. What is left over of a whole number of cells is shared between the sides on top of it.
constexpr int kMargin = 2;

unsigned modsFrom(SDL_Keymod state) {
  unsigned mods = 0;
  if (state & SDL_KMOD_SHIFT) mods |= kModShift;
  if (state & SDL_KMOD_ALT) mods |= kModAlt;
  if (state & SDL_KMOD_CTRL) mods |= kModCtrl;
  if (state & SDL_KMOD_GUI) mods |= kModSuper;
  return mods;
}

// The key id for an SDL keycode: a codepoint for a key that makes a character, a Key:: id for the others, 0 for one
// that is ignored (a modifier other than Shift on its own).
int keyFor(SDL_Keycode key) {
  if (key >= SDLK_F1 && key <= SDLK_F12) return Key::F1 + static_cast<int>(key - SDLK_F1);
  if (key >= SDLK_F13 && key <= SDLK_F24) return Key::F13 + static_cast<int>(key - SDLK_F13);
  if (key >= SDLK_KP_1 && key <= SDLK_KP_9) return '1' + static_cast<int>(key - SDLK_KP_1);
  switch (key) {
    case SDLK_KP_0: return '0';
    case SDLK_UP: return Key::Up;
    case SDLK_DOWN: return Key::Down;
    case SDLK_LEFT: return Key::Left;
    case SDLK_RIGHT: return Key::Right;
    case SDLK_HOME: return Key::Home;
    case SDLK_END: return Key::End;
    case SDLK_PAGEUP: return Key::PageUp;
    case SDLK_PAGEDOWN: return Key::PageDown;
    case SDLK_INSERT: return Key::Insert;
    case SDLK_DELETE: return Key::Delete;
    case SDLK_BACKSPACE: return Key::Backspace;
    case SDLK_RETURN:
    case SDLK_KP_ENTER: return Key::Enter;
    case SDLK_TAB: return Key::Tab;
    case SDLK_ESCAPE: return Key::Escape;
    case SDLK_MENU: return Key::Menu;
    case SDLK_KP_DIVIDE: return Key::KpDivide;
    case SDLK_KP_MULTIPLY: return Key::KpMultiply;
    case SDLK_KP_PLUS: return '+';
    case SDLK_KP_MINUS: return '-';
    case SDLK_KP_PERIOD: return '.';
    case SDLK_CAPSLOCK: return Key::CapsLock;
    case SDLK_LSHIFT: return Key::LeftShift;
    case SDLK_RSHIFT: return Key::RightShift;
    case SDLK_PRINTSCREEN: return Key::PrintScreen;
    case SDLK_PAUSE: return Key::Pause;
    default: break;
  }
  // Modifiers, locks and the other keys that make no character have the extended bit.
  if ((key & (SDLK_EXTENDED_MASK | SDLK_SCANCODE_MASK)) || key < 0x20 || key == 0x7f) return 0;
  return static_cast<int>(key);
}

// The keys of the number pad that may type a character.
bool onKeypad(SDL_Scancode s) {
  return (s >= SDL_SCANCODE_KP_DIVIDE && s <= SDL_SCANCODE_KP_PERIOD && s != SDL_SCANCODE_KP_ENTER) || s == SDL_SCANCODE_KP_EQUALS;
}

// A function of a library SDL has loaded, null where there is none: nothing here is linked to X11 or Wayland.
template <class Fn>
Fn loaded(const char * library, const char * name) {
  void * lib = dlopen(library, RTLD_LAZY | RTLD_NOLOAD);
  return lib ? reinterpret_cast<Fn>(dlsym(lib, name)) : nullptr;
}

// How the loop waits for the display server without SDL_WaitEvent(), which cannot wait for anything else.
//
// X11: SDL reads its connection and nothing else does (the Vulkan surface has one of its own, see XcbSurface), so once
// SDL has taken in all there is, the descriptor is readable exactly when more has come.
//
// Wayland: every thread of the process reads the one connection, a Vulkan driver's too, and sorts what it reads into
// queues; one that read our events would leave the descriptor empty and us asleep. The library's protocol for this is to
// announce the read before waiting (PreparedRead) and then to read or to call it off.
//
// Neither: a driver of SDL's that shows no connection is looked at every few milliseconds.
struct DisplayWait {
  enum class Kind { X11, WAYLAND, POLLED };
  Kind kind = Kind::POLLED;
  int fd = -1;
  void * display = nullptr;
  int (*prepare_read)(void *) = nullptr;
  int (*read_events)(void *) = nullptr;
  void (*cancel_read)(void *) = nullptr;
  int (*flush)(void *) = nullptr;
  int (*lock_modifiers)(void *, unsigned, unsigned, unsigned) = nullptr;

  explicit DisplayWait(SDL_Window * window) {
    const SDL_PropertiesID props = SDL_GetWindowProperties(window);
    if (void * x = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr)) {
      display = x;
      if (auto number = loaded<int (*)(void *)>("libX11.so.6", "XConnectionNumber")) {
        fd = number(x);
        kind = Kind::X11;
        lock_modifiers = loaded<decltype(lock_modifiers)>("libX11.so.6", "XkbLockModifiers");
        flush = loaded<int (*)(void *)>("libX11.so.6", "XFlush");
      }
    } else if (void * w = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr)) {
      display = w;
      const char * lib = "libwayland-client.so.0";
      prepare_read = loaded<int (*)(void *)>(lib, "wl_display_prepare_read");
      read_events = loaded<int (*)(void *)>(lib, "wl_display_read_events");
      cancel_read = loaded<void (*)(void *)>(lib, "wl_display_cancel_read");
      flush = loaded<int (*)(void *)>(lib, "wl_display_flush");
      if (auto number = loaded<int (*)(void *)>(lib, "wl_display_get_fd"); number && prepare_read && read_events && cancel_read && flush) {
        fd = number(w);
        kind = Kind::WAYLAND;
      }
    }
  }
};

// The announcement of a read of a Wayland connection: other threads that read it wait for this one, so it is always
// followed by the read or, whatever happens, called off.
class PreparedRead {
 public:
  // None when events are already waiting to be dispatched.
  static std::optional<PreparedRead> begin(const DisplayWait & wait) {
    if (wait.prepare_read(wait.display) != 0) return std::nullopt;
    return PreparedRead(wait);
  }
  PreparedRead(PreparedRead && other) noexcept : wait_(std::exchange(other.wait_, nullptr)) { }
  PreparedRead & operator=(PreparedRead &&) = delete;
  ~PreparedRead() {
    if (wait_) wait_->cancel_read(wait_->display);
  }
  // Sorts what has come into its queues; SDL's next pump dispatches SDL's, and finds a connection that failed.
  void read() {
    if (const DisplayWait * wait = std::exchange(wait_, nullptr)) wait->read_events(wait->display);
  }

 private:
  explicit PreparedRead(const DisplayWait & wait) : wait_(&wait) { }
  const DisplayWait * wait_;
};

// The compositor's word that it can use another picture (wl_surface.frame), asked for and heard by the thread that makes the
// frames. A driver would wait for it without an end, and a hidden window never gets one: here it is waited for where a message
// can end the wait. It has an event queue of its own, so SDL never dispatches it, and reads the connection as DisplayWait does.
class FrameCallback final : public EventSource {
 public:
  // Null where the window is not on Wayland or the library lacks something.
  static std::shared_ptr<FrameCallback> create(SDL_Window * window) {
    auto made = std::shared_ptr<FrameCallback>(new FrameCallback(window));
    return made->surface_ ? made : nullptr;
  }
  ~FrameCallback() override {
    forget();
    if (surface_) wrapper_destroy_(surface_);
    if (queue_) queue_destroy_(queue_);
  }

  // The next commit of the surface asks for the word; what was asked before no longer matters.
  void ask() {
    forget();
    if (broken_) return;
    constexpr uint32_t kSurfaceFrame = 3;  // the request's number in the core protocol
    callback_ = make_(surface_, kSurfaceFrame, interface_, nullptr);
    if (callback_) listen_(callback_, reinterpret_cast<void (**)()>(&listener_), this);
  }
  void forget() {
    if (callback_) proxy_destroy_(std::exchange(callback_, nullptr));
  }
  bool outstanding() const { return callback_ != nullptr; }

  std::optional<TimePoint> prepare(std::vector<Wait> & waits) override {
    if (!callback_) return std::nullopt;
    while (prepare_read_(display_, queue_) != 0) {
      if (dispatch_(display_, queue_) < 0) {
        fail();
        return TimePoint{};
      }
    }
    prepared_ = true;
    if (!callback_) return TimePoint{};
    const bool full = flush_(display_) < 0 && errno == EAGAIN;
    waits.push_back({fd_, full ? Ready::READ | Ready::WRITE : Ready::READ});
    return std::nullopt;
  }
  bool check(std::span<const Wait> waits) override {
    if (!std::exchange(prepared_, false)) return false;
    if (!waits.empty() && any(waits[0].ready & (Ready::READ | Ready::HANGUP | Ready::FAILED))) {
      if (read_(display_) < 0 && errno != EAGAIN) fail();
    } else {
      cancel_(display_);
    }
    if (!broken_ && dispatch_(display_, queue_) < 0) fail();
    return false;  // the frame is made after every turn of the loop, not here
  }
  void cancel() override {
    if (std::exchange(prepared_, false)) cancel_(display_);
  }
  void dispatch() override { }

 private:
  explicit FrameCallback(SDL_Window * window) {
    const SDL_PropertiesID props = SDL_GetWindowProperties(window);
    display_ = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
    void * surface = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
    if (!display_ || !surface) return;
    const char * lib = "libwayland-client.so.0";
    bool all = true;
    auto get = [&](auto & fn, const char * name) {
      fn = loaded<std::remove_reference_t<decltype(fn)>>(lib, name);
      all = all && fn;
    };
    void * (*create_queue)(void *) = nullptr;
    void * (*create_wrapper)(void *) = nullptr;
    void (*set_queue)(void *, void *) = nullptr;
    int (*get_fd)(void *) = nullptr;
    get(create_queue, "wl_display_create_queue");
    get(create_wrapper, "wl_proxy_create_wrapper");
    get(set_queue, "wl_proxy_set_queue");
    get(get_fd, "wl_display_get_fd");
    get(queue_destroy_, "wl_event_queue_destroy");
    get(wrapper_destroy_, "wl_proxy_wrapper_destroy");
    get(proxy_destroy_, "wl_proxy_destroy");
    get(make_, "wl_proxy_marshal_constructor");
    get(listen_, "wl_proxy_add_listener");
    get(interface_, "wl_callback_interface");
    get(prepare_read_, "wl_display_prepare_read_queue");
    get(dispatch_, "wl_display_dispatch_queue_pending");
    get(read_, "wl_display_read_events");
    get(cancel_, "wl_display_cancel_read");
    get(flush_, "wl_display_flush");
    if (!all) return;
    fd_ = get_fd(display_);
    queue_ = create_queue(display_);
    // A wrapper, so that what is made from it is on our queue from the start and the surface itself stays on SDL's.
    if (queue_) surface_ = create_wrapper(surface);
    if (surface_) set_queue(surface_, queue_);
  }
  // The connection is gone, which SDL says to the application: nothing is waited for any more.
  void fail() {
    broken_ = true;
    forget();
  }
  static void done(void * self, void * /*callback*/, uint32_t /*time*/) { static_cast<FrameCallback *>(self)->forget(); }

  struct Listener {
    void (*done)(void *, void *, uint32_t);
  };
  Listener listener_{&FrameCallback::done};
  void * display_ = nullptr;
  void * queue_ = nullptr;
  void * surface_ = nullptr;
  void * callback_ = nullptr;
  int fd_ = -1;
  bool prepared_ = false, broken_ = false;
  void (*queue_destroy_)(void *) = nullptr;
  void (*wrapper_destroy_)(void *) = nullptr;
  void (*proxy_destroy_)(void *) = nullptr;
  void * (*make_)(void *, uint32_t, const void *, ...) = nullptr;
  int (*listen_)(void *, void (**)(), void *) = nullptr;
  const void * interface_ = nullptr;
  int (*prepare_read_)(void *, void *) = nullptr;
  int (*dispatch_)(void *, void *) = nullptr;
  int (*read_)(void *) = nullptr;
  void (*cancel_)(void *) = nullptr;
  int (*flush_)(void *) = nullptr;
};

// A Vulkan surface on an X11 connection of its own. The driver waits for its frames' completions on the surface's
// connection, from threads of its own, and while it does it takes in whatever else arrives there: on SDL's connection that
// is input, moved out of the descriptor's sight.
struct XcbSurface {
  void * connection = nullptr;
  bool shared = false;  // the surface had to be made on SDL's connection after all
  ~XcbSurface() {
    auto disconnect = loaded<void (*)(void *)>("libxcb.so.1", "xcb_disconnect");
    if (connection && disconnect) disconnect(connection);
  }
  VkSurfaceKHR create(VkInstance instance, SDL_Window * window) {
    const SDL_PropertiesID props = SDL_GetWindowProperties(window);
    void * display = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
    const Sint64 id = SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
    auto name = loaded<const char * (*)(void *)>("libX11.so.6", "XDisplayString");
    auto sync = loaded<int (*)(void *, int)>("libX11.so.6", "XSync");
    auto connect = loaded<void * (*)(const char *, int *)>("libxcb.so.1", "xcb_connect");
    auto failed = loaded<int (*)(void *)>("libxcb.so.1", "xcb_connection_has_error");
    // Not among the functions of volk's build here; null where the instance lacks the extension.
    auto make = reinterpret_cast<VkResult (*)(VkInstance, const CreateInfo *, const VkAllocationCallbacks *, VkSurfaceKHR *)>(
        vkGetInstanceProcAddr(instance, "vkCreateXcbSurfaceKHR"));
    if (!display || !id || !name || !sync || !connect || !failed || !make) return VK_NULL_HANDLE;
    sync(display, 0);  // the server has to know the window before another connection names it
    connection = connect(name(display), nullptr);
    if (!connection || failed(connection)) return VK_NULL_HANDLE;
    CreateInfo info;
    info.connection = connection;
    info.window = static_cast<uint32_t>(id);
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    return make(instance, &info, nullptr, &surface) == VK_SUCCESS ? surface : VK_NULL_HANDLE;
  }

 private:
  // VkXcbSurfaceCreateInfoKHR, whose header wants XCB's.
  struct CreateInfo {
    VkStructureType type = VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR;
    const void * next = nullptr;
    VkFlags flags = 0;
    void * connection = nullptr;
    uint32_t window = 0;
  };
};

// Whether the Vulkan library SDL loaded has an instance extension.
bool instanceHas(const char * extension) {
  auto proc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
  auto list = proc ? reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(proc(nullptr, "vkEnumerateInstanceExtensionProperties")) : nullptr;
  uint32_t count = 0;
  if (!list || list(nullptr, &count, nullptr) != VK_SUCCESS) return false;
  std::vector<VkExtensionProperties> all(count);
  if (list(nullptr, &count, all.data()) != VK_SUCCESS) return false;
  return std::any_of(all.begin(), all.end(), [&](const auto & e) { return std::strcmp(e.extensionName, extension) == 0; });
}

// Whether SDL talks to an input method over D-Bus, which has no descriptor to wait on. Without one in the environment
// text input is the compositor's, on the Wayland connection.
bool dbusInputMethod() {
  const char * module = std::getenv("SDL_IM_MODULE");
  const char * modifiers = std::getenv("XMODIFIERS");
  for (const char * name : {"fcitx", "ibus"}) {
    if ((module && std::strstr(module, name)) || (modifiers && std::strstr(modifiers, name))) return true;
  }
  return false;
}

// Whether a key that repeats is held. SDL makes the repeats on Wayland itself, each time it is pumped.
bool repeatingKeyHeld() {
  int count = 0;
  const bool * keys = SDL_GetKeyboardState(&count);
  for (int i = 0; i < count; i++) {
    if (keys[i] && (i < SDL_SCANCODE_LCTRL || i > SDL_SCANCODE_RGUI)) return true;
  }
  return false;
}

VkResult queryOutputSupport(const Device & device, VkImageUsageFlags usage, OutputSupport & out, std::string * error) {
  out = {};
  out.extended_colorspaces = device.hasExtendedColorSpaces();
  out.surface_usage = usage;
  auto features = [&](VkFormat format) {
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(device.physical(), format, &properties);
    return properties.optimalTilingFeatures;
  };
  out.sdr_source_features = features(VK_FORMAT_R8G8B8A8_UNORM);
  std::vector<VkSurfaceFormatKHR> formats;
  VkResult r = VK_INCOMPLETE;
  for (int attempt = 0; attempt < 4 && r == VK_INCOMPLETE; ++attempt) {
    uint32_t count = 0;
    r = vkGetPhysicalDeviceSurfaceFormatsKHR(device.physical(), device.surface(), &count, nullptr);
    if (r != VK_SUCCESS) continue;
    formats.resize(count);
    if (count) r = vkGetPhysicalDeviceSurfaceFormatsKHR(device.physical(), device.surface(), &count, formats.data());
    formats.resize(count);
  }
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkGetPhysicalDeviceSurfaceFormatsKHR", r);
    return r;
  }
  auto add = [&](VkSurfaceFormatKHR pair) {
    VkFormatFeatureFlags flags = features(pair.format);
    if (pair.format == VK_FORMAT_A2B10G10R10_UNORM_PACK32) {
      VkImageFormatProperties properties{};
      const VkResult result = vkGetPhysicalDeviceImageFormatProperties(device.physical(), pair.format, VK_IMAGE_TYPE_2D,
          VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, &properties);
      if (result == VK_ERROR_FORMAT_NOT_SUPPORTED)
        flags &= ~static_cast<VkFormatFeatureFlags>(VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT);
      else if (result != VK_SUCCESS) {
        if (error) *error = failure("vkGetPhysicalDeviceImageFormatProperties", result);
        return result;
      }
    }
    out.pairs.push_back({pair, flags});
    return VK_SUCCESS;
  };
  for (VkSurfaceFormatKHR pair : formats) {
    if (pair.format != VK_FORMAT_UNDEFINED) {
      if (const VkResult result = add(pair); result != VK_SUCCESS) return result;
    } else if (pair.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
      add({VK_FORMAT_B8G8R8A8_UNORM, pair.colorSpace});
      add({VK_FORMAT_R8G8B8A8_UNORM, pair.colorSpace});
    }
  }
  return VK_SUCCESS;
}

HdrObservation observeHdr(SDL_Window * window, bool preview = false) {
  const SDL_PropertiesID props = SDL_GetWindowProperties(window);
  return {SDL_GetBooleanProperty(props, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false),
          SDL_GetFloatProperty(props, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 0),
          SDL_GetFloatProperty(props, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 0),
          preview ? 203.0f : 0.0f};
}

// The PQ source white is a Wayland preview assumption, not a measured panel
// value. Do not opt other WSI paths into that convention.
bool hdrPreviewRequested() {
  const char * mode = std::getenv("CELLUI_VULKAN_HDR");
  const char * driver = SDL_GetCurrentVideoDriver();
  return mode && std::strcmp(mode, "preview") == 0 && driver && std::strcmp(driver, "wayland") == 0;
}

}  // namespace

// SDL and its window, which outlive the host: the Vulkan surface is destroyed with the device, after the host has gone.
struct Sdl {
  SDL_Window * window = nullptr;
  bool vulkan = false;  // the library was loaded before the window
  ~Sdl() {
    if (window) SDL_DestroyWindow(window);
    if (vulkan) SDL_Vulkan_UnloadLibrary();
    SDL_Quit();
  }
};

// What a frame needs to know of the window. SDL tells it on the main thread only, so it goes to the frames by value.
struct WindowState {
  HostMetrics metrics;
  VkOffset2D origin{};  // of the cells in the window, in pixels
  int pixel_w = 0, pixel_h = 0;
  bool minimised = false;
  HdrObservation hdr;
  SDL_DisplayID display = 0;
  double refresh_hz = 0;
};

struct SdlHost::Impl {
  SdlHost * owner = nullptr;
  std::shared_ptr<Sdl> sdl;
  SDL_Window * window = nullptr;
  SurfaceProvider provider;
  std::shared_ptr<XcbSurface> xcb = std::make_shared<XcbSurface>();
  // The turn's part in the wait. `reading` goes before `waiting`, which it uses.
  std::optional<DisplayWait> waiting;
  std::optional<PreparedRead> reading;
  bool input_method = false;
  // Until when what follows an event of the display may still come up in a pump: a change of the focus on X11, which SDL
  // settles a moment later, and an input method's answer to a key.
  std::optional<EventSource::TimePoint> settle_at;
  // News of the window that poll() hands over when it has read all there is.
  struct News {
    bool recheck_output = false, repaint = false, other_display = false, any = false;
  } news;
  HostMetrics m;
  double density = 1.0;  // pixels to a point
  int margin = kMargin;  // the least round the cells, in pixels
  VkOffset2D origin{};   // of the cells in the window, in pixels
  std::deque<BackendEvent> queue;
  std::set<SDL_Scancode> held;
  double scroll_x = 0, scroll_y = 0;
  float last_fy = 0, last_fx = 0;
  bool pointer_position_valid = false;
  int last_row = 0, last_col = 0;

  // The pointer's shape: what the frame asked for over each place, and the system cursors made for them.
  std::vector<CursorArea> cursor_areas;
  MouseCursor shown_cursor = MouseCursor::DEFAULT;
  std::array<SDL_Cursor *, 6> cursors{};
  ~Impl() {
    for (SDL_Cursor * cursor : cursors)
      if (cursor) SDL_DestroyCursor(cursor);
  }
  void updateCursor();

  // Between the two threads.
  struct Handover {
    std::mutex mutex;
    WindowState window;
    News news;
  } handover;
  WindowState windowState() const;
  void handOver();
  // On the frames' thread.
  void takeOver();

  // The rest is the frames' alone.
  WindowState seen;
  std::shared_ptr<FrameCallback> frame_callback;
  Connection frame_callback_source;

  Device * device = nullptr;
  Renderer * renderer = nullptr;
  VkSwapchainKHR swapchain = VK_NULL_HANDLE;
  OutputState output;
  bool hdr_preview = false;
  std::string output_notice;
  VkExtent2D extent{};
  std::vector<VkImage> swap_images;
  bool dirty = true, recheck_output = true;
  uint32_t next_present_id = 1, latest_present_id = 0, observed_present_id = 0;
  std::optional<std::chrono::steady_clock::time_point> presentation_target;
  // Survives swapchain recreation: a new surface is not a new refresh opportunity.
  std::optional<std::chrono::steady_clock::time_point> last_present_call;
  // Frames in flight: each owns what the GPU is still using for it (the encoded picture, a command buffer, the
  // semaphore the acquire signals, the fence that says the work is done), and the CPU waits for a slot only
  // when it comes round again.
  static constexpr size_t kSlots = Renderer::kOutputSlots;
  // How often a frame asks for an image of a surface that keeps going out of date, before it is skipped.
  static constexpr int kAcquireAttempts = 3;
  struct Slot {
    VkSemaphore acquired = VK_NULL_HANDLE;
    VkFence done = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    Image encoded;
  };
  std::array<Slot, kSlots> slots;
  size_t next_slot = 0;
  // One for each swap chain image: what the present waits for.
  std::vector<VkSemaphore> finished;

  void measure();
  void setSize(int pixel_w, int pixel_h);
  double displayHz() const;
  void translate(const SDL_Event & event);
  void tellVisible();
  bool told_visible = true;
  // `text` is the character text input made of the press, 0 where the keymap has to say.
  void key(const SDL_KeyboardEvent & e, int text = 0);
  // A key that may type a character (not a shortcut), which text input then reports as text too.
  bool makesText(const SDL_KeyboardEvent & e) const;
  // A press of such a key with the text the input method made of it (null: none came, a dead key or a sequence
  // in progress), and text that came with no key (an input method's commit).
  void textKey(const SDL_KeyboardEvent & e, const char * text);
  void commit(const char * text);
  bool text_input = false;
  bool composing = false;  // the input method has unfinished text
  void button(const SDL_MouseButtonEvent & e);
  void motion(const SDL_MouseMotionEvent & e);
  void wheel(const SDL_MouseWheelEvent & e);
  void cellPosition(float x, float y, int & row, int & col, float & fy, float & fx) const;
  // A swap chain is published only with its per-image semaphores and the HDR targets, if needed.
  OutputReady makeSwapchain(std::string * error);
  void publishOutput(std::optional<OutputProfile> profile);
  OutputReady outputFailure(const char * what, VkResult result, std::string * error);
  void logOutput(const OutputChoice & choice);
  void dropSwapchain();
  void destroyFinished();
  // After a submit that failed once the acquire had handed the slot an image: takes the acquire's signal back and
  // leaves the slot's fence one that signals. False when it could not, which is a device that is gone.
  bool recoverSlot(Slot & slot);
  bool repaint = false;
  std::atomic<size_t> presented = 0;
  Faults faults;
  // When the event being translated was made, by the display server's clock where it has one.
  std::chrono::steady_clock::time_point event_time;
  void push(BackendEvent e) {
    e.input.withTimestamp(event_time);
    queue.push_back(std::move(e));
  }
};

WindowState SdlHost::Impl::windowState() const {
  WindowState w;
  w.metrics = m;
  w.origin = origin;
  SDL_GetWindowSizeInPixels(window, &w.pixel_w, &w.pixel_h);
  w.minimised = (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0;
  w.hdr = observeHdr(window, hdr_preview);
  w.display = SDL_GetDisplayForWindow(window);
  w.refresh_hz = displayHz();
  return w;
}

void SdlHost::Impl::handOver() {
  if (!std::exchange(news.any, false)) return;
  const WindowState now = windowState();
  std::lock_guard<std::mutex> lock(handover.mutex);
  handover.window = now;
  handover.news.any = true;
  handover.news.recheck_output |= news.recheck_output;
  handover.news.other_display |= news.other_display;
  handover.news.repaint = !now.minimised && (handover.news.repaint || news.repaint);
  news = {};
}

void SdlHost::Impl::takeOver() {
  News now;
  {
    std::lock_guard<std::mutex> lock(handover.mutex);
    if (!handover.news.any) return;
    now = std::exchange(handover.news, {});
    seen = handover.window;
  }
  recheck_output |= now.recheck_output;
  repaint |= now.repaint;
  if (now.other_display) latest_present_id = observed_present_id = 0;
}

void SdlHost::Impl::updateCursor() {
  const MouseCursor shape = mouseCursorAt(cursor_areas, last_row, last_col);
  if (shape == shown_cursor) return;
  shown_cursor = shape;
  const size_t i = static_cast<size_t>(shape);
  if (!cursors[i]) {
    SDL_SystemCursor system = SDL_SYSTEM_CURSOR_DEFAULT;
    switch (shape) {
      case MouseCursor::POINTER: system = SDL_SYSTEM_CURSOR_POINTER; break;
      case MouseCursor::TEXT: system = SDL_SYSTEM_CURSOR_TEXT; break;
      case MouseCursor::GRABBING: system = SDL_SYSTEM_CURSOR_MOVE; break;  // SDL has no closed hand
      case MouseCursor::NOT_ALLOWED: system = SDL_SYSTEM_CURSOR_NOT_ALLOWED; break;
      case MouseCursor::INHERIT:
      case MouseCursor::DEFAULT: break;
    }
    cursors[i] = SDL_CreateSystemCursor(system);
  }
  if (cursors[i]) SDL_SetCursor(cursors[i]);
}

void SdlHost::Impl::measure() {
  const float scale = SDL_GetWindowDisplayScale(window);
  m.scale = scale > 0.1f ? static_cast<double>(scale) : 1.0;
  density = static_cast<double>(std::max(SDL_GetWindowPixelDensity(window), 0.1f));
  m.cell_w = std::max(static_cast<int>(std::lround(kCellW * m.scale)), 4);
  m.cell_h = std::max(static_cast<int>(std::lround(kCellH * m.scale)), 8);
  margin = static_cast<int>(std::lround(kMargin * m.scale));
  // Dark whatever the system's theme is: the light look is not finished here. HostMetrics' own colours are the dark ones.
  int w = 0, h = 0;
  SDL_GetWindowSizeInPixels(window, &w, &h);
  setSize(w, h);
}

void SdlHost::Impl::setSize(int pixel_w, int pixel_h) {
  const int least = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0 ? 0 : margin;
  m.cols = std::max((pixel_w - 2 * least) / m.cell_w, 1);
  m.rows = std::max((pixel_h - 2 * least) / m.cell_h, 1);
  origin = {std::max((pixel_w - m.cols * m.cell_w) / 2, 0), std::max((pixel_h - m.rows * m.cell_h) / 2, 0)};
}

void SdlHost::Impl::cellPosition(float x, float y, int & row, int & col, float & fy, float & fx) const {
  // Window points to pixels to cells; what is round the cells goes to the ones at the edge.
  const float px = x * static_cast<float>(density) - static_cast<float>(origin.x), py = y * static_cast<float>(density) - static_cast<float>(origin.y);
  const float max_x = std::max(0.0f, static_cast<float>(m.cols) - 0.001f), max_y = std::max(0.0f, static_cast<float>(m.rows) - 0.001f);
  fx = std::clamp(px / static_cast<float>(m.cell_w), 0.0f, max_x);
  fy = std::clamp(py / static_cast<float>(m.cell_h), 0.0f, max_y);
  col = static_cast<int>(fx);
  row = static_cast<int>(fy);
}

void SdlHost::Impl::key(const SDL_KeyboardEvent & e, int text) {
  const bool pressed = e.down;
  unsigned mods = modsFrom(e.mod);
  if (!pressed && !held.erase(e.scancode)) return;
  // Paste, as the window does.
  if (pressed && ((e.key == SDLK_INSERT && (mods & kModShift)) || (e.key == SDLK_V && (mods & kModCtrl) && !(mods & kModAlt)))) {
    if (char * pasted = SDL_GetClipboardText()) {
      if (*pasted) push(BackendEvent::makePaste(pasted));
      SDL_free(pasted);
    }
    return;
  }
  int key = keyFor(e.key);
  if (key == 0) return;
  // The input method's own while it composes. Those SDL gets back from it (XIM, a Wayland compositor) never arrive,
  // but where it is asked over D-Bus the key comes all the same.
  if (pressed && composing && (key == Key::Enter || key == Key::Escape || key == Key::Backspace || key == Key::Delete || key == Key::Tab ||
                               key == Key::Left || key == Key::Right || key == Key::Up || key == Key::Down || key == Key::Home ||
                               key == Key::End || key == Key::PageUp || key == Key::PageDown))
    return;
  if (isShiftKey(key)) mods = pressed ? mods | kModShift : mods & ~kModShift;
  Input::Kind kind;
  if (pressed) kind = held.insert(e.scancode).second ? Input::Kind::PRESS : Input::Kind::REPEAT;
  else kind = Input::Kind::RELEASE;
  // The key is the one without its modifiers, which is what shortcuts name; what it types with them is its text:
  // a capital, or '"' for Shift+2 on a Finnish layout.
  Input input = keyInput(key, mods, kind);
  if (!(mods & (kModCtrl | kModAlt | kModSuper)) && key >= 0x20 && key < Key::First) {
    const SDL_Keycode code = SDL_GetKeyFromScancode(e.scancode, e.mod, false);
    const int typed = text ? text : (code & (SDLK_EXTENDED_MASK | SDLK_SCANCODE_MASK)) ? 0 : static_cast<int>(code);
    if (typed >= 0x20 && typed != 0x7f && typed != key) {
      if ((mods & kModShift) && key < 0x7f && !std::isalpha(key) && typed < 0x7f) {
        // A symbol key makes another symbol with Shift: the id is that, and the base id the one without.
        input = keyInput(typed, mods, kind);
        input.withBaseId(key);
      } else {
        input = Input(key, -1, -1, false, mods & kModShift, false, mods & kModMeta, kind, typed);
      }
    }
  }
  push(BackendEvent::makeInput(input));
}

bool SdlHost::Impl::makesText(const SDL_KeyboardEvent & e) const {
  if (!e.down || !text_input) return false;
  if (e.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
  if (onKeypad(e.scancode)) return true;
  const int id = keyFor(e.key);
  return id >= 0x20 && id < Key::First;
}

// The characters of UTF-8 text.
static std::vector<int> codepoints(const char * text) {
  std::vector<int> out;
  const auto * p = reinterpret_cast<const unsigned char *>(text);
  while (*p) {
    int c = *p, extra = 0;
    if (c >= 0xF0) { c &= 0x07; extra = 3; }
    else if (c >= 0xE0) { c &= 0x0F; extra = 2; }
    else if (c >= 0xC0) { c &= 0x1F; extra = 1; }
    p++;
    for (; extra && (*p & 0xC0) == 0x80; extra--, p++) c = (c << 6) | (*p & 0x3F);
    out.push_back(c);
  }
  return out;
}

void SdlHost::Impl::commit(const char * text) {
  // Each character as a key pressed and released, as the window's input method does.
  for (int c : codepoints(text)) {
    if (c < 0x20 || c == 0x7f) continue;
    push(BackendEvent::makeInput(keyInput(c, 0, Input::Kind::PRESS)));
    push(BackendEvent::makeInput(keyInput(c, 0, Input::Kind::RELEASE)));
  }
}

void SdlHost::Impl::textKey(const SDL_KeyboardEvent & e, const char * text) {
  // Nothing came with the key: a dead key, or one that goes into a sequence, makes no character of its own. A key
  // of the number pad without Num Lock types nothing and is still a key.
  if (!text) {
    if (onKeypad(e.scancode)) key(e);
    return;
  }
  const std::vector<int> made = codepoints(text);
  const SDL_Keycode typed = SDL_GetKeyFromScancode(e.scancode, e.mod, false);
  // The text is what the key types, or the key's own letter in the other case (Shift or Caps Lock, on any layout):
  // it is the key, and its release and repeats are the key's.
  char own[5] = {};
  SDL_UCS4ToUTF8(e.key, own);
  if (made.size() == 1 && (made[0] == static_cast<int>(typed) || made[0] == static_cast<int>(e.key) || made[0] == keyFor(e.key) ||
                           SDL_strcasecmp(own, text) == 0)) {
    key(e, made[0]);
    return;
  }
  // The key made something else (the second key of a sequence, an input method's choice): the press is the text.
  held.erase(e.scancode);
  commit(text);
}

void SdlHost::Impl::button(const SDL_MouseButtonEvent & e) {
  if (e.button < 1 || e.button > 3) return;
  int row, col;
  float fy, fx;
  cellPosition(e.x, e.y, row, col, fy, fx);
  last_row = row;
  last_col = col;
  last_fy = fy;
  last_fx = fx;
  const unsigned mods = modsFrom(SDL_GetModState());
  Input input(Key::Button1 + e.button - 1, row, col, mods & kModAlt, mods & kModShift, mods & kModCtrl, mods & (kModMeta | kModSuper),
              e.down ? Input::Kind::PRESS : Input::Kind::RELEASE);
  push(BackendEvent::makeInput(input.withPosition(fy, fx)));
}

void SdlHost::Impl::motion(const SDL_MouseMotionEvent & e) {
  int row, col;
  float fy, fx;
  cellPosition(e.x, e.y, row, col, fy, fx);
  if (pointer_position_valid && fy == last_fy && fx == last_fx) return;
  pointer_position_valid = true;
  last_row = row;
  last_col = col;
  last_fy = fy;
  last_fx = fx;
  updateCursor();
  const unsigned mods = modsFrom(SDL_GetModState());
  Input input(Key::Motion, row, col, mods & kModAlt, mods & kModShift, mods & kModCtrl, mods & (kModMeta | kModSuper), Input::Kind::RELEASE);
  push(BackendEvent::makeInput(input.withPosition(fy, fx)));
}

void SdlHost::Impl::wheel(const SDL_MouseWheelEvent & e) {
  // SDL counts notches, positive away from the person; the application's Button5 is down. The values already have
  // the system's natural scrolling in them, so `direction`, which would take it out again, is not read.
  scroll_y -= static_cast<double>(e.y);
  scroll_x += static_cast<double>(e.x);
  const unsigned mods = modsFrom(SDL_GetModState());
  auto emit = [&](int button) {
    push(BackendEvent::makeInput(Input(button, last_row, last_col, mods & kModAlt, mods & kModShift, mods & kModCtrl, mods & (kModMeta | kModSuper), Input::Kind::PRESS)
                                     .withPosition(last_fy, last_fx)));
  };
  // Whole notches, rounded away from zero at a half, the remainder kept: a half step one way never comes out as
  // an event the other way.
  auto take = [](double & accumulated) {
    const long n = std::lround(accumulated);
    accumulated -= static_cast<double>(n);
    return n;
  };
  for (long n = take(scroll_y); n != 0; n += n > 0 ? -1 : 1) emit(n > 0 ? Key::Button5 : Key::Button4);
  for (long n = take(scroll_x); n != 0; n += n > 0 ? -1 : 1) emit(n > 0 ? Key::Button7 : Key::Button6);
}

void SdlHost::Impl::tellVisible() {
  const bool seen_now = !(SDL_GetWindowFlags(window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED));
  if (std::exchange(told_visible, seen_now) != seen_now) push(BackendEvent::makeVisible(seen_now));
}

void SdlHost::Impl::translate(const SDL_Event & event) {
  switch (event.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: push(BackendEvent::makeClose()); break;
    case SDL_EVENT_WINDOW_EXPOSED:
      news.any = news.repaint = true;
      tellVisible();
      break;
    case SDL_EVENT_WINDOW_HIDDEN:
    case SDL_EVENT_WINDOW_OCCLUDED: tellVisible(); break;
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_SHOWN:
      news.any = news.recheck_output = news.repaint = true;
      tellVisible();
      break;
    case SDL_EVENT_WINDOW_MINIMIZED:
      news.any = news.recheck_output = true;
      news.repaint = false;
      tellVisible();
      break;
    case SDL_EVENT_WINDOW_HDR_STATE_CHANGED:
      if (event.window.windowID == SDL_GetWindowID(window)) news.any = news.recheck_output = true;
      break;
    // The margin round the cells goes with fullscreen, which the window may say after its new size.
    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
      news.any = news.recheck_output = news.repaint = true;
      const int rows = m.rows, cols = m.cols;
      int w = 0, h = 0;
      SDL_GetWindowSizeInPixels(window, &w, &h);
      setSize(w, h);
      if (rows != m.rows || cols != m.cols) push(BackendEvent::makeResize(m.rows, m.cols));
      break;
    }
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED: {
      news.any = news.recheck_output = news.other_display = true;
      measure();
      push(BackendEvent::makeDisplay());
      push(BackendEvent::makeResize(m.rows, m.cols));
      break;
    }
    case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
      if (event.display.displayID == SDL_GetDisplayForWindow(window)) {
        news.any = news.recheck_output = news.other_display = true;
        push(BackendEvent::makeDisplay());
      }
      break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED: push(BackendEvent::makeFocus(true)); break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
      // Keys held when the focus goes would never be released.
      held.clear();
      push(BackendEvent::makeFocus(false));
      break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: key(event.key); break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: button(event.button); break;
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
      if (SDL_GetMouseFocus() == window) {
        SDL_MouseMotionEvent entered{};
        SDL_GetMouseState(&entered.x, &entered.y);
        motion(entered);
      }
      break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
      pointer_position_valid = false;
      push(BackendEvent::makePointerLeave());
      break;
    case SDL_EVENT_MOUSE_MOTION: motion(event.motion); break;
    case SDL_EVENT_MOUSE_WHEEL: wheel(event.wheel); break;
    default: break;
  }
}

// ---------------------------------------------------------------- the swap chain

void SdlHost::Impl::dropSwapchain() {
  latest_present_id = observed_present_id = 0;
  if (!device || !swapchain) return;
  vkDeviceWaitIdle(device->vk());
  destroyFinished();
  vkDestroySwapchainKHR(device->vk(), swapchain, nullptr);
  swapchain = VK_NULL_HANDLE;
  swap_images.clear();
}

void SdlHost::Impl::destroyFinished() {
  for (VkSemaphore semaphore : finished) vkDestroySemaphore(device->vk(), semaphore, nullptr);
  finished.clear();
}

bool SdlHost::Impl::recoverSlot(Slot & slot) {
  VkDevice vk = device->vk();
  // The acquire signalled the slot's semaphore, which only a wait takes back; the fence says when it has.
  VkSemaphoreSubmitInfo wait{};
  wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
  wait.semaphore = slot.acquired;
  wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  VkSubmitInfo2 submit{};
  submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
  submit.waitSemaphoreInfoCount = 1;
  submit.pWaitSemaphoreInfos = &wait;
  vkResetFences(vk, 1, &slot.done);
  if (vkQueueSubmit2(device->queue(), 1, &submit, slot.done) == VK_SUCCESS) return true;
  // Nothing will signal the fence: one made signalled keeps the next frame from waiting for ever.
  vkDestroyFence(vk, slot.done, nullptr);
  VkFenceCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
  slot.done = VK_NULL_HANDLE;
  vkCreateFence(vk, &info, nullptr, &slot.done);
  return false;
}

void SdlHost::Impl::publishOutput(std::optional<OutputProfile> profile) {
  output.install(profile);
}

Host::OutputReady SdlHost::Impl::outputFailure(const char * what, VkResult result, std::string * error) {
  dirty = true;
  if (error && what) *error = failure(what, result);
  if (result == VK_ERROR_DEVICE_LOST || result == VK_ERROR_SURFACE_LOST_KHR) {
    publishOutput(std::nullopt);
    return OutputReady::LOST;
  }
  return OutputReady::FAILED;
}

namespace {

bool hasMailbox(const Device & device) {
  VkPresentModeKHR modes[16];
  uint32_t count = std::size(modes);
  const VkResult r = vkGetPhysicalDeviceSurfacePresentModesKHR(device.physical(), device.surface(), &count, modes);
  return (r == VK_SUCCESS || r == VK_INCOMPLETE) && std::find(modes, modes + count, VK_PRESENT_MODE_MAILBOX_KHR) != modes + count;
}

}  // namespace

void SdlHost::Impl::logOutput(const OutputChoice & choice) {
  if (!hdr_preview) return;
  std::string message = choice.reason;
  if (choice.profile && choice.profile->encoding == OutputEncoding::HDR10_PQ)
    message = "HDR10 PQ, signal white " + std::to_string(choice.profile->reference_white_nits) +
              " nits, headroom " + std::to_string(choice.profile->headroom);
  else if (choice.profile) message = "SDR: " + message;
  if (message != output_notice) {
    output_notice = message;
    std::fprintf(stderr, "cellui Vulkan output: %s\n", message.c_str());
  }
}

Host::OutputReady SdlHost::Impl::makeSwapchain(std::string * error) {
  recheck_output = false;
  VkSurfaceCapabilitiesKHR caps{};
  VkResult r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device->physical(), device->surface(), &caps);
  if (r != VK_SUCCESS) return outputFailure("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", r, error);

  const int pw = seen.pixel_w, ph = seen.pixel_h;
  VkExtent2D want = caps.currentExtent;
  if (faults.minimised || seen.minimised || pw <= 0 || ph <= 0) want = {0, 0};
  else if (want.width == 0xFFFFFFFFu) {
    want.width = std::clamp(static_cast<uint32_t>(pw), caps.minImageExtent.width, caps.maxImageExtent.width);
    want.height = std::clamp(static_cast<uint32_t>(ph), caps.minImageExtent.height, caps.maxImageExtent.height);
  }
  if (want.width == 0 || want.height == 0) {
    dropSwapchain();
    publishOutput(std::nullopt);
    extent = want;
    dirty = true;
    return OutputReady::SKIPPED;
  }

  OutputSupport support;
  r = queryOutputSupport(*device, caps.supportedUsageFlags, support, error);
  if (r != VK_SUCCESS) return outputFailure(nullptr, r, error);
  const HdrObservation & hdr = seen.hdr;
  const SDL_DisplayID display = seen.display;
  OutputChoice choice = output.select(support, hdr, hdr_preview, display);
  if (!choice.profile) {
    if (error) *error = choice.reason;
    dropSwapchain();
    publishOutput(std::nullopt);
    dirty = true;
    return OutputReady::FAILED;
  }

  // A change of luminance parameters does not require a different swapchain.
  if (!dirty && swapchain && output.installed() && output.installed()->sameSurface(*choice.profile) &&
      extent.width == want.width && extent.height == want.height) {
    publishOutput(choice.profile);
    logOutput(choice);
    return OutputReady::READY;
  }

  // Keep the old targets alive until the old swapchain is retired and the
  // queue is idle. Allocate new HDR targets before installing the profile.
  std::array<Image, kSlots> targets;
  if (choice.profile->encoding == OutputEncoding::HDR10_PQ) {
    if (!renderer->prepareHdr10(error)) { dirty = true; return OutputReady::FAILED; }
    for (size_t i = 0; i < slots.size(); ++i) {
      const auto & image = slots[i].encoded;
      if (image && image.format() == choice.profile->surface_format.format &&
          image.width() == want.width && image.height() == want.height) continue;
      targets[i] = renderer->makeHdr10Target(want.width, want.height, error);
      if (!targets[i]) { dirty = true; return OutputReady::FAILED; }
    }
  }

  VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  if (!(caps.supportedCompositeAlpha & static_cast<VkCompositeAlphaFlagsKHR>(alpha))) alpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
  VkSwapchainCreateInfoKHR info{};
  info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
  info.surface = device->surface();
  info.minImageCount = std::max(caps.minImageCount + 1, 3u);
  if (caps.maxImageCount) info.minImageCount = std::min(info.minImageCount, caps.maxImageCount);
  info.imageExtent = want;
  info.imageArrayLayers = 1;
  info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  info.preTransform = caps.currentTransform;
  info.compositeAlpha = alpha;
  info.presentMode = frame_callback && hasMailbox(*device) ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR;
  info.clipped = VK_TRUE;

  auto create = [&](const OutputProfile & profile, VkSwapchainKHR & made) {
    info.imageFormat = profile.surface_format.format;
    info.imageColorSpace = profile.surface_format.colorSpace;
    info.oldSwapchain = swapchain;
    const VkResult result = vkCreateSwapchainKHR(device->vk(), &info, nullptr, &made);
    // Vulkan retires the old swapchain even if creation fails.
    dropSwapchain();
    return result;
  };
  VkSwapchainKHR made = VK_NULL_HANDLE;
  r = create(*choice.profile, made);
  if (choice.profile->encoding == OutputEncoding::HDR10_PQ && hdrNegotiationRejected(r)) {
    output.rejectHdr();
    const auto rejected = r;
    choice = output.select(support, hdr, hdr_preview, display);
    if (!choice.profile) {
      publishOutput(std::nullopt);
      dirty = true;
      if (error) *error = failure("vkCreateSwapchainKHR (HDR10)", rejected) + "; " + choice.reason;
      return OutputReady::FAILED;
    }
    // A single attempt with the SDR pair, without the retired old chain.
    made = VK_NULL_HANDLE;
    r = create(*choice.profile, made);
  }
  if (r != VK_SUCCESS) {
    publishOutput(std::nullopt);
    return outputFailure("vkCreateSwapchainKHR", r, error);
  }

  // The new one is published only whole: its images and a semaphore for each.
  uint32_t n = 0;
  r = vkGetSwapchainImagesKHR(device->vk(), made, &n, nullptr);
  std::vector<VkImage> images(n);
  if (r == VK_SUCCESS) r = vkGetSwapchainImagesKHR(device->vk(), made, &n, images.data());
  images.resize(n);
  std::vector<VkSemaphore> semaphores;
  if (r == VK_SUCCESS) {
    VkSemaphoreCreateInfo semaphore{};
    semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (uint32_t i = 0; i < n && r == VK_SUCCESS; i++) {
      VkSemaphore made_semaphore = VK_NULL_HANDLE;
      r = vkCreateSemaphore(device->vk(), &semaphore, nullptr, &made_semaphore);
      if (r == VK_SUCCESS) semaphores.push_back(made_semaphore);
    }
  }
  if (faults.publish) {
    faults.publish = false;
    r = VK_ERROR_OUT_OF_HOST_MEMORY;
  }
  if (r != VK_SUCCESS || n == 0) {
    for (VkSemaphore semaphore : semaphores) vkDestroySemaphore(device->vk(), semaphore, nullptr);
    vkDestroySwapchainKHR(device->vk(), made, nullptr);
    publishOutput(std::nullopt);
    if (r != VK_SUCCESS) return outputFailure("the swap chain's images", r, error);
    if (error) *error = "the swap chain has no images";
    dirty = true;
    return OutputReady::FAILED;
  }
  if (choice.profile->encoding == OutputEncoding::HDR10_PQ) {
    for (size_t i = 0; i < slots.size(); ++i)
      if (targets[i]) slots[i].encoded = std::move(targets[i]);
  }
  swapchain = made;
  extent = want;
  swap_images = std::move(images);
  finished = std::move(semaphores);
  dirty = false;
  publishOutput(choice.profile);
  logOutput(choice);
  return OutputReady::READY;
}

// ------------------------------------------------------------------------ SdlHost

SdlHost::SdlHost() : impl_(new Impl) { impl_->owner = this; }

void SdlHost::beginFrames(EventLoop & loop) {
  if (impl_->frame_callback) impl_->frame_callback_source = loop.add(impl_->frame_callback);
}

void SdlHost::endFrames() {
  Impl & s = *impl_;
  s.frame_callback_source.disconnect();
  s.frame_callback.reset();
  if (!s.device) return;
  s.device->waitIdle(nullptr);
  for (Impl::Slot & slot : s.slots) {
    slot.encoded = Image();
    if (slot.acquired) vkDestroySemaphore(s.device->vk(), slot.acquired, nullptr);
    if (slot.done) vkDestroyFence(s.device->vk(), slot.done, nullptr);
    if (slot.commands) vkFreeCommandBuffers(s.device->vk(), s.device->commandPool(), 1, &slot.commands);
    slot = {};
  }
  s.dropSwapchain();
  s.device = nullptr;
  s.renderer = nullptr;
}

bool SdlHost::canUseWorker() const {
  // On SDL's own connection the driver would read our input, and one SDL has no descriptor for is only looked at now and then.
  return impl_->waiting->kind != DisplayWait::Kind::POLLED && !impl_->xcb->shared;
}

// The driver may still be using the window, so it cannot be destroyed. Hiding it also withdraws what SDL has exported of it
// (xdg-foreign): mutter 46.2 uses freed memory, and may take the session with it, when a client ends without.
void SdlHost::leaveBehind() {
  SDL_HideWindow(impl_->window);
  if (impl_->waiting->kind != DisplayWait::Kind::WAYLAND) return;
  if (auto roundtrip = loaded<int (*)(void *)>("libwayland-client.so.0", "wl_display_roundtrip")) roundtrip(impl_->waiting->display);
}

SdlHost::~SdlHost() {
  endFrames();
  // The surface goes with the device, and the window after it.
  impl_.reset();
}

std::unique_ptr<SdlHost> SdlHost::create(const std::string & title, std::string * error, bool allow_cpu) {
  // The program decides what a signal does: SDL's handler would only post an event nobody is woken for.
  SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
  // Composed text is drawn in the field; the input method keeps its list of choices.
  SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "composition");
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
    if (error) *error = std::string("SDL cannot start its video: ") + SDL_GetError();
    return nullptr;
  }
  std::unique_ptr<SdlHost> host(new SdlHost);
  Impl & s = *host->impl_;
  s.sdl = std::make_shared<Sdl>();
  // Before the window, so that a machine that cannot run the renderer is never shown one.
  s.sdl->vulkan = SDL_Vulkan_LoadLibrary(nullptr);
  uint32_t count = 0;
  const char * const * names = s.sdl->vulkan ? SDL_Vulkan_GetInstanceExtensions(&count) : nullptr;
  if (!names) {
    if (error) *error = std::string("SDL has no Vulkan surface for this display: ") + SDL_GetError();
    return nullptr;
  }
  for (uint32_t i = 0; i < count; i++) s.provider.instance_extensions.emplace_back(names[i]);
  const char * video = SDL_GetCurrentVideoDriver();
  // For XcbSurface; SDL itself may be content with Xlib's.
  const std::string xcb_surface = "VK_KHR_xcb_surface";
  auto & extensions = s.provider.instance_extensions;
  if (video && std::string_view(video) == "x11" && std::find(extensions.begin(), extensions.end(), xcb_surface) == extensions.end() && instanceHas(xcb_surface.c_str()))
    extensions.push_back(xcb_surface);
  s.provider.instance = Instance::create(s.provider.instance_extensions, error);
  if (!s.provider.instance || !s.provider.instance->hasDevice(allow_cpu, error)) return nullptr;
  s.window = SDL_CreateWindow(title.c_str(), kStartCols * kCellW + 2 * kMargin, kStartRows * kCellH + 2 * kMargin,
                              SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  s.sdl->window = s.window;
  if (!s.window) {
    if (error) *error = std::string("SDL cannot open a window: ") + SDL_GetError();
    return nullptr;
  }
  s.hdr_preview = hdrPreviewRequested();
  s.measure();
  s.waiting.emplace(s.window);
  s.news.any = true;
  s.handOver();
  s.input_method = dbusInputMethod();
  SDL_Window * window = s.window;
  std::shared_ptr<Sdl> keep = s.sdl;
  const bool x11 = s.waiting->kind == DisplayWait::Kind::X11;
  s.provider.create = [window, x11, xcb = s.xcb](VkInstance instance, std::string * why) -> VkSurfaceKHR {
    VkSurfaceKHR surface = x11 ? xcb->create(instance, window) : VK_NULL_HANDLE;
    if (surface) return surface;
    xcb->shared = x11;
    if (!SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface)) {
      if (why) *why = std::string("SDL cannot make a Vulkan surface: ") + SDL_GetError();
      return VK_NULL_HANDLE;
    }
    return surface;
  };
  s.provider.destroy = [keep, xcb = s.xcb](VkInstance instance, VkSurfaceKHR surface) { SDL_Vulkan_DestroySurface(instance, surface, nullptr); };
  return host;
}

bool SdlHost::probeOutput(const Device & device, std::ostream & out, std::string * error) const {
  SDL_PumpEvents();
  VkSurfaceCapabilitiesKHR caps{};
  const VkResult r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device.physical(), device.surface(), &caps);
  if (r != VK_SUCCESS) {
    if (error) *error = failure("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", r);
    return false;
  }
  OutputSupport support;
  if (queryOutputSupport(device, caps.supportedUsageFlags, support, error) != VK_SUCCESS) return false;
  const HdrObservation hdr = observeHdr(impl_->window, impl_->hdr_preview);
  const char * driver = SDL_GetCurrentVideoDriver();
  out << "SDL " << SDL_GetVersion() << ", video driver " << (driver ? driver : "unknown") << '\n'
      << "device: " << device.info().name << ", extended colour spaces enabled: " << support.extended_colorspaces << '\n'
      << "HDR metadata advertised: " << device.info().hdr_metadata << '\n'
      << "window HDR: " << hdr.enabled << ", SDR white scale: " << hdr.white_scale << ", headroom: " << hdr.headroom << '\n'
      << "surface usage: " << support.surface_usage << ", SDR source features: " << support.sdr_source_features << '\n';
  for (const SurfacePair & pair : support.pairs)
    out << "format " << static_cast<int>(pair.format.format) << ", colour space " << static_cast<int>(pair.format.colorSpace) << ", features " << pair.features << '\n';
  auto printChoice = [&](const char * label, const OutputChoice & choice) {
    out << label << ": ";
    if (choice.profile)
      out << (choice.profile->encoding == OutputEncoding::HDR10_PQ ? "HDR10" : "SDR") << " (format "
          << static_cast<int>(choice.profile->surface_format.format) << ", colour space " << static_cast<int>(choice.profile->surface_format.colorSpace) << ") ";
    out << choice.reason << '\n';
  };
  const OutputChoice active = chooseOutput(support, hdr, impl_->hdr_preview);
  printChoice("selected", active);
  if (impl_->device) {
    if (impl_->output.installed()) printChoice("installed", {impl_->output.installed(), impl_->output_notice});
    else out << "installed: none\n";
  }
  // A diagnostic only: a PQ source white must be verified before presentation.
  HdrObservation candidate = hdr;
  candidate.pq_reference_white_nits = 203;
  printChoice("candidate IF PQ reference white is verified as 203 nits", chooseOutput(support, candidate, true));
  if (!active.profile && error) *error = active.reason;
  return active.profile.has_value();
}

HostMetrics SdlHost::metrics() const { return impl_->m; }

HostMetrics SdlHost::frameMetrics() const { return impl_->seen.metrics; }

double SdlHost::refreshHz() const { return impl_->seen.refresh_hz; }

bool SdlHost::waitsForDisplay() const { return impl_->frame_callback && impl_->frame_callback->outstanding(); }

bool SdlHost::hasWindowNews() const {
  std::lock_guard<std::mutex> lock(impl_->handover.mutex);
  return impl_->handover.news.any;
}

std::string SdlHost::windowSystem() const {
  const char * driver = SDL_GetCurrentVideoDriver();
  return driver ? driver : "";
}

double SdlHost::Impl::displayHz() const {
  const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
  const SDL_DisplayMode * mode = display ? SDL_GetCurrentDisplayMode(display) : nullptr;
  if (!mode) return 0;
  if (mode->refresh_rate_numerator > 0 && mode->refresh_rate_denominator > 0)
    return static_cast<double>(mode->refresh_rate_numerator) / mode->refresh_rate_denominator;
  return mode->refresh_rate > 0 ? mode->refresh_rate : 0;
}

namespace {

// VK_GOOGLE_display_timing uses CLOCK_MONOTONIC on Linux. Translate
// relative to a nearby steady_clock sample, not by assuming equal epochs.
uint64_t monotonicNs() {
  timespec ts{};
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
  return static_cast<uint64_t>(ts.tv_sec) * 1'000'000'000 + static_cast<uint64_t>(ts.tv_nsec);
}

}  // namespace

std::optional<Host::PresentationTiming> SdlHost::presentationTiming() {
  Impl & s = *impl_;
  if (!s.device || !s.device->hasDisplayTiming() || !s.swapchain ||
      !s.latest_present_id || s.latest_present_id == s.observed_present_id) return std::nullopt;
  uint32_t count = 0;
  if (vkGetPastPresentationTimingGOOGLE(s.device->vk(), s.swapchain, &count, nullptr) != VK_SUCCESS || !count) return std::nullopt;
  std::vector<VkPastPresentationTimingGOOGLE> timings(count);
  const VkResult result = vkGetPastPresentationTimingGOOGLE(s.device->vk(), s.swapchain, &count, timings.data());
  if (result != VK_SUCCESS && result != VK_INCOMPLETE) return std::nullopt;
  for (uint32_t i = 0; i < count; ++i) {
    const auto & timing = timings[i];
    if (timing.presentID != s.latest_present_id || !timing.actualPresentTime) continue;
    s.observed_present_id = timing.presentID;
    VkRefreshCycleDurationGOOGLE duration{};
    if (vkGetRefreshCycleDurationGOOGLE(s.device->vk(), s.swapchain, &duration) != VK_SUCCESS ||
        !duration.refreshDuration || duration.refreshDuration > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
      return std::nullopt;
    const auto now = std::chrono::steady_clock::now();
    const uint64_t ns = monotonicNs();
    if (!ns || ns < timing.actualPresentTime || ns - timing.actualPresentTime > 5'000'000'000ULL) return std::nullopt;
    const auto ago = std::chrono::nanoseconds(static_cast<int64_t>(ns - timing.actualPresentTime));
    return PresentationTiming{now - ago, std::chrono::nanoseconds(static_cast<int64_t>(duration.refreshDuration))};
  }
  return std::nullopt;
}

void SdlHost::setPresentationTarget(std::optional<std::chrono::steady_clock::time_point> target) {
  impl_->presentation_target = target;
}

const SurfaceProvider * SdlHost::surface() const { return &impl_->provider; }

bool SdlHost::attach(Device & device, Renderer & renderer, bool on_worker, std::string * error) {
  impl_->device = &device;
  impl_->takeOver();
  if (on_worker) impl_->frame_callback = FrameCallback::create(impl_->window);
  impl_->renderer = &renderer;
  for (Impl::Slot & slot : impl_->slots) {
    VkSemaphoreCreateInfo semaphore{};
    semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    // Signalled at the start: a slot never used has nothing to wait for.
    VkFenceCreateInfo fence{};
    fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    VkCommandBufferAllocateInfo commands{};
    commands.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    commands.commandPool = device.commandPool();
    commands.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    commands.commandBufferCount = 1;
    VkResult r = vkCreateSemaphore(device.vk(), &semaphore, nullptr, &slot.acquired);
    if (r == VK_SUCCESS) r = vkCreateFence(device.vk(), &fence, nullptr, &slot.done);
    if (r == VK_SUCCESS) r = vkAllocateCommandBuffers(device.vk(), &commands, &slot.commands);
    if (r != VK_SUCCESS) {
      if (error) *error = failure("creating a frame's synchronisation", r);
      return false;
    }
  }
  // The window has to be able to show a frame before the program is up on it, not when the first one is drawn. A
  // window with no pixels yet (minimised) is a state that passes.
  std::string why;
  const auto status = impl_->makeSwapchain(&why);
  if (status == OutputReady::FAILED || status == OutputReady::LOST) {
    if (error) *error = "the window cannot show frames: " + why;
    return false;
  }
  return true;
}

std::optional<HdrInfo> SdlHost::hdr() const { return impl_->output.hdr(); }

bool SdlHost::takeOutputChanged() { return impl_->output.takeChanged(); }

Host::OutputReady SdlHost::updateOutput(std::string * error) {
  Impl & s = *impl_;
  s.takeOver();
  if (!s.recheck_output) return OutputReady::READY;
  const auto previous = s.output.installed();
  const VkExtent2D old_extent = s.extent;
  const bool was_dirty = s.dirty;
  const auto result = s.makeSwapchain(error);
  if (result == OutputReady::READY &&
      (was_dirty || previous != s.output.installed() || old_extent.width != s.extent.width || old_extent.height != s.extent.height))
    s.repaint = true;
  return result;
}

void SdlHost::setMouseCursors(const std::vector<CursorArea> & areas) {
  impl_->cursor_areas = areas;
  impl_->updateCursor();
}

SdlHost::Faults & SdlHost::faults() { return impl_->faults; }

size_t SdlHost::presentCount() const { return impl_->presented; }

MouseCursor SdlHost::shownCursor() const { return impl_->shown_cursor; }

void SdlHost::setClipboardText(const std::string & text) {
  if (!text.empty()) SDL_SetClipboardText(text.c_str());
}

void SdlHost::releaseCapsLock() {
  const auto & connection = impl_->waiting;
  if (!connection || !connection->lock_modifiers || !connection->flush) return;
  // XkbUseCoreKbd and LockMask from the X11 protocol. As in DisplayWait,
  // keep Xlib optional and leave SDL in charge of reading its connection.
  constexpr unsigned core_keyboard = 0x0100, lock_mask = 1u << 1;
  if (connection->lock_modifiers(connection->display, core_keyboard, lock_mask, 0)) {
    connection->flush(connection->display);
    SDL_SetModState(SDL_Keymod(SDL_GetModState() & ~SDL_KMOD_CAPS));
  }
}

void SdlHost::clearComposition() {
  Impl & s = *impl_;
  s.composing = false;
  if (!s.text_input) return;
  SDL_ClearComposition(s.window);
  // That does nothing on X11 and Wayland, where turning text input off and on resets the input method.
  SDL_StopTextInput(s.window);
  s.text_input = SDL_StartTextInput(s.window);
}

bool SdlHost::setFullscreen(bool on) { return SDL_SetWindowFullscreen(impl_->window, on); }

bool SdlHost::fullscreen() const { return (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_FULLSCREEN) != 0; }

void SdlHost::setTextCursor(bool visible, int row, int col) {
  Impl & s = *impl_;
  if (visible != s.text_input) {
    // Refused by a Wayland compositor with no text input of its own: the keys are then taken as keys.
    s.text_input = visible && SDL_StartTextInput(s.window);
    if (!visible) {
      SDL_StopTextInput(s.window);
      s.composing = false;
    }
  }
  if (!visible) return;
  // An input method's windows go by the cursor, in the window's points.
  const float d = static_cast<float>(s.density);
  const SDL_Rect area{static_cast<int>(static_cast<float>(s.origin.x + col * s.m.cell_w) / d), static_cast<int>(static_cast<float>(s.origin.y + row * s.m.cell_h) / d),
                      static_cast<int>(static_cast<float>(s.m.cell_w) / d), static_cast<int>(static_cast<float>(s.m.cell_h) / d)};
  SDL_SetTextInputArea(s.window, &area, 0);
}

std::optional<EventSource::TimePoint> SdlHost::prepareWait(std::vector<Wait> & waits) {
  using namespace std::chrono_literals;
  using Kind = DisplayWait::Kind;
  Impl & s = *impl_;
  const auto now = std::chrono::steady_clock::now();
  if (s.settle_at && now >= *s.settle_at) s.settle_at.reset();
  // Everything the connection holds is taken in before anything is waited for.
  SDL_PumpEvents();
  if (SDL_HasEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST)) return EventSource::TimePoint{};
  if (s.waiting->kind == Kind::POLLED || s.xcb->shared) return now + 8ms;
  if (s.waiting->kind == Kind::X11) {
    if (s.waiting->flush) s.waiting->flush(s.waiting->display);  // what the pump asked for after its last look
    waits.push_back({s.waiting->fd});
  } else {
    // Another thread has just read events of ours: round again, to have SDL take them.
    if (auto read = PreparedRead::begin(*s.waiting)) s.reading.emplace(std::move(*read));
    else return EventSource::TimePoint{};
    const bool full = s.waiting->flush(s.waiting->display) < 0 && errno == EAGAIN;
    waits.push_back({s.waiting->fd, full ? Ready::READ | Ready::WRITE : Ready::READ});
    if (repeatingKeyHeld()) return now + 10ms;
  }
  // An input method answers a key with its text by a message of its own, which nothing here can wait for.
  if (s.text_input && s.input_method) return now + (s.settle_at ? 8ms : 200ms);
  return s.settle_at;
}

bool SdlHost::checkWait(std::span<const Wait> waits) {
  Impl & s = *impl_;
  const bool arrived = !waits.empty() && any(waits[0].ready);
  if (s.reading) {
    if (any(waits[0].ready & (Ready::READ | Ready::HANGUP | Ready::FAILED))) s.reading->read();
    s.reading.reset();
  }
  if (arrived) {
    SDL_PumpEvents();
    if (s.waiting->kind == DisplayWait::Kind::X11 || s.input_method) s.settle_at = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
  }
  return SDL_HasEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

void SdlHost::cancelWait() { impl_->reading.reset(); }

std::vector<BackendEvent> SdlHost::poll() {
  std::vector<SDL_Event> raw;
  SDL_Event event;
  while (SDL_PollEvent(&event)) raw.push_back(event);
  const auto now = std::chrono::steady_clock::now();
  const Uint64 ticks = SDL_GetTicksNS();
  for (size_t i = 0; i < raw.size(); i++) {
    const SDL_Event & e = raw[i];
    const Uint64 at = e.common.timestamp;
    impl_->event_time = at && at < ticks ? now - std::chrono::nanoseconds(ticks - at) : now;
    if (e.type == SDL_EVENT_KEY_DOWN && impl_->makesText(e.key)) {
      // The text of a key comes right behind it.
      const bool followed = i + 1 < raw.size() && raw[i + 1].type == SDL_EVENT_TEXT_INPUT;
      impl_->textKey(e.key, followed ? raw[i + 1].text.text : nullptr);
      if (followed) i++;
    } else if (e.type == SDL_EVENT_TEXT_EDITING) {
      impl_->composing = e.edit.text && *e.edit.text;
      impl_->push(BackendEvent::makeComposition(impl_->composing ? e.edit.text : "", e.edit.start, e.edit.length));
    } else if (e.type == SDL_EVENT_TEXT_INPUT) {
      impl_->commit(e.text.text);
    } else {
      impl_->translate(e);
    }
  }
  std::vector<BackendEvent> out(impl_->queue.begin(), impl_->queue.end());
  impl_->queue.clear();
  impl_->handOver();
  return out;
}

Host::Shown SdlHost::show(Renderer & renderer, Image & scene, std::string * error, bool * retry) {
  Impl & s = *impl_;
  if (s.faults.in_show) s.faults.in_show();
  Impl::Slot & slot = s.slots[s.next_slot];
  // The slot's last frame has to be over before its picture is drawn again.
  const VkResult waited = vkWaitForFences(s.device->vk(), 1, &slot.done, VK_TRUE, UINT64_MAX);
  if (waited != VK_SUCCESS) {
    if (error) *error = failure("vkWaitForFences", waited);
    if (waited == VK_ERROR_DEVICE_LOST) s.publishOutput(std::nullopt);
    return waited == VK_ERROR_DEVICE_LOST ? Shown::LOST : Shown::FAILED;
  }

  bool shown = false;
  for (int attempt = 0; attempt < Impl::kAcquireAttempts; attempt++) {
    s.takeOver();
    if (s.dirty || s.recheck_output) {
      const OutputReady made = s.makeSwapchain(error);
      if (made == OutputReady::FAILED) return Shown::FAILED;
      if (made == OutputReady::LOST) return Shown::LOST;
      if (made == OutputReady::SKIPPED) return Shown::SKIPPED;
    }
    const OutputProfile & profile = *s.output.installed();
    const bool native_hdr = profile.encoding == OutputEncoding::HDR10_PQ;
    const VkFormat format = native_hdr ? profile.surface_format.format : VK_FORMAT_R8G8B8A8_UNORM;
    const uint32_t width = native_hdr ? s.extent.width : scene.width();
    const uint32_t height = native_hdr ? s.extent.height : scene.height();
    if (!slot.encoded || slot.encoded.format() != format || slot.encoded.width() != width || slot.encoded.height() != height) {
      slot.encoded = native_hdr ? renderer.makeHdr10Target(width, height, error) : renderer.makeSdrTarget(scene, error);
      if (!slot.encoded) return Shown::FAILED;
    }
    if (!(native_hdr ? renderer.checkHdr10(scene, slot.encoded, profile.reference_white_nits, profile.headroom, error)
                     : renderer.checkSdr(scene, slot.encoded, error)))
      return Shown::FAILED;
    uint32_t index = 0;
    VkResult r;
    if (s.faults.out_of_date > 0) {
      s.faults.out_of_date--;
      r = VK_ERROR_OUT_OF_DATE_KHR;
    } else {
      r = vkAcquireNextImageKHR(s.device->vk(), s.swapchain, UINT64_MAX, slot.acquired, VK_NULL_HANDLE, &index);
    }
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
      s.dirty = true;
      continue;
    }
    if (r == VK_ERROR_SURFACE_LOST_KHR || r == VK_ERROR_DEVICE_LOST) {
      if (error) *error = failure("vkAcquireNextImageKHR", r);
      s.publishOutput(std::nullopt);
      return Shown::LOST;
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
      if (error) *error = failure("vkAcquireNextImageKHR", r);
      return Shown::FAILED;
    }
    if (r == VK_SUBOPTIMAL_KHR) s.dirty = true;
    const VkImage target = s.swap_images[index];
    // The scene lies at its origin, cut where the window has no room for it.
    const uint32_t x = std::min(static_cast<uint32_t>(s.seen.origin.x), s.extent.width);
    const uint32_t y = std::min(static_cast<uint32_t>(s.seen.origin.y), s.extent.height);
    const uint32_t w = std::min(s.extent.width - x, scene.width()), h = std::min(s.extent.height - y, scene.height());
    const Color bg = s.seen.metrics.default_bg;
    VkCommandBuffer commands = slot.commands;
    vkResetCommandBuffer(commands, 0);
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(commands, &begin);
    auto barrier = [&](VkImageLayout from, VkImageLayout to, VkAccessFlags2 access) {
      VkImageMemoryBarrier2 b{};
      b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
      b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
      b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
      b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
      b.dstAccessMask = access;
      b.oldLayout = from;
      b.newLayout = to;
      b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      b.image = target;
      b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      VkDependencyInfo dep{};
      dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
      dep.imageMemoryBarrierCount = 1;
      dep.pImageMemoryBarriers = &b;
      vkCmdPipelineBarrier2(commands, &dep);
    };
    const VkImageLayout scene_layout = scene.layout();  // put back if the commands never run
    if (native_hdr) renderer.recordHdr10(commands, s.next_slot, scene, slot.encoded, profile.reference_white_nits, profile.headroom, bg, s.seen.origin);
    else renderer.recordSdr(commands, s.next_slot, scene, slot.encoded);
    slot.encoded.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    barrier(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    if (native_hdr) {
      // The packed PQ image already includes the margins. Copy exactly the
      // bits of the negotiated format, with no transfer or gamut conversion.
      VkImageCopy copy{};
      copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      copy.dstSubresource = copy.srcSubresource;
      copy.extent = {s.extent.width, s.extent.height, 1};
      vkCmdCopyImage(commands, slot.encoded.vk(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target,
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    } else {
      // What the scene does not reach (the margins round the cells) is the background.
      const auto srgb = bg.toSrgb8();
      VkClearColorValue clear;
      clear.float32[0] = static_cast<float>(srgb[0]) / 255.0f;
      clear.float32[1] = static_cast<float>(srgb[1]) / 255.0f;
      clear.float32[2] = static_cast<float>(srgb[2]) / 255.0f;
      clear.float32[3] = 1.0f;
      const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      vkCmdClearColorImage(commands, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clear, 1, &range);
      // The blit writes what the clear did.
      barrier(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_2_TRANSFER_WRITE_BIT);
      VkImageBlit blit{};
      blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      blit.dstSubresource = blit.srcSubresource;
      blit.srcOffsets[1] = {static_cast<int32_t>(w), static_cast<int32_t>(h), 1};
      blit.dstOffsets[0] = {static_cast<int32_t>(x), static_cast<int32_t>(y), 0};
      blit.dstOffsets[1] = {static_cast<int32_t>(x + w), static_cast<int32_t>(y + h), 1};
      if (w && h)
        vkCmdBlitImage(commands, slot.encoded.vk(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
    }
    barrier(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, 0);
    if (const VkResult ended = vkEndCommandBuffer(commands); ended != VK_SUCCESS) {
      if (error) *error = failure("vkEndCommandBuffer", ended);
      scene.restoreLayout(scene_layout);
      const bool recovered = s.recoverSlot(slot);
      s.dirty = true;
      slot.encoded = Image();
      if (!recovered) s.publishOutput(std::nullopt);
      return recovered ? Shown::FAILED : Shown::LOST;
    }

    // The copy waits for the image the screen has let go of, and the present for the copy; nothing here waits for
    // the GPU.
    VkSemaphoreSubmitInfo wait{};
    wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    wait.semaphore = slot.acquired;
    wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkSemaphoreSubmitInfo signal{};
    signal.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signal.semaphore = s.finished[index];
    signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkCommandBufferSubmitInfo command{};
    command.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    command.commandBuffer = commands;
    VkSubmitInfo2 submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit.waitSemaphoreInfoCount = 1;
    submit.pWaitSemaphoreInfos = &wait;
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &command;
    submit.signalSemaphoreInfoCount = 1;
    submit.pSignalSemaphoreInfos = &signal;
    vkResetFences(s.device->vk(), 1, &slot.done);
    r = s.faults.submit != VK_SUCCESS ? std::exchange(s.faults.submit, VK_SUCCESS) : vkQueueSubmit2(s.device->queue(), 1, &submit, slot.done);
    if (r != VK_SUCCESS) {
      if (error) *error = failure("vkQueueSubmit2", r);
      scene.restoreLayout(scene_layout);
      // The acquire's image and signal are the slot's still: take the signal back, and let the swap chain go with
      // the image.
      const bool recovered = s.recoverSlot(slot);
      s.dirty = true;
      slot.encoded = Image();  // the layout it was recorded in never happened
      if (!recovered || r == VK_ERROR_DEVICE_LOST) s.publishOutput(std::nullopt);
      return recovered && r != VK_ERROR_DEVICE_LOST ? Shown::FAILED : Shown::LOST;
    }
    VkPresentInfoKHR present{};
    present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &s.finished[index];
    present.swapchainCount = 1;
    present.pSwapchains = &s.swapchain;
    present.pImageIndices = &index;
    // Frame dispatch is paced separately. Rendering and image acquisition can
    // take different amounts of time, so enforce the physical bound again
    // here, after preparation, for every actual queue-present call.
    const auto cadence = graphicalCadence(refreshHz(), RefreshSource::MODE);
    const auto period = cadence.refresh_hz
        ? std::chrono::ceil<std::chrono::steady_clock::duration>(std::chrono::duration<double>(1.0 / *cadence.refresh_hz))
        : cadence.fallback_interval;
    if (s.last_present_call) {
      const auto due = *s.last_present_call + period;
      while (std::chrono::steady_clock::now() < due) std::this_thread::sleep_until(due);
    }
    // When the driver exposes native timing, tag all frames for actual
    // presentation feedback. A future target is only an earliest bound
    // within the selected physical period; urgent and retry frames have 0.
    VkPresentTimeGOOGLE timing{};
    VkPresentTimesInfoGOOGLE times{};
    if (s.device->hasDisplayTiming()) {
      timing.presentID = s.next_present_id++;
      if (s.next_present_id == 0) s.next_present_id = 1;
      if (s.presentation_target) {
        const auto now = std::chrono::steady_clock::now();
        if (*s.presentation_target > now) {
          const uint64_t ns = monotonicNs();
          const auto delay = std::chrono::duration_cast<std::chrono::nanoseconds>(*s.presentation_target - now).count();
          if (ns && delay > 0) timing.desiredPresentTime = ns + static_cast<uint64_t>(delay);
        }
      }
      times.sType = VK_STRUCTURE_TYPE_PRESENT_TIMES_INFO_GOOGLE;
      times.swapchainCount = 1;
      times.pTimes = &timing;
      present.pNext = &times;
    }
    s.last_present_call = std::chrono::steady_clock::now();
    if (s.frame_callback) s.frame_callback->ask();
    r = vkQueuePresentKHR(s.device->queue(), &present);
    if (s.frame_callback && r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) s.frame_callback->forget();  // nothing was committed
    // Let the real present consume the semaphore before simulating a status.
    if (r == VK_SUCCESS && s.faults.present != VK_SUCCESS) r = std::exchange(s.faults.present, VK_SUCCESS);
    if (s.device->hasDisplayTiming() && (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR))
      s.latest_present_id = timing.presentID;
    s.next_slot = (s.next_slot + 1) % Impl::kSlots;
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) {
      s.dirty = true;
    } else if (r != VK_SUCCESS) {
      // The present may or may not have taken the semaphore: a new swap chain starts with new ones.
      s.dirty = true;
      if (error) *error = failure("vkQueuePresentKHR", r);
      if (r == VK_ERROR_SURFACE_LOST_KHR || r == VK_ERROR_DEVICE_LOST) {
        s.publishOutput(std::nullopt);
        return Shown::LOST;
      }
      return Shown::FAILED;
    }
    if (r == VK_ERROR_OUT_OF_DATE_KHR) break;
    shown = true;
    s.presented++;
    break;
  }
  if (shown) return Shown::SHOWN;
  // Out of date every time it was asked: another frame's try, a few times.
  if (retry) *retry = true;
  return Shown::SKIPPED;
}

bool SdlHost::takeRepaint() {
  const bool was = std::exchange(impl_->repaint, false);
  // The window may be back from where the compositor asks for nothing.
  if (was && impl_->frame_callback) impl_->frame_callback->forget();
  return was;
}

}  // namespace cellui::vulkan

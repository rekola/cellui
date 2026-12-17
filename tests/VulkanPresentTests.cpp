#include "TestFramework.h"
#include "VulkanFixtureSkip.h"

#include "Backend.h"
#include "SdlHost.h"

#include <SDL3/SDL.h>

// Xlib's macros (Button1, KeyPress, ...) are why this has a file of its own.
#if defined(__linux__) && __has_include(<X11/Xlib.h>)
#include <X11/Xlib.h>
#include <dlfcn.h>

#include <cstdlib>
#include <cstring>

using cellui::CellBuffer;
using cellui::Color;
using namespace cellui::vulkan;

namespace {

struct TestWindow {
  std::unique_ptr<Backend> backend;
  TestWindow() {
    std::string error;
    auto host = SdlHost::create("cellui present test", &error);
    if (!host) {
      vulkanFixtureUnavailable("no window", error.c_str());
      return;
    }
    backend = Backend::create(std::move(host), true, &error);
    if (!backend) vulkanFixtureUnavailable("no Vulkan device for the window", error.c_str());
  }
  explicit operator bool() const { return backend != nullptr; }
};

}  // namespace
namespace {

// The window's own pixels as the X server holds them (RGB, row 0 first): what the display shows, read the way no
// picture of the screen tool does for a window that has its own colour map.
struct XCapture {
  void * lib = nullptr;
  Display * display = nullptr;
  ::Window window = 0;
  decltype(&XGetImage) get_image = nullptr;
  bool ok() const { return display && window && get_image; }
  XCapture() {
    lib = dlopen("libX11.so.6", RTLD_NOW);
    if (!lib) return;
    get_image = reinterpret_cast<decltype(&XGetImage)>(dlsym(lib, "XGetImage"));
    int n = 0;
    SDL_Window ** windows = SDL_GetWindows(&n);
    if (n) {
      const SDL_PropertiesID props = SDL_GetWindowProperties(windows[0]);
      display = static_cast<Display *>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr));
      window = static_cast<::Window>(SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
    }
    SDL_free(windows);
  }
  ~XCapture() {
    if (lib) dlclose(lib);
  }
  // Pixel (x, y) as 0xRRGGBB, or -1.
  struct Shot {
    XImage * image = nullptr;
    XCapture * owner = nullptr;
    ~Shot() {
      if (image) image->f.destroy_image(image);
    }
    long at(int x, int y) const {
      if (!image || image->bits_per_pixel != 32 || image->red_mask != 0xff0000 || image->green_mask != 0xff00 || image->blue_mask != 0xff) return -1;
      uint32_t p;
      std::memcpy(&p, image->data + static_cast<size_t>(y) * static_cast<size_t>(image->bytes_per_line) + static_cast<size_t>(x) * 4, 4);
      return static_cast<long>(p & 0xffffff);
    }
  };
  Shot grab(int width, int height) {
    Shot shot;
    shot.owner = this;
    shot.image = get_image(display, window, 0, 0, static_cast<unsigned>(width), static_cast<unsigned>(height), AllPlanes, ZPixmap);
    return shot;
  }
};

}  // namespace

// What reaches the display, read back from the X server: every cell a colour of its own and none the mirror of
// another, so a shifted, mirrored or colour-swapped picture cannot pass.
TEST(sdl_window_presents_the_scene_to_the_display_cell_by_cell) {
  TestWindow w;
  if (!w) return;
  XCapture x;
  if (!x.ok()) {
    vulkanFixtureUnavailable("the window is not on an X server this test can read", "no Xlib or a window of another system");
    return;
  }
  for (int i = 0; i < 10; i++) {
    SDL_Delay(20);
    w.backend->poll();  // whatever the window does as it comes up
  }
  const int rows = w.backend->rows(), cols = w.backend->cols();
  const int cw = w.backend->display().cell_px_width, ch = w.backend->display().cell_px_height;
  CellBuffer frame(rows, cols);
  auto colour = [](int r, int c) { return Color(static_cast<uint8_t>(10 + r * 29 % 230), static_cast<uint8_t>(20 + c * 17 % 220), static_cast<uint8_t>(((r * 7 + c * 13) % 5) * 50 + 5)); };
  for (int r = 0; r < rows; r++) {
    for (int c = 0; c < cols; c++) {
      CellBuffer::Cell cell;
      cell.text = " ";
      cell.bg = colour(r, c);
      frame.put(r, c, cell);
    }
  }
  int wrong = 0, first_r = -1, first_c = -1;
  long first_got = 0, first_want = 0;
  for (int attempt = 0; attempt < 100; attempt++) {
    w.backend->present(frame);
    CHECK(w.backend->lastError().empty());
    SDL_Delay(20);
    XCapture::Shot shot = x.grab(cols * cw, rows * ch);
    if (!shot.image) continue;
    wrong = 0;
    for (int r = 0; r < rows; r++) {
      for (int c = 0; c < cols; c++) {
        const auto want = colour(r, c).toSrgb8();
        const long got = shot.at(c * cw + cw / 2, r * ch + ch / 2);
        const long expected = (want[0] << 16) | (want[1] << 8) | want[2];
        // The output stage may be one level off in a channel; a shifted or swapped picture is far more.
        auto near = [&](int shift) { return std::abs(static_cast<int>((got >> shift) & 0xff) - static_cast<int>((expected >> shift) & 0xff)) <= 1; };
        if (got < 0 || !near(16) || !near(8) || !near(0)) {
          if (!wrong) {
            first_r = r;
            first_c = c;
            first_got = got;
            first_want = expected;
          }
          wrong++;
        }
      }
    }
    if (!wrong) break;
  }
  if (wrong) std::printf("  %d of %d cells differ; first (%d, %d): got %06lx, want %06lx\n", wrong, rows * cols, first_r, first_c, first_got, first_want);
  CHECK(wrong == 0);
}
#else

TEST(sdl_window_presents_the_scene_to_the_display_cell_by_cell) {
  vulkanFixtureUnavailable("reading the display back", "this system has no Xlib to do it with");
}

#endif

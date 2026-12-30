#include <cellui/vulkan/Context.h>

#include <cstdio>
#include <cstring>

#ifdef CELLUI_HAS_SDL
#include "vulkan/SdlHost.h"
#include <iostream>
#endif

// Prints what Vulkan offers on this machine, so a renderer's choices can be
// checked on real hardware.
int main(int argc, char ** argv) {
  if (argc > 1) {
    if (argc != 2 || std::strcmp(argv[1], "--window") != 0) {
      std::fprintf(stderr, "usage: cellui_vulkan_probe [--window]\n");
      return 2;
    }
#ifdef CELLUI_HAS_SDL
    std::string error;
    using namespace cellui::vulkan;
    // The host and its swapchain must go before the renderer and device.
    std::unique_ptr<Device> device;
    std::unique_ptr<Renderer> renderer;
    auto host = SdlHost::create("Vulkan output probe", &error);
    if (host) {
      device = Device::create(true, &error, host->surface());
      if (device) {
        renderer = Renderer::create(*device, &error);
        if (renderer) {
          const bool attached = host->attach(*device, *renderer, false, &error);
          std::string report_error;
          const bool reported = host->probeOutput(*device, std::cout, &report_error);
          if (attached && reported) return 0;
          if (error.empty()) error = report_error;
        }
      }
    }
    std::fprintf(stderr, "%s\n", error.c_str());
#else
    std::fprintf(stderr, "SDL window support not built\n");
#endif
    return 1;
  }
  using namespace cellui::vulkan;
  Capabilities caps = query();
  if (!caps.loader) {
    std::printf("no Vulkan: %s\n", caps.error.c_str());
    return 1;
  }
  std::printf("instance %u.%u, swap chain colour spaces: %s\n", caps.instance_version >> 22, (caps.instance_version >> 12) & 0x3ff,
              caps.swapchain_colorspace ? "yes" : "no");
  for (const DeviceInfo & d : caps.devices) {
    std::printf("%s (%s): %s%s%s; dma-buf export %s, HDR metadata %s\n", d.name.c_str(), d.hardware() ? "hardware" : "CPU",
                d.usable ? "usable" : "unusable", d.usable ? "" : ": ", d.reason.c_str(), d.dmabuf_export ? "yes" : "no",
                d.hdr_metadata ? "yes" : "no");
  }
  const DeviceInfo * best = caps.best(false);
  std::printf("would use: %s\n", best ? best->name.c_str() : "none (the terminal or window backend)");
  return 0;
}

#include <cellui/vulkan/Open.h>

#include <cellui/vulkan/Context.h>

#include "Backend.h"

#include <cstdlib>
#ifdef CELLUI_HAS_SDL
#include "SdlHost.h"
#endif

namespace cellui::vulkan {

bool knownBadDriver(const DeviceInfo &) { return false; }

namespace {

std::unique_ptr<cellui::Backend> open(const std::string & title, std::string * error) {
  const Capabilities caps = query();
  if (!caps.loader) {
    if (error) *error = "no Vulkan loader or instance (" + caps.error + ")";
    return nullptr;
  }
  // A software rasteriser is too slow to be what a person gets; CELLUI_VULKAN_ALLOW_CPU lets a test run on one.
  const char * cpu = std::getenv("CELLUI_VULKAN_ALLOW_CPU");
  const bool allow_cpu = cpu && *cpu && *cpu != '0';
  if (!caps.best(allow_cpu)) {
    if (error) {
      const char * wanted = std::getenv("CELLUI_VULKAN_DEVICE");
      *error = "no hardware Vulkan device that can run the renderer";
      if (wanted && *wanted) *error += std::string(" and is named like CELLUI_VULKAN_DEVICE, ") + wanted;
      for (const DeviceInfo & d : caps.devices) *error += "; there is " + d.name;
    }
    return nullptr;
  }
#ifdef CELLUI_HAS_SDL
  std::unique_ptr<SdlHost> host = SdlHost::create(title, error);
  if (!host) return nullptr;
  return Backend::create(std::move(host), allow_cpu, error);
#else
  (void)title;
  if (error) *error = "this build has no window host for the Vulkan backend";
  return nullptr;
#endif
}

}  // namespace

std::unique_ptr<cellui::Backend> openBackend(const std::string & title, std::string * error) {
  std::unique_ptr<cellui::Backend> backend = open(title, error);
  if (!backend && error) *error += " (`--ui window` and `--ui terminal` do not need Vulkan)";
  return backend;
}

}  // namespace cellui::vulkan

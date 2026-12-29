#include <cellui/vulkan/Open.h>

#include "Backend.h"

#include <cstdlib>
#ifdef CELLUI_HAS_SDL
#include "SdlHost.h"
#endif

namespace cellui::vulkan {

namespace {

std::unique_ptr<cellui::Backend> open(const std::string & title, std::string * error) {
  // A software rasteriser is too slow to be what a person gets; CELLUI_VULKAN_ALLOW_CPU lets a test run on one.
  const char * cpu = std::getenv("CELLUI_VULKAN_ALLOW_CPU");
  const bool allow_cpu = cpu && *cpu && *cpu != '0';
#ifdef CELLUI_HAS_SDL
  std::unique_ptr<SdlHost> host = SdlHost::create(title, error, allow_cpu);
  if (!host) return nullptr;
  return Backend::create(std::move(host), allow_cpu, error);
#else
  (void)title;
  (void)allow_cpu;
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

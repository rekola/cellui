#include <cellui/vulkan/Open.h>

#include "Backend.h"

#include <cstdlib>
#include <string_view>
#ifdef CELLUI_HAS_SDL
#include "SdlHost.h"
#endif

namespace cellui::vulkan {

namespace {

std::unique_ptr<cellui::Backend> open(const std::string & title, std::string * error, bool may_use_worker) {
  // A software rasteriser is too slow to be what a person gets; CELLUI_VULKAN_ALLOW_CPU lets a test run on one.
  const char * cpu = std::getenv("CELLUI_VULKAN_ALLOW_CPU");
  const bool allow_cpu = cpu && *cpu && *cpu != '0';
#ifdef CELLUI_HAS_SDL
  std::unique_ptr<SdlHost> host = SdlHost::create(title, error, allow_cpu);
  if (!host) return nullptr;
  // Frames on a thread of their own are for trying until scrolling is on it too: "force" also with a driver not tried yet.
  const char * worker = std::getenv("CELLUI_VULKAN_WORKER");
  const std::string_view asked = worker && may_use_worker ? worker : "";
  const auto frames = asked == "force" ? Backend::Frames::ON_WORKER_ALWAYS : asked == "1" ? Backend::Frames::ON_WORKER : Backend::Frames::WITH_APPLICATION;
  return Backend::create(std::move(host), allow_cpu, error, frames);
#else
  (void)title;
  (void)allow_cpu;
  (void)may_use_worker;
  if (error) *error = "this build has no window host for the Vulkan backend";
  return nullptr;
#endif
}

}  // namespace

std::unique_ptr<cellui::Backend> openBackend(const std::string & title, std::string * error, bool may_use_worker) {
  std::unique_ptr<cellui::Backend> backend = open(title, error, may_use_worker);
  if (!backend && error) *error += " (`--ui window` and `--ui terminal` do not need Vulkan)";
  return backend;
}

}  // namespace cellui::vulkan

#include <cellui/vulkan/Open.h>

#include <cellui/vulkan/Context.h>

namespace cellui::vulkan {

bool knownBadDriver(const DeviceInfo &) { return false; }

std::unique_ptr<cellui::Backend> openBackend(const std::string &, std::string * error) {
  const Capabilities caps = query();
  if (!caps.loader) {
    if (error) *error = "no Vulkan loader or instance (" + caps.error + ")";
    return nullptr;
  }
  if (!caps.best(false)) {
    if (error) *error = "no hardware Vulkan device that can run the renderer";
    return nullptr;
  }
  // The device is there; what shows its frames is not written yet.
  if (error) *error = "this build has no window host for the Vulkan backend yet";
  return nullptr;
}

}  // namespace cellui::vulkan

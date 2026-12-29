#pragma once

#include <cstdlib>
#include <string_view>

namespace cellui::vulkan {

// Diagnosis only: CELLUI_VULKAN_OLD names, separated by commas, the parts of a frame drawn the slower, older way:
// uploads, compare, bloom, cull, output or all of them; nobloom draws no bloom.
inline bool oldPath(std::string_view part) {
  static const char * const set = std::getenv("CELLUI_VULKAN_OLD");
  if (!set) return false;
  for (std::string_view rest = set; !rest.empty();) {
    const size_t comma = rest.find(',');
    const std::string_view one = rest.substr(0, comma);
    if (one == part || (one == "all" && part != "nobloom")) return true;
    if (comma == std::string_view::npos) break;
    rest.remove_prefix(comma + 1);
  }
  return false;
}

}  // namespace cellui::vulkan

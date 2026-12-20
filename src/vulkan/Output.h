#pragma once

#include <volk.h>

#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace cellui::vulkan {

enum class OutputEncoding { SDR, HDR10_PQ, SCRGB_LINEAR };

struct OutputProfile {
  OutputEncoding encoding = OutputEncoding::SDR;
  VkSurfaceFormatKHR surface_format{};
  float reference_white_nits = 0;
  float headroom = 1;
};

struct HdrObservation {
  bool enabled = false;
  float white_scale = 0;  // SDL linear sRGB scale, not nits.
  float headroom = 0;
  // Set only when the host knows how its WSI interprets PQ reference white.
  float pq_reference_white_nits = 0;
};

struct SurfacePair {
  VkSurfaceFormatKHR format;
  VkFormatFeatureFlags features;
};

struct OutputSupport {
  bool extended_colorspaces = false;
  VkImageUsageFlags surface_usage = 0;
  VkFormatFeatureFlags sdr_source_features = 0;
  std::vector<SurfacePair> pairs;
};

struct OutputChoice {
  std::optional<OutputProfile> profile;
  std::string reason;
};

inline bool validPqParameters(float white, float headroom) {
  return std::isfinite(white) && white > 0 && white < 10000 &&
         std::isfinite(headroom) && headroom > 1;
}

inline OutputChoice chooseOutput(const OutputSupport & support, const HdrObservation & hdr, bool allow_hdr) {
  if (!(support.surface_usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) return {{}, "surface cannot be copied into"};
  auto has = [&](VkFormat format, VkColorSpaceKHR space, VkFormatFeatureFlags need) {
    for (const SurfacePair & pair : support.pairs)
      if (pair.format.format == format && pair.format.colorSpace == space && (pair.features & need) == need) return true;
    return false;
  };

  std::string reason;
  if (!allow_hdr) reason = "HDR preview not enabled";
  else if (!support.extended_colorspaces) reason = "extended colour spaces not enabled";
  else if (!hdr.enabled) reason = "window HDR inactive";
  else if (!std::isfinite(hdr.white_scale) || hdr.white_scale <= 0 ||
           !validPqParameters(hdr.pq_reference_white_nits, hdr.headroom)) reason = "HDR white or headroom unknown";
  else {
    constexpr auto format = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    constexpr auto space = VK_COLOR_SPACE_HDR10_ST2084_EXT;
    constexpr VkFormatFeatureFlags need = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT |
                                          VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    if (has(format, space, need))
      return {OutputProfile{OutputEncoding::HDR10_PQ, {format, space}, hdr.pq_reference_white_nits, hdr.headroom}, {}};
    reason = "no usable HDR10 format/colour-space pair";
  }

  if (support.sdr_source_features & VK_FORMAT_FEATURE_BLIT_SRC_BIT) {
    for (VkFormat format : {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM})
      if (has(format, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, VK_FORMAT_FEATURE_BLIT_DST_BIT))
        return {OutputProfile{OutputEncoding::SDR, {format, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}, 0, 1}, reason};
  }
  return {{}, "no usable 8-bit sRGB format (" + reason + ")"};
}

}  // namespace cellui::vulkan

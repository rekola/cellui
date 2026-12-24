#pragma once

#include <volk.h>

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <cellui/DisplayInfo.h>

namespace cellui::vulkan {

enum class OutputEncoding { SDR, HDR10_PQ, SCRGB_LINEAR };

struct OutputProfile {
  OutputEncoding encoding = OutputEncoding::SDR;
  VkSurfaceFormatKHR surface_format{};
  float reference_white_nits = 0;
  float headroom = 1;

  bool sameSurface(const OutputProfile & other) const {
    return surface_format.format == other.surface_format.format && surface_format.colorSpace == other.surface_format.colorSpace;
  }
  bool operator==(const OutputProfile & other) const {
    return encoding == other.encoding && sameSurface(other) && reference_white_nits == other.reference_white_nits && headroom == other.headroom;
  }
};

struct HdrObservation {
  bool enabled = false;
  float white_scale = 0;  // SDL linear sRGB scale, not nits.
  float headroom = 0;
  // Verified WSI source white, or the explicitly enabled preview convention.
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

// Only explicit negotiation errors may reject HDR. Allocation, submission and
// device/surface failures must keep their ordinary failure handling.
inline bool hdrNegotiationRejected(VkResult result) {
  return result == VK_ERROR_FORMAT_NOT_SUPPORTED || result == VK_ERROR_INITIALIZATION_FAILED;
}

// A requested profile is not active until the host has installed its resources.
class OutputState {
 public:
  OutputChoice select(const OutputSupport & support, const HdrObservation & hdr, bool allow_hdr, uint32_t display) {
    auto choice = chooseOutput(support, hdr, allow_hdr);
    if (!choice.profile || choice.profile->encoding != OutputEncoding::HDR10_PQ) {
      candidate_.reset();
      rejected_.reset();
      return choice;
    }
    candidate_ = Candidate{*choice.profile, hdr.white_scale, display};
    if (rejected_ == candidate_) {
      auto fallback = chooseOutput(support, hdr, false);
      fallback.reason = fallback.profile ? "HDR10 swapchain rejected" : "HDR10 swapchain rejected; no usable SDR pair";
      return fallback;
    }
    rejected_.reset();
    return choice;
  }

  void rejectHdr() { rejected_ = candidate_; }

  const std::optional<OutputProfile> & installed() const { return installed_; }
  bool install(std::optional<OutputProfile> profile) {
    if (installed_ == profile) return false;
    installed_ = profile;
    return true;
  }
  bool takeChanged() {
    if (reported_ == installed_) return false;
    reported_ = installed_;
    return true;
  }

  HdrInfo hdr() const {
    HdrInfo info;
    info.gamut = Gamut::UNKNOWN;
    if (installed_ && installed_->encoding == OutputEncoding::HDR10_PQ) {
      info.available = true;
      info.peak = installed_->headroom;
      // The encoded source white is not the measured display SDR white.
    }
    return info;
  }

 private:
  struct Candidate {
    OutputProfile profile;
    float white_scale;
    uint32_t display;
    bool operator==(const Candidate &) const = default;
  };
  std::optional<Candidate> candidate_, rejected_;
  std::optional<OutputProfile> installed_, reported_;
};

}  // namespace cellui::vulkan

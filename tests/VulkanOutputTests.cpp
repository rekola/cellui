#include "TestFramework.h"
#include "Output.h"

#include <limits>

using namespace cellui::vulkan;

namespace {
OutputSupport support() {
  return {true, VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_FORMAT_FEATURE_BLIT_SRC_BIT,
          {{{VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}, VK_FORMAT_FEATURE_BLIT_DST_BIT},
           {{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}, VK_FORMAT_FEATURE_BLIT_DST_BIT},
           {{VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT},
            VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT}}};
}

bool isSdr(const OutputChoice & choice) {
  return choice.profile && choice.profile->encoding == OutputEncoding::SDR &&
         choice.profile->surface_format.format == VK_FORMAT_B8G8R8A8_UNORM;
}
}

TEST(vulkan_output_policy_prefers_sdr_until_hdr_is_enabled_and_calibrated) {
  auto caps = support();
  HdrObservation hdr{true, 1, 4, 203};
  CHECK(isSdr(chooseOutput(caps, hdr, false)));
  auto choice = chooseOutput(caps, hdr, true);
  CHECK(choice.profile && choice.profile->encoding == OutputEncoding::HDR10_PQ);
  CHECK(choice.profile && choice.profile->surface_format.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT);
  CHECK(choice.profile && choice.profile->headroom == 4 && choice.profile->reference_white_nits == 203);
  hdr.enabled = false;
  CHECK(isSdr(chooseOutput(caps, hdr, true)));
  hdr.enabled = true;
  hdr.pq_reference_white_nits = 0;
  CHECK(isSdr(chooseOutput(caps, hdr, true)));
  hdr.pq_reference_white_nits = 203;
  hdr.headroom = 1;
  CHECK(isSdr(chooseOutput(caps, hdr, true)));
  hdr.headroom = std::numeric_limits<float>::infinity();
  CHECK(isSdr(chooseOutput(caps, hdr, true)));
  hdr.headroom = 4;
  hdr.white_scale = std::numeric_limits<float>::quiet_NaN();
  CHECK(isSdr(chooseOutput(caps, hdr, true)));
}

TEST(vulkan_output_policy_requires_the_exact_pair_and_features) {
  HdrObservation hdr{true, 1, 4, 203};
  auto caps = support();
  caps.pairs.back().format.colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
  CHECK(isSdr(chooseOutput(caps, hdr, true)));
  caps = support();
  caps.pairs.back().features = VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
  CHECK(isSdr(chooseOutput(caps, hdr, true)));
  caps = support();
  caps.extended_colorspaces = false;
  CHECK(isSdr(chooseOutput(caps, hdr, true)));
  caps = support();
  caps.pairs.back().format = {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT};
  CHECK(isSdr(chooseOutput(caps, hdr, true)));
  caps.surface_usage = 0;
  CHECK(!chooseOutput(caps, hdr, true).profile);
  caps = support();
  caps.sdr_source_features = 0;
  CHECK(!chooseOutput(caps, hdr, false).profile);
  caps = support();
  caps.pairs.erase(caps.pairs.begin() + 1);
  auto choice = chooseOutput(caps, hdr, false);
  CHECK(choice.profile && choice.profile->surface_format.format == VK_FORMAT_R8G8B8A8_UNORM);
}

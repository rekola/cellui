#include "TestFramework.h"

#include "BlurKernel.h"

using cellui::vulkan::BlurKernel;

TEST(vulkan_blur_kernel_matches_the_sampled_gaussian) {
  for (float sigma : {0.01f, 0.4f, 1.0f, 2.5f, 4.0f, 6.110101f, 12.649111f, 24.899799f, 100.0f}) {
    const auto kernel = BlurKernel::gaussian(sigma);
    const float step = std::max(1.0f, sigma / 4.0f);
    const int taps = static_cast<int>(std::ceil(3.0f * sigma / step));
    CHECK(kernel.step == step);
    CHECK(kernel.taps == taps);
    float sum = 0.0f;
    for (int k = -taps; k <= taps; k++) {
      const float offset = static_cast<float>(k) * step;
      const float weight = std::exp(-0.5f * offset * offset / (sigma * sigma));
      CHECK_NEAR(kernel.weights[static_cast<size_t>(std::abs(k))], weight, 1e-6f);
      sum += weight;
    }
    CHECK_NEAR(kernel.weight_sum, sum, 1e-5f);
    CHECK(kernel.reach() >= static_cast<float>(taps) * step + 1.0f);
  }
  const auto identity = BlurKernel::gaussian(0.0f);
  CHECK(identity.taps == 0);
  CHECK(identity.weights[0] == 1.0f);
  CHECK(identity.weight_sum == 1.0f);
}

TEST(vulkan_blur_kernel_reach_includes_fractional_outer_taps) {
  const float sigma = std::sqrt(2.0f * 15.0f * 16.0f / 3.0f);
  const auto kernel = BlurKernel::gaussian(sigma);
  // Rounding can add a tap outside the nominal three-sigma reach.
  CHECK(kernel.reach() > std::ceil(3.0f * sigma));
  CHECK(kernel.reach() >= static_cast<float>(kernel.taps) * kernel.step + 1.0f);
}

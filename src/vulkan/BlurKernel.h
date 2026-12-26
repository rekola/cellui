#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace cellui::vulkan {

// Gaussian taps are identical for every pixel and both axes of a blur.
// Passed to the fragment shader as scalar members in std430 layout.
struct BlurKernel {
  float step = 1.0f;
  float weight_sum = 1.0f;
  int32_t taps = 0;
  // Three sigma at a spacing of at least sigma/4 takes at most 12
  // taps per side, plus one if the float ratio rounds just above 12.
  std::array<float, 14> weights{1.0f};

  static BlurKernel gaussian(float sigma) {
    BlurKernel kernel;
    if (!(sigma > 0.0f) || !std::isfinite(sigma)) return kernel;
    kernel.step = std::max(1.0f, sigma / 4.0f);
    const float count = std::ceil(3.0f * sigma / kernel.step);
    kernel.taps = static_cast<int32_t>(std::min(count, static_cast<float>(kernel.weights.size() - 1)));
    for (int32_t k = 1; k <= kernel.taps; k++) {
      const float ratio = (static_cast<float>(k) * kernel.step) / sigma;
      kernel.weights[static_cast<std::size_t>(k)] = std::exp(-0.5f * ratio * ratio);
    }
    kernel.weight_sum = 0.0f;
    for (int32_t k = -kernel.taps; k <= kernel.taps; k++)
      kernel.weight_sum += kernel.weights[static_cast<std::size_t>(std::abs(k))];
    return kernel;
  }

  // Include the outermost discrete tap and a linear-filter margin.
  // Three sigma alone can round to less than the sampled extent.
  float reach() const { return std::ceil(static_cast<float>(taps) * step) + 1.0f; }
};

static_assert(offsetof(BlurKernel, weights) == 12);
static_assert(sizeof(BlurKernel) == 68);

}  // namespace cellui::vulkan

#pragma once

#include <array>
#include <cstddef>
#include <optional>

namespace cellui {

// Temporal work affected by the quality budget, not by presentation cadence.
enum class OptionalFeature { BACKDROP, DECORATION, CHARTS, SCROLL_EASING, PREVIEWS, COUNT };
inline constexpr std::size_t kOptionalFeatureCount = static_cast<std::size_t>(OptionalFeature::COUNT);
using FeatureCosts = std::array<std::optional<double>, kOptionalFeatureCount>;

}  // namespace cellui

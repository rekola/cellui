#pragma once

#include <cellui/LinkStatus.h>

namespace cellui {

enum class PictureQuality { FULL, REDUCED, LOW };

// LIVE follows changes below the backdrop; STATIC retains the full blur
// until it is invalidated. CELLS and FLAT are terminal transport fallbacks.
enum class BackdropMode { LIVE, STATIC, CELLS, FLAT };
enum class PreviewMode { CONTINUOUS, HOVER_ONLY, PAUSED };

// Recommended temporal work, independent of cadence. Graphical spatial
// fidelity always stays full; the terminal chooses its own encoding and
// backdrop compromises. Basic hover detection and tooltips are capabilities.
struct QualityBudget {
  QualityLevel level = QualityLevel::FULL;
  bool reduced_motion = false;  // snap scroll easing and transitions
  bool hover_previews = true;
  bool pointer_shapes = true;
  PictureQuality picture_quality = PictureQuality::FULL;
  BackdropMode backdrop_mode = BackdropMode::LIVE;
  // Minimum intervals between optional producer updates, not frame cadence.
  // Zero adds no quality-specific limit; urgent/essential work is exempt.
  std::chrono::milliseconds decorative_update_interval{0};
  std::chrono::milliseconds chart_update_interval{0};
  PreviewMode optional_previews = PreviewMode::CONTINUOUS;
};

struct RenderingBudget {
  CadenceBudget cadence;
  QualityBudget quality;
};

constexpr QualityBudget qualityBudgetFor(QualityLevel level, PresentationKind kind = PresentationKind::GRAPHICAL) {
  using namespace std::chrono;
  QualityBudget budget;
  budget.level = level;
  if (level >= QualityLevel::ECONOMY) {
    budget.backdrop_mode = BackdropMode::STATIC;
    budget.decorative_update_interval = milliseconds(33);
  }
  if (level >= QualityLevel::REDUCED) {
    budget.decorative_update_interval = milliseconds(50);
    budget.chart_update_interval = milliseconds(40);
  }
  if (level >= QualityLevel::LOW) {
    budget.reduced_motion = true;
    budget.decorative_update_interval = milliseconds(100);
    budget.chart_update_interval = milliseconds(80);
    budget.optional_previews = PreviewMode::HOVER_ONLY;
  }
  if (level >= QualityLevel::MINIMAL) {
    budget.hover_previews = false;
    budget.optional_previews = PreviewMode::PAUSED;
  }
  // Existing interactive recommendations for constrained terminal links.
  if (kind == PresentationKind::TRANSPORT) {
    budget.reduced_motion = level >= QualityLevel::REDUCED;
    budget.hover_previews = level < QualityLevel::REDUCED;
    budget.pointer_shapes = level < QualityLevel::LOW;
  }
  return budget;
}

// Picture support is a capability, not a graphical quality decision.
// Keep existing callers source-compatible.
constexpr QualityBudget qualityBudgetFor(QualityLevel level, bool /*pictures*/) {
  return qualityBudgetFor(level);
}

inline RenderingBudget renderingBudgetFor(const LinkStatus & status) {
  return {status.cadence, qualityBudgetFor(status.quality_level, status.cadence.kind)};
}

}  // namespace cellui

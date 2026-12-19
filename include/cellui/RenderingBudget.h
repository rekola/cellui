#pragma once

#include <cellui/LinkStatus.h>

namespace cellui {

enum class PictureQuality { FULL, REDUCED, LOW };

// LIVE follows changes below the backdrop; STATIC keeps the initial blur;
// CELLS keeps a cell-only blur; FLAT dims without blurring.
enum class BackdropMode { LIVE, STATIC, CELLS, FLAT };

// Recommended visual fidelity, independent of cadence. Basic hover detection
// and tooltips are a display capability, not a quality feature.
struct QualityBudget {
  QualityLevel level = QualityLevel::FULL;
  bool reduced_motion = false;
  bool hover_previews = true;
  bool pointer_shapes = true;
  PictureQuality picture_quality = PictureQuality::FULL;
  BackdropMode backdrop_mode = BackdropMode::LIVE;
};

struct RenderingBudget {
  CadenceBudget cadence;
  QualityBudget quality;
};

constexpr QualityBudget qualityBudgetFor(QualityLevel level, bool pictures) {
  switch (level) {
    case QualityLevel::FULL:
      return {};
    case QualityLevel::ECONOMY:
      return {level, false, true, true, PictureQuality::FULL, pictures ? BackdropMode::STATIC : BackdropMode::LIVE};
    case QualityLevel::REDUCED:
      return {level, true, false, true, PictureQuality::REDUCED, BackdropMode::STATIC};
    case QualityLevel::LOW:
      return {level, true, false, false, PictureQuality::LOW, pictures ? BackdropMode::CELLS : BackdropMode::STATIC};
    case QualityLevel::MINIMAL:
      return {level, true, false, false, PictureQuality::LOW, BackdropMode::FLAT};
  }
  return {};
}

}  // namespace cellui

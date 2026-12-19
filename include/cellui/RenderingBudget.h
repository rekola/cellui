#pragma once

#include <cellui/LinkStatus.h>

#include <algorithm>
#include <chrono>

namespace cellui {

enum class PictureQuality { FULL, REDUCED, LOW };

// LIVE follows changes below the backdrop; STATIC keeps the initial blur;
// CELLS keeps a cell-only blur; FLAT dims without blurring.
enum class BackdropMode { LIVE, STATIC, CELLS, FLAT };

// Recommended visual fidelity for the display path. Input, commands and
// essential information are independent of this budget.
struct RenderingBudget {
  int autonomous_fps = 60;
  bool reduced_motion = false;
  bool hover = true;
  bool pointer_shapes = true;
  PictureQuality picture_quality = PictureQuality::FULL;
  BackdropMode backdrop_mode = BackdropMode::LIVE;

  using Duration = std::chrono::steady_clock::duration;

  // Minimum interval between unsolicited updates, such as a moving meter.
  // An update requested by input does not have to wait for this interval.
  constexpr Duration autonomousInterval() const {
    return Duration(std::chrono::seconds(1)) / std::max(1, autonomous_fps);
  }

  // A producer can also have a slower minimum interval, e.g. while idle.
  constexpr bool autonomousFrameDue(Duration elapsed, Duration minimum_interval = {}) const {
    return elapsed >= std::max(autonomousInterval(), minimum_interval);
  }
};

// The effective class includes any user pin. Picture support affects the
// cost of emulating backdrops.
constexpr RenderingBudget renderingBudgetFor(LinkClass cls, bool pictures) {
  switch (cls) {
    case LinkClass::FULL:
      return {};
    case LinkClass::HZ_30:
      return {30, false, true, true, PictureQuality::FULL, pictures ? BackdropMode::STATIC : BackdropMode::LIVE};
    case LinkClass::HZ_15:
      return {15, true, false, true, PictureQuality::REDUCED, BackdropMode::STATIC};
    case LinkClass::HZ_5:
      return {5, true, false, false, PictureQuality::LOW, pictures ? BackdropMode::CELLS : BackdropMode::STATIC};
    case LinkClass::HZ_1:
      return {1, true, false, false, PictureQuality::LOW, BackdropMode::FLAT};
  }
  return {};
}

}  // namespace cellui

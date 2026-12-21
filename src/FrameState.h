#pragma once

#include <cellui/BackdropLayer.h>
#include <cellui/SurfacePlane.h>

#include <vector>

namespace cellui {

// What the last frame holds besides its cells: the layers set aside for backdrops and scrolled planes, the raised
// areas, pointer shapes, band borders, hit areas, the pictures and the proportional text runs. The root plane keeps
// one, filled from the frame the scene compositor made, and hands each part out once.
class FrameState {
 public:
  const std::vector<ImagePlacement> & images() const { return placements_; }
  std::vector<TextRun> takeTextRuns() { return std::move(text_runs_); }
  std::vector<BackdropLayer> takeBackdropLayers() { return std::move(layers_); }
  std::vector<ElevatedArea> takeElevations() { return std::move(elevations_); }
  std::vector<CursorArea> takeMouseCursors() { return std::move(mouse_cursors_); }
  std::vector<CellBorder> takeBorders() { return std::move(borders_); }
  std::vector<HitArea> takeHitAreas() { return std::move(hit_areas_); }

 private:
  friend class SurfacePlane;
  std::vector<ImagePlacement> placements_;
  std::vector<TextRun> text_runs_;
  std::vector<BackdropLayer> layers_;
  std::vector<ElevatedArea> elevations_;
  std::vector<CursorArea> mouse_cursors_;
  std::vector<CellBorder> borders_;
  std::vector<HitArea> hit_areas_;
  std::optional<scene::Caret> caret_;
};

}  // namespace cellui

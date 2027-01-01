#pragma once

#include <cellui/BackdropLayer.h>
#include <cellui/PlaneInfo.h>
#include <cellui/scene/Scene.h>

#include <optional>
#include <vector>

namespace cellui {

// What the last frame holds besides its cells: the layers set aside for backdrops and scrolled planes, the raised
// areas, pointer shapes, band borders, hit areas, the pictures and the proportional text runs. The presentation host
// keeps one, filled from the frame the scene compositor made, and each part is handed out once.
struct FrameState {
  const std::vector<ImagePlacement> & images() const { return placements_; }
  std::vector<TextRun> takeTextRuns() { return std::move(text_runs_); }
  std::vector<BackdropLayer> takeBackdropLayers() { return std::move(layers_); }
  std::vector<ElevatedArea> takeElevations() { return std::move(elevations_); }
  std::vector<CursorArea> takeMouseCursors() { return std::move(mouse_cursors_); }
  std::vector<CellBorder> takeBorders() { return std::move(borders_); }
  std::vector<HitArea> takeHitAreas() { return std::move(hit_areas_); }
  std::vector<ShownScroll> takeScrolls() { return std::move(scrolls_); }

  std::vector<ImagePlacement> placements_;
  std::vector<TextRun> text_runs_;
  std::vector<BackdropLayer> layers_;
  std::vector<ElevatedArea> elevations_;
  std::vector<CursorArea> mouse_cursors_;
  std::vector<CellBorder> borders_;
  std::vector<HitArea> hit_areas_;
  std::vector<ShownScroll> scrolls_;
  std::optional<scene::Caret> caret_;
  std::shared_ptr<const FrameNotes> notes_;
};

}  // namespace cellui

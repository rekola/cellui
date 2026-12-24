#include <cellui/SurfacePlane.h>

#include "SceneMirror.h"
#include "FrameState.h"

#include <atomic>

namespace cellui {
namespace {
uint64_t nextPresentationSource() {
  static std::atomic<uint64_t> next{1};
  return next.fetch_add(1, std::memory_order_relaxed);
}
}  // namespace

SurfacePlane::SurfacePlane(CellBuffer & target, const StyleProvider & styles, std::shared_ptr<void> app_context)
  : SurfacePlane(target, std::make_shared<UiContext>(std::move(app_context)), styles) {}

SurfacePlane::SurfacePlane(CellBuffer & target, std::shared_ptr<UiContext> context, const StyleProvider & styles)
  : SurfacePlane(target.rows(), target.cols(), styles, std::move(context)) {
  target_ = &target;
  present_ = [compositor = scene::SceneCompositor{}, source = uint64_t{0},
              style = std::shared_ptr<const StyleProvider>{}](SurfacePlane & surface) mutable {
    const auto current = surface.mirror_->owner().display().style;
    if (!source || style != current) {
      source = nextPresentationSource();
      style = current;
    }
    surface.composeFromScene(compositor, source);
  };
}

void SurfacePlane::composeFromScene(scene::SceneCompositor & compositor, uint64_t source) {
  SceneMirror & scene = *mirror_;
  // With nothing applied since the last frame there is nothing to compose: the cells are still in the target and the
  // rest is the last frame's, handed out again (what a frame of the application's does not change costs a copy).
  const bool reuse = scene.unchanged() && scene.sizedAs(target_->rows(), target_->cols());
  if (!reuse) {
    scene::SceneFrame frame = compositor.compose(scene.owner().describe(), scene.owner().display());
    scene.tookSlots(frame.slots, frame.covered);
    *target_ = std::move(frame.cells);
    scene.last() = std::move(frame);  // the cells in it are gone: they are the target's
  }
  scene.composed(reuse, target_->rows(), target_->cols());
  const scene::SceneFrame & frame = scene.last();
  FrameState & out = *frame_;
  out.placements_ = frame.placements;
  out.text_runs_ = frame.text_runs;
  out.layers_ = frame.layers;
  for (BackdropLayer & layer : out.layers_) if (layer.source_node) layer.source_scene = source;
  out.elevations_ = frame.elevations;
  out.mouse_cursors_ = frame.mouse_cursors;
  out.borders_ = frame.borders;
  out.hit_areas_ = frame.hits;
  out.caret_ = frame.caret;
}

}  // namespace cellui

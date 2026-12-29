#include <cellui/SurfacePlane.h>

#include "Presenter.h"
#include "SurfaceScene.h"
#include "scene/SceneCompositor.h"

#include <algorithm>
#include <atomic>

namespace cellui {
namespace {

uint64_t nextPresentationSource() {
  static std::atomic<uint64_t> next{1};
  return next.fetch_add(1, std::memory_order_relaxed);
}

// Composes on the UI thread: the compositor, the last frame, and what taking a frame means for the slots.
class PresentationHost : public Presenter {
 public:
  void present(SurfaceScene & surfaces, CellBuffer & target) override {
    scene::Owner & owner = surfaces.owner();
    // With nothing applied since the last frame there is nothing to compose: the cells are still in the target and the
    // rest is the last frame's, handed out again (what a frame of the application's does not change costs a copy).
    const bool reuse = have_last_ && owner.sequence() == last_sequence_ && target.rows() == rows_ && target.cols() == cols_;
    if (!reuse) {
      const scene::SceneState state = owner.state();
      if (!source_ || style_ != state.display.style) {
        source_ = nextPresentationSource();
        style_ = state.display.style;
      }
      scene::SceneFrame frame = compositor_.compose(state.nodes, state.display);
      takeSlots(surfaces, state.nodes, frame);
      target = std::move(frame.cells);
      last_ = std::move(frame);  // the cells in it are gone: they are the target's
      last_sequence_ = state.sequence;  // what a writer published meanwhile is for the next
    }
    have_last_ = true;
    rows_ = target.rows();
    cols_ = target.cols();
    (reuse ? reuses_ : composes_)++;

    frame_.placements_ = last_.placements;
    frame_.text_runs_ = last_.text_runs;
    frame_.layers_ = last_.layers;
    for (BackdropLayer & layer : frame_.layers_) if (layer.source_node) layer.source_scene = source_;
    frame_.elevations_ = last_.elevations;
    frame_.mouse_cursors_ = last_.mouse_cursors;
    frame_.borders_ = last_.borders;
    frame_.hit_areas_ = last_.hits;
    frame_.caret_ = last_.caret;
  }
  void forgetFrame() override { have_last_ = false; }

 private:
  // The frame took what the slots held in `nodes` (by id); those whose picture lies under an active backdrop (`covered`,
  // sorted) and that ask for it are paused, the others resumed.
  void takeSlots(SurfaceScene & surfaces, const std::vector<scene::NodeInfo> & nodes, const scene::SceneFrame & frame) {
    scene::Owner & owner = surfaces.owner();
    for (uint64_t key : frame.slots) {
      const scene::Node * node = surfaces.slotNode(key);
      if (!node) continue;
      const auto shown = std::lower_bound(nodes.begin(), nodes.end(), node->id(), [](const scene::NodeInfo & info, uint64_t id) { return info.id < id; });
      if (shown != nodes.end() && shown->id == node->id()) owner.consume(*shown);
      if (owner.pausesUnderBackdrop(*node)) owner.setPaused(*node, std::binary_search(frame.covered.begin(), frame.covered.end(), key));
    }
  }

  scene::SceneCompositor compositor_;
  uint64_t source_ = 0;  // names the style of this host's frames to what caches their layers
  std::shared_ptr<const StyleProvider> style_;
  scene::SceneFrame last_;
  bool have_last_ = false;
  uint64_t last_sequence_ = 0;
  int rows_ = -1, cols_ = -1;
};

}  // namespace

SurfacePlane::SurfacePlane(CellBuffer & target, const StyleProvider & styles, std::shared_ptr<void> app_context)
  : SurfacePlane(target, std::make_shared<UiContext>(std::move(app_context)), styles) {}

SurfacePlane::SurfacePlane(CellBuffer & target, std::shared_ptr<UiContext> context, const StyleProvider & styles)
  : SurfacePlane(target.rows(), target.cols(), styles, std::move(context)) {
  target_ = &target;
  presenter_ = std::make_unique<PresentationHost>();
}

}  // namespace cellui

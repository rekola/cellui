#include <cellui/SurfacePlane.h>

#include "Presenter.h"
#include "scene/SceneCompositor.h"

#include <algorithm>
#include <atomic>
#include <utility>

namespace cellui {
namespace {

uint64_t nextPresentationSource() {
  static std::atomic<uint64_t> next{1};
  return next.fetch_add(1, std::memory_order_relaxed);
}

// Composes on the UI thread: the compositor, the last frame, and what taking a frame means for the slots.
class PresentationHost : public Presenter {
 public:
  explicit PresentationHost(CellGraphicsRenderer cells) : compositor_(std::move(cells)) {}
  void present(scene::FrameSource & owner, CellBuffer & target, Glide::TimePoint now) override {
    // With nothing applied since the last frame there is nothing to compose: the cells are still in the target and the
    // rest is the last frame's, handed out again. Not its layers, each a screen of cells: they are handed over, since
    // keeping a copy would cost every frame more than composing again costs the rare one that asks for it.
    const bool reuse = have_last_ && frame_had_no_layers_ && !moving_ && owner.sequence() == sequence_ && target.rows() == rows_ && target.cols() == cols_;
    if (!reuse) {
      scene::SceneState state = owner.state();
      if (!source_ || style_ != state.display.style) {
        source_ = nextPresentationSource();
        style_ = state.display.style;
      }
      scene::SceneFrame frame = compositor_.compose(state.nodes, state.display, now);
      takeSlots(owner, state.nodes, frame);
      target = std::move(frame.cells);
      moving_ = frame.moving;
      last_ = std::move(frame);  // the cells in it are gone: they are the target's
      frame_.notes_ = std::move(state.notes);
      sequence_ = state.sequence;  // what a writer published meanwhile is for the next
    }
    have_last_ = true;
    rows_ = target.rows();
    cols_ = target.cols();
    (reuse ? reuses_ : composes_)++;

    frame_.placements_ = last_.placements;
    frame_.text_runs_ = last_.text_runs;
    frame_had_no_layers_ = last_.layers.empty();
    frame_.layers_ = std::exchange(last_.layers, {});
    for (BackdropLayer & layer : frame_.layers_) if (layer.source_node) layer.source_scene = source_;
    frame_.elevations_ = last_.elevations;
    frame_.mouse_cursors_ = last_.mouse_cursors;
    frame_.borders_ = last_.borders;
    frame_.hit_areas_ = last_.hits;
    frame_.scrolls_ = last_.scrolls;
    frame_.caret_ = last_.caret;
  }
  void forgetFrame() override { have_last_ = false; }

 private:
  // The frame took what the slots held in `nodes` (by id); those whose picture lies under an active backdrop (`covered`,
  // sorted) and that ask for it are paused, the others resumed.
  void takeSlots(scene::FrameSource & owner, const std::vector<scene::NodeInfo> & nodes, const scene::SceneFrame & frame) {
    if (frame.slots.empty()) return;
    for (const scene::NodeInfo & node : nodes) {
      const scene::Effects & effects = node.effects;
      const uint64_t key = effects.writer ? effects.writer_key : effects.picture && effects.picture->slot ? effects.picture->key : 0;
      if (key == 0 || std::find(frame.slots.begin(), frame.slots.end(), key) == frame.slots.end()) continue;
      owner.consume(node);
      if (node.pauses_under_backdrop) owner.setPaused(node, std::binary_search(frame.covered.begin(), frame.covered.end(), key));
    }
  }

  scene::SceneCompositor compositor_;
  uint64_t source_ = 0;  // names the style of this host's frames to what caches their layers
  std::shared_ptr<const StyleProvider> style_;
  scene::SceneFrame last_;
  bool have_last_ = false, frame_had_no_layers_ = true;
  int rows_ = -1, cols_ = -1;
};

}  // namespace

std::unique_ptr<Presenter> makePresenter(CellGraphicsRenderer cells) { return std::make_unique<PresentationHost>(std::move(cells)); }

SurfacePlane::SurfacePlane(CellBuffer & target, const StyleProvider & styles, std::shared_ptr<void> app_context)
  : SurfacePlane(target, std::make_shared<UiContext>(std::move(app_context)), styles) {}

SurfacePlane::SurfacePlane(CellBuffer & target, std::shared_ptr<UiContext> context, const StyleProvider & styles)
  : SurfacePlane(target.rows(), target.cols(), styles, std::move(context)) {
  target_ = &target;
  presenter_ = makePresenter();
}

}  // namespace cellui

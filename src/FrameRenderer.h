#pragma once

#include "FrameFeedback.h"
#include "FrameNotes.h"
#include "Presenter.h"

#include <cellui/Backend.h>
#include <cellui/StageStats.h>

#include <memory>
#include <optional>

namespace cellui {

class DialogSelection;

// The half of an application that makes frames: composes the scene that the other half commits to and hands the frame to
// the backend. The two share the scene, the feedback and, while they are one thread, the dialog selection.
class FrameRenderer {
 public:
  using TimePoint = Backend::TimePoint;
  FrameRenderer(scene::Owner & scene, Backend & backend, std::shared_ptr<FrameFeedback> feedback);

  // The next frame is shown even if the scene is still the one shown last.
  void force() { forced_ = true; }
  bool forced() const { return forced_; }
  // What is selected in the composed text, and its colour; null while nothing can be.
  void setSelection(std::shared_ptr<DialogSelection> selection, const Color & tint) {
    selection_ = std::move(selection);
    selection_tint_ = tint;
  }
  // A frame step handed the scene over (for LatencyStats: until a frame shows it).
  void committed(TimePoint at) {
    if (!committed_) committed_ = at;
  }
  // The frame step that is a part of this frame, where the application draws when the display lets a frame start. Its cost
  // and the frame's are then one thread's, and one figure.
  struct Step {
    TimePoint begun;
    const FeatureStageCapture & stages;
  };
  // The gate is open. Shows the scene as it is now; false when there is nothing new.
  bool render(int64_t frame_time_us, const Step * step = nullptr);

 private:
  void show(int64_t frame_time_us, TimePoint begun, const FeatureStageCapture & stages);
  CursorRequest cursor(const FrameNotes * notes);

  scene::Owner & scene_;
  Backend & backend_;
  std::shared_ptr<FrameFeedback> feedback_;
  std::unique_ptr<Presenter> presenter_;
  CellBuffer cells_{0, 0};
  uint64_t generation_ = 0;
  bool forced_ = true;
  std::shared_ptr<DialogSelection> selection_;
  Color selection_tint_;
  std::optional<TimePoint> committed_;
};

}  // namespace cellui

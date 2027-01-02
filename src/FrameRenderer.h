#pragma once

#include "FrameFeedback.h"
#include "FrameNotes.h"
#include "Presenter.h"

#include <cellui/Backend.h>
#include <cellui/StageStats.h>

#include <chrono>
#include <memory>
#include <optional>

namespace cellui {

// The half of an application that makes frames: composes the scene that the other half commits to and hands the frame to
// the backend. The two share the scene and the feedback, and nothing else, so this half may be another thread's
// (RenderWorker).
class FrameRenderer {
 public:
  using TimePoint = Backend::TimePoint;
  FrameRenderer(scene::FrameSource scene, Backend & backend, std::shared_ptr<FrameFeedback> feedback);

  // The next frame is shown even if the scene is still the one shown last.
  void force() { forced_ = true; }
  bool forced() const { return forced_; }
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
  // The gate is open. Shows the scene as it is now; false when there is nothing new, or nothing yet.
  bool render(int64_t frame_time_us, const Step * step = nullptr);

 private:
  void show(int64_t frame_time_us, TimePoint begun, const FeatureStageCapture & stages);
  CursorRequest cursor(const FrameNotes * notes);
  // The time a frame started at `start` is for: on the grid of the display's refreshes, which the start is late for by
  // whatever held the thread, so that what moves goes as far from each frame to the next.
  TimePoint timeFor(TimePoint start, std::chrono::steady_clock::duration refresh);

  scene::FrameSource scene_;
  Backend & backend_;
  std::shared_ptr<FrameFeedback> feedback_;
  std::unique_ptr<Presenter> presenter_;
  CellBuffer cells_{0, 0};
  uint64_t generation_ = 0;
  bool forced_ = true;
  std::optional<TimePoint> shown_for_;  // the time the last frame was for
  std::optional<SelectionTint> tint_;  // while something is selected
  std::optional<TimePoint> committed_;
};

}  // namespace cellui

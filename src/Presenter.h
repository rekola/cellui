#pragma once

#include "FrameState.h"
#include <cellui/scene/CellGraphicsRenderer.h>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace cellui {

namespace scene {
class FrameSource;
}

// What composes a surface's scene into frames. The surfaces know it only by this; the one that does it
// (PresentationHost.cpp) is built with the compositor, which the writing side does not link.
class Presenter {
 public:
  virtual ~Presenter() = default;
  // Composes the scene as it is at `now` into `target`, or hands out the last frame again when nothing was applied since.
  virtual void present(scene::FrameSource & scene, CellBuffer & target, Glide::TimePoint now) = 0;
  // The frame composed last shows something on its way: one for a later time is another.
  bool moving() const { return moving_; }
  // The frame composed last, besides its cells.
  FrameState & frame() { return frame_; }
  // The next present() composes whatever was applied (for a caller that has written over the cells it was given).
  virtual void forgetFrame() = 0;
  // Of the last commit in the frame composed last.
  uint64_t sequence() const { return sequence_; }
  size_t composes() const { return composes_; }
  size_t reuses() const { return reuses_; }

 protected:
  FrameState frame_;
  uint64_t sequence_ = 0;
  bool moving_ = false;
  size_t composes_ = 0, reuses_ = 0;
};

// The one there is (PresentationHost.cpp).
std::unique_ptr<Presenter> makePresenter(CellGraphicsRenderer cells = {});

}  // namespace cellui

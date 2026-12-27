#pragma once

#include "FrameState.h"

#include <cstddef>

namespace cellui {

class SurfaceScene;

// What composes a surface's scene into frames. The surfaces know it only by this; the one that does it
// (PresentationHost.cpp) is built with the compositor, which the writing side does not link.
class Presenter {
 public:
  virtual ~Presenter() = default;
  // Composes the scene into `target`, or hands out the last frame again when nothing was applied since.
  virtual void present(SurfaceScene & scene, CellBuffer & target) = 0;
  // The frame composed last, besides its cells.
  FrameState & frame() { return frame_; }
  // The next present() composes whatever was applied (for a caller that has written over the cells it was given).
  virtual void forgetFrame() = 0;
  size_t composes() const { return composes_; }
  size_t reuses() const { return reuses_; }

 protected:
  FrameState frame_;
  size_t composes_ = 0, reuses_ = 0;
};

}  // namespace cellui

#pragma once

#include <cellui/FrameRequest.h>
#include <cellui/Image.h>
#include <cellui/Picture.h>
#include <cellui/Slot.h>

#include <cstdint>
#include <memory>

namespace cellui {

// The writer's end of a slot, for one other thread (move it there; it cannot be copied). It never touches the plane
// tree, never keeps a plane alive, and never waits for a frame or for the UI thread. A default one is inert: it is
// never open, never worth drawing and publishes nothing, which is what a program that shows nothing (headless)
// hands its drawing thread. It is a scene::Publisher of the slot's node.
class ImageSlotWriter {
 public:
  ImageSlotWriter() = default;
  ImageSlotWriter(ImageSlotWriter &&) noexcept = default;
  ImageSlotWriter & operator=(ImageSlotWriter &&) noexcept = default;

  // The slot has not been closed (the plane or the handle is not gone). A thread that sees false should stop.
  bool open() const { return publisher_.alive(); }
  // Whether the slot takes a picture now: open, allowed, not paused and there are pixels to draw. A writer that
  // keeps its readings up to date while a picture waits asks this.
  bool accepting() const { return publisher_.accepting(); }
  // Whether drawing is worthwhile: accepting, and the last picture published has been taken by the compositor, so
  // a writer draws at most one picture for each frame composed, at whatever rate frames are. A check, never a wait.
  bool wanted() const { return publisher_.wanted(); }
  // What to draw with, as the UI thread last set it: one snapshot, so the size, the scale and the colours agree.
  // Cheap (a lock for a pointer copy); take it once per picture. Never null.
  std::shared_ptr<const WriterSnapshot> snapshot() const;

  // Shows `picture`, complete, in place of the last one, and asks for a frame (coalesced, answered at the pacer's
  // rate). False when the slot is closed, scopes are not allowed or it is paused: nothing was done. The version is the
  // process's atomic counter's.
  bool publish(Picture picture);
  // Publishes drawing data instead of pixels. The scene rasterises it at
  // presentation time; the same wanted/accepting rules apply.
  bool publish(std::shared_ptr<const Graphics> recording);

 private:
  friend class ImageSlot;
  explicit ImageSlotWriter(scene::Publisher publisher, std::optional<OptionalFeature> feature)
      : publisher_(std::move(publisher)), feature_(feature) { }
  scene::Publisher publisher_;
  std::optional<OptionalFeature> feature_;
};

// A Slot for pictures: the UI thread's end.
//
// The compositor places the node's latest picture as an ordinary image: at its own pixel size from the rectangle's
// top-left cell, cut off at the rectangle's edges (a picture smaller than the rectangle leaves the rest of it as the
// plane's cells are). So a slot works wherever a placed image does. The slot is allowed only while it and every plane
// above it are shown.
class ImageSlot : public Slot {
 public:
  ImageSlot() = default;
  // Attaches a slot to cells (row, col) .. +rows, +cols of `plane`; its geometry is the cells times the cell's size in
  // pixels. `frame` is what the writer's publishes ask for a frame with (Application::frameRequester()); the default
  // keeps the one the plane's scene has. Nothing is worth drawing until setAllowed(true).
  ImageSlot(Plane & plane, int row, int col, int rows, int cols, FrameRequester frame = {});
  ImageSlot(ImageSlot && other) noexcept = default;
  ImageSlot & operator=(ImageSlot && other) noexcept = default;

  // The writer's end; one writer per slot, so a second call gives an inert one.
  // Tag optional pictures so a backend can attribute update work such as
  // uploading pixels and regenerating their bloom. Never tag essential meters.
  ImageSlotWriter writer(std::optional<OptionalFeature> feature = {});
  // Keeps the last picture on screen while the writer is told not to draw (wanted() false), at once. Not the same as
  // disallowing, which clears.
  void setPaused(bool paused);
  bool paused() const { return publisher_.paused(); }
  // Paused by the compositor, each frame, while an active backdrop (a dialog's blur or dim) lies over the slot's
  // picture, and resumed when it goes: a picture that changes under a backdrop makes the window blur the whole
  // stack again for every frame. setPaused() is then the compositor's.
  void setPauseUnderBackdrop(bool on);
  SlotGeometry geometry() const;

  uint64_t loads() const { return publisher_.taken(); }  // for tests: pictures or recordings the compositor took
};

}  // namespace cellui

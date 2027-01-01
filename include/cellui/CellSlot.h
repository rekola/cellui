#pragma once

#include <cellui/FrameRequest.h>
#include <cellui/Slot.h>
#include <cellui/scene/Scene.h>

#include <memory>

namespace cellui {

class Plane;

// The writer's end of a cell slot, for one other thread: it publishes whole grids of cells, and sees the size it
// may draw (the snapshot's `size`, in cells) and the style. Like ImageSlotWriter it never touches the plane tree
// and never waits. A default one is inert.
class CellSlotWriter {
 public:
  CellSlotWriter() = default;
  CellSlotWriter(CellSlotWriter &&) noexcept = default;
  CellSlotWriter & operator=(CellSlotWriter &&) noexcept = default;

  bool open() const { return publisher_.alive(); }
  bool accepting() const { return publisher_.accepting(); }
  // Whether drawing is worthwhile: accepting, and the last grid published has been taken by a frame (a check, never a wait).
  bool wanted() const { return publisher_.wanted(); }
  // Size in cells, style and generation as the UI thread last set them. Never null.
  std::shared_ptr<const WriterSnapshot> snapshot() const;
  // Shows `grid` in place of the last one and asks for a frame. False when closed, not allowed or paused.
  bool publish(std::shared_ptr<const scene::CellGrid> grid);
  // A backend-owned cell Graphics representation, instead of prepainting
  // a private cell plane on the producer thread.
  bool publish(std::shared_ptr<const Graphics> recording);

 private:
  friend class CellSlot;
  explicit CellSlotWriter(scene::Publisher publisher) : publisher_(std::move(publisher)) { }
  scene::Publisher publisher_;
};

// A Slot for cells: a plain node of the scene under the plane's, with a grid for its content. Cells the grid leaves
// blank show the plane's own. Allowed only while it and every plane above it are shown; disallowing clears it.
class CellSlot : public Slot {
 public:
  CellSlot() = default;
  CellSlot(Plane & plane, int row, int col, int rows, int cols, FrameRequester frame = {});
  CellSlot(CellSlot && other) noexcept = default;
  CellSlot & operator=(CellSlot && other) noexcept = default;

  // One writer per slot; a second call gives an inert one.
  CellSlotWriter writer();
};

}  // namespace cellui

#pragma once

#include <cellui/FrameRequest.h>
#include <cellui/ImageSlot.h>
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

 private:
  friend class CellSlot;
  explicit CellSlotWriter(scene::Publisher publisher) : publisher_(std::move(publisher)) { }
  scene::Publisher publisher_;
};

// A rectangle of a plane whose cells another thread draws: a plain node of the scene under the plane's, with a
// grid for its content. Cells the grid leaves blank show the plane's own. UI thread only, except the writer.
// Allowed only while it and every plane above it are shown; disallowing clears it.
class CellSlot {
 public:
  CellSlot() = default;
  CellSlot(Plane & plane, int row, int col, int rows, int cols, FrameRequester frame = {});
  ~CellSlot() { close(); }
  CellSlot(const CellSlot &) = delete;
  CellSlot & operator=(const CellSlot &) = delete;
  CellSlot(CellSlot && other) noexcept;
  CellSlot & operator=(CellSlot && other) noexcept;

  bool open() const { return publisher_.alive(); }
  // One writer per slot; a second call gives an inert one.
  CellSlotWriter writer();
  void setAllowed(bool allowed);
  bool allowed() const { return publisher_.allowed(); }
  void setRect(int row, int col, int rows, int cols);
  void clear();
  void close();
  bool fresh() const { return publisher_.fresh(); }
  uint64_t published() const { return publisher_.published(); }

 private:
  template <class F>
  void change(F && edit, bool ask_frame);

  scene::Node node_;
  scene::Publisher publisher_;
  std::weak_ptr<SlotHost> host_;
  bool writer_taken_ = false;
};

}  // namespace cellui

#pragma once

#include <cellui/SlotGeometry.h>
#include <cellui/StyleProvider.h>
#include <cellui/scene/Scene.h>

#include <cstdint>
#include <memory>

namespace cellui {

class Plane;

// Everything a writer needs to draw, as one immutable value: the geometry, the style (a snapshot of the
// application's provider, never modified; a program's own derived provider is cast back to its type where its
// colours are wanted) and a generation. The generation differs from the last whenever anything in the snapshot
// changed, and also when the slot comes back to be drawn (resumed after a pause, allowed again), so a writer that
// redraws when it differs from the generation it last published always redraws what the slot lost.
using WriterSnapshot = scene::NodeSnapshot;

// What a plane gives a slot to act through: the application's end of the scene, which only the UI thread has.
class SlotHost {
 public:
  virtual ~SlotHost() = default;
  // What is written before the next frame step, which commits it. Asks for that step.
  virtual scene::Transaction & slotChanges() = 0;
  // Counts the frame steps: a change made in this one is not in the scene yet.
  virtual uint64_t frameStep() const = 0;
  virtual SlotGeometry geometry(scene::Size size) const = 0;
  virtual void retire(const scene::Node & node) = 0;
  virtual void setPaused(const scene::Node & node, bool paused) = 0;
  virtual void setPauseUnderBackdrop(const scene::Node & node, bool on) = 0;
};

// What the node of a slot for pictures says of the picture placed under `key`.
scene::Effects pictureSlotEffects(uint64_t key, scene::Size size);

// The node a plane made for a slot, and the host to act on it through.
struct SlotLink {
  scene::Node node;
  std::weak_ptr<SlotHost> host;
  uint64_t key = 0;  // what the picture is placed under, 0 for a slot of cells
};

// What ImageSlot and CellSlot share: the UI thread's handle on a rectangle of a plane that another thread draws. Not a
// widget, not a plane, owns no events. It is a node of the scene under the plane's. Destroying it (or the plane) closes
// the slot. UI thread only, except for what the writer end does.
//
// What is changed here reaches the writer with the next frame step, together with what the planes drew, and asks for
// one; until then a new slot takes nothing. The getters say what was asked for. Closing is heard at once, so a program
// may close a slot and join its writer.
class Slot {
 public:
  Slot(const Slot &) = delete;
  Slot & operator=(const Slot &) = delete;

  // Attached and not closed (a plane that cannot show it closes it at once).
  bool open() const { return publisher_.alive(); }
  // Whether it may be drawn now (the same conditions the UI uses for what it draws itself); a writer's wanted().
  // Disallowing clears the slot, and a publish that comes after it is refused, so allowing again shows nothing
  // until the next publish and never a stale reading; allowing again is a new generation, so the writer redraws.
  void setAllowed(bool allowed);
  // False also while a plane above it is hidden, once a frame step has said so.
  bool allowed() const { return pending() ? allowed_ : publisher_.allowed(); }
  // Moves and resizes the rectangle. A new size, scale or cell size is a new snapshot for the writer; what is on show
  // stays (cut to the rectangle) until the writer's next one.
  void setRect(int row, int col, int rows, int cols);
  // Shows nothing until the next publish: at once, so that nothing published from now on is lost.
  void clear();
  // The slot is closed and detached. Also what the destructor does.
  void close();
  // Whether the slot holds something no frame has shown yet (what was published, or a clear), for a program that shows
  // a frame only when something changed.
  bool fresh() const { return publisher_.fresh() || (blanked_ && pending()); }
  uint64_t published() const { return publisher_.published(); }  // for tests

 protected:
  Slot() = default;
  ~Slot() { close(); }
  Slot(Slot && other) noexcept;
  Slot & operator=(Slot && other) noexcept;
  void attach(SlotLink link, scene::Position position, scene::Size size);

  scene::Node node_;
  scene::Publisher publisher_;
  std::weak_ptr<SlotHost> host_;
  uint64_t key_ = 0;  // a picture's
  scene::Position position_;
  scene::Size size_;
  bool writer_taken_ = false;

 private:
  // Whether what was last asked of allowed() waits for a frame step.
  bool pending() const;
  bool allowed_ = false;
  bool blanked_ = false;    // disallowed while something was on show
  uint64_t asked_in_ = 0;   // the frame step setAllowed() was last called in, 0 for never
};

}  // namespace cellui

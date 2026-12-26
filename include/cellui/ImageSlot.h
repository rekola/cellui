#pragma once

#include <cellui/FrameRequest.h>
#include <cellui/Image.h>
#include <cellui/Picture.h>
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
  virtual void drain() = 0;  // applies what was committed
  virtual void setPaused(const scene::Node & node, bool paused) = 0;
  virtual void setPauseUnderBackdrop(const scene::Node & node, bool on) = 0;
};

// The node a plane made for a slot, and the host to act on it through.
struct SlotLink {
  scene::Node node;
  std::weak_ptr<SlotHost> host;
  uint64_t key = 0;  // what the picture is placed under
};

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

 private:
  friend class ImageSlot;
  explicit ImageSlotWriter(scene::Publisher publisher, std::optional<OptionalFeature> feature)
      : publisher_(std::move(publisher)), feature_(feature) { }
  scene::Publisher publisher_;
  std::optional<OptionalFeature> feature_;
};

// The UI thread's handle on a rectangle of a plane that another thread draws: not a widget, not a plane, owns no
// events. It is a node of the scene, a picture under the plane's node. Destroying it (or the plane) closes the slot. UI
// thread only, except for what the writer end does.
//
// The compositor places the node's latest picture as an ordinary image: at its own pixel size from the rectangle's
// top-left cell, cut off at the rectangle's edges (a picture smaller than the rectangle leaves the rest of it as the
// plane's cells are). So a slot works wherever a placed image does. The slot is allowed only while it and every plane
// above it are shown.
class ImageSlot {
 public:
  ImageSlot() = default;
  // Attaches a slot to cells (row, col) .. +rows, +cols of `plane`. Its geometry is read from the plane now (cells
  // times the cell's size in pixels). `frame` is what the writer's publishes ask for a frame with
  // (Application::frameRequester()); the default keeps the one the plane's scene has. Nothing is worth drawing until
  // setAllowed(true).
  ImageSlot(Plane & plane, int row, int col, int rows, int cols, FrameRequester frame = {});
  ~ImageSlot() { close(); }
  ImageSlot(const ImageSlot &) = delete;
  ImageSlot & operator=(const ImageSlot &) = delete;
  ImageSlot(ImageSlot && other) noexcept;
  ImageSlot & operator=(ImageSlot && other) noexcept;

  // Attached and not closed (a plane that cannot show it closes it at once).
  bool open() const { return publisher_.alive(); }
  // The writer's end; one writer per slot, so a second call gives an inert one.
  // Tag optional pictures so a backend can attribute update work such as
  // uploading pixels and regenerating their bloom. Never tag essential meters.
  ImageSlotWriter writer(std::optional<OptionalFeature> feature = {});
  // Whether scopes may be drawn now (the same conditions the UI uses for its own scopes); a writer's wanted().
  // Disallowing clears the slot, and a publish that comes after it is refused, so allowing again shows nothing
  // until the next publish and never a stale reading; allowing again is a new generation, so the writer redraws.
  void setAllowed(bool allowed);
  bool allowed() const { return publisher_.allowed(); }
  // Keeps the last picture on screen while the writer is told not to draw (wanted() false). Not the same as
  // disallowing, which clears.
  void setPaused(bool paused);
  bool paused() const { return publisher_.paused(); }
  // Paused by the compositor, each frame, while an active backdrop (a dialog's blur or dim) lies over the slot's
  // picture, and resumed when it goes: a picture that changes under a backdrop makes the window blur the whole
  // stack again for every frame. setPaused() is then the compositor's.
  void setPauseUnderBackdrop(bool on);
  // Moves and resizes the rectangle. A new pixel size, scale or cell size is a new snapshot for the writer; the
  // picture on show stays (cut to the rectangle) until the writer's next one.
  void setRect(int row, int col, int rows, int cols);
  // Shows nothing until the next publish.
  void clear();
  // The slot is closed and detached. Also what the destructor does.
  void close();
  SlotGeometry geometry() const;

  // Whether the slot holds something the compositor has not shown yet (a published picture, or a clear), for a
  // program that shows a frame only when something changed.
  bool fresh() const { return publisher_.fresh(); }

  // For tests: pictures published, pictures the compositor took.
  uint64_t published() const { return publisher_.published(); }
  uint64_t loads() const { return publisher_.taken(); }

 private:
  template <class F>
  void change(F && edit, bool ask_frame);

  scene::Node node_;
  scene::Publisher publisher_;
  std::weak_ptr<SlotHost> host_;
  uint64_t key_ = 0;
  bool writer_taken_ = false;
};

}  // namespace cellui

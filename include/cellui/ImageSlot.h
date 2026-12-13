#pragma once

#include <cellui/FrameRequest.h>
#include <cellui/Image.h>
#include <cellui/Picture.h>
#include <cellui/StyleProvider.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>

namespace cellui {

class Plane;

// What a writer should draw: the size of the slot's rectangle in pixels, the display scale to draw text and line
// widths at, and whether the display takes float pictures (Picture::hdr). Set by the UI thread.
struct SlotGeometry {
  int width = 0, height = 0;
  int cell_width = 0, cell_height = 0;  // one cell, in pixels (a painter that lays out by cells)
  double scale = 1.0;
  bool hdr = false;
  bool empty() const { return width <= 0 || height <= 0; }
  bool operator==(const SlotGeometry &) const = default;
};

// Everything a writer needs to draw, as one immutable value: the geometry, the style (a snapshot of the
// application's provider, never modified; a program's own derived provider is cast back to its type where its
// colours are wanted) and a generation. The generation differs from the last whenever anything in the snapshot
// changed, and also when the slot comes back to be drawn (resumed after a pause, allowed again), so a writer that
// redraws when it differs from the generation it last published always redraws what the slot lost.
struct WriterSnapshot {
  uint64_t generation = 0;
  SlotGeometry geometry;
  std::shared_ptr<const StyleProvider> style;  // null only for an inert writer's
};

// The record the UI-side handle (ImageSlot), the writer's end (ImageSlotWriter) and the plane's compositor share.
// It is held by shared_ptr from all three, so it outlives the plane it is attached to.
//
// The latest picture and the geometry are under one mutex, held only for a pointer swap or a struct copy: neither
// the writer nor the UI thread ever waits for anything but the other's few instructions. (A mutex rather than
// std::atomic<std::shared_ptr>: that is not in every standard library cellui builds with, libstdc++'s is a lock
// in disguise that ThreadSanitizer cannot see through, and the picture's last reference is dropped outside the
// lock either way.)
struct ImageSlotState {
  explicit ImageSlotState(FrameRequester requester) : frame(std::move(requester)) { }

  // The compositor, once a frame: the latest picture, or none. UI thread.
  std::shared_ptr<const Image> load();
  // The writer: swaps `picture` in. False when closed or not allowed (nothing happens).
  bool store(std::shared_ptr<const Image> picture);
  // The UI thread: scopes may be drawn or not. Not allowed drops the picture, so allowing again shows nothing until
  // the next publish.
  void setAllowed(bool on);
  // The UI thread: paused keeps the picture on screen but the writer is not asked for another and a late
  // publish is refused, so what is shown does not change (a blurred backdrop over the slot would redo its stack
  // for every new picture). Unlike not allowed, nothing is cleared.
  void setPaused(bool on);
  // The UI thread: the writer sees it closed from now on, and the picture is dropped.
  void close();
  // The UI thread: each makes a new snapshot (a new generation) when it changes something. The picture stays.
  void setGeometry(const SlotGeometry & g);
  void setStyle(std::shared_ptr<const StyleProvider> style);
  SlotGeometry geometryNow();
  std::shared_ptr<const WriterSnapshot> snapshotNow();

  const FrameRequester frame;  // immutable
  std::atomic<bool> closed{ false };  // set under `mutex`; read anywhere
  std::atomic<bool> allowed{ false };  // the UI thread: scopes may be drawn now (set under `mutex`)
  std::atomic<bool> unconsumed{ false };  // a picture was accepted and the compositor has not loaded it yet
  std::atomic<bool> fresh{ false };  // stored since the compositor last loaded: a frame has something to show
  std::atomic<bool> paused{ false };  // set under `mutex`; read anywhere
  std::atomic<bool> pause_under_backdrop{ false };  // the compositor pauses it while a backdrop covers the picture
  std::atomic<bool> has_pixels{ false };  // geometry is not empty
  std::atomic<bool> writer_taken{ false };
  std::atomic<uint64_t> stored{ 0 };  // pictures swapped in
  std::atomic<uint64_t> dropped{ 0 };  // publishes that found it closed
  std::atomic<uint64_t> loads{ 0 };  // pictures the compositor took

 private:
  void remakeSnapshot();  // under mutex_

  std::mutex mutex_;
  std::shared_ptr<const Image> image_;
  SlotGeometry geometry_;
  std::shared_ptr<const StyleProvider> style_;
  uint64_t generation_ = 0;
  std::shared_ptr<const WriterSnapshot> snapshot_;
};


// The writer's end of a slot, for one other thread (move it there; it cannot be copied). It never touches the plane
// tree, never keeps a plane alive, and never waits for a frame or for the UI thread. A default one is inert: it is
// never open, never worth drawing and publishes nothing, which is what a program that shows nothing (headless)
// hands its drawing thread.
class ImageSlotWriter {
 public:
  ImageSlotWriter() = default;
  ImageSlotWriter(ImageSlotWriter &&) noexcept = default;
  ImageSlotWriter & operator=(ImageSlotWriter &&) noexcept = default;

  // The slot has not been closed (the plane or the handle is not gone). A thread that sees false should stop.
  bool open() const { return state_ && !state_->closed.load(std::memory_order_acquire); }
  // Whether the slot takes a picture now: open, allowed, not paused and there are pixels to draw. A writer that
  // keeps its readings up to date while a picture waits asks this.
  bool accepting() const { return open() && state_->allowed.load(std::memory_order_acquire) && !state_->paused.load(std::memory_order_acquire) && state_->has_pixels.load(std::memory_order_acquire); }
  // Whether drawing is worthwhile: accepting, and the last picture published has been taken by the compositor, so
  // a writer draws at most one picture for each frame composed, at whatever rate frames are. A check, never a wait.
  bool wanted() const { return accepting() && !state_->unconsumed.load(std::memory_order_acquire); }
  // What to draw with, as the UI thread last set it: one snapshot, so the size, the scale and the colours agree.
  // Cheap (a lock for a pointer copy); take it once per picture. Never null.
  std::shared_ptr<const WriterSnapshot> snapshot() const;

  // Shows `picture`, complete, in place of the last one, and asks for a frame (coalesced, answered at the pacer's
  // rate). False when the slot is closed or scopes are not allowed: nothing was done. The version is the process's atomic
  // counter's.
  bool publish(Picture picture);

 private:
  friend class ImageSlot;
  explicit ImageSlotWriter(std::shared_ptr<ImageSlotState> state) : state_(std::move(state)) { }
  std::shared_ptr<ImageSlotState> state_;
};

// The UI thread's handle on a rectangle of a plane that another thread draws: not a widget, not a plane, owns no
// events. Destroying it (or the plane) closes the slot. UI thread only, except for what the writer end does.
//
// The compositor loads the latest picture once per frame and places it as an ordinary image: at its own pixel
// size from the rectangle's top-left cell, cut off at the rectangle's edges (a picture smaller than the
// rectangle leaves the rest of it as the plane's cells are). So a slot works wherever a placed image does.
class ImageSlot {
 public:
  ImageSlot() = default;
  // Attaches a slot to cells (row, col) .. +rows, +cols of `plane`. Its geometry is read from the plane now (cells
  // times the cell's size in pixels). `frame` is what the writer's publishes ask for a frame with
  // (Application::frameRequester()); the default asks for none. Nothing is worth drawing until setAllowed(true).
  ImageSlot(Plane & plane, int row, int col, int rows, int cols, FrameRequester frame = {});
  ~ImageSlot() { close(); }
  ImageSlot(const ImageSlot &) = delete;
  ImageSlot & operator=(const ImageSlot &) = delete;
  ImageSlot(ImageSlot && other) noexcept : plane_(other.plane_), state_(std::move(other.state_)) { other.plane_ = nullptr; }
  ImageSlot & operator=(ImageSlot && other) noexcept;

  // Attached and not closed (a plane that cannot show it closes it at once).
  bool open() const { return state_ && !state_->closed.load(std::memory_order_acquire); }
  // The writer's end; one writer per slot, so a second call gives an inert one.
  ImageSlotWriter writer();
  // Whether scopes may be drawn now (the same conditions the UI uses for its own scopes); a writer's wanted().
  // Disallowing clears the slot, and a publish that comes after it is refused, so allowing again shows nothing
  // until the next publish and never a stale reading; allowing again is a new generation, so the writer redraws.
  void setAllowed(bool allowed);
  bool allowed() const { return state_ && state_->allowed.load(std::memory_order_acquire); }
  // Keeps the last picture on screen while the writer is told not to draw (wanted() false). Not the same as
  // disallowing, which clears.
  void setPaused(bool paused);
  bool paused() const { return state_ && state_->paused.load(std::memory_order_acquire); }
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
  SlotGeometry geometry() const { return state_ ? state_->geometryNow() : SlotGeometry{}; }

  // Whether the slot holds something the compositor has not shown yet (a published picture, or a clear), for a
  // program that shows a frame only when something changed.
  bool fresh() const { return state_ && state_->fresh.load(std::memory_order_acquire); }

  // For tests: pictures published, publishes that found it closed, pictures the compositor took.
  uint64_t published() const { return state_ ? state_->stored.load() : 0; }
  uint64_t loads() const { return state_ ? state_->loads.load() : 0; }

 private:
  SlotGeometry geometryFor(int rows, int cols) const;

  Plane * plane_ = nullptr;
  std::shared_ptr<ImageSlotState> state_;
};

}  // namespace cellui

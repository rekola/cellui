---
paths:
  - "include/cellui/scene/**"
  - "include/cellui/{ImageSlot,CellSlot,SlotGeometry,FrameRequest,FrameRequester,SurfacePlane}.h"
  - "src/scene/**"
  - "src/Surface*"
  - "src/{ImageSlot,CellSlot,FrameRequest,FrameRequester,PresentationHost,ImageVersion}.cpp"
  - "tests/{Scene*,Surface*,ImageSlot,CellSlot,FrameRequest,CanvasThreads}Tests.cpp"
---

# The scene and drawing from other threads

`docs/scene.md` explains the API; `plans/concurrent-scene-proposal.md` is the design. The plane tree is moving onto it.

## The scene (`cellui/scene/Scene.h`)

- A tree any thread may change and none can break. The application has the `Owner`; a thread holds `Node` handles (never a
  pointer into the tree) and begins a `Transaction` from one.
- `commit()` takes a sequence number and appends in one critical section. The owner's `drain()` applies commits in order,
  each whole, at the start of every loop turn, whether or not a frame is shown.
- An operation on a dead, foreign, root or not yet created node, a cycle, or a create past `max_nodes` is dropped and counted
  (`Owner::counters()`), and from a `StrictScope` thread fails loudly.
- Content is one immutable value, a `CellGrid` or a picture. `publish()` is refused at the call when not ready, gone, hidden or
  paused. It raises `unconsumed`, which `Owner::consume()` lowers when a frame took the content.

## Composing a frame (`SurfacePlane::refresh()`)

1. The root plane keeps a scene with a node for each plane (`src/SurfaceScene.cpp`). Place, size, shown, effects, scroll and
   sibling order are committed and applied when they are set.
2. At `refresh()` each plane written to since the last one (`touched()`) freezes its cells, text runs and pictures
   (`src/SurfaceFreeze.cpp`), committed as one transaction and drained. Content is a whole grid, so it is not sent at every
   write.
3. `scene::SceneCompositor`, held by `src/PresentationHost.cpp`, composes the frame from the nodes alone; the root hands out
   the layers, areas, hit areas, pictures and text runs through `take*()` (`FrameState`).

- A picture or an image slot is a node under its plane, drawn with its parent's cells and under its other children.
- What a plane last froze is its own (`published_`), and nothing is keyed by an address but the plane's owner tag (hit areas).
- When nothing was applied since the last frame, the last one is handed out again (`sceneReuses()`), in microseconds;
  `composeNextRefresh()` is for a caller that wrote over the cells it was given.
- The writing side does not link the compositor. `tests/SurfaceCommitTests.cpp`, built without it, holds the contract: each
  setter writes its operation once and nothing for the same value, and each way of drawing reaches the node at the next refresh.

## Asking for a frame

`Application::frameRequester()`: `request()` from any thread. Requests coalesce, the pacer's rate still holds, and it is safe
after the application has gone.

## `ImageSlot`: a rectangle of a plane whose picture a writer thread draws

- The UI thread owns the handle (`setRect()`, `setAllowed()`, `clear()`, `fresh()`) and hands `writer()` to one thread.
- `wanted()` says whether drawing is worth it: open, allowed, not paused, with pixels, and the last picture taken by a frame.
  So a writer draws at most one picture per composed frame, with no rate from the UI; it is a check, never a wait.
  `accepting()` is for keeping readings current while a picture waits.
- `snapshot()` is everything it draws with, immutable (`generation`, `SlotGeometry`, the style). Redraw when the generation
  differs from the one last *published*; a refused publish was not one. A new size, style, resume or allowing again changes it.
- The old picture stays until the next publish after a resize. Not allowed drops the picture; `setPaused()` keeps it.
  `setPauseUnderBackdrop(true)` pauses the slot while an active backdrop lies over it.
- A hidden plane disallows its slots, which the scene hears at the next frame. The plane closes them when it goes; a writer
  that sees `open()` false stops.
- A program that shows a frame only when something changed adds `fresh()` to its own test.
- A display with no pictures gives a slot no pixels: the program keeps its cell path there.
- `CellSlot` is the same for a `CellGrid` and works on every display; blank cells show the plane's own.

## Rules for a writer

- The style is `StyleProvider::snapshot()`, read from another thread for good, so a provider holds plain values and caches
  nothing. The live one is changed in place on the UI thread, which then says `Application::stylesChanged()`.
- Draw with canvas on a context of the thread's own (`nativeLinearContext()`), count the time under `Stage::WRITER_RENDER`
  (`StageStats::markWriterThread()`) and take versions from `nextImageVersion()`.
- Placement keys and the root's shared image registry are UI-thread-only: a writer never reaches them.
- Check with `-DCELLUI_ENABLE_TSAN=ON`; `tools/tsan.supp` is for the uninstrumented Cairo.

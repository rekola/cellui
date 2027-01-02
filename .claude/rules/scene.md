---
paths:
  - "include/cellui/scene/**"
  - "include/cellui/{Slot,ImageSlot,CellSlot,SlotGeometry,FrameRequest,FrameRequester,SurfacePlane}.h"
  - "src/scene/**"
  - "src/Surface*"
  - "src/{Slot,ImageSlot,CellSlot,FrameRequest,FrameRequester,PresentationHost,FrameRenderer,RenderWorker,ImageVersion}.cpp"
  - "src/{FrameRenderer,RenderWorker,DialogSelection,FrameFeedback,FrameNotes,StepPacer,Presenter}.h"
  - "tests/{Scene*,Surface*,ImageSlot,CellSlot,FrameRequest,CanvasThreads,FramesApart,RenderWorker}Tests.cpp"
---

# The scene and drawing from other threads

`docs/scene.md` explains the scene API and surface ownership.

## The scene (`cellui/scene/Scene.h`)

- A tree any thread may change and none can break. The application has the `Owner`; a thread holds `Node` handles (never a
  pointer into the tree) and begins a `Transaction` from one.
- `commit()` applies its operations at once, whole, on the thread that commits, under the scene's one lock. The compositor
  holds that lock only to copy the nodes (`Owner::state()`); what a commit replaced is freed, and the log and the failure
  handler are called, after it was let go.
- A transaction may stay open for long: it drops what later operations replaced, and nodes both created and destroyed in it.
- An operation on a dead, foreign, root or not yet created node, a cycle, or a create past `max_nodes` is dropped and counted
  (`Owner::counters()`), and from a `StrictScope` thread fails loudly.
- Content is one immutable value, a `CellGrid`, `Image` or `Graphics`. `publish()` is refused at the call when not ready, gone, hidden or
  paused. It raises `unconsumed`, which `Owner::consume()` lowers when a frame took that content: what came after the
  frame's copy stays unconsumed.

## Composing a frame (`SurfacePlane::refresh()`)

1. The root plane keeps a scene with a node for each plane (`src/SurfaceScene.cpp`). What is set on planes and slots (place,
   size, shown, effects, scroll, order, new and destroyed ones) is collected in **one open transaction**.
2. `flushScene()`, the end of `Application`'s frame step and the first half of `refresh()`, freezes the cells, text runs and
   pictures of each plane written to since the last one (`touched()`, `src/SurfaceFreeze.cpp`) into it and commits it. So a
   frame never shows a plane at its new place with its old cells. A frame hook that refuses leaves it open.
3. `scene::SceneCompositor`, held by `src/PresentationHost.cpp`, composes the frame from the nodes alone. A root made on a
   `CellBuffer` (a test's) has one of its own and hands out the parts through `take*()` (`FrameState`); an application's root
   only writes the scene.

- A picture, graphics recording or image slot is a node under its plane, drawn with its parent's cells and under its other children.
- Graphics recordings never carry canvas handles, UI pointers or hit identities. Drawing commands create no hit regions. The compositor rasterises and retains their pictures, keyed by immutable identity and raster parameters.
- What a plane last froze is its own (`published_`), and nothing is keyed by an address but the plane's owner tag (hit areas).
- A frame is composed for a time. While a `ScrollGlide` or `Band::row_glide` in it is on its way, `FrameRenderer` asks for the next by itself, for times on the grid of the display's refreshes.
- When nothing was committed since the last frame and nothing moves, the last one is handed out again (`sceneReuses()`), in microseconds, unless it had layers, which the backend was given: it is then composed again;
  `composeNextRefresh()` is for a caller that wrote over the cells it was given.
- The writing side does not link the compositor. `tests/SurfaceCommitTests.cpp`, built without it, holds the contract: each
  setter writes its operation once and nothing for the same value, and all of it reaches the scene at the next refresh, in one
  commit.

## An application's two halves

- `Application::frameStep()` is the application's: the frame hook, the animations, the program's drawing, and the commit, with
  `FrameNotes` (where text goes, the planes and the focus for a backend that wants them).
- `FrameRenderer` makes frames: it copies the scene, composes it and gives it to the backend. The halves share the scene and
  `FrameFeedback` (the last frame's number and time, the hit areas by frame, the text to
  select from) and nothing else: a new thing that both need goes with the commit or comes back as a value.
- **A step that changes nothing makes no frame**, however often it is asked for. `redrawScreen()`, `present()`, a new
  size, display or quality level force one, and a frame that did not reach the screen (`Backend::lastFrameShown()`) is made
  again.
- Where `Backend::framesApart()` is false the step is a part of the frame: both are done when the gate opens, so a late step is
  a late frame and movement stays even. Where it is true the application's steps go by `StepPacer` and its own clock, and the
  gate shows what was committed last (`TestBackend::setFramesApart()`).
- Where `Backend::framesOnWorker()` is true too, `RenderWorker` is the thread that has the `FrameRenderer`, the gate and all of
  the backend that is about showing frames; `Backend.h` says which calls those are. The application starts it and stops it
  first of all at its end. What it is told is the last of each kind, never a queue, and nothing but `stop()` waits for it.
  No backend for a screen says so yet; `tests/StallingBackend.h` does, and can hold a frame for as long as a test likes.
- A writer's publish asks the worker by itself (`FrameRequester` reaches both loops), so it needs no turn of the application's.

## Asking for a frame

`Application::frameRequester()`: `request()` from any thread. Requests coalesce, the pacer's rate still holds, and it is safe
after the application has gone.

## `ImageSlot`: a rectangle of a plane whose picture a writer thread draws

`Slot` is what it shares with `CellSlot`.

- The UI thread owns the handle (`setRect()`, `setAllowed()`, `clear()`, `fresh()`) and hands `writer()` to one thread.
- Opening, `setAllowed()` and `setRect()` reach the writer with the next frame step, which they ask for and which comes even
  if the frame hook refuses; a publish before that is refused, and the new generation makes the writer draw. The getters say
  what was asked for. Closing (also by the plane's end), `clear()` and `setPaused()` are heard at once, so a program can close
  a slot and join its writer.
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

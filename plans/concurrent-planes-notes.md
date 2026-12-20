# Concurrent plane writes: notes toward a plan

Notes, not the plan: they record how cellui is built today, the direction the
author wants, and where it meets the code, so whoever writes the plan starts
from the facts. Spans cellui, `rekola/canvas` and synth.

## Decisions

These come from a review of the notes and override them where they differ.

- **Superseded** (see `concurrent-scene-proposal.md`): the goal is a scene tree
  that is concurrent by construction, with a very small API, that no caller on
  any thread can put in a broken state. So the section "Rule for who may do
  what" no longer holds: structure changes (create, destroy, reparent, place,
  resize, show, order, effects, content) are not UI-thread-only; they are
  commands in transactions that the compositor applies. And the scene/content
  split is no longer postponed: it is the design. The slot, writer snapshot,
  pausing, consumption and any-thread frame request were its prototype and carry
  over. The decisions below that say a plane's cells stay UI-thread-only
  describe the widget layer's private surface, not the scene.

- Prove the design with one end-to-end case before any large refactor. The
  scene/content split inside `SurfacePlane` is postponed until the meter works
  and has shown what the simple approach cannot do.
- A picture is already an immutable `shared_ptr<const Image>` that reaches the
  backend as a placement. So the mechanism for the first slice is a **slot**
  holding the latest image, attached to a plane's rectangle, which the
  compositor reads once per frame.
- A pixel layer is a separate handle attached to a plane's rectangle, not a new
  kind of `Plane`. `Plane`'s API and all widgets stay unchanged.
- One writer thread per slot.
- A plane's own cells stay UI-thread-only, permanently as far as this work is
  concerned; a writer may publish a complete grid of cells through a slot (under
  investigation, not built: "Text scopes from the writer thread" below).
  Until it is built, displays without pictures keep today's path: results through
  `ThreadInbox` and cell charts drawn on the UI thread. The headless mode stays
  on that path for good: it needs the values and draws nothing.
- Each publish is a complete new image for now. Retained content, tiles, triple
  buffering and damage rectangles are postponed; the meter is small and redrawn
  in full. The writer-facing calls are shaped so that a later change of handover
  mechanism does not change the callers.
- Rate limiting is by consumption (built: `ImageSlotState::unconsumed`, `ImageSlotWriter::wanted()`/`accepting()`). A writer draws at most one picture
  per frame shown, with no rate from the UI. The slot tracks whether the last
  accepted picture has been consumed: when the compositor loads a newly published
  picture it marks the slot consumed, and `wanted()` is false while the last
  accepted picture is not. "Consumed" means composed, not presented by the
  backend (the pacer already accounts for the link). It is a check, never a
  wait: the visualization thread has other work and must not block on a slot.
  A slot that is paused, disallowed or not composed (plane hidden or scrolled
  away) must never stay unconsumed for ever while otherwise wanted; the unchanged-
  reading skips stay. A picture's data is then up to one frame interval old.
- The event and listener model ("Events without a widget tree") is a separate
  project: `events-without-a-widget-tree.md`.

Not in the first slice: moving or hiding planes from other threads (atomic place
and visible), resize and display-scale changes reaching the writer, retained
content, tiles, damage rectangles, the scene/content split, the event and
listener model, concurrent writes to cells, the spectrum and the heatmap.

## Status

Kept current as steps are completed.

- [x] Decisions recorded; events section moved out.
- [x] Step 1: ThreadSanitizer build (`CELLUI_ENABLE_TSAN` standalone, `SYNTH_ENABLE_TSAN`; `tools/tsan.supp` for the
  uninstrumented system libraries). No data race in cellui's or synth's own code. Not clean, all single-threaded or
  timing: `session_restores_the_terminal_when_killed` fails under TSan only (a fork child's `raise(SIGTERM)`
  returns: TSan defers the signal); one intermittent "unlock of an unlocked mutex" from `~FontFallback` ->
  `FcCharSetDestroy` (fontconfig's own mutex, one thread); the pacing harness's link-class check and two synth chord
  entry tests (wall-clock intervals) fail from TSan's slowdown. See the report.
- [x] Step 2: `FrameRequests`/`FrameRequester` (`FrameRequest.h`), `Application::frameRequester()`.
- [x] Step 3: `ImageSlot`, `ImageSlotWriter` (`ImageSlot.h`), `Plane::attachImageSlot()`, the atomic
  `nextImageVersion()`; `tests/ImageSlotTests.cpp` (the TSan publish/destroy test is
  `slot_publishing_thread_and_composing_ui_thread_with_the_plane_destroyed_in_the_middle`).
- [x] Canvas audit: `concurrent-planes-canvas-audit.md` (canvas unchanged); `tests/CanvasThreadsTests.cpp`.
- [x] Pre-step-4 follow-ups: `tools/tsan.supp` narrowed to `race:libcairo.so.2` (a race report with a Cairo frame; Cairo has no
  symbols here, so no function names to match) and `mutex:~FontFallback`; the `~FontFallback` warning is a TSan artefact
  of fontconfig's own cache lock (reproduces on every run in one thread, not during static destruction, no `FcFini`
  anywhere), no lifetime bug; a plain `synth_tests` run passes both chord-entry tests (they fail only from TSan's
  slowdown) and the plain pacing harness passes its link-class check (it too fails only under TSan); canvas
  (branch `claude/charming-galileo-gk9hrw`, its own commit): `std::call_once` for GDI+'s start-up,
  `Color::BLACK/WHITE/RED` const. **The Quartz and GDI+ findings of the canvas audit are from reading the code only and
  still need a run on those platforms, as does the GDI+ edit (not compiled here).**
- [x] Step 4: the level meter on the visualization thread. synth: `MeterSink.h` (what `VisualizationThread` calls with
  every block's levels), `ChannelLevels.h` (the bars' smoothing, shared with `ChannelMeter`), `MeterSlotSink` (keeps its
  own `ChannelLevels`, draws with `sparkline_image::renderPicture()` on the visualization thread, publishes to the
  meter's `ImageSlot`; skips unchanged readings, honours the profile's frame rate itself), `InteractiveUI::updateMeterSlot()`
  (allowed in Arrangement view with the scopes shown while `profile_.meter` or in its hold; cleared after the hold;
  styles re-sent on a theme change), `UI::meterSink()`. Result events leave the meter alone while it is on a slot
  (`meterOnSlot()`); displays with no pictures and headless keep the cell path. cellui: `ImageSlot::fresh()` (the frame
  hook shows a frame for a slot that has something new), the geometry carries the cell's size,
  `Stage::WRITER_RENDER`. Spectrum and heatmap are unchanged.
- Measured (GTK window under Xvfb, `gtk_window_measures_a_slot_publishing_every_frame_under_a_dialog`): a slot that
  publishes a new picture every frame under a dialog's backdrop makes the stack again each frame (0 of 60 frames from
  the kept stack, against 59-60 of 60 with the slot still) and the snapshot goes from about 0.1 ms to about 75 ms a frame
  on the software renderer the display gave (no DRI3 under Xvfb). That figure is not a GPU's and says nothing about a
  real display; it was not measured on one.

- Baseline and paused slots: under the same dialog a picture redrawn every frame with `drawImageAt()` (the path the
  spectrum uses) costs the same as a publishing slot (0 of 60 frames from the kept stack, about 100 ms a frame in both,
  one run of the test, on the Xvfb software renderer): the slot exposed the cost, it did not add it. A slot that
  pauses under the backdrop (`setPauseUnderBackdrop()`) has 59 of 60 frames from the kept stack, about 2.4 ms a frame.

- Writer snapshot: `ImageSlotWriter::snapshot()` gives one immutable `WriterSnapshot` (generation, geometry, style
  as `shared_ptr<const StyleProvider>`). The live provider is changed in place by the UI thread and every plane holds
  a reference to it, so a new *object* is a copy (`StyleProvider::snapshot()`, virtual, the derived type's own) made
  when the program says the style changed (`Application::stylesChanged()`); the root plane keeps the list of live slots
  and gives each the new copy. Both providers (cellui's and synth's) hold plain values only: no mutable member, cache,
  lazy computation or static state. A resume and being allowed again also bump the generation.

## Where the notes did not match the code

- `Image::version` comes from `nextImageVersion()`, a function-static, non-atomic counter in `SurfacePlane.cpp`, not
  from the root plane (as "not the root's" implies); placement keys (`nextKey()`) are the same kind of static. The
  version counter is now one atomic for the process (`Image.h`); keys stay UI-thread-only.
- canvas' Cairo backend draws text with Cairo's toy API (`cairo_select_font_face`), not Pango; Pango is the GTK
  window's.
- The painters (`trace_image`, `sparkline_image`, `dial_image`, `heatmap_image`, `waveform_image`) each record a
  `StageTimer(Stage::PICTURE_RENDER)`, so they touch the stage statistics from whatever thread draws (atomics, so
  race-free). The only reader is the per-second link log in `TerminalSession`, which prints the UI thread's CPU and each
  stage's share; a thread that called `StageStats::markWriterThread()` counts those renders as `writer_render`.
- The meter is gated by `profile_.meter` and the Arrangement view, not by `profile_.scopes` and
  `scopes_on_screen_` alone; and `handleVisualizationResultEvent()` says every result is applied for the spectrum
  and grid (only the meter and the grid skip unchanged readings).
- The scroll-layer branch of `compose()` places images in the plane's own coordinates, not the screen's, which the
  notes do not say; a slot goes through the same code.

## Goal

A thread other than the UI thread draws into something that is on screen,
without a hop through the UI thread: the visualization thread, with the FFT
result in hand, draws the spectrum or a level meter itself; another thread may
move that plane meanwhile. Not the audio thread: nothing here allocates or
blocks, so the audio side keeps handing numbers over with the rings it has.

The author's picture of the end state:

- a **thread-safe concrete representation of the screen and its layers**
  (what gets composed and shown), and
- above it a **document model** (widgets, focus, layout, commands) that is
  *not* thread-safe and is only ever touched by the UI thread;
- a layer whose content is a **pixel buffer** can be drawn into from any one
  writer thread (polygons, lines, text through canvas) and published; the
  canvases get thread-safe pixel buffers for that.

The nested tree (done) was the precondition: a plane's place is one value
relative to its parent, so a thread can move a plane without knowing where
its parent is.

## How it is built today

### The planes

`SurfacePlane` (cellui `SurfacePlane.h`, one class, ~330 lines of header) is at
once:

- **document-ish state**: parent and children, name, visible, elevation, mouse
  cursor, owner widget (`Plane::owner()`, which hit areas come from), the
  reader (a text field), corner radius, border, scrim, band, blend;
- **drawing state**: the pen (`style_`: fg, bg, weight, lift, zoom, ...), the
  `putstr()`/`putText()`/`fill()` API that writes through it;
- **content**: `CellBuffer local_` (a grid of `Cell`), `images_` (pictures
  placed over cells), `texts_` (proportional text runs);
- **compositor state, on the root**: `layers_`, `elevations_`, `placements_`,
  `text_runs_`, `hit_areas_`, `mouse_cursors_`, `borders_` — `mutable`,
  rebuilt by every `refresh()`.

`Plane` is the abstract face widgets draw on. It has a second implementation,
`HeadlessPlane` in synth's `HeadlessUI.cpp`, which draws nothing and only
carries the controller. A `Widget` owns a `unique_ptr<Plane>`
(`Widget(Plane& parent)` makes `parent.createChild()`), so widgets and the
concrete layer are one object graph, both UI-thread-only.

A `Cell` is a large struct and holds a `std::string text`, so it is not trivially
copyable; copying a grid allocates for anything past the small-string size.

### The frame

`SurfacePlane::refresh()` (root, UI thread) does everything:
`collect()` walks the tree to `Paint`s (position, clip, height) and sorts by
height; `compose()` writes each plane's cells into the root's `CellBuffer`,
setting aside a `BackdropLayer` for every backdrop (blur, dim) and every plane
that scrolls by a fraction of a cell; it also builds `ElevatedArea`s (shadows),
`CellBorder`s, `TextRun`s, mouse cursor areas and hit areas.

What goes to the display is plain data: the composed `CellBuffer`, the
`ImagePlacement`s (`shared_ptr<const Image>` each) and a `FrameInfo` of
vectors. `Backend::present()` / `presentTaking()` take them, **on the UI
thread**; `Backend::requestFrame()` is documented UI-thread-only. The terminal
encoder, the GTK window and Win32 only read what they are given.

So the system *already* has the shape the author describes in one respect:
between "what the widgets draw" and "what the backend shows" there is a
concrete, value-like frame. What is missing is that the thing before the
compositor (the plane tree with its cells) is owned by the UI thread, and that
the compositor is one UI-thread pass over it.

### Pictures

A chart is rendered on the UI thread: `trace_image::renderPicture()` makes a
canvas context (`nativeLinearContext()`), draws, copies the pixels out as a
`Picture` (8-bit `pixels` or float `hdr` with `hdr_scale`/`hdr_peak`), and
`Plane::drawImageAt()` / `drawHdrImageAt()` wraps them in an `Image` with a
new version. Backends upload on a version change. So a picture is already a
`shared_ptr<const Image>` that nothing mutates afterwards: the right shape to
hand across threads. What is wrong is only who makes it and how it gets from
one thread to the other.

`drawSharedImageAt()` keeps a registry of pictures by key in the root
(`shared_images_`, an unguarded `std::map`): UI-thread only, and meters would
not use it anyway (each frame is new).

The visualization thread today sends `VisualizationResultEvent`s through
`ThreadInbox`; `InteractiveUI::handleVisualizationResultEvent()` copies the
FFT bins, compares with the last, and feeds `LineChart`, the heatmap and the
level meter on the UI thread, which render pictures there. That is the
hop the goal removes. (It also does throttling and blanking by link class; see
`PerformanceProfile.h`.)

### What is already thread-safe

`ThreadInbox` (a mutex-guarded queue, drained on the UI thread, wakes the
loop), `RealtimeRing` (lock-free, trivially copyable payloads of up to 64
bytes), `Wakeup`, `StageStats`' atomics, `NativeContext`: Quartz's font cache
is `thread_local`, GDI+ is initialised once. Nothing in the planes, `Image` or
the backends is.

## Direction

### Three layers instead of two

1. **Scene** (thread-safe, concrete): a tree of layer records. Each has a
   place relative to its parent, a size, visible, elevation, band and blend,
   and a **content slot**. This is what the compositor reads.
2. **Content** (what a slot holds), of two kinds:
   - *cells*: the `CellBuffer` plus runs and placed images, as now;
   - *pixels*: a `shared_ptr<const Image>` (8-bit or float) with its pixel
     size, scale and peak.
3. **Document** (UI thread only): widgets, focus, layout, commands. Owns
   handles to scene layers; does everything it does today.

`Plane` keeps being what widgets draw on, so no widget changes. Underneath,
`SurfacePlane` becomes a UI-thread wrapper that owns a scene layer and writes
into its cell content; the pen state and the `putstr()` family stay on the
wrapper, since they are drawing-API, not scene. The compositor then walks the
scene, not the widgets' planes. The split is also what a later compositor
thread would need, but that is not a goal here.

### Rule for who may do what

*Superseded: see the first entry under Decisions.*

- UI thread: create and destroy layers, reparent, resize, change content kind,
  change anything that affects hit testing or focus.
- A layer's **place** (row, col in the parent) and **visible**: any thread, as
  one atomic value each (row and column packed in a 64-bit word so a move is
  never half seen). The compositor loads them once per frame.
- A **pixel layer's content**: one writer thread at a time (the thread that
  owns the handle). The content is *retained*, like the text cells and like an
  HTML5 canvas: nothing clears it but `clear()`, and drawing adds to what is
  there. The writer draws (which publishes nothing), then `publish()`es the region it changed:
  the compositor sees the previous complete state or the new one, never a
  mixture, and the writer never waits for the UI thread nor the UI thread for
  the writer. See "Retained content" for how.
- A **cell layer's content**: UI thread only, as now. Concurrent writes to
  cells are not needed for meters (they are pictures, or one-row sparklines
  that can be pictures) and would force `Cell` to become trivially copyable
  (interned or inline text). Left out on purpose; revisit only if a use shows.
- Lifetime: the writer's handle is to the content slot, not to the tree node.
  When the UI thread destroys the layer the slot is closed and a later
  `publish()` does nothing. The writer never keeps a plane alive and never
  touches the tree.

### Asking for a frame from another thread

`Backend::requestFrame()` is UI-thread only. A publish has to cause a frame,
coalesced: an atomic "frame wanted" flag plus the loop's `wake()` (as
`ThreadInbox` already wakes), checked where the loop turn starts. Frame
pacing (`FramePacer`, the app's link-class cap in `frameDue()`) stays the
UI thread's: a writer that publishes at 200 Hz still yields frames at the
pacer's rate, and the compositor reads only the latest picture. A writer
should be able to ask whether it is worth drawing (`wanted()`: the layer is
visible, on screen, and the link class allows scopes), so a hidden scope costs
nothing; today that decision is `scopes_on_screen_` and `profile_.scopes` in
`InteractiveUI`.

### Canvases (`rekola/canvas`)

The author expects canvas can have thread-safe pixel buffers.
What is needed from canvas:

- a drawing target a writer thread owns that keeps its content between calls (no automatic clear; `clear()`/`clearRect()` when wanted), whose pixels can be handed over
  without a copy where the backend allows (Cairo image surfaces share their
  data; Quartz and GDI+ may need a copy), and a way to make it a
  `cellui::Image` / `Picture` (8-bit, or float with scale and peak);
- a published copy of the part that changed (`getImageData()`'s shape: a
  rectangle of pixels out), so drawing the next stroke never touches what is
  on screen;
- the guarantee that independent contexts on different threads do not share
  state: fonts and glyph caches (Quartz has a per-thread cache already; Cairo's
  and Pango's font maps, and GDI+'s global state, need checking), colour-space
  conversion tables, and `startNativeLibrary()`;
- text, lines and polygons through the same context, so a meter draws its
  scale labels without touching the UI thread. (Today text for charts is laid
  out by the display from cell text runs; a pixel layer's text is canvas',
  which means a font the display has and a size that follows the display
  scale, both of which the writer must be told: `displayScale()`, cell pixel
  size.)

The painters in cellui (`TraceImage`, `SparklineImage`, `WaveformImage`,
`HeatmapImage`, `DialImage`) take values and a look and return a picture;
they would run on the writer's thread unchanged as long as they only use their
own context.

### Retained content

The first sketch redraws the whole picture every time, which is the easy case:
a fresh buffer each frame, cycled. A raytracer is the opposite: it renders
more of the same picture each time a scanline is ready, and what was drawn
stays. The text cells already work this way (a plane keeps what was written
until `erase()`), so a pixel layer should too, not behave like a throw-away
frame.

That changes what is handed over, since a plain swap of two buffers shows the
writer a buffer that lacks the last scanlines. Three ways, to be measured:

1. **Tiles.** The writer keeps one canvas surface for good. `publish(rect)`
   copies out only the rectangle (or the bands of rows) that changed into new
   immutable tiles; the layer's published picture is a set of `shared_ptr`
   tiles in which the unchanged ones are shared with the last version. The
   copy is proportional to what changed (a scanline), the compositor sees a
   consistent set of tiles, and the backends already think in damage: the
   kitty encoder edits a rectangle in place (`editKitty()`), the CPU bloom
   recomputes only the changed rectangle (`HdrFlattenState`), the GTK window
   uploads per picture version. A `damage` rectangle on the published `Image`
   would let them skip the rest.
2. **Triple buffer with carry-over.** The writer's back buffer starts as the
   last published one plus the rectangles published since it was last the back
   buffer. Same damage tracking, but whole-picture buffers instead of tiles,
   and a copy-forward of the changed rectangles each swap.
3. **One shared buffer, scanline at a time.** The writer writes into the
   buffer the compositor reads, and publishes with a release store of "rows
   valid up to here". Cheapest, but the compositor can read a row while it is
   written unless rows are written once and never again, which is true for a
   raytracer and false for a stroke, so it is a special case at best.

Whatever is chosen, drawing never publishes. Every drawing call, `clear()`
included, only changes the writer's own canvas and adds to its dirty region;
`publish()` sends the accumulated region (or a rectangle the writer names) and
empties it, so a `clear()` followed by the new content shows as one change and
a half-drawn frame is never visible. `clear()` is not special: it dirties the
whole rectangle, like a fill. Nothing is drawn between publishes that the
compositor can see.

 `resize()` is UI-thread-only and says what
happens to the content (kept in the overlap, cleared, or scaled: HTML5 clears;
a raytracer wants to be told and start again), and a layer that is hidden or
scrolled away keeps its content, since the writer may be a render that takes a
minute.

A display with no pictures has no pixel layer to show; a writer that is
expected to draw there too needs the cell fallback (see the open questions),
and a raytracer does not.

### The document side

Nothing in widgets needs to become thread-safe. A widget that shows a
concurrently drawn thing (say the arrangement view's scope row) owns a
`PixelLayer` handle; the app hands the writer thread the *other* end (the
writer handle, plus a way to read the current size in pixels and the display
scale). Layout still decides rows and columns on the UI thread, and the size
reaches the writer as a message; the writer redraws at the new size on its
next publish (until then the compositor scales or clips the old picture).

### Events without a widget tree

Moved to `events-without-a-widget-tree.md`: a separate project, not part of the
concurrent-drawing work.

## Example usage (sketches: the names are not decided)

### A visualization thread draws a meter itself

The UI thread makes the layer and hands the thread the writer end; nothing
else about the thread changes.

```cpp
// UI thread, when the arrangement view builds its scope row.
cellui::PixelLayer meter = scope_plane.createPixelLayer();   // a layer over the plane's cells
meter.placeIn(scope_plane, 0, 0);                            // the layer's place is atomic from here on
visualization_.setMeterWriter(meter.writer());               // the writer end: one thread may use it

// Visualization thread, each time it has a result.
void VisualizationThread::publishMeter(const std::vector<float> & loudness) {
  auto & out = meter_writer_;
  if (!out.wanted()) return;                  // closed, hidden, or the link class has no scopes
  auto size = out.pixelSize();                // set by the UI thread from the layer's cells and the display scale
  auto & target = out.canvas();               // the layer's own canvas: it keeps what was drawn, so a redraw clears first
  target.clear();
  drawLevelBars(target, loudness, size);      // lines, polygons and text through canvas, as the painters do
  out.publish();                              // shows the cleared-and-redrawn picture as one change; asks for a frame; never blocks
}
```

The UI thread never sees a half-drawn picture and never waits. A move from a
third thread is `meter.moveTo(row, col)`, one atomic store.

### A widget detached from the widget tree

Some things have no business in the widget tree: no focus, no keys, no
pointer, no layout beyond a rectangle. A scope or a meter is one. The handle
above is that: not a `Widget`, not attached, owning no events. A widget (or a
plain layout function) places it; a program may also hold it directly.

```cpp
// Anywhere on the UI thread: a rectangle on the screen that something else paints.
cellui::PixelLayer scope = app.root().createPixelLayer();
scope.placeIn(app.root(), 2, 40);
scope.resize(8, 30);                        // cells; UI thread only, the writer is told the pixel size
std::thread([w = scope.writer()]() mutable {
  while (w.open()) {
    auto bins = waitForSpectrum();          // this thread's own work
    if (w.wanted()) { drawSpectrum(w.canvas(), bins, w.pixelSize()); w.publish(); }
  }
}).detach();
```

When the layer is destroyed `open()` turns false and `publish()` does
nothing, so the thread ends without being joined by the UI thread's teardown.

Where the display has no pictures the layer shows nothing (or its cell
fallback; see the open questions), so a writer asks `wanted()` first.

### A raytracer filling an on-screen buffer scanline by scanline

```cpp
cellui::PixelLayer view = panel.createPixelLayer();
view.placeIn(panel, 1, 1);
view.resize(30, 80);

std::thread([w = view.writer(), scene]() mutable {
  auto size = w.pixelSize();
  w.clear();                                     // the canvas only; shown with the first publish
  for (int y = 0; y < size.height && w.open(); y++) {
    renderScanline(w.canvas(), scene, y);        // draws into the layer's own canvas, adds to what is there
    w.publish({0, y, size.width, 1});            // the scanline (and the first clear) shows at the next frame; the rest is untouched
  }
}).detach();
```

The compositor shows whatever has been published so far, so the picture fills
in from the top while the thread works. A later `w.clear()` and a second pass
start the next render; a pan or a changed camera is a UI-thread message that
the thread reads between scanlines.

## What to check before writing the plan

- Does anything in the compositor depend on a plane's cells being stable
  across the pass in a way a pixel layer would break? (Bands, scroll layers,
  backdrops under a pixel layer: a pixel layer should be allowed anywhere a
  placed image is.)
- Window backends: the GTK window uploads a texture per `Image` version and
  keeps the stack cache keyed on prints of everything composed. A layer that
  publishes every frame invalidates the stack under it every frame; measure
  with a dialog open over a live scope.
- The terminal: a picture that changes every frame costs link bytes. The link
  class already limits scopes; a writer must still be told to stop.
- Where `Image` is built from a writer's buffer, the `version` must come from
  an atomic counter, not the root's.
- `shared_images_` and the stage statistics must stay off the writer path.
- A thread-sanitizer build (`-DSYNTH_ENABLE_SANITIZERS` is ASan and UBSan
  only) and a test that publishes from a thread while the UI composes. That
  test is what proves the claim; without it the design is a wish.
- `HeadlessUI`: pixel layers need a no-op writer there, since the
  visualization results are used for the status output.

## Order, if it holds up

1. Atomic place and visible; a frame request from any thread. Small, and
   already useful: a thread can move a plane.
2. The scene/content split inside `SurfacePlane`, with cell content as it is
   and no change to widgets. The compositor reads the scene.
3. Pixel content and `publish()`; a test with a writer thread under TSan.
4. canvas: owned, cycled targets and the thread-safety audit.
5. Move one scope (the level meter is the simplest: a bar and a lamp) off the
   UI thread end to end, then the spectrum and the heatmap.

Steps 1 and 2 change no behaviour and can be tested with what exists.

## Open questions

- Is a pixel layer a kind of plane (`Plane::createPixelChild()`), or a
  separate handle that is attached to a plane's rectangle? The second keeps
  `Plane`'s API as it is and puts the cells and the picture in the same cells
  region, like `drawImageAt()` does today.
- One writer per layer, or may a layer be written from a pool? One writer per
  layer is much simpler and is all the use case needs.
- Tiles, a triple buffer with carry-over, or a shared buffer with a valid
  row count? Measure the copy cost against a 4K float picture for a scanline
  and for a whole redraw at 60 Hz; the meter wants the second, the raytracer
  the first. Tiles give both, and the pool of tiles takes the place of the
  pooled buffers.
- Does the published `Image` carry a damage rectangle, so backends redo only
  what changed (the kitty edit and the CPU bloom already can)?
- Does a pixel layer have its own pixel size (and so need to be told the
  display's), or is it always the layer's cells times the cell size? The
  first lets the writer draw at the display scale and be sharp.
- Cells on another thread: truly never, or only for a one-row sparkline on
  displays with no pictures (the terminal without a graphics protocol)? Those
  displays have the cell versions in `term/CellCharts.h`, which are text. That
  case may force the cell question after all.

## Text scopes from the writer thread (investigation, not built)

The cell versions of the meter and the scopes (`term/CellCharts.h`) draw through
the `Plane` API, on the UI thread. Wanted: the writer draws them into a private
grid and publishes the whole grid as an immutable value through a slot; the
compositor loads it once a frame and composes it into the plane's rectangle,
with the writer snapshot, pausing and consumption unchanged.

What the cell charts use of a plane: `setFgColor()`, `setBgColor()`, `putstr()`
and `getStyles()` (the sparkline, the trace, the waveform row), and for the
heatmap a `HeatmapChart` widget (a child plane, `getDim()`, the same four calls).
Nothing else: no images, text runs, bands, lifts or backdrops.

- **(a) A detached `SurfacePlane` as the scratch surface**: works today with no
  change to cellui. Nothing it touches on this path is shared: the pen is a
  member, `putstr()` writes the plane's own `CellBuffer`, the only static in the
  plane code is `nextKey()` (non-atomic, used only by slot and image placement),
  the shared-image registry, stage statistics and the widget registry are per
  root or never reached. Style resolution is `getStyles()`, a reference bound at
  construction: a scratch plane built with `*snapshot->style` can only see the
  snapshot, so it is rebuilt when the generation changes (3 us to 164 us for 180
  to 2880 cells). The charts' own `Charts` object holds two flags and is const.
- **(b) A cell surface extracted from `SurfacePlane`**: the charts take
  `Plane &`, so the surface must be a `Plane` (14 pure virtuals, reader and
  `createChild()` among them) or every chart signature, `LineChart` and
  `HeatmapChart` change; the extraction itself moves the pen, `putstr()` and the
  buffer out of a 1061-line `SurfacePlane.cpp` and is the scene split in small.
  It buys a compile-time guarantee that a writer cannot reach tree or compositor
  state.

Composition: the grid is a layer of its plane, over the plane's own cells in the
slot's rectangle (as a placed image is), a blank cell of the grid transparent;
`compose()` reads a slot's cell where it reads `local_`'s, in the scroll path
over the copy it makes. Not allowed shows the plane's own cells again, so the
UI-thread cell path is the fallback under it. A grid carries no `image`,
`text_run`, `lift` or `backdrop` (the slot refuses a grid that has any); a
proportional text run cannot be in it, since the scratch root says the display
has none. The slot's geometry needs rows and columns, since a display with no
pictures has no pixel size and `has_pixels` is false there today.

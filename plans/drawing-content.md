# Drawing content in the scene

Widgets describe what they draw, the scene carries it, and the render worker rasterises it on the CPU. The result is a
picture, shown by each backend exactly as pictures are shown today. None of the Shapes API is built yet; a plain trace
already has a specialised CPU rasteriser in `trace_image`.

There are two graphical content APIs:

- **Pixels**, the present one (`drawImage()`, `drawHdrImage()`, `ImageSlot`), for what is pixel data by nature.
- **Shapes**, the new one, for everything with geometry.

Cell grids remain scene content in their own right. canvas stays as the general CPU rasteriser. It is an implementation
detail, not part of the Shapes API or the scene format.

## Why

- The application thread describes geometry and appearance. The render worker ([render-thread.md](render-thread.md))
  turns it into pixels; a drawing replaced before the worker takes it need not be rasterised. Moving an already
  rasterised bitmap to the worker alone does not remove its drawing cost from the application thread.
- Vulkan and the 2D fallback consume the same CPU-generated pictures, including HDR where supported. The CPU
  renderer is shared, not a second implementation for each display. Moving to a different display does not change
  how a widget describes geometry.
- An optional native GPU implementation can bypass rasterising and uploading a picture if a measured cost warrants
  it. It is not needed to introduce Shapes or migrate any painter.

This extends the approved render-thread design. It does not change its threading model, order of backend migrations
or acceptance criteria. The renderer consumes shapes on the render worker where the backend has one; a backend still
on one thread can use the same implementation until it moves rendering off the application thread.

## Shapes

A third kind of scene content beside a cell grid and a picture: an immutable list, published like the others, clipped and
scrolled by the scene. The list and a view transform can be published independently. The renderer resolves geometry,
transform, clip and raster placement together. The scene describes appearance as well as geometry: colours, stroke width, radius, gradients,
fonts, opacity and order. The widget and shared styles choose these; the backend implements their presentation.
It does not invent a separate theme.

Ordinary shapes have explicit geometry. Positions can be in fractional plane cells; radii, stroke widths, gaps and
other display-sized lengths can be in logical px, scaled by the display's HiDPI scale exactly once. A VR display
can map logical px to apparent size. Layout/world-space distances are distinct from display-sized lengths, not
another name for px. Colours are linear Rec.2020, past white too.

| Shape | Used by |
|---|---|
| Rectangle, rounded or not | backgrounds, bars, meters, controls |
| Line through points, with a colour at each or a gradient, solid or dashed | traces, curves, graph edges |
| Area between a line and a base, with a gradient | traces |
| Circle and arc, filled or stroked | dials, knobs, lamps |
| Marker, with a size and style | graph nodes, point marks |
| Filled path | controls |
| Text run | labels in any of them |
| Clip | all |

A marker is a point symbol, not necessarily a disc or a sphere: a filled circle in a 2D picture, a sprite or billboard
in a spatial display. Explicitly two-dimensional circles and arcs remain useful shapes. Other spatial primitives can
be added when needed. The list grows only where a painter needs it; check what each painter uses of canvas when moving it.

A primitive must be described as data with canvas-independent geometry and appearance: no canvas types, handles,
contexts, paths, fonts, callbacks or arbitrary drawing commands in the public API or immutable scene. Keep semantics
amenable to GPU implementation: if a primitive could not reasonably be drawn with shaders (including a supporting
geometry or glyph preparation pass), state why it is needed before adding it. Do not write a shader just to prove this,
and do not restrict ordinary shapes to what today's Vulkan implementation happens to support.

## Picking

A shape can carry an optional element (pick) identity under its scene owner's tag. A graph marker and its label can
name the same element. A button can use just the owner tag, as it does today. Hit geometry respects the presented
transform, clip and visual stacking order, including labels. A display can resolve a pointer or a spatial ray to this
identity.

Use the common generation/time and event-dispatch contract in [render-thread.md](render-thread.md#what-comes-back),
not a shapes-specific input system. The backend/presenter supplies immutable picking data or a resolved identity
from it; the application dispatcher invokes the handler on the application thread. No application callback or
widget pointer is stored in scene content or called on the render worker. No input handler waits for layout,
rasterisation, presentation or GPU readback.

## Later: layout-backed drawings (not needed by ordinary shapes)

Shapes describe geometry; topology describes relationships from which a layout produces geometry. Keep these
distinct within drawing content. All three migration steps need only explicit geometry. A separate graph follow-up
can add layout-backed drawings to the Shapes API: an immutable topology and layout requirements alongside shapes
whose points can refer to anchors. Ordinary shapes never require a layout engine. This follow-up does not depend on
native GPU drawing or replacing canvas.

A point in an anchored shape is a coordinate, or an **anchor**: a node identity and an offset. An unplaced node's
position is resolved by the presenter, not by the widget. Explicit positions and custom layouts can still be supplied
when wanted. The same content can eventually be placed in three dimensions.

    nodes   1, 2
    links   1-2, weight 0.8
    line    from at(1) to at(2)
    marker  at(1), radius 6 px, pick id 1
    text    "Kick", at(1) + 10 px, pick id 1

- A line runs between the middles of its nodes and is drawn before the markers, which cover its ends.
- Display-sized offsets use logical px: zoom moves nodes apart and leaves marks and text their size.
- Whether a label fits is known only after layout, with text measured. It carries rules: the sides to try, in order;
  whether it may be dropped where it overlaps, and its priority then; or that it always shows.
- The same resolved geometry is used for painting and picking, with stable node identities
  (`GraphModel::nodeKey()`), or identities scoped to the topology revision when no key is provided.
- Layout takes many frames for a large graph. Its work is incremental and bounded, does not hold up the application or
  frame presentation, abandons obsolete work, and reports when it has settled.

"At a node", "beside a node" and "drop where it overlaps" are what the graph needs. No general constraint solver or
VR layout API is added before it is needed. The advanced topology ideas in [graph.md](graph.md#future-topology)
remain requirements to keep possible, not prerequisites of the drawing API.

## Shared styles

A call for each node and edge does not serve thousands of them. Where a large drawing needs it, state a rule once
for a whole set, with immutable arrays for the varying data. This can describe explicit geometry as well as anchored
geometry. For example, in the later layout-backed drawing:

    layout(topology)
    styles(nodeStyles)                 a few: radius, fill, text
    edges(edge, width 1.5 px)          every link; its weight scales the width
    nodes(classOfNode)                 a style number for each node
    node(cursor, highlight)            the few exceptions

- What differs between elements is in plain arrays (style numbers, labels), immutable and shared between publishes.
- Moving the cursor or the pointer changes only the exceptions; unchanged geometry and styles remain shared.
- The renderer can batch by style, preserving the intended layering and picking order.
- Single shapes remain for traces, controls and one-off marks.

## CPU rasterisation and pictures

Translate shapes into canvas drawing operations inside one cellui CPU renderer. Use the existing
`nativeLinearContext()` and `readPicture()` path (including scale, peak, alpha and colour-space metadata).
Keep the existing efficient `trace_image` plain-line/fill raster path behind the same Shapes implementation;
do not replace a measured fast path with slower general canvas calls. Marked, dashed and other general shapes
use canvas. The widget cannot choose either implementation.

The worker makes immutable pictures, attaches them to its local presentation/composition data and uses the existing
picture path. It does not publish pictures back to the application or mutate its scene. Vulkan uploads those pictures
and composites them just as it does now; the 2D fallback composites the same rasterised pictures, without Vulkan.
Both use the same rasterised source at the same raster size/scale/format; the display's normal output colour mapping,
HDR support and compositing still apply. The image terminal uses the same CPU renderer and its existing picture encoder.
Displays without pictures keep their existing cell representation; only a terminal backend chooses braille or blocks.

Preserve the current picture semantics: premultiplied/straight alpha at the existing boundaries, linear Rec.2020 HDR
and the existing SDR conversion, light past white and bloom (`LitRegions.h`). Do not introduce a new image transport,
a backend-specific Shapes API, or a new worker just for shapes.

## canvas on the worker

The earlier [canvas thread-safety audit in cellui #161](https://github.com/rekola/cellui/pull/161) was for independent
contexts made on several threads. Its two recommended changes were merged in
[canvas #120](https://github.com/rekola/canvas/pull/120): `Color::BLACK/WHITE/RED` are const and
`ContextGDIPlus::initialize()` itself uses `std::call_once`. Verify the dependency pin includes both before starting.

| Platform | Requirements from the audit |
|---|---|
| All | Each context, surface, graphics state, paths and font/cache objects belong to their creating thread through drawing, readback and destruction. Share only immutable values and completed picture pixels, not live canvas handles. Concurrent image decoding through stb_image was flagged for mutable failure/flip state; it is not needed to draw shapes. Do not add it here without a separate fix/audit. |
| Linux / Cairo | Independent `cairo_t` and `cairo_surface_t` per target. The audit relied on Cairo 1.16+ and fontconfig 2.11+ for internally locked toy-font/FreeType caches; verify supported versions. Float-support detection is a thread-safe local static; headroom is per surface. canvas uses Cairo's toy text API, not GTK's Pango. Keep GTK/Pango objects on their permitted threads, and any cellui `FontFallback` cache per instance. |
| macOS / Quartz | Use the `thread_local` `Quartz2DCache` from `nativeContext()` / `nativeLinearContext()`. Its font map and lazy colour spaces are not shared across threads. Contexts and all their surfaces, including those retaining that cache, remain on the creating thread; the long-lived render worker reuses its own cache. Use bitmap contexts, not window/UI objects. |
| Windows / GDI+ | Ensure GDI+ starts once before any context is made (`startNativeLibrary()`, and the guarded canvas initializer). Keep bitmap, graphics, font, pen and brush objects thread-owned. Do not shut GDI+ down while contexts exist. Its internal serialisation may cost time even with independent objects; measure concurrent measuring/drawing for contention. |

The audit ran Linux tests with Cairo 1.18/fontconfig 2.15, including concurrent text and line rendering
(`tests/CanvasThreadsTests.cpp`); the Quartz and GDI+ conclusions were from source review, not runtime tests.
Repeat independent-context tests with the render worker and application measuring concurrently, on all three platforms,
including first use, text fallback, float/byte pictures, resize and teardown. Use TSan on Linux, noting the existing
system-library suppressions and that TSan cannot see inside uninstrumented Cairo or fontconfig. No broadening of
suppressions to hide races in cellui or canvas. A render stall must not make the application's measurement path wait
for the worker; if library-internal serialization measurably couples them, resolve it before accepting the migration.

### Text measurement

Keep the existing platform text rendering and the contract in [render-thread.md](render-thread.md). The application's
`TextMeasure` owns its own font resources and measures locally without consulting the render worker. For a Shapes text
run, use the same text metrics/shaping implementation, selected face/fallback, font size/style, scale and rounding on the
two sides. Where canvas paints the run, use matching thread-local canvas measuring resources; where the existing glyph/run
atlas or native shaping path paints it, use its corresponding measuring path, not Cairo toy metrics for a Pango or
DirectWrite run. Keep both consumers of shared code on independent instances (or share only immutable font descriptors or
shaped data). A display/font change invalidates both measurement and raster caches; metrics and raster results identify
the same font/scale generation.

Moving existing measurement and raster resources to their proper owners is in scope. Replacing the font stack,
glyph atlases, or all cell text rendering is not. Test advance, bearings, baseline, fallback, wide/combining characters,
emoji and proportional runs against the rendered result on each platform.

## Raster caching and bounded work

A shape list has an immutable content identity/version, like an existing picture. A cache entry belongs to the renderer
and is keyed by that identity and the raster parameters that actually affect the result: pixel extent, scale, font and
colour/format generation, and any transform or local clip baked into the pixels. A hit reuses the same immutable
picture and picture version, including the existing backend texture/encoding cache. Do not hash or compare every
primitive on every frame merely to find that a list has not changed.

- An unchanged list at the same raster parameters is not rasterised or uploaded again while retained and used.
  Changes to placement, opacity or clip that can be composed downstream do not invalidate its raster content.
- A different list invalidates that list's raster, not every drawing in the frame. Work is proportional to the
  changed list's geometry and pixel coverage (plus clearing/reading its output extent), not to the total scene.
  A fully changed list may need a full raster and upload, including overlapping strokes/fills. Start with whole-list
  invalidation; independent lists and retained immutable arrays let static and dynamic parts change independently.
  Where measurement justifies it, keep tiles or damaged regions on the rendering side, not in widgets or the API.
- Reuse a picture for a pan when the compositor's placement and clipping preserve the intended resolution and
  appearance; re-rasterise at the correct scale where zoom, fractional sampling or insufficient cached coverage
  requires it. Do not stretch an old low-resolution raster instead of preserving spatial quality.
- Bound cache memory, including retained lists, temporary surfaces, pictures, GPU textures and upload staging.
  Evict unused data, invalidate stale size/scale generations, and consume only the latest committed scene;
  replaced intermediate versions need not be rasterised. Reuse scratch storage if useful. No cache lock or
  renderer backlog may block input/the application's commit path.

Instrument raster cache hits and misses, bytes rasterised and uploaded, preparation, rasterisation and composition.
Test repeated static frames, changes to one of many lists, view-only changes, resize/HiDPI/font changes and a stalled
worker. Ordinary unchanged active scenes should not continuously allocate, rasterise or upload new pictures.

## First measurement: traces

Moving work from the application to the worker reduces input latency even if the total work is the same. It does
not by itself make a new picture cheaper. Compare with today's `trace_image::renderPicture()` and existing picture
transport/upload path before moving traces. Retain the plain-trace fast path: [cellui #347](https://github.com/rekola/cellui/pull/347)
measured a 160×20 trace at 0.07 ms float / 0.06 ms byte, down from 0.7 / 3.7 ms with the general path, and a
30,000-row table drag step at 8.5 ms down from 22 ms (software test display, before merging the render worker;
not a real window or terminal measurement).

The important worst case is a large trace whose entire content changes every frame (e.g. a scope). A cache cannot
save that raster. Today the CPU samples/draws and produces a picture, then the backend consumes it; with Shapes
the CPU still samples/prepares and draws, but rasterisation and picture conversion happen on the worker and the
application publishes immutable geometry/style data instead of pixels. Expect the same full picture upload to Vulkan
for each newly displayed version, not an extra upload; no additional full-picture round trip or copy through the scene.

For illustration, a 1920×480 **physical** pixel trace has 921,600 pixels. From the current Vulkan picture path
(`Renderer::texture()` stages RGBA8 or converts float pictures to RGBA16F):

| Picture format | CPU picture storage | Vulkan upload per new frame | At 60 new frames/s |
|---|---:|---:|---:|
| RGBA8 | 3.69 MB | 3.69 MB | 221 MB/s |
| HDR, RGBA32F in CPU memory / RGBA16F texture | 14.75 MB | 7.37 MB | 442 MB/s |

These are payload estimates (decimal MB), not bandwidth or timing measurements; exclude scratch, copies, staging,
conversion, cache misses and composition. Use the measured display rate and actual number of frames drawn, not a
fixed 60 Hz assumption. For a trace with approximately one point per physical pixel column, 1920 pairs of float
coordinates are only about 15.4 kB before styles/attributes; this is an illustration of why a native GPU trace
could be worthwhile, not a claim about a particular shader or its measured throughput.

At step 1, measure the same traces before and after, with the same pixels, values, brightness, marks, gaps, cursor,
fill, quality and presentation cadence, at small and large sizes (including HiDPI and multiple simultaneous scopes):

- Time spent sampling/building/publishing shapes on the application thread and the latency of input under load.
- CPU raster/readback time on the worker, allocations and bytes; conversion (including float-to-half), staging,
  GPU upload and frame/presentation cost on Vulkan, and corresponding picture cost on the 2D fallback and terminal.
- Fully changing traces, unchanged traces, and superseded updates; sustained and worst/percentile frame costs and
  missed presentation intervals. Compare the direct CPU fast path and general canvas path separately.

Report the cost of the new path compared with today's, and whether it meets the frame budget at the measured
refresh rate. Optimise avoidable CPU work or copies first. A large continuously changing trace is the first
candidate for an optional native GPU path if the measurements show CPU rasterisation/upload is a material bottleneck.
Do not invent an unmeasured threshold or make a shader a prerequisite for step 1.

## Order

1. **Shapes with traces.** Introduce immutable explicit shape content, the shared canvas-backed CPU renderer and
   the existing specialised trace rasteriser on the render worker; traces are the first user. Prove independent
   context ownership, matching text metrics, raster caching, unchanged appearance and the measurements above.
2. **Other painters**, one at a time: sparklines and meters, waveforms, gauges and lamps, panel controls and the dial.
   The picture versions of existing `Charts` calls publish shapes; heatmaps stay pixels, as they are written directly.
3. **Graph with explicit geometry and a view transform** ([graph.md](graph.md)). Keep its existing layout and label
   geometry on the application thread for now. Publish geometry in graph coordinates with a separate view transform;
   the worker handles rasterisation, clipping, picture caching and tiling. Preserve picking against actual presented
   geometry, smooth scrolling, logical marker/text sizes, behaviour, appearance and performance. The widget chooses
   no cache or raster strategy.

Each step is independently testable. This is the complete CPU Shapes migration; later graph work on topology, anchors
and layout is recorded above and in [graph.md](graph.md#later-layout-backed-drawings). It does not require either of
the following optional, independent proposals.

### Optional: native GPU rendering

Implement a primitive natively behind the same Shapes API only when a measurement demonstrates a benefit.
Keep the CPU implementation and picture path available, ensure the same geometry, visual order, clipping, logical
sizes, HDR/bloom, picking and appearance (tolerance-based comparisons, not pixel-exact), and measure again.
No widget, app, or public API changes and no backend selection at a call site. A mixed scene may use pictures and
native primitives; preserve ordering and compositor semantics. Do not duplicate every shape in shaders in advance.

### Separate proposal: replacing canvas

Canvas removal and replacement of its text rendering are not steps of this plan. See
[canvas-replacement.md](canvas-replacement.md); any future decision to remove canvas must be justified independently,
not assumed to be a benefit of Shapes.

## Done when

- Graphical geometry painters publish immutable Shapes; pixels by nature stay Pixels and cell fallbacks stay cells.
  No API or scene type depends on canvas; the CPU raster implementation still uses it.
- Vulkan and the 2D fallback use the same CPU raster implementation and existing picture paths. Unchanged active
  shape lists reuse their pictures; changes are local and bounded. No extra full-picture transfer to the application.
- The application thread does not rasterise migrated shapes. A stalled worker does not hold up application input or
  other event sources; commits do not build a rendering backlog.
- Text measurement agrees with rendered text; thread ownership, colours, HDR and spatial fidelity are verified on
  supported platforms. Reduce temporal quality before spatial fidelity.
- Report application and worker costs separately, cache and upload measurements and input latency on real windows
  and terminals. The graph additionally meets its behaviour and performance acceptance tests.
- Neither native GPU drawing nor removal of canvas is required for acceptance.

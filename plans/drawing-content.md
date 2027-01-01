# Drawing content in the scene

Widgets describe what they draw, the scene carries it, and the render worker rasterises it on the CPU. The result is a
picture, shown through the existing picture path. Introduce the Graphics scene content and migrate clients with a
shared worker-owned canvas adapter and today's picture formats first. A plain trace already has a specialised CPU
rasteriser in `trace_image`; preserve it. Once clients publish Graphics instead of drawing canvas bitmaps, the
renderer will be replaced without changing them. The [approved canvas replacement](canvas-replacement.md) provides one
cellui CPU geometry renderer on all platforms and linear Rec.2020 RGBA16F HDR Graphics pictures. Neither the new renderer
nor FP16 storage is a prerequisite for the scene API or any client migration.

There are two graphical content APIs:

- **Pixels**, the present one (`drawImage()`, `drawHdrImage()`, `ImageSlot`), for what is pixel data by nature.
- **Graphics**, a canvas-style recording API, for rendering geometry and embedded text.

Cell grids remain scene content in their own right. Keep canvas initially as the worker-side geometry and text rasteriser; keep its colour mapping and today’s
picture storage through the painter migrations. The replacement is a small CPU path rasteriser and a native text
provider on each platform, not a second general-purpose canvas. Neither implementation is part of the Graphics API or
scene format. Canvas removal from cellui, synth and stocks is approved; the painter migrations and renderer replacement have
separate rollout gates.

## Why

- The application thread describes geometry and appearance. The render worker ([render-thread.md](render-thread.md))
  turns it into pixels; a drawing replaced before the worker takes it need not be rasterised. Moving an already
  rasterised bitmap to the worker alone does not remove its drawing cost from the application thread.
- Vulkan and the 2D fallback consume the same CPU-generated pictures. A common HDR-capable CPU renderer also
  removes the differences between Cairo, Quartz and GDI+ geometry and avoids GDI+'s lack of float drawing surfaces.
  Geometry has one thread-ownership contract and one implementation to test. The backend still determines what the display can show.
- RGBA16F uses half the retained picture storage of RGBA32F, and matches Vulkan's existing HDR texture format.
  It avoids the per-upload float-to-half conversion and makes the CPU implementation less platform-dependent.
- All backends, including Vulkan, consume CPU-rasterised Graphics pictures. Native GPU drawing of Graphics is not planned.

This extends the approved render-thread design. It does not change its threading model, order of backend migrations
or acceptance criteria. The renderer consumes graphics on the render worker where the backend has one; a backend still
on one thread can use the same implementation until it moves rendering off the application thread.

## Graphics: recorded drawing operations

A third kind of scene content beside a cell grid and a picture: an immutable graphics recording, published like
the others, clipped and scrolled by the scene. The widget draws into a lightweight `graphics::Context` using an
API close to the existing canvas API (which is itself modelled on HTML5 Canvas). The context serialises drawing
operations and their state into owned values. On finish it produces immutable `Graphics` content; there is no
surface to draw on, and no canvas dependency in the public API or scene type. For example:

```cpp
graphics::Context ctx(pixelWidth, pixelHeight, displayScale);
ctx.fillStyle = background;
ctx.fillRect(0, 0, logicalWidth, logicalHeight);
ctx.fillStyle = foreground;
ctx.font.size = 12;
ctx.textBaseline = graphics::TextBaseline::MIDDLE;
ctx.fillText("Output", 4, 10);
plane.drawGraphicsAt(row, col, std::move(ctx).finish());
```

The same drawing code can be used in the executing canvas painter and in the recorder with minimal changes.
Match existing canvas operation names, arguments, state defaults and semantics (including value gradients, path
construction, transforms and save/restore when they are needed). The recording is a typed display list, not a byte
stream, remote command protocol, lambda or list of interactive scene objects. Initially record each draw operation
with the state it uses; this preserves ordering and snapshots paint and text state without serialising unused state
changes. A future operation can record path or clip commands where needed. Keep data immutable and owned, including
strings, paths, fonts described by name/size/style, and gradient stops. Replaying a list must not call the widget or
capture a live canvas object or a font resource. The renderer can batch as long as it preserves the result.

The widget chooses colours, line widths, gradients, fonts, opacity, geometry and order. The backend implements their
presentation. The drawing and a view transform can be published independently. Logical px are scaled by HiDPI
exactly once; the recording has a physical target extent and a scale from its local coordinates to physical pixels.
An existing painter that deliberately snaps to physical pixels can record those coordinates with scale 1, just as
it did with the executing canvas. World-space distances are distinct from display-sized lengths, not another name
for px. A spatial display can map logical px to apparent size. Colours are linear Rec.2020, past white too.

Only implement operations/settings that actual migrated painters use; do not implement a general HTML5 Canvas
clone. The first PR needs only:

- `fillStyle` (colour with optional alpha), `fillRect()`, `createLinearGradient()` and `addColorStop()`;
- `font.family`, `font.size`, the necessary baseline/alignment settings and `fillText()`;
- finishing a recording and publishing it to the scene.

Subsequent painters can extend the API when needed: path construction (lines, curves, arcs, rectangles), fill and
stroke, line styles, local transforms, clipping and save/restore. Look at their existing canvas calls first. Do not
add unused methods, flags, colour spaces or state machinery in anticipation. No pixel readback, native surfaces,
synchronous queries of the renderer or arbitrary executable drawing commands. Pixel-only content stays on the existing Pixels API. A recording that mixes pixels and geometry or text may own
a source picture and record Canvas 2D's five-argument `drawImage(image, x, y, width, height)` with the sampled
`imageSmoothingEnabled` state (nearest neighbour or smoothing). It publishes the source at its original resolution,
not an enlarged bitmap. The common CPU renderer samples and composites it in linear premultiplied light, including
HDR, in command order. No image readback, file decoding or native image handles in the recorder. Measure text on the
application thread through the shared text metrics contract below; a width-anchored, clamped overlay label can instead
defer placement and measurement to the renderer.
Terminals without pictures may replay the same recording directly as cells. For the heatmap, the terminal
samples the source image over its sextants (quadrants when sextants are unavailable), quantizes each cell to
two displayed colours, and places the ordinary text glyphs over the area. A label's background is the mean
of the displayed samples it covers, before the two-colour quantization; ink and background are blended in
linear light. A wide glyph necessarily uses one background for its full width. Only the terminal renderer
knows these glyphs. Other cell painters retain their existing paths until their own migration needs this.
A recording without physical pixel metrics uses a nominal 8x16 cell extent; the terminal chooses its own
subcell resolution independently. No full-size bitmap or Canvas is needed to draw the heatmap in cells.

For each new drawing operation identify the painter that needs it and how it fits the small common CPU fill/stroke/text
path. Do not design new operations for a hypothetical GPU implementation.

## Hit regions and picking (independent of Graphics)

Drawing has no pick identities and creates no hit regions. A complex dial may contain a hundred drawing commands
but have just the existing owner hit area. A waveform can contain thousands of rectangles without a hit region
per rectangle. Invisible padding, a large hit target around a small mark, and a union of several disjoint areas
can all be useful. Interaction belongs to the widget and the scene's existing hit-area mechanism, not the
graphics recorder.

Extend that mechanism only when a widget needs separately interactive parts (the graph). Publish explicit hit
geometry with stable owner and element identities, separate from drawing commands, under the same view transform
and clip. A graph marker and its label can contribute to one node target; edges need no targets unless the widget
makes them interactive. A region can include multiple geometric parts; the renderer/presenter can index them
where measurement warrants it. Hit priority and clipping must match the presented view and its intended interactive
stacking; do not generate hit geometry from all painted paths, nor require a region to match a visual shape.
One region may be represented as a 2D hit shape or spatial hit volume; a ray can resolve to the same semantic identity.

Use the common generation/time and event-dispatch contract in [render-thread.md](render-thread.md#what-comes-back),
not a graphics-specific input system. Publish picking data consistent with the actual presented transform and clip;
a backend or presenter can supply an identity from it. The application dispatcher invokes the handler on the
application thread. No application callback or widget pointer is stored in scene content or called on the render
worker. No input handler waits for layout, rasterisation, presentation or GPU readback. The first Graphics PR
does not extend the hit-area API; use the existing plane hit area unchanged.

## Later: layout-backed drawings (not needed by ordinary graphics)

Graphics describe geometry; topology describes relationships from which a layout produces geometry. Keep those
distinct. All three migration steps need only explicit geometry. A separate graph follow-up can add an immutable
topology, layout requirements and anchored drawing descriptions as a separate kind of content. The presenter
generates graphics and independent hit regions after resolving layout, rather than adding topology or semantic
identities to ordinary canvas-style drawing commands. This follow-up is independent of the approved renderer replacement and does not require GPU drawing.

A point in an anchored drawing description is a coordinate, or an **anchor**: a node identity and an offset.
An unplaced node's position is resolved by the presenter, not by the widget. Explicit positions and custom layouts
can still be supplied when wanted. The same content can eventually be placed in three dimensions.

    topology  nodes 1, 2; link 1-2, weight 0.8
    graphics  line from at(1) to at(2)
              marker at(1), radius 6 px
              text "Kick", at(1) + 10 px
    hit       node 1, region around at(1) and displayed label

- A line runs between the middles of its nodes and is drawn before the markers, which cover its ends.
- Display-sized offsets use logical px: zoom moves nodes apart and leaves marks and text their size. A marker
  is a point symbol, not necessarily a disc or a sphere: a filled circle in 2D, a sprite or billboard in VR.
- Whether a label fits is known only after layout, with text measured. It carries rules: the sides to try, in order;
  whether it may be dropped where it overlaps, and its priority then; or that it always shows.
- Painting and hit regions are derived from the same resolved geometry, but remain independent. Hit regions use
  stable node identities (`GraphModel::nodeKey()`), or identities scoped to the topology revision when no key
  is provided.
- Layout takes many frames for a large graph. Its work is incremental and bounded, does not hold up the application or
  frame presentation, abandons obsolete work, and reports when it has settled.

"At a node", "beside a node" and "drop where it overlaps" are what the graph needs. No general constraint solver or
VR layout API is added before it is needed. The advanced topology ideas in [graph.md](graph.md#future-topology)
remain requirements to keep possible, not prerequisites of the drawing API.

## Shared styles and large drawings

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
- The renderer can batch by style, preserving the intended layering. Hit regions are separate and only for
  interactive targets; batch/index them independently if needed.
- Ordinary graphics remain canvas-style recordings for controls and one-off marks. Add bulk drawing operations
  for large traces or other painters only when measured useful.

## CPU rasterisation and pictures

Initially replay Graphics through canvas in one CPU rasteriser on the render/presentation side. Begin with waveform
rectangles and sparkline rectangles, gradients and labels. Keep the existing SDR/HDR picture formats and colour
mapping. Both Vulkan and 2D consume the pictures produced by this adapter. Use independent thread-owned native
contexts, not a canvas in each widget. This is the first implementation, not a trial of FP16 storage.

Once the clients publish Graphics, switch them behind the same API to the approved common CPU renderer. It uses
one antialiased path fill over flattened segments; the stroker produces filled outlines, and a shared text provider
on each platform supplies glyph/run coverage. Keep the existing direct opaque-rectangle and plain-trace paths where
applicable, and the shared image sampling/compositing path for heatmaps. Reuse rather than duplicate sampling and colour code.
Compare each painter with canvas on each platform (appearance, time and memory gates in
[canvas-replacement.md](canvas-replacement.md#canvas-is-the-reference-until-the-switch)). Windows
gets the same HDR-capable geometry code as Linux and macOS. No changes to the widgets on switching renderer defaults.
A canvas-like recording interface is not a requirement to build an HTML5 Canvas clone or a font library.

### Approved picture representation (FP16, after client migration)

Use RGBA16F (IEEE binary16, four channels, eight bytes per pixel) for completed HDR graphics pictures, retained
in the worker's existing picture cache. Keep geometry, colours, coverage, blending, gradients and intermediate
filtering in FP32 or better. Blend in linear light with premultiplied alpha internally, and quantise a finished
pixel only once to the existing picture convention (straight alpha). In particular do not accumulate overlapping
translucent primitives in half precision just to save scratch memory. Start with simple FP32 scratch storage;
measure peak memory and use bounded scratch regions/scanlines if warranted. The retained picture is FP16, not
a second retained FP32 copy.

`Picture::hdr` and `Image::hdr` currently own FP32 channel arrays. Vulkan already stages them as RGBA16F.
Extend the internal picture storage/read view to carry FP16 without adding a separate image transport.
Existing Pixels callers, including `drawHdrImage()` and `ImageSlot`, can continue to supply their current format;
they do not need to be migrated to introduce Graphics. Preserve ordinary RGBA8 pictures. Dispatch by format once
at the renderer's read boundary, not by backend or widget. Vulkan can copy completed FP16 pixels into its
existing staging buffer without converting from FP32 on every upload. CPU compositors and image terminals
decode the half values where they already read pixels; do not expand and keep whole FP32 copies in caches.
Reuse the existing half conversion code where suitable; no hardware FP16 arithmetic is required. Measure
conversion cost on supported CPUs rather than assuming it is free.

Preserve linear Rec.2020, SDR white = 1, alpha semantics, `hdr_scale` and conservative `hdr_peak`
(`LitRegions.h` / bloom classification). A stored half must not overflow or flush away materially visible
dark values: choose a representable scale when necessary, and account for quantisation when bounding peak.
Alpha is never scaled. Test near black, bright highlights, gradients, transparent edges and repeated blends,
plus extreme finite values; do not silently clamp HDR to SDR or change the current SDR tone/colour mapping.
The same input and precision contract applies to all backends. If the trial shows an unacceptable precision
or performance issue, correct the replacement and repeat the trial before switching that painter; do not reduce spatial
fidelity or silently keep FP32 copies of completed HDR Graphics pictures. FP32 remains the intermediate arithmetic format.

### Presentation

The worker makes immutable pictures, attaches them to its local presentation/composition data and uses the existing
picture path. It does not publish pictures back to the application or mutate its scene. Vulkan uploads those pictures
and composites them just as it does now; the 2D fallback composites the same rasterised pictures, without Vulkan.
Both use the same source at the same raster size/scale/format; the display's normal output colour mapping,
HDR support and compositing still apply. The image terminal uses the same CPU renderer and its existing picture encoder.
Displays without pictures keep their existing cell representation; only a terminal backend chooses braille or blocks.

No new worker, image transport or backend-specific Graphics API. The approved CPU replacement removes GDI+'s 8-bit surface limitation on Windows. This does not
imply that every display or window backend supports HDR output.

### First implementation gate

Migrate waveform and sparkline painters to immutable recordings, replayed through canvas in the existing
compositor. Check appearance (including labels, gradients, guides, HDR and clipping), picture identity and cache
reuse, and verify that publishing on the application thread does not rasterise or wait for the worker. Compare
application and worker costs separately with today’s canvas calls at the same physical sizes. No new picture
format, new geometry engine, or text-provider replacement in this step. The tests and measurements gate further
client migrations, not the implementation of every possible primitive.

After the migration, compare the FP16 renderer and picture path against canvas and the existing direct
trace renderer at the same size, appearance and display cadence. The per-painter default gate, trials,
quantitative visual/time/memory tolerances and final canvas deletion are specified in
[canvas-replacement.md](canvas-replacement.md#steps-and-trials). Measurements decide when a painter switches;
a failed gate leaves it on the transitional adapter until the replacement is corrected. Do not maintain two permanent
implementations of every primitive.

## Text and transitional canvas use on the worker

These canvas-specific rules apply only until the approved replacement is complete. They are deleted with canvas
in step C7; the new geometry renderer has one thread-ownership contract across platforms.

The earlier [canvas thread-safety audit in cellui #161](https://github.com/rekola/cellui/pull/161) was for independent
contexts made on several threads. Its two recommended changes were merged in
[canvas #120](https://github.com/rekola/canvas/pull/120): `Color::BLACK/WHITE/RED` are const and
`ContextGDIPlus::initialize()` itself uses `std::call_once`. The current cellui pin (`8d747ce`) includes both.

| Platform | Requirements from the audit |
|---|---|
| All | Each context, surface, graphics state, paths and font/cache objects belong to their creating thread through drawing, readback and destruction. Share only immutable values and completed picture pixels, not live canvas handles. Concurrent image decoding through stb_image was flagged for mutable failure/flip state; it is not needed to replay graphics. Do not add it here without a separate fix/audit. |
| Linux / Cairo | Independent `cairo_t` and `cairo_surface_t` per target. The audit relied on Cairo 1.16+ and fontconfig 2.11+ for internally locked toy-font/FreeType caches; verify supported versions. Float-support detection is a thread-safe local static; headroom is per surface. canvas uses Cairo's toy text API, not GTK's Pango. Keep GTK/Pango objects on their permitted threads, and any cellui `FontFallback` cache per instance. |
| macOS / Quartz | Use the `thread_local` `Quartz2DCache` from `nativeContext()` / `nativeLinearContext()`. Its font map and lazy colour spaces are not shared across threads. Contexts and all their surfaces, including those retaining that cache, remain on the creating thread; the long-lived render worker reuses its own cache. Use bitmap contexts, not window/UI objects. |
| Windows / GDI+ | Ensure GDI+ starts once before any context is made (`startNativeLibrary()`, and the guarded canvas initializer). Keep bitmap, graphics, font, pen and brush objects thread-owned. Do not shut GDI+ down while contexts exist. Its internal serialisation may cost time even with independent objects; measure concurrent measuring/drawing for contention. |

The audit ran Linux tests with Cairo 1.18/fontconfig 2.15, including concurrent text and line rendering
(`tests/CanvasThreadsTests.cpp`); the Quartz and GDI+ conclusions were from source review, not runtime tests.
Repeat independent-context tests with the render worker and application measuring concurrently, on all three platforms,
including first use, text fallback, byte glyph masks and any transitional float/byte canvas geometry, resize and teardown. Use TSan on Linux, noting the existing
system-library suppressions and that TSan cannot see inside uninstrumented Cairo or fontconfig. No broadening of
suppressions to hide races in cellui or canvas. A render stall must not make the application's measurement path wait
for the worker; if library-internal serialization measurably couples them, resolve it before accepting the migration.

### Text measurement and the approved providers

Keep the existing `TextMeasure`, glyph and run sheets, and their placement/packing caches. The
[canvas replacement](canvas-replacement.md#text-one-contract-one-provider-per-platform) defines a narrow
device-independent shaping, metrics, fallback and coverage interface: DirectWrite on Windows, Core Text on
macOS and a single Linux provider selected in its trials (PangoFT2 without GTK is the starting recommendation;
FreeType/HarfBuzz/fontconfig/FriBidi is the alternative). GTK is going away; Vulkan's present masks come
from canvas, not GTK's Pango renderer. The same chosen provider supplies cell text and Graphics text on
each platform. Only geometry is intended to be identical across platforms; font metrics and
appearance are platform-dependent. A text-stack unification is not part of this plan.

The application's `TextMeasure` owns its font/shaping caches; the worker owns its own provider and
coverage/sheets. Share only immutable descriptors or shaped records and font/scale generation, not
native objects. Local measurement and drawing use the same font/fallback, shaping, style and scale
on each platform; no synchronous worker request. The provider supplies fractional-position grayscale
or colour glyph coverage for the renderer to composite in linear light with the requested HDR ink,
into the same half-float picture. Intrinsic colour emoji are not tinted as monochrome masks. Terminal
cell widths do not depend on a local font rasteriser.

During the client migration the canvas measuring/raster path retains matching thread-local resources
until the relevant provider work is ready. C2/C3 of the replacement plan own the text-provider and
sheet extraction, reusing the `TextMeasure` contract delivered by render-thread steps 4/5. GTK-removal
B2's glyph work waits for those steps and consumes the same sheets/provider; its SDL host and
presentation work can proceed independently. B2 does not wait for the full geometry/FP16 replacement.
See the replacement plan for the ordering, trials (including mixed direction, colour emoji and
cross-thread metrics), platform dependencies/licences and acceptance tolerances.

## Raster caching and bounded work

A graphics recording has an immutable content identity/version, like an existing picture. A cache entry belongs to the renderer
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
- Reusable recordings (e.g. lamp on/off states) may keep their rasters while the recording is owned elsewhere.
  Cache keys must not keep the recordings alive; bound inactive rasters separately from those in the current frame.
- Bound cache memory, including retained lists, temporary surfaces, pictures, GPU textures and upload staging.
  Evict unused data, invalidate stale size/scale generations, and consume only the latest committed scene;
  replaced intermediate versions need not be rasterised. Reuse scratch storage if useful. No cache lock or
  renderer backlog may block input/the application's commit path.

Instrument raster cache hits and misses, bytes rasterised and uploaded, preparation, rasterisation and composition.
Test repeated static frames, changes to one of many lists, view-only changes, resize/HiDPI/font changes and a stalled
worker. Ordinary unchanged active scenes should not continuously allocate, rasterise or upload new pictures.

## Later measurement: traces

Moving work from the application to the worker reduces input latency even if the total work is the same. It does
not by itself make a new picture cheaper. Compare with today's `trace_image::renderPicture()` and existing picture
transport/upload path before moving traces. Retain the plain-trace fast path: [cellui #347](https://github.com/rekola/cellui/pull/347)
measured a 160×20 trace at 0.07 ms float / 0.06 ms byte, down from 0.7 / 3.7 ms with the general path, and a
30,000-row table drag step at 8.5 ms down from 22 ms (software test display, before merging the render worker;
not a real window or terminal measurement).

The important worst case is a large trace whose entire content changes every frame (e.g. a scope). A cache cannot
save that raster. Today the CPU samples/draws and produces a picture, then the backend consumes it; with Graphics
the CPU still samples/prepares and draws, but rasterisation and picture conversion happen on the worker and the
application publishes immutable geometry/style data instead of pixels. With the later FP16 renderer the retained output is FP16;
Vulkan can stage it directly, while the CPU path reads it as needed. Expect the same full picture upload to Vulkan
for each newly displayed HDR version as today, not half of today's upload; only the CPU picture storage and upload-time
conversion change. No additional full-picture round trip or copy through the scene.

For illustration, a 1920×480 **physical** pixel trace has 921,600 pixels. From the current Vulkan picture path
(`Renderer::texture()` stages RGBA8 or converts float pictures to RGBA16F):

| Picture format | CPU picture storage | Vulkan upload per new frame | At 60 new frames/s |
|---|---:|---:|---:|
| RGBA8 | 3.69 MB | 3.69 MB | 221 MB/s |
| Today's HDR, RGBA32F in CPU / RGBA16F texture | 14.75 MB | 7.37 MB | 442 MB/s |
| Planned HDR, RGBA16F in CPU / RGBA16F texture | 7.37 MB | 7.37 MB | 442 MB/s |

These are payload estimates (decimal MB), not bandwidth or timing measurements; exclude scratch, copies, staging,
conversion, cache misses and composition. Use the measured display rate and actual number of frames drawn, not a
fixed 60 Hz assumption. For a trace with approximately one point per physical pixel column, 1920 pairs of float
coordinates are only about 15.4 kB before styles/attributes; publication can avoid moving a large bitmap through
the application, but the worker still has to rasterise and the backend upload the new picture. This is not a throughput
measurement.

When migrating traces, measure the same traces before and after, with the same pixels, values, brightness, marks, gaps, cursor,
fill, quality and presentation cadence, at small and large sizes (including HiDPI and multiple simultaneous scopes):

- Time spent sampling/building/publishing recordings on the application thread and the latency of input under load.
- CPU raster and picture packing/readback time on the worker, retained and peak/scratch bytes, allocations;
  staging, GPU upload and frame/presentation cost on Vulkan and the corresponding composition cost on the
  2D fallback and terminal. Repeat for float-to-half packing and half-decoding in the later FP16 trial.
- Fully changing traces, unchanged traces, and superseded updates; sustained and worst/percentile frame costs and
  missed presentation intervals. Compare the direct CPU fast path and general canvas path separately.

Report the cost of the new path compared with today's, and whether it meets the frame budget at the measured
refresh rate. Optimise avoidable CPU work or copies first and retain the specialised trace renderer. This is the
large-changing-picture case for the approved CPU renderer's default-switch trial, not a candidate for native GPU drawing.

## Order

1. **Graphics with waveforms and sparklines.** Introduce the immutable graphics recording and one shared
   canvas-backed CPU rasteriser on the render/presentation side. Record fills, rectangles, gradients and sparkline
   labels with the existing canvas-style calls; no hit-region additions. Preserve existing HDR/SDR picture formats,
   placement, clipping and cell fallbacks. Test thread ownership,
   cache reuse and unchanged appearance. No FP16 storage or new text provider in this PR.
2. **Other painters**, one at a time: lamps (path arcs, fill and stroke), then meters, gauges and shared control spans,
   remaining panel controls and the dial, curves and traces.
   Move embedded text with the geometry using the same adapter. Preserve the specialised direct trace renderer
   behind the scene API, and measure the large changing trace case. Heatmaps record a sample-resolution image and ordinary marker/text
   commands; enlarge and composite it on the worker, preserving HDR beneath labels. The terminal without pictures
   replays that same recording as subcell blocks with native text over the average background. Their labels use the common text
   provider when it replaces Canvas. Include synth's picture-producing clients in the
   migration, keeping producer sampling and slot lifetime/quality rules intact. Include stocks' chart and meter
   clients; its icon loader passes encoded files to TableIcon in C1b. Unchanged PNGs can go straight
   to Kitty. Icons that need decoding remain Pixels. See canvas-replacement C6 for the cross-repo rollout; complete Graphics client migrations
   before C5.
3. **Graph with explicit geometry and a view transform** ([graph.md](graph.md)). Keep its existing layout and label
   geometry on the application thread for now. Publish graphics in graph coordinates and independent hit regions
   if needed, with a common view transform;
   the worker handles rasterisation, clipping, picture caching and tiling. Preserve picking against actual presented
   geometry, smooth scrolling, logical marker/text sizes, behaviour, appearance and performance. The widget chooses
   no cache or raster strategy.

Each step is independently testable. These are the client migrations; later graph work on topology, anchors
and layout is recorded above and in [graph.md](graph.md#later-layout-backed-drawings). The canvas-backed
adapter suffices during steps 1–3. Text-provider work and renderer trials may proceed beside them according
to the replacement plan, but no default geometry/FP16 swap precedes the client migration. No widget needs
another migration when the renderer changes.

### Native GPU rendering — not planned

Graphics geometry is rasterised on the CPU by the same code for Vulkan, the 2D fallback and picture
terminals. Vulkan still uploads and presents pictures, draws cells with its atlases and implements its
existing compositor effects. There is no native GPU Graphics implementation or shader path in this plan.

### Approved next project: CPU renderer, FP16 pictures and removal of canvas

After the client migration, the approved [canvas replacement](canvas-replacement.md) switches the
renderer behind Graphics, with half-float HDR pictures, platform text libraries and cellui-owned colour
mapping. Its steps C1–C7 include the cross-repo build order, alignment with render-thread and GTK
removal, numeric tolerances and default-switch trials. Remove canvas from cellui, synth and stocks at the last
step, once all replacements pass. No widget/API changes at the switch and no permanent canvas-backed
geometry or text. The topology/layout follow-up stays independent.

## Done when

- Graphical geometry painters publish immutable Graphics; pixel-only content stays Pixels, mixed drawings can contain source pixels, and cell fallbacks stay cells (the heatmap uses backend replay of the same Graphics recording).
  No Graphics API or scene type depends on canvas; drawing commands never create hit regions. The worker-side
  canvas adapter and existing picture formats are
  sufficient for this migration; the later FP16 renderer and dedicated text provider have separate acceptance criteria.
- Vulkan and the 2D fallback use the same CPU raster implementation and existing picture paths. Unchanged active
  graphics recordings reuse their pictures; changes are local and bounded.
  No extra full-picture transfer to the application.
- The application thread does not rasterise migrated graphics. A stalled worker does not hold up application input or
  other event sources; commits do not build a rendering backlog.
- Text measurement agrees with rendered text; thread ownership, colours, HDR and spatial fidelity are verified on
  supported platforms. Reduce temporal quality before spatial fidelity.
- Report application and worker costs separately, cache and upload measurements and input latency on real windows
  and terminals. The graph additionally meets its behaviour and performance acceptance tests.
- Native GPU drawing is not planned. Complete removal of canvas is approved but has its own acceptance gates;
  it is not required for accepting the client migration (steps 1–3).

# Replacing canvas

**Approved. C1 is done** (`Color.cpp` maps without canvas; `ColorTests.cpp` keeps canvas as the reference until C7). Remove canvas from cellui, synth and stocks. There will be one small, cellui-owned CPU geometry
renderer on Linux, Windows and macOS, for the Vulkan window, the 2D fallback and picture terminals.
Completed HDR Graphics pictures are linear Rec.2020 RGBA16F; ordinary SDR pictures remain RGBA8.
The backends consume the same pictures at the same extent and scale. Vulkan still uploads and
composes pictures, cells and effects; it does not draw Graphics primitives natively. There is no GPU
Graphics renderer planned.

The reasons are consistent geometry on the three platforms; half-float drawing on all three (GDI+
cannot draw to a float surface); one set of thread-ownership rules for geometry rather than three;
and fewer platform-specific drawing paths to maintain and test. Text is different: use the platform's
text libraries directly, with one common interface. **Only geometry will look the same across platforms;
text will neither necessarily look nor measure the same.** On any one platform the application and
renderer must agree. Combining the platforms' text stacks is a later, separate question.

The order in [drawing-content.md](drawing-content.md) stands. First migrate clients to immutable Graphics
recordings executed through the shared canvas adapter on the render worker, preserving the direct trace
and pixel-data paths. Then change the renderer behind the recordings. No widget changes at the swap.
The decision to replace canvas does not depend on comparing the cost of retaining it. Measurements
determine when the replacement becomes the default for each painter, not whether it is built.
Keep the reference implementation until every consumer has migrated and the replacement meets the
acceptance criteria below.

## Text: one contract, one provider per platform

Keep `TextMeasure`, `GlyphSheet`, `TextRunSheet` and `AtlasSheet`. The latter three own allocation, keys,
packing, eviction and uploads as today; their source of glyph/run coverage changes. The cell painter and
arbitrary Graphics text use the same provider. A terminal without pictures still measures and lays out
cells with the existing Unicode cell-width rules; it does not pretend to know the terminal's font metrics.
Picture terminals use the provider for text in their pictures.

### The contract

A private, device-independent text interface takes a font descriptor (family/fallback preference,
style, weight, logical size), text, language/direction when available, scale, and a fractional origin.
It returns:

- measured advance, ascent/descent, baseline and ink bounds, plus the same cluster-to-text/caret mapping
  used for selection, alignment, wrapping and emphasis;
- a shaped run or ordered runs with resolved face identifiers, glyph identifiers, positions, advances,
  cluster boundaries and direction; fallback is part of shaping, not a second choice at raster time;
- run coverage at a fractional physical position, with origin/bearings relative to the measured baseline,
  as a grayscale alpha mask and, where needed, a colour glyph image (or ordered mask/colour layers).
  The caller chooses ink, clipping, cell-box alignment and compositing. Do not expose native handles
  or require a GPU, a cell grid, a window, or an executable callback.

Allow a wide/combining cluster to occupy the cell box assigned by cellui, and preserve its actual shaped
advance for proportional/Graphics text. Cell-specific borders, block/braille shapes and underlining remain
cellui's responsibility where they are today; do not build a new text-layout engine. A proportional run
must support mixed direction and preserve logical cluster indices even when drawn in visual order.
Fallback must respect clusters (including emoji sequences, combining marks, variation selectors and
joiners), not replace each code point independently. Use installed fonts, including fonts with colour
glyphs; missing glyphs get the provider's normal fallback/tofu policy, not silent omission.

The application's `TextMeasure` owns its own provider instance and measurement/shaping caches, with no
coverage surfaces or atlas/device dependency. The render worker owns its own instances, raster resources,
font/run caches and atlas sheets through creation, use and destruction. Independent off-thread pixel
producers that need text likewise own their instances. Share immutable font descriptors, configuration
and font/scale generation, and optionally immutable shaped records with stable resolved face keys,
never layout objects or mutable faces. Resolve the same font configuration and hinting/shaping flags
on both threads and reconstruct a face locally by its stable key if consuming a shaped record.
A display, scale or font configuration change invalidates both caches by generation. Old runs may
finish with their old generation but must not be used with new metrics. No measurement waits for the
worker or holds a lock needed to present. The provider must not depend on an event loop or UI object.

Grayscale coverage (c) is linear coverage, not gamma-encoded ink. For opacity (a) and linear Rec.2020
ink (I), blend premultiplied RGB I × a × c and alpha a × c over the destination in FP32, just as a geometry
fill. HDR ink can be brighter than white without making coverage brighter than 1. Use grayscale
rather than LCD subpixel masks; Graphics may be translated or composited over any background.
A colour glyph's intrinsic colours are not replaced with the text ink: convert its tagged or documented
source colour space (normally sRGB for byte bitmaps) to linear Rec.2020, handling premultiplication in
the correct order, and blend with its alpha and the drawing's opacity. Foreground-colour layers in a
colour font use the requested ink. The renderer must not quantise HDR ink through an 8-bit
text-bitmap surface. Finish the same RGBA16F picture as geometry. Atlas packing may need colour
entries alongside the existing mono/emphasis masks; preserve its structure and cache policy, not
a one-channel limitation that drops colour emoji.

### Platform providers and dependencies

| Platform | Provider and ownership | Dependencies |
|---|---|---|
| Windows | DirectWrite (already used in `src/win32/Window.cpp`): reuse font matching, layout/fallback, shaping and metrics. Use glyph-run analysis with grayscale coverage or a thread-owned offscreen Direct2D bitmap target when required for colour layers/bitmap glyphs (DirectWrite colour-run APIs). Measure and rasterise with the same metrics mode, rendering mode, scale and subpixel phase. Use DirectWrite's visual order and cluster mapping for bidi/complex scripts; test emoji. Each thread owns its layouts, analysis objects, faces/caches and any offscreen targets. A documented thread-safe DirectWrite factory may be shared; no window/device target is shared. | System DirectWrite/Direct2D and Windows SDK libraries, already linked, under Microsoft's platform terms; no new redistributable font engine. Remove the canvas GDI+ backend, GDI+ initialization/link and canvas-specific includes/options. Ordinary Win32 GDI/window dependencies remain if used. |
| macOS | Core Text (`CTFont`, `CTLine`/`CTRun` or typesetter): cascading faces, shaping and bidi resolution; extract advances/bearings and draw runs into thread-owned grayscale or colour bitmap contexts via the system text APIs. Core Graphics is used only as a glyph raster target, not for Graphics geometry. Share immutable descriptors if useful; each thread owns layouts, runs, bitmap targets and caches. Keep font choice, scale and fractional origin identical for measuring and drawing. Preserve system colour emoji and CJK fallback. | System CoreText, CoreFoundation and CoreGraphics frameworks, under Apple's SDK/platform terms; no new third-party dependencies. Link frameworks directly as needed. Remove canvas Quartz 2D context/cache and geometry drawing; do not remove system frameworks needed for text or the window. |
| Linux | Choose the provider in step C2, before B2's glyph work (comparison below). Independent font maps or FreeType libraries/faces, shaping/layout resources and caches per thread. Share immutable font configuration/resolved face descriptors and generation. No GTK window, Pango/GLib main loop or Vulkan device is required. | Explicit package dependencies for the chosen **text** provider; remove Cairo geometry and canvas's fontconfig/toy-text path. GTK removal no longer decides the text dependencies. |

Linux's Vulkan sheets obtain masks via `CanvasRasterizer` and `TextRunRasterizer` today. GTK is going
away; do not extract its window's Pango code as a prerequisite. Compare the following choices on the
same text cases, including fractional positions, font-size changes and concurrent use.

| Candidate | What the libraries handle | What cellui would have to own |
|---|---|---|
| **Pango without GTK, using PangoFT2** (recommended starting point) | Pango layout/itemisation, font fallback/fontconfig, cluster mapping, bidi (FriBidi), shaping (HarfBuzz), and FreeType faces/masks. PangoFT2 has a direct FreeType bitmap route. | Thin layout/metrics and glyph/run adapter, plus a library-backed colour glyph route for fonts whose bitmap/layers are not handled by a grayscale PangoFT2 operation. Prove actual emoji and colour formats before choosing; do not implement a colour-font renderer. |
| PangoCairo, offscreen | Same layout/fallback/bidi as PangoFT2, Cairo handles drawing the shaped text including supported colour glyphs. Does not require GTK. | Similar or smaller glue, but retains Cairo as a text-only dependency and native offscreen contexts. This is less attractive because we want Cairo gone with canvas's geometry path; use it in the comparison to establish whether PangoFT2's colour path is adequate. Selecting it as a shipping provider requires an explicit decision to retain Cairo for text only. |
| FreeType + HarfBuzz + fontconfig + FriBidi | FreeType rasterises glyphs (including supported colour bitmaps/layers), HarfBuzz shapes selected face/script runs, fontconfig finds fonts, FriBidi resolves bidi levels/order. | Itemisation, language/script/direction runs, cluster-aware fallback and reshaping, visual run ordering, line/cluster metrics and the integration of the colour glyph APIs. HarfBuzz alone is neither a bidi algorithm nor font fallback. This is considerably more glue and a larger correctness surface, even though it removes GLib. |

Estimate for planning, not measured: the PangoFT2 or PangoCairo adapter should be a few hundred lines of
C++ plus tests and colour handling; the direct stack may be several hundred to over a thousand lines
because the layout/fallback orchestration must be written and tested here. Report actual adapter size,
dependencies (including transitive libraries), and unsupported cases in C2. Prefer PangoFT2 for less code
and robust layout if it satisfies the tests. Prefer the direct stack if the C2 comparison demonstrates
equivalent complete text behavior with comparably small glue and avoids GLib. Ship exactly one Linux
provider. Do not retain both as fallback implementations.

Linux package/licence accounting: Pango and GLib/GObject are LGPL-2.1-or-later; FriBidi is
LGPL-2.1-or-later; HarfBuzz is Old MIT (check individual optional components); fontconfig uses its
MIT-style permissive licence; FreeType offers the FreeType License (with acknowledgement) or GPL-2.0-or-later.
Use the FreeType License for the MIT cellui build and the required notices. Pango brings GLib/GObject,
HarfBuzz, FriBidi, fontconfig and FreeType; PangoCairo additionally brings Cairo (LGPL-2.1-or-MPL-1.1).
With the direct stack the latter four font/shaping/bidi libraries are explicit dependencies and GLib
leaves with GTK. With Pango, GLib stays as a text dependency, **not** a GLib event loop. Pango is not a
reason to retain GTK. Use distro-provided shared LGPL libraries for normal Linux packages, record
exact versions, notices and redistribution obligations for bundled distributions, and verify optional
font codecs/transitive licences. No new runtime fonts are shipped by this plan; if fixed test fonts
are bundled, choose freely licensed fixtures (e.g. OFL-1.1 Noto) and include their licences.

References for implementation: [Pango and its dependencies](https://github.com/GNOME/pango/blob/main/README.md),
[PangoFT2](https://docs.gtk.org/PangoFT2/), [HarfBuzz licence](https://github.com/harfbuzz/harfbuzz/blob/main/COPYING),
[FreeType licence](https://github.com/freetype/freetype/blob/master/LICENSE.TXT),
[FriBidi](https://github.com/fribidi/fribidi), [GLib](https://docs.gtk.org/glib/),
[DirectWrite colour glyphs](https://learn.microsoft.com/en-us/windows/win32/directwrite/color-fonts),
[Core Text](https://developer.apple.com/documentation/CoreText).

### The Linux provider's first step

`src/text/TextProvider.h` is the contract, private; `FreeTypeProvider.cpp` the Linux implementation, in a library of
its own (`cellui_text`) that `cellui` does not link yet. Nothing switches over in this step.

- One line of UTF-8 in, with spans of another weight or slant. Out: glyphs in visual order with their faces by file and
  index, so that any thread's provider can draw them; clusters for carets and hit testing; advance, ascent, descent and
  ink bounds.
- Coverage is a grey mask and, only where a colour glyph is, a premultiplied sRGB image beside it. A span's group can be
  drawn alone, which is how emphasis gets a mask of its own.
- Fallback is by grapheme cluster: the first face of fontconfig's order with all of it. A cluster of emoji presentation
  (wide pictograph, flag or U+FE0F) looks at colour faces first. A space stays in the asked-for face.
- fontconfig's configuration is loaded once and shared; each provider has its own FreeType library and faces.
- The library is built where FreeType, HarfBuzz, FriBidi and fontconfig are found. They become required at the switch.

### Comparing the provider with canvas before the switch

`tools/text_compare/` sets the same strings with `TextRunRasterizer` (canvas) and with the provider, placed by canvas'
rule (the baseline at `h/2 + (ascent - descent)/2`, the same size and margin), at cells of several sizes. It reports the
difference in width, in where the ink of each side of the line lands, and in where an ellipsis cuts, and writes both
as one picture. The tolerance is this plan's: anchor and baseline within 0.5 px, and every other difference explained.

Found on x86-64 Linux (`sans-serif` was Inter), 120 lines of three styles at four cell sizes:

- canvas' width is that of the ink, not of the advance: a space at either end counts nothing, and canvas does not
  kern. `draw` moves its pen by that width between the pieces of a run, so the space before an emphasised word all
  but goes (a 9 px gap is 3 px).
- Widths differ by up to 8 % on Latin text (most on kerned pairs) and 33 % with fallback faces, so most lines cut
  for an ellipsis elsewhere. The 0.5 px tolerance cannot hold for width or right-hand edges; these are deliberate.
- canvas neither orders right-to-left text nor joins Arabic.
- Baselines: of 60 lines in one Latin face, 52 agree and the rest are 1 px off. canvas centres each fallback stretch
  by that face's own metrics, so those move within a line; the provider keeps one baseline. Putting the provider's
  baseline on a whole pixel agrees less often, so it stays fractional.

### The switch: runs and cells

`TextRunRasterizer` sets text runs with the provider, for measuring and drawing alike, and `CanvasRasterizer` the
characters of cells, which the glyph sheets are made from. `CELLUI_TEXT=canvas` in the environment brings canvas back
while the two are being compared in programs. Windows and macOS are unchanged.

Every glyph's baseline is on a whole pixel and its outline is hinted up and down only (FreeType's light hinting), so
bars and baselines are sharp while widths stay the shaping's. A cell's character, a monospace run and an underline are
on whole pixels across as well; proportional text is not.

- Sizes, margins, the middle baseline and the underline are as before.
- A run is shaped as one line, its emphasised and italic parts as spans, so an ellipsis is placed by the run's own width.
- A run is a coverage mask, so the provider is asked for faces without colour first.
- The four libraries are required where the Vulkan window is built, which is what shows these runs.

### The Windows provider's first step

`DirectWriteProvider.cpp` implements the same contract in `cellui_text` on Windows. It draws the text of Graphics
recordings there, unless `CELLUI_RASTER=canvas`; the window goes on setting its cells and text runs with DirectWrite
itself, and the cell rasteriser is not built on Windows.

- A line is one `IDWriteTextLayout`, read back through a renderer of its own: DirectWrite picks the faces, orders and
  shapes. Clusters come from its cluster maps, joined where they cut a grapheme.
- A glyph is covered by a glyph run analysis: grey antialiasing, hinted up and down only, the baseline on a whole pixel,
  the fraction across kept. A colour glyph is its layers, composed here.
- Where there are spans, standard ligatures are off, so that no glyph is of two groups.
- `Face::colour` carries `Font::colour` to `draw`, as one face has both forms.
- Tested by CI on Windows. Wine's DirectWrite is a partial one: the emboldening, hinting, fraction, bounds and
  trailing-space cases fail there and pass on Windows.

### The macOS provider's first step

`CoreTextProvider.cpp` implements the same contract in `cellui_text` on macOS. Nothing draws with it yet: canvas still
sets the text there.

- A line is one `CTLine`: Core Text picks the fallback faces, orders and shapes. Clusters come from the runs' string
  indices, joined where they cut a grapheme.
- A face is kept by its PostScript name in the font setup, as the system's fallback faces cannot be opened by name.
- Glyphs are drawn by Core Graphics: grey antialiasing and fractions of a pixel across, the baseline on a whole pixel.
  Core Text does not hint, so a thin bar can be soft.
- Bold and italic are the family's own faces, else made up in drawing. A weight under 600 is the regular face.
- A glyph of the last-resort font counts as missing.
- Tested by CI on macOS.

## Geometry and pictures: small, one general path

Use a single coverage rasteriser, not three native drawing implementations or a new general graphics
library. Flatten line/arc/curve paths after the logical-to-device transform; bound deviation to at most
1/8 physical pixel (tighten if the coverage comparison fails). Rasterise the resulting line segments
with one antialiased path fill, using the winding rule the current painters need (nonzero), pixel
coverage and shared clip intersection. Account for coincident edges, self-intersections, closed
subpaths and degenerate/very short lines; deterministic sampling and winding at tile boundaries.
Clear/clip transparent holes in graph pictures with the same coverage. Filled integer rectangles
can retain the existing direct span fill, an exact special case rather than a second general renderer.

The stroker converts the centreline and width into filled outlines, then uses that same AA fill.
Start from the actual canvas calls, whose pinned defaults are butt cap, miter join with limit 10
(bevel when the limit is exceeded), no dash array. Check the recorded call set when client migration
is finished; this is the current cellui inventory, not a licence to implement every Canvas option.

| Painters | Stroke/geometry needed |
|---|---|
| `Lamp.cpp`, `Gauge.cpp` | Full circular rim stroke (closed, no ends to cap); filled circles/sectors, move/close; no dashes. Bars/spans are filled rectangles. |
| `DialImage.cpp`, `Knob.cpp` | Solid arcs for rings with butt ends, separate solid pointer/notch/tick lines with butt ends; default join for any connected segments, width and global alpha as used for dimmed dials. |
| `ToggleControl.cpp`, `PolarPad.cpp`, `ControlDrawing.cpp` helpers | Power-symbol arc/line, concentric rings, axes and marks: solid butt ends/default miter joins. Faders and range/level bars use filled rects/spans. |
| `TraceImage.cpp`, `CurveView.cpp`, line/spectrum/waveform scopes using these | Default butt caps and miter joins for solid sample polylines, single-column/degenerate points, hairline cursor, filled area/markers. Broken stretches already split into explicit thinner, dimmer 4-logical-pixel dashes and roughly equal gaps from the stretch start (at least two physical columns), joined at their boundaries; preserve this painter logic, no general dash-array engine. Keep `trace_image`'s specialised plain path. |
| `GraphImage.cpp` | Independently stroked weighted straight edges, default butt ends under markers, no joins between edges or dashes. Filled discs, transparent circular clipping/clearing, labels and view transform; clipped geometry must match at a tile edge. |
| `SparklineImage.cpp`, `WaveformImage.cpp`, `HeatmapImage.cpp` | Filled rectangles, linear gradients and/or embedded text; heatmap samples remain pixels in a `drawImage` command, markers are rectangles, and labels use the text provider. No generic strokes. |

There are no explicit round/square cap or round/bevel join style requests in these cellui painters;
the miter-limit bevel is an internal stroker case. Tests include reversals and acute corners. Do not
add unused style switches or arbitrary dash patterns. Review any synth-specific graphical consumers'
actual commands during client migration, and list any newly required operation here before adding
it. Synth's meter, spectrum, waveform and heatmap slot producers currently call cellui's image painters;
they do not need a second stroker.

Maintain drawing order and only the transformations, clipping/save/restore and linear gradients
needed by the recordings. Transform logical px once; gradient stops and coverage evaluated at the
same device coordinates, with the current colour/alpha interpolation semantics. No scratch baking
of a tile's independent origin: panning and clipping must not change its coverage or gradient.
Blend in linear Rec.2020 light with premultiplied alpha, FP32 scratch (or higher where needed for
stable geometry), using the same operation for text coverage. Quantise once at completion to straight
RGBA16F for HDR Graphics (eight bytes per pixel) with representable `hdr_scale` and conservative
`hdr_peak`; alpha is not scaled. Preserve SDR mapping/RGBA8 and the established straight-alpha
picture transport. Do not keep a second retained FP32 copy. See the format and cache contract in
[drawing-content.md](drawing-content.md). Process bounded scratch regions if needed to meet the
memory gate; never reduce spatial fidelity. The worker's immutable pictures continue through existing
texture/compositor/terminal paths; no drawing back into application surfaces.

One set of geometry thread rules: immutable recordings and completed pictures may cross threads;
renderer, scratch, path flattening/stroking state, caches and unfinished pictures are owned by the
thread executing them. No global mutable drawing state. Workers can drop superseded commits.
No platform-native geometry contexts or per-platform geometry rules.

Not in this plan: a complete HTML5 Canvas implementation, arbitrary brushes, filters, shadows or
blend modes not needed by painters, native surfaces, image decoding, readback from widgets, a font
shaper or glyph-outline/colour-font renderer written by us, a new atlas format beyond the needed
colour entries, GPU primitives, a new picture protocol, topology/layout or presentation effects
duplicating the scene compositor. Pixel-only content (decoded photographs and raw pixel slots) remains Pixels. Mixed heatmap drawings keep the sample grid as pixels inside Graphics, scaled/composited by the shared renderer and overlaid with ordinary rectangles and text. Existing backdrop/bloom/terminal encoding and the specialised trace renderer
stay; reuse their colour/coverage code instead of making them draw through the general path.

### The rasteriser

`src/raster/PathRasterizer.h`: outlines that do not cross themselves, and do not share ground turning the same way, are
covered exactly by summing signed areas along each row. Others are sampled in 8 or 16 bands of a row, cut also at
horizontal edges, which makes overlaps a true union. A stroke is one outline where its corners allow, and otherwise a
quad for each segment and a polygon for each corner. Flattened arcs bound the area of the true ones. Coordinates are
not snapped: a painter that wants a sharp hairline puts it on a pixel's centre. Coverage goes to the painter
a row at a time, each row only as far as edges reach in it, so that a long slanted line costs by its length and not by
the box round it.

`src/CoveragePainter.cpp` draws the commands of a recording with it and with the text provider, in premultiplied linear
light. It is what `rasterizeGraphics()` does; `CELLUI_RASTER=canvas` in the environment has canvas draw them instead.
Text on macOS, which has no provider yet, is still canvas'.

A graph is a recording too, with `erase()` for the holes round its nodes in a glass picture. Against canvas' own drawing
of it (x86-64, `-O3`), pictures of 30 nodes at 800x480, 200 at 1600x900 and 1000 at 1920x1080 take about as long: 3,
31 and 155 to 160 ms.
`Charts` publishes the recording, which is rasterised on the render worker.

## Canvas is the reference until the switch

**Not for geometry.** canvas does not set out to follow the HTML canvas rules, its backends differ among themselves,
and no application depends on exact output. Fill and stroke are judged against the shapes themselves (areas and
coverage known by arithmetic), and compared with canvas only by eye. What follows about matching a reference is for
colour, pictures and text.

Run both implementations on the same recorded inputs, at the same physical extent, scale, format,
colour mapping and drawing order on Linux, Windows and macOS. Save reference images and per-painter
numeric diffs, including standalone shapes and the gallery/cellui and synth/stocks painters in context.
Reference fixtures include small and large, quiet/full, clipped and transparent, animated/changed and
retained states. Compare geometry without text first; separately measure text placements and metrics.
When a provider changes, glyph outlines need not be pixel-identical to the old provider.
GDI+ cannot produce the HDR reference: compare Windows geometry against its SDR canvas output,
and compare Windows HDR output against the analytic FP32/FP64 fixtures and the float reference
pictures from Linux/macOS, using the same geometry, colour mapping and output scale.

Initial acceptance tolerances (physical pixels, before output bloom/tone mapping unless otherwise noted):

- Fully covered flat geometry and alpha: SDR channels within 2/255 of the reference; HDR channels
  within max(2 binary16 ULPs at the expected value, 0.5% of that value), evaluated in linear light
  after applying the picture scale. Compare translucent colours premultiplied. Near-zero values must
  remain representable to the format's limits, not be dropped by flushing all subnormals.
- Coverage edges: normal distance of the 50% coverage contour at most 0.5 physical px; mean absolute
  alpha difference over the one-pixel edge band no more than 0.08, 99th percentile no more than 0.25.
  Area error per connected shape no more than max(1 pixel of coverage, 2% of area). Check tiny
  shapes separately, missing pieces, holes, seams, cut-off strokes, changed joins or winding are failures
  regardless of aggregate score. For opaque backgrounds compare normalized premultiplied foreground
  coverage against a separately rendered mask. A fixed geometry-only list with identical physical
  inputs must agree across OSes within one output quantisation step (including SDR) or one half ULP.
- Text using the new provider: same font/scale generation, fallback, clusters, order and advances on
  application and worker, advance/bearings/baseline within 1/64 physical px; atlas and CPU path
  coverage from the same provider within one mask step (1/255), given the same origin and hinting.
  Old-to-new text compare layout, clipping, baselines, anchor and alignment (anchor/baseline within
  0.5 physical px where font metrics permit), measured extents, fit and wrapping; intentional changes
  due to a different font/metric must be reviewed with annotated examples, no missing text, lost
  fallback, unexpected truncation or changed selection mapping. Do not use an image score to
  waive text loss.

When the native references differ from each other more than the tolerance, or a reference has a
known bug, review the actual geometry and compare with analytic coverage/metrics at high precision.
Document a per-fixture accepted difference, expected shape and reason before changing its expected
output; do not relax all thresholds to match an incorrect reference. No feature or visible detail is
removed to pass. Retain the approved fixtures and deterministic numeric tests after canvas is gone.

The default switch is per painter. Compare repeated cold and warm runs with identical data and
visual quality, on each supported OS and backend, at the same cadence and physical sizes. Record
application preparation/input latency, worker raster time, end-to-end frame cost, retained pictures,
peak scratch/total memory (including native/library caches), uploads and encoding separately.
The new path must have p95 CPU raster and end-to-end work at most **110% of reference + 0.05 ms**;
peak total/scratch bytes at most **115% of reference + 256 KiB per worker** (the allowance accounts
for fixed small buffers); retained HDR picture bytes must be at most half the former FP32 payload,
plus small metadata, and retained total cache bytes at most **110% of reference + 64 KiB**.
No new missed intervals in the controlled-duration load test, no input delay coupled to a slow
renderer, no unbounded growth. These are proposed rollout margins, not measured results; capture
distributions, medians/p95 and peak, repeat enough for stable results and report any exception to
the user rather than lower spatial quality. A failed gate leaves that painter on the transitional
adapter while the implementation is corrected; it does not reopen the decision to replace canvas.

## Steps and trials

Every step is a separate reviewable change. First run the stated trials for the component being
built; the trials themselves are deliverables, not tasks already completed. All steps leave
cellui, synth and stocks building and their applicable tests passing on the supported platforms,
including a build of both applications against the candidate cellui checkout (use their existing
`FETCHCONTENT_SOURCE_DIR_CELLUI` override), and the usual pinned/default checkout. Build window,
Vulkan-free 2D when available, and terminal configurations; no new mandatory backend for a
headless program. Never update synth's pin to a commit that requires unmerged application changes.
Stocks follows cellui main: land its direct-canvas migration while cellui still includes canvas,
so it builds against both the current main and the candidate no-canvas tree. Do not remove
cellui's exported canvas dependency until stocks no longer relies on it. The exact filenames below identify current integration
points; new private implementation file names are illustrative.

| Step | First trial / failure condition, then work | Files / dependencies |
|---|---|---|
| C1. Own the colour mapping | Capture numeric fixtures from today's `Color`/canvas mapping: in-gamut, outside sRGB, past white, near black and extreme finite components; compare the port with reference to within 1 byte on 8-bit output and 2e-6 absolute on normalized float channels. A non-finite result, unexpected hue/range loss or failed existing HDR tests blocks the step. | `src/Color.cpp`, `include/cellui/Color.h`, `tests/ColorTests.cpp`, `HdrBloom` and HDR tests, `CMakeLists.txt` as needed. Port the needed colour mapping into cellui with attribution to the MIT canvas code. Can run beside client migrations and render-thread work; keep an optional test-only reference until C7. |
| C1b. Remove stocks' direct image-decoding dependency | Capture fixtures from `src/icons/IconLoader.cpp`'s current canvas decoder: supported image formats, grayscale/alpha, RGB/RGBA, transparency, malformed/truncated and oversized images. Require matching dimensions and straight RGBA8 pixels for lossless formats (within 2/255 per channel for lossy-decoder rounding), no loss of supported formats, no cache or cancellation regression, and bounded decode allocations. Test disk and network/failure paths with fixtures, no real requests. | Land cellui's backend-independent `loadImage(path)` and `decodeImage(bytes)` first. Return straight RGBA8 Picture data with dimension and output byte limits. Keep pinned stb_image private with its licence, static linkage, concurrent tests and no decoder setting changes. Verify both applications while canvas still coexists. Then pass original files from both stocks cache and HTTP paths to TableIcon::fromEncoded with 4096 pixels per side and 64 MiB output. Let cellui pass unchanged PNGs through to Kitty and supply pixels for other displays, padding, tinting and filtering. Preserve HTTP, caches, identity, cancellation, refusal handling and loader-thread ownership. Audit direct uses and update icon tests and dependency notices. Independent of Graphics and render-thread work. Merge stocks before C7 while cellui still exports canvas. |
| C2. Common provider and selection | **Trial 1** on Windows/DirectWrite, macOS/Core Text and each Linux candidate: Latin with kerning, CJK with a CJK font, a colour emoji font (including sequences), combining marks, Arabic or Hebrew with numbers and mixed Latin direction, and a character lacking in the first face. Measure on one thread and draw independently on another at integral and fractional positions, several logical sizes and scales; require the text tolerances, no tofu when a fallback font exists, correct clusters/order/colour, and no wait on a stalled renderer. **Trial 3** on Linux runs all the candidates side by side on these cases, reports supported colour formats, dependency closure/versions/licences and adapter line counts. A missing required case, inconsistent metrics, UI/event-loop dependency or a second layout algorithm is a failure; solve it before choosing. | Keep `include/cellui/TextMeasure.h` and existing Backend/Display contract. Add private `TextProvider` interface and platform implementations under `src/text/`; adapt `TextRunRasterizer.*`, `CanvasRasterizer.cpp`/cell placement pieces, `FontFallback.h`, `src/win32/Window.cpp`, Vulkan measure factory, `CMakeLists.txt`, platform CI packages and new text-provider tests. Keep production canvas adapter for reference. Choose Linux provider before B2's glyph work; can start during Graphics migration and render-thread steps. |
| C3. Use the provider in the sheets and shared CPU text | **Trial 2:** draw the same trial-1 runs through the Vulkan `GlyphSheet`/`TextRunSheet` atlases and the CPU text path; compare coverage, metrics, placement, emphasis, fallback and colour entries with the above tolerances at fractional origins, resize/font change and atlas eviction. Test Vulkan and CPU without sharing device/window state. Wrong mask placement, colour loss, a second shaping implementation or a cross-thread resource dependency fails the trial. | `GlyphSheet.*`, `TextRunSheet.*`, `AtlasSheet.*`, `CellRasterizer.h`, `TextRunRasterizer.*`, provider, `src/vulkan/Renderer.cpp` and glyph/text shaders only for sampling colour/mono atlas entries, `src/win32/Window.cpp`, CPU backdrop text (`term/BackdropEmulation.cpp` or moved shared equivalent); old and new implementations selectable in tests. Use the same provider for Graphics labels, including heatmap label composition. B2 builds its CPU compositor on these sheets, not a second font stack. Client migration can continue with canvas geometry. |
| C4. Half-float picture storage | **Trial 5:** near black, bright highlights, gradients, transparent edges and repeated blends (plus extreme finite values, scaling and straight-alpha transport) against FP32/FP64 and the canvas reference. Verify representable scale and conservative peak; compare HDR decoding/tone mapping/bloom on Vulkan, 2D and picture terminals, and byte/half payloads. Clipped highlights, visible lost dark values, alpha fringes, false peak bounds, unintended SDR mapping or a full retained FP32 copy fail. | `PictureData.h`, `Image.h`, pixel read views, `ImageScale`, `HdrBloom`, `LitRegions`, CPU compositor, `src/vulkan/Renderer.cpp`, terminal flatten/upload paths and HDR/format tests. Use an internal format/read view; existing Pixels writers still work. Develop and test the storage in parallel if the interfaces are stable; do not switch Graphics to FP16 before its client migration and C5. |
| C5. CPU geometry behind Graphics | **Trial 4:** coverage of fill and stroke against arithmetic and against point sampling: whole and fractional origins, scales 1 to 3, thin, tiny, acute, overlapping, self-crossing, clipped and tile-edge cases. A wrong area, a seam, a doubled overlap or a lost shape blocks. One look beside canvas. **Trial 6:** benchmarks for every painter, cold/warm retained states, and a continuously changing large trace at 1920x480 physical px and several smaller sizes/scales, including multiple scopes; compare plain direct trace separately from general path, CPU raster, preparation, latency, memory, upload/encode and present cadence. Failure is exceeding the time/memory gate or a display/pacing regression. | `src/GraphicsRasterizer.cpp` (shared replay selector during transition), new CPU path-fill/stroker, colour/coverage and glyph compositing units, `src/scene/SceneCompositor.cpp`, `TraceImage.cpp`, `tests/*Graphics*Tests.cpp` and painter/scene tests. Tests consume the same recordings as production; Windows does HDR on the new CPU renderer. The reference/implementation may be developed beside client migration, but the production swap follows drawing-content steps 1–3 and C1–C4. No changes to painters at this swap. Switch one painter at a time after the gates; no permanent second implementation. |
| C6. Cross-repo default rollout and reference retirement | Before retiring the last reference adapters, compare synth meter/scope/rack/graph/heatmap and stocks chart, table-icon and meter views before/after on relevant backends and verify direct trace, colour, labels and producer cancellation/latest-version behavior; same latency and memory gates. Failure leaves the call site on the tested transitional adapter, not a broken pin. | During drawing-content steps 1–3, migrate synth image painters used by `src/ui/MeterSlotSink.cpp`, `SpectrumSlotSink.cpp`, `WaveformSlotSink.cpp`, `HeatmapSlotSink.cpp` and any other actual direct consumers. Preserve producer sampling, slot generation/close/pause and plain-trace/heatmap fast paths; pixel-only data remain Pixels, geometry-bearing slots publish immutable Graphics via the existing slot publication contract extended only if needed. For heatmaps the recording owns the sample-resolution image, followed by marker and label operations, not a list of rectangles for the grid. The cell-only terminal also consumes that recording, with subcell sampling and native glyphs rather than Canvas text. Migrate text placement and coverage to the provider without changing clients. Include stocks chart/card and meter painters through their cellui widgets and migrate any direct geometry consumers before C5; keep their downloaded icons as Pixels (C1b), not Graphics. Finish all client changes and check synth/stocks CMake and CI dependencies with the new public API before C5. In C6 change only renderer routing/defaults and dependency pins. By this step, all consumers use the new renderer/provider or direct pixel paths; the last remaining reference wrappers (including `*_image::renderPicture()` if still used) delegate to the new renderer, never canvas in application code. |
| C7. Delete canvas (last) | Repeat the acceptance fixtures with all defaults switched and build from clean source with no canvas target, headers or checkout, on every platform and in all three repos. A remaining consumer, unresolved fixture or failing build blocks deletion. | Remove from all three repositories as detailed below; stocks C1b must already be merged. Verify both apps against the no-canvas cellui tree before merging it; update the synth pin after the candidate passes. Update stocks CI packages and dependency notices in the coordinated rollout. Keep numerical/reference fixture tests, not the canvas comparison code or dependency. |

### C1: the gamut edge as a cubic

cellui maps colours to sRGB itself, giving what canvas gives, in its own formulation. canvas' `ColorSpace.cpp` is by
cellui's author (2026), so there is no third party to credit.

- At a fixed OKLab lightness and hue, each cube-root LMS value is linear in the chroma scale `t`, so each linear RGB
  channel is a cubic in `t`. The gamut edge is the first channel to reach 0: build the cubics once from matrices kept as
  `constexpr` data and solve them with a bracketed Newton iteration, in place of 20 bisection steps that each convert
  OKLab to RGB. A channel can dip below 0 and come back (blue hues), so the cubic's turning points split the range
  first, and the crossing found is the first. `Color::linear()` and the sRGB mapping share it.
- The tone map is written as `1 - (1 - c / peak) / peak`, which is the same curve.
- No custom literals: nothing here has a unit for one to name.
- The result is no longer bisection's, so the 2e-6 of the table above does not apply to colours whose chroma is reduced. They must
  stay within one 8-bit level of canvas, and the solver's edge must be no less exact than bisection's. Keep it only if
  measurably faster.

**Done** (x86-64, `-O2`): 233 ns for a colour outside sRGB, from 521; at most one 8-bit level from canvas; against a
brute-force edge in double, 1.5e-5 at worst where bisection is 2.5e-5.

### C2: the Linux trial

`tools/text_trial/` (`-DCELLUI_TEXT_TRIALS=ON`) builds one program per candidate behind one interface: shape and measure
a line, draw it at a fractional position into a buffer of premultiplied RGBA. It is a probe, not the provider, and the
library does not link it. It runs trial 1's cases on each candidate and reports, per case: missing glyphs, colour,
cluster and visual order, advances that agree between a measuring thread and a drawing thread, and coverage that agrees
between threads; and per candidate its shared libraries and adapter lines. It does not choose: the results go here.

**Results** (Ubuntu 24.04 x86-64; Pango 1.52.1, HarfBuzz 8.3.0, FreeType 2.13, FriBidi 1.0.13, fontconfig 2.15.0, cairo
1.18.0; Noto Color Emoji, which is a bitmap font):

| | PangoFT2 | PangoCairo | FreeType + HarfBuzz + fontconfig + FriBidi |
|---|---|---|---|
| Latin, CJK, combining, Arabic, Hebrew, fallback | drawn, none missing | drawn, none missing | drawn, none missing |
| Colour emoji | **fails**: no colour, bitmaps at their own size | drawn | drawn |
| Measured and drawn on two threads | agree | agree | agree |
| Ink moved by a 0.25 px shift (text, not emoji) | 0 to 0.41 | 0.24 to 0.27 | 0.23 to 0.27 |
| Adapter lines | 110, shared with PangoCairo | 110 | 253 |
| Shared libraries of the probe, C++ runtime included | 30 | 43 | 20 |

- PangoFT2 does not pass: colour emoji would need a second drawing route beside it. Turning hinting off through its
  font map did not change its uneven placement.
- The direct stack sets the fallback line 5 px narrower than Pango and the Arabic and Hebrew lines 0.5 px: the spaces
  beside a fallback run come from different fonts. Which is wanted is a choice to make.
- The direct probe leaves out what a provider needs: ascent, descent and ink bounds, carets and selection, emphasis,
  variation selectors, COLR fonts, emoji outside U+1F000 to U+1FAFF, and script extensions. Its 253 lines will grow.
- Not tried: trial 1 on Windows and macOS, a stalled renderer, ThreadSanitizer.

**Decided: the direct stack** (FreeType, HarfBuzz, fontconfig, FriBidi). It draws every case, and synth's accidentals,
without GLib or Cairo. The provider itself is still to be written.

### Order relative to other plans

1. **Render-thread steps 4/5 — already split `TextMeasure` from presentation.** Keep that public
   contract and application's ownership; the existing `canvasTextMeasure()` is the transitional
   supplier. The render-thread plan owns the thread boundaries, invalidation and delivery of display
   generations; C2 changes the font implementation once, not the event loop or application API.
   Render-thread steps 6, 7 and 8 (Vulkan, scroll/hit testing, terminal) and 10 (Win32 worker) do
   not wait for C2–C5; use the transitional adapter until the defaults switch.
2. **C2 then C3 own the glyph/text split.** Select the Linux provider before GTK-removal B2's
   glyph part. Extract device-independent shaping/coverage and sheet access here, so there is
   one provider contract and one sheet implementation. The other B1 experiments and B2's SDL
   host/build/window/pixel presentation may proceed in parallel; don't land an interim second
   Canvas-based glyph abstraction just for B2. If a sheet extraction is needed before provider
   selection, land its interface and transitional canvas adapter once here, then replace the
   adapter, not the sheet.
3. **GTK-removal B2** then consumes the common sheets and provider to draw cells/text/pictures in
   memory. B2 owns the 2D compositor and presentation, not glyph shaping. B2's glyph completion
   waits for C2/C3; this is a dependency on the direct Linux text work, not the whole geometry/FP16
   replacement. D (apps stop asking for GTK) and E (delete GTK) keep the existing dependency on
   B2 and render-thread step 9's real-hardware acceptance. If Pango is selected, remove GTK,
   GSK and the GLib main-loop integration as planned but retain Pango/GLib packages for text.
   If the direct stack wins, GLib/Pango go. The canvas-on-Cairo text endpoint in the GTK-removal
   plan is superseded by this plan. Keep GTK working until E; it does not need new rendering code.
4. **Graphics client migration steps 1–3** proceed in their current order with the shared canvas
   adapter and existing formats (including synth and stocks clients as above). C1/C1b, C2/C3 and the internal
   C4/C5 trials can be done beside those changes. The default geometry/FP16 swap waits for
   completed client migration, color/provider contracts and passed trials. C7 waits for all
   painter switches, direct text consumers, the merged stocks C1b, GTK-removal E and the cross-repo build gates; remove
   nothing while another path needs the dependency. The future graph topology/layout work and
   any unification of text providers are separate.

### Deletion checklist (C7)

- Cellui: remove the canvas FetchContent pin/target, exported include and link dependencies from
  `cellui_scene`, `cellui_widgets`, `cellui_compositor`, `cellui`; delete `NativeContext.cpp/.h`,
  native Cairo/Quartz/GDI+ contexts and the executing canvas adapter. Remove the old
  `CanvasRasterizer`, `canvasTextMeasure`, canvas-backed `TextRunRasterizer` code and
  `CELLUI_CANVAS_RASTERIZER` switch; keep their now provider-based responsibilities without
  canvas names. Remove `Color.cpp`'s canvas colour include, native context and raster/reference-only
  tests; keep the replacement thread-ownership, appearance and numeric fixtures.
- Build: remove `CELLUI_CANVAS_CXX_FLAGS`, the `CANVAS_BUILD_TESTS` and
  `CANVAS_BACKEND_{CAIRO,GDIPLUS,QUARTZ}` setup, canvas include roots and test-only target,
  the canvas pin and remaining `canvas::` uses. Remove Linux `libcairo2-dev` and native geometry
  links (if the PangoCairo exception is approved, Cairo remains solely a text dependency);
  keep `libfontconfig1-dev` or package metadata if the chosen provider needs it, and add its
  explicit Linux development/runtime packages. Remove Windows GDI+ and macOS Quartz geometry
  build paths (retain the native text frameworks and Win32 window libraries). Audit all backend
  configurations and platform CI packages/comments. No GTK dependencies merely for text.
- Delete the Cairo/Quartz/GDI+ context ownership rules, `CanvasThreadsTests.cpp` and canvas-native
  audit/test scaffolding after equivalent provider/renderer concurrency tests pass. Remove the
  Cairo-specific `tools/tsan.supp` suppression, fontconfig/canvas suppression where no longer
  applicable, and broad ASan leak disabling for the removed library; keep only independently
  evidenced narrow suppressions for a remaining text/system dependency. GTK-specific
  `tools/tsan_gtk.supp` leaves at E; test the new paths under the existing sanitizers.
- Synth: remove any canvas flags/pins/includes/links and raster wrappers still referring to it
  (`CMakeLists.txt`, CI workflows, UI/slot sources, notes/dependency docs); update cellui pin.
- Stocks: C1b removes the direct canvas includes and decode from `src/icons/IconLoader.cpp`;
  keep the icon loader and its existing picture/data interface. Remove remaining canvas options,
  transitive includes/links and references from `CMakeLists.txt`, CI workflows and dependency
  documentation, including the canvas entry in `THIRD_PARTY_LICENSES.md` (retain stb_image's own
  licence/notice) and the Linux Cairo packages no longer needed by the selected provider.
  Verify default/main and explicit checkout configurations, including the optional market-data
  server build where supported. Remove obsolete docs/rules in all
  three (including `.claude/rules/text-pictures.md`, platform rules and dependency instructions).
  Retain notices for any MIT canvas code carried into cellui, especially the colour mapping.

The work is done when no production or test target in cellui, synth or stocks fetches, includes or links
canvas, directly or transitively; geometry is the common deterministic CPU path on
all platforms, HDR Graphics pictures are half-floats, text comes from the chosen platform providers
with matching local measurement, and the per-painter acceptance gates have been met.

## Last: a fallback font shipped with synth

synth's note names use musical symbols (U+266D to U+266F, U+1D12A to U+1D133) that few fonts have, and a machine
without one shows tofu. synth ships Noto Music and hands it to cellui, which knows only that an application gave it a
font file and the characters it is for.

Noto Music is OFL-1.1 with no reserved font name, about 80 KB, and has every one of these but not the arrows U+2191 and
U+2193, which stay with the text's font. It is shipped whole and unmodified, as a file rather than a dependency on a
distribution's package. FreeSerif (GPL-3+ with a font exception) and Unifont (GPL-2+ as Ubuntu packages it) have the
symbols too, but their terms would come with the file.

The direct text stack is chosen but not written, so this is built on today's paths (canvas, `FontFallback`, Pango in the
GTK window, DirectWrite in the Win32 one). The provider reads the same registry: a grapheme
that begins with one of its characters is set in that file, without asking fontconfig, and raised the same way.

### Interface

`cellui/ApplicationFonts.h`: `addApplicationFont(path, ranges, placement)`, called before the `Application` is made. From then on
the font draws the characters of `ranges` that it has, **ahead of the font the text asks for** and of installed fonts.
For any other
character it is merely one more installed font.

The ranges are what makes it win. As a mere fallback it would be asked only where the text's own font lacks a character:
♭♮♯ would come from whatever the monospace font is, and the others from whichever installed font fontconfig ranks first
(FreeSerif, say), so one note name could mix two designs and differ between machines. Naming the ranges also keeps a
font with other coverage from taking over letters. Arrows are in no range and stay with the text's font.

### Placement

Such a font's line box is not the text's (Noto Music's is 1.79 em), so its glyphs are placed **on the baseline of the
font asked for**, never centred on their own metrics. The same size in em is used. In a cell, a glyph narrower than the
cell is centred and a wider one is shrunk to it; in a run it keeps its own advance.

A music font puts its accidentals where a staff wants them: on the text's baseline Noto Music's ♯ spans -0.25 to
0.51 em, where capitals span 0 to 0.73. Seen in a screenshot, they hang low. The placement `CENTERED` raises each glyph
so that the middle of its ink is the middle of the capitals (0.36 em), which puts ♭ ♮ ♯ and 𝄫 from about the baseline
to the capitals' top and 𝄪 in the middle, as a text font has them. On Windows this holds in cells, not in proportional
runs.

### Where it applies

| Path | How |
| --- | --- |
| Linux canvas: cell rasterizer, text runs and their measure, text in pictures | registered with `FcConfigAppFontAddFile`; the text is cut into spans, and the font's spans name its family |
| GTK window (Pango) | the same registration; a family attribute over those bytes of each layout |
| Win32 window (DirectWrite) | a private font collection built from the file, set on those ranges of each layout |
| macOS (Core Text) | `CTFontManagerRegisterFontsForURL` for the process; the spans name its family |
| Terminal cells, line prompt, no screen | **not possible**: the terminal's own font draws the text |

Gaps: text in pictures on Windows (canvas' GDI+ backend draws every string in one fixed family); macOS and Windows have
no test that looks at the pixels.

Fontconfig and Core Text select by family name, so a system copy of the same family competes with the file. Fontconfig
prefers the higher font version among otherwise equal matches, so an older installed copy loses.

### Tests

Under a fontconfig configuration with no font that has the symbols, each code point draws the same pixels as the font's
own glyph and not the missing-glyph box; a character of no range still comes from the text's font.

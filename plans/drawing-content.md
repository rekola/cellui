# Drawing content in the scene, and no canvas

Widgets describe what they draw, the scene carries it, and whoever shows it rasterises it. None of this is built yet,
except that a plain trace is already rasterised in `trace_image` without canvas.

**In the end the canvas library is gone.** Everything graphical is drawn through one of two APIs:

- **Pixels**, the present one (`drawImage()`, `drawHdrImage()`, `ImageSlot`), for what is pixel data by nature.
- **Shapes**, the new one, for everything with geometry.

Cell grids remain scene content in their own right. No painter keeps a third graphical API, and canvas is removed
from the build, so synth no longer fetches it either.

## Why

- The application thread describes geometry and appearance. The render worker ([render-thread.md](render-thread.md))
  turns it into pixels; a drawing replaced before the worker takes it need not be rasterised. Moving an already
  rasterised bitmap to the worker alone does not remove its drawing cost from the application thread.
- Vulkan draws shapes on the GPU, with no intermediate picture to upload.
- Share the CPU renderer across displays, including float pictures. Differences in font resources and GPU sampling
  need not be pixel-identical.

This extends the approved render-thread design. It does not change its threading model, order of backend migrations
or acceptance criteria. The renderer consumes shapes on the render worker where the backend has one; a backend still
on one thread can use the same implementation.

## Shapes

A third kind of scene content beside a cell grid and a picture: an immutable list, published like the others, clipped and
scrolled by the scene. The scene describes appearance as well as geometry: colours, stroke width, radius, gradients,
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

## Layout-backed drawings (step 7, not needed by ordinary shapes)

Shapes describe geometry; topology describes relationships from which a layout produces geometry. Keep these
distinct within drawing content. Steps 1–6 need only explicit geometry. Step 7 adds layout-backed drawings to the
Shapes API: an immutable topology and layout requirements alongside shapes whose points can refer to anchors.
Ordinary shapes never require a layout engine.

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
geometry. For example, at step 7:

    layout(topology)
    styles(nodeStyles)                 a few: radius, fill, text
    edges(edge, width 1.5 px)          every link; its weight scales the width
    nodes(classOfNode)                 a style number for each node
    node(cursor, highlight)            the few exceptions

- What differs between elements is in plain arrays (style numbers, labels), immutable and shared between publishes.
- Moving the cursor or the pointer changes only the exceptions; unchanged geometry and styles remain shared.
- The renderer can batch by style, preserving the intended layering and picking order.
- Single shapes remain for traces, controls and one-off marks.

## Who draws them

- **One CPU rasteriser** in cellui, for every display without its own: image terminals, tests, the windows.
- **Vulkan shaders.** Lines and gradients need antialiasing, and what is past white must be counted for bloom
  (`LitRegions.h`).
- **Cells** go on reading values where that is their representation: the terminal backend alone chooses the braille
  or block form, not the widget or common graphical renderer.

Raster caching, tiles, overscan needed by the rasteriser, dirty regions, prefetching and picture identities belong
to the rendering implementation, shared across backends where applicable. Neither a widget nor the Shapes API
chooses a tile size or raster cache strategy.

A widget does not change where it draws through `Charts`: `drawTrace()` keeps its arguments, and its picture version
publishes shapes. Tests compare the CPU and GPU versions with a tolerance, not pixel for pixel.

## Order

1. **Shapes with explicit geometry**, the immutable scene content type, the shared CPU renderer and traces as the first
   user. Measure application and renderer cost separately, including a stalled renderer. No layout or new picking
   primitive is needed.
2. **Native Vulkan shape rendering**, sharing appearance and geometry rules with the CPU renderer.
3. **Other painters**, one at a time: sparklines and meters, waveforms, gauges and lamps, panel controls and the dial.
   Heatmaps stay pixels: they are written directly, without canvas.
4. **Text and remaining canvas dependencies**, including colour mapping, float surfaces and font measurement.
5. **Graph rendering**, using shapes with explicit geometry ([graph.md](graph.md)). The graph still calculates its
   layout and positions on the application thread, but no longer rasterises, tiles or manages pictures there.
   Preserve behaviour, labels, picking, appearance and performance. This exercises the Shapes API on a more demanding
   drawing before adding layout-backed content.
6. **Remove canvas**, including build dependencies in cellui and synth, once the previous migrations and text/HDR
   acceptance tests pass. Do not wait for topology-backed drawings to remove it.
7. **Layout-backed drawings**. Add anchors and topology as layout input alongside shapes; move graph layout, projection,
   label placement, view and picking geometry to the presenter. Use the existing render-thread event and picking
   contract (its step 7, not a second implementation). Advanced topology and VR features remain future work.

Each step is independently testable. Do not start a later milestone to work around an incomplete earlier one.

## Text is the large part

canvas also draws all the text of the windows and picture terminals: the glyph atlases (`GlyphSheet`, `TextRunSheet`),
`CanvasRasterizer` (GTK, and the terminal's backdrop emulation), text measuring, and labels inside pictures. It gives the
platform's fonts and fallback on Cairo, Quartz and GDI+. Its replacement rasterises glyphs into Pixels and draws them
through text runs, with one shaping and measurement contract.

Whether glyphs come from FreeType and HarfBuzz everywhere or from each platform's own (Core Text, DirectWrite) is
chosen at step 4, with fonts, shaping, fallback, emoji, wide characters, combining marks, bidirectional text and
proportional text tried. The application's metrics must agree with the rendered text, without a synchronous request
to the render worker. No canvas removal before this replacement is working on the supported platforms.

## What else leans on canvas

- `Color` uses its mapping of a colour outside sRGB or past white. That moves into cellui.
- Its surfaces for float pictures, and reading them back (`NativeContext`).
- Tests and `tools/tsan.supp` that name it.

## Done when

- At step 6 nothing includes `canvas/`, and `CMakeLists.txt` does not fetch it. Every graphical painter publishes Pixels
  or Shapes.
- The application thread publishes immutable geometry rather than rasterising it. A stalled worker does not hold up
  application input or other event sources; commits do not build a rendering backlog.
- Text, colours, HDR and spatial fidelity are preserved on each platform, with automated comparisons and visual review.
  Reduce temporal quality before spatial fidelity.
- Frame and application-thread times are measured before and after, on real windows and terminals, in addition to
  the CPU/GPU rendering comparisons.
- At step 7 the graph's layout and visual presentation are also off the application thread wherever a render worker
  exists, with the behaviour and performance acceptance tests in [graph.md](graph.md).

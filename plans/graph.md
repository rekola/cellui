# Graph follow-ups

Separate the graph widget from how the graph is presented, after the Graphics API is available. The changes here
start in step 3 of [drawing-content.md](drawing-content.md#order), followed separately by layout-backed drawings.
They are not prerequisites for the first graphics or for the render-thread migration, and do not depend on GPU drawing
or complete removal of the canvas dependency.

## The boundary

`Graph` draws its own tiles today: tile identities, margins round the view and rounding to 1024ths of a cell are all in
the widget. A backend that shows a graph in three dimensions can use none of it.

| Part | Step 3: explicit graphics | Later: layout-backed graphics |
|---|---|---|
| `Graph`, the widget | Model, cursor, hover and press, commands, signals, semantics; layout, view and label geometry | Model, cursor, hover and press, commands, signals, semantics; appearance and layout/view intents |
| Scene | Immutable graphics and independent hit regions with a common view transform | Immutable topology and drawing descriptions with styles and anchored or explicit positions |
| Presentation | Rendering, clipping, picture caches and tiling | Also layout, view or camera, projection, label placement and picking geometry |

### Step 3: rendering only

Use the Graphics API; the widget still supplies the geometry calculated using its existing layout, including labels.
Publish explicit graph-space graphics with a view transform for pan and zoom. Keep existing hit testing where it
can use the presented geometry; introduce independent node hit regions only when presentation needs them. Logical-pixel marker sizes,
stroke widths and text sizes retain their meaning when zoom changes. Pan need not rebuild the geometry. The renderer
resolves projection, clipping and placement consistently with picking; reuse raster content only where correct.
Do not first invent a separate graph-to-bitmap presenter interface. Shared CPU rendering code handles tiles,
raster margins, picture identities and rounded raster coordinates, if needed, and both Vulkan and the 2D fallback
show the pictures as they do today. Graph never chooses a raster or cache strategy. Preserve appearance and
interactions; native GPU drawing or complete removal of the canvas dependency is a separate, optional effort.

### Later: layout-backed drawings

The display's presenter resolves anchored drawing descriptions and independent hit regions using the topology, as described in
[drawing-content.md](drawing-content.md#later-layout-backed-drawings-not-needed-by-ordinary-graphics).
Graph describes what to draw and what to do, not how to project or rasterise it.

- Share the current `SpringLayout`, 2D placement, projection and label geometry wherever suitable; share raster
  rendering across displays that need it. Another presenter may place the same graph in three dimensions.
  No graph-specific rendering requirement is imposed on every backend.
- The widget supplies view intents: pan, zoom at a point, fit, reveal a node. View changes alone need not replace
  topology or restyle the drawing.
- The widget knows the neighbours, so it moves along edges and by the model's order by itself.
- For spatial commands (e.g. move left), use the last valid published placement/projection, through a shared
  immutable snapshot or a query over it. Do not remove spatial navigation or change cursor commands into
  asynchronous action callbacks. They must work without waiting for a frame. If no positions have ever been
  published for the relevant nodes, use the existing no-position behaviour.
- Preserve custom layouts and explicit positions. Layout controls (choosing it, stop, resume) become requests,
  and `layout_settled` reports from the presenter dispatched on the application thread, scoped to the current
  layout/model. Preserve places across a new model by `nodeKey()`.
- `GraphModel` is asked on the application thread, so the render worker cannot call it. Content carries
  immutable topology, labels and styles, shared between publishes. If large graphs need lazy labels, the
  presenter requests them asynchronously from the application, not by calling the model.
- The widget and shared styles choose colour, radius, border width and other appearance. The renderer draws
  markers as appropriate for the display (in VR, likely sprites or billboards). Display-sized lengths are logical px.
  No 3D-specific interface or extra abstraction until something needs it.

## Future topology

Keep these ideas in mind when choosing the topology representation, anchors, style and pick identities. They
are not required at step 3 or for the initial layout-backed implementation; do not make a choice that rules them out.

### A small model that says much

The model is made of few, general things: nodes, edges with a direction and a weight, a group number on an edge, and
styles. A feature that these express gets no type of its own: a post, a face and a loop are all edges. Add to the model
only what they cannot say, and leave out a feature before the generality that would allow it.

### Edge groups

Something that joins several nodes, such as a post by one person that mentions others, is a set of ordinary edges with
the same group number: from the poster to each person mentioned, and from the poster to itself, so that a post with no
mentions still has an edge. It is built an edge at a time, with no lists.

- The topology gets an optional group for each edge. Layout and neighbours see ordinary edges.
- A group can be given a style, a label and a pick id, and lit as a whole.
- The edges have to point somewhere: `GraphEdge` has `from` and `to` but says it has no direction. It gets one, with an
  arrowhead as a shared style. A chord move may sound better in one direction than the other, so the demo may
  need this early.
- An edge from a node to itself is skipped by the drawing today. It is drawn as a loop.
- A face is an edge group too: its half-edges, so a side shared by two faces is two edges, one in each. A style for all
  edge groups paints them all.
- Only a group whose edges close into a valid face cycle has an area to fill, found by following each edge's `to` to the next one's
  `from`. A post's group is a star: it is lit or stroked, not filled. Closing a cycle alone does not guarantee a valid
  non-self-intersecting face in the chosen geometry.
- Many posts between the same two people are many edges between them. Whether they pull the two closer in the layout,
  and how they are drawn apart, is decided when this is built.

### Not supported

Common features of graph formats and libraries that are outside the proposed model or not yet supported. A reader
that meets an unsupported feature must report it or reject the file rather than silently change what the graph is.

| Not supported | Instead |
|---|---|
| Hyperedges, as a list of an edge's members | Edge groups |
| Nested graphs, subgraphs, collapsed groups | |
| Ports, where on a node an edge ends | |
| Typed attributes on nodes and edges | The application's model holds its data |
| Labels on edges | |
| Shells, solids and meshes with places of their own | Faces are edge groups; a shell is at most faces that share sides |
| Changing a large topology in place | A change is a new topology |
| Dragging nodes, selecting several, editing | Dragging will need pinned nodes in the layout |

## Picking goes by what is shown

Use the same [input and picking contract](render-thread.md#what-comes-back) as buttons and other elements.
A node marker and its label can contribute to the same explicit hit target, under one owner and element identity.
Drawing commands have no hit identities; only interactive targets get regions. At step 3 the widget supplies explicit
graphics and a view transform, with independent hit regions if needed;
later the presenter generates the geometry. In either case hit testing uses the geometry that was actually presented,
including label overlap, order and clipping, not the latest layout or an unseen target scroll position.

A pointer (or later a spatial ray) resolves to an identity. The application dispatcher delivers the event
and invokes signals on the application thread. The widget alone changes cursor and hover, manages press
and release, and executes commands. No renderer calls a widget, model or application callback.
A keyboard or accessibility command need not wait for any visual snapshot.

Stable keys, or IDs scoped to the topology/model revision, prevent an old displayed index from acting on a
different node. Revalidate after every callback that can replace the model or destroy the widget. Cancel
an active gesture on model replacement or capture loss; a stale or uncertain hit cannot activate another
node, and cannot prevent releasing a held press. This is especially important for synth, which plays
notes on press and stops them on release.

## To fix on the way

- A release chooses its node before `released` and `node_hovered` are emitted. A handler that replaces the model leaves
  `setCursor()` and `clicked` with an index of the old graph. The same issue can occur with semantic commands.
- A new model clears the pressed node but not `pressing_` or `panning_`. End the gesture on model replacement,
  capture loss, or other cancellation, without delivering a second release or click after it has ended.
- The labels of the cursor's and the hovered node show even where there was no room, but only the cursor's can be hit.
  Hit test the label actually on top.
- `setCursor()` redraws when the cursor has not moved; skip redundant work if neither the appearance nor reveal
  request changes. Change only affected labels/styles when cursor or hover moves; do not invalidate topology or
  rerun the layout for a label-only change.

## What must stay

Every feature there is, smooth scrolling, accessibility, custom layout, spatial and topology navigation,
node places finer than a cell, and terminals. Nothing need be compatible with the present interface.
Preserve appearance and spatial fidelity; reduce temporal quality before spatial fidelity.

Accessibility does not depend on the scene: it comes from the widget's `semantics()` and `semanticParts()`, which go on
exposing the graph and the node under the cursor.

## Done when

- At step 3, `Graph` and synth name no tile, picture identity, raster margin or rasterisation rounding. Graph
  publishes graphics (and separate hit regions where needed). CPU raster and terminal picture tests belong to the shared renderer/backend.
- In the later layout-backed phase, Graph publishes immutable topology and drawing descriptions, and no longer runs layout, projection,
  label placement or raster drawing. Widget tests exercise behaviour and semantics independently of drawing;
  presenter tests exercise layout, view, labels and the shared render/pick geometry.
- Each fault above has a regression test that fails without its fix. Include model replacement from signals while
  the widget survives, destruction from signals, semantic Press, lost capture, and held-note release exactly once.
- Clicks and navigation work while the presentation worker is stalled or layout is changing; a stale or ambiguous
  pointer hit never activates the wrong element. Test overlapping labels, panning, easing, zoom and resize.
- Repeat the graph performance measurements, including application-thread cost, renderer cost and bytes sent to
  the terminal. Check the same scenes by eye and on real displays; performance improvements must not remove features.

## Why these: measured at a million nodes

One thread, 4-core cloud machine, 1,000,000 nodes and 5,000,000 edges at
1920x1080, throwaway code. "Local" edges join nearby nodes, as in a settled
layout, except about one in eight, which are random; "random" ones all are.

| Work | Local | Random |
|---|---|---|
| Uniform grid over the nodes | 23 ms | |
| Repulsion from the 9 nearest grid cells | 125 ms | 125 ms |
| Attraction along the edges | 71 ms | 71 ms |
| Scan of all edges against the view | 76 ms | 115 ms |
| Edges added into a density buffer | 2.7 s | 13.7 s |
| Edges as canvas strokes (from 20,000) | 42 s | 237 s |

These measurements motivate moving rendering in step 3 and layout in a later follow-up, with incremental presentation for
very large graphs later. A canvas stroke is 8 to 47 us in these measurements; remeasure using Graphics before
choosing a representation or acceleration strategy.

**ForceAtlas2** is a separate class, added when a graph needs it. Its repulsion is over
the whole graph through a Barnes-Hut tree, O(n log n) a round, which is what
the built-in one lacks. It needs degrees and weights (both in the topology)
and state between rounds (its own). Write it from the paper (Jacomy et al., 2014),
not from Gephi's source, whose licence (GPL/CDDL) is not ours.

## Drawing: a million nodes, later

These are possible optimisations to measure, not part of the initial Graphics or topology implementation.

- Presentation work is incremental and bounded, with progressively updated output on the rendering side.
  The raster renderer may cache pictures, and the terminal alone decides how to present cells.
- An optional overview view when zoomed far out could represent nodes and edges with a logarithmic density
  buffer, a value a pixel or (on a terminal) a braille dot. Close up it is lines and markers as now.
  This is a zoom-dependent representation, not a way to silently reduce spatial quality under load.
- Edges are drawn in an order shuffled once, so any prefix is a fair sample: the
  renderer publishes after a time slice and goes on until the picture is whole.
- A grid index of the nodes can accelerate picking, using the same snapshot as the presented drawing.

## Not in the first version

See [Future topology](#future-topology) above. Layout on the GPU is later too.

## Follow-ups, outside this plan

- `Tree` does not scale. `TreeView::setRows()` takes every row and makes a path
  string for each, `setCursor()` measures every label (`widest()`), and
  `semanticParts()` makes a part for each shown row. A file system needs a model
  asked for children as they are opened, and should expose the cursor as a single semantic part.
- `Table` draws only the rows in view, but `semanticParts()` makes every row and
  cell. The cursor rule would fix it; `Driver::findPart()` and the tests that look
  a row up by name rely on the full list and need another way to find one.

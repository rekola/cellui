# Graph follow-ups

Separate the graph widget from how the graph is presented, before more graph features are added. None of this is built yet.

## The boundary

`Graph` draws its own tiles today: tile identities, margins round the view and rounding to 1024ths of a cell are all in
the widget. A backend that shows a graph in three dimensions can use none of it.

| Part | Holds |
|---|---|
| `Graph`, the widget | The model, the layout, the cursor, hover and press, commands, signals, semantics |
| `GraphPresenter`, from the display | The view or camera, projection, where labels go, picking, drawing, everything about tiles and pictures |
| The scene | What the presenter produces |

- The display supplies the presenter, as it supplies `Charts` now. The widget never asks which backend it is on.
- There is one raster presenter, shared by every display that shows pictures or cells. No backend copies it.
- The widget gives the presenter the graph as values: topology, positions, colours, the labels asked for, and which node
  is the cursor, hovered or pressed. It gives view changes as intents: pan, zoom at a point, fit, reveal a node.
- The presenter answers what is at a point and where a node is on the screen. `nodeAt()`, `cellOf()` and the directional
  cursor commands go through it, as "the node to the left" depends on the view.
- No interface for three dimensions, and no other layer, until something needs it.

## Scene content

A presenter that emitted only flat shapes could not show a graph in three dimensions, so the boundary is the presenter
and not a shape interface.

1. **The raster presenter keeps publishing pictures and cells**, as the widget does now. Nothing in the scene changes.
2. **Drawing content in the scene**, later: an immutable list of shapes that the render worker rasterises, or draws on the
   GPU. The presenter emits it where the display takes it, and tiles remain only where pictures do. Scrolling moves the
   node and changes no content. This is not the graph's alone and needs a plan of its own.

## Picking goes by what is shown

Hit testing reads the positions as they are now, while the picture on the screen is from the last frame drawn. With the
render worker ([render-thread.md](render-thread.md)) the difference can be several frames. An event carries the generation
of the frame it was made on, so the presenter keeps what picking needs for each generation that may still be on the screen,
with the same geometry that was drawn.

## To fix on the way

- A release chooses its node before `released` and `node_hovered` are emitted. A handler that replaces the model leaves
  `setCursor()` and `clicked` with an index of the old graph.
- A new model clears the pressed node but not `pressing_` or `panning_`. Find out whether a press can end with no release,
  and end it then too.
- The labels of the cursor's and the hovered node show even where there was no room, but only the cursor's can be hit.
- `setCursor()` redraws when the cursor has not moved.

## What must stay

Every feature there is, smooth scrolling, accessibility, node places finer than a cell, and terminals. Nothing need be
compatible with the present interface.

Accessibility does not depend on the scene: it comes from the widget's `semantics()` and `semanticParts()`, which go on
exposing the graph and the node under the cursor.

## Done when

- `Graph.h` and synth name no tile, picture identity, raster margin or rasterisation rounding.
- The widget's tests are about behaviour and semantics, on a presenter that draws nothing they look at. Tile tests belong
  to the raster presenter.
- Each fault above has a test that fails without its fix.
- The graph's performance measurements are repeated and compared with those from before.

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

So the layout and the drawing leave the UI thread one day, and a picture is then
shown before it is complete: points 2, 4 and 5. A canvas stroke is 8 to 47 us, so
drawing directly is right for some hundreds of edges, which is the first version.

**ForceAtlas2** is a separate class, added when a graph needs it. Its repulsion is over
the whole graph through a Barnes-Hut tree, O(n log n) a round, which is what
the built-in one lacks. It needs degrees and weights (both in the topology)
and state between rounds (its own). Write it from the paper (Jacomy et al., 2014),
not from Gephi's source, whose licence (GPL/CDDL) is not ours.

## Drawing: a million nodes, later


- A thread draws and publishes through an `ImageSlot`, or a `CellSlot` where there
  are no pictures.
- Zoomed out, nodes and edges are added into a density buffer on a logarithmic
  scale, a value a pixel or a braille dot. Close up it is lines and discs as now.
- Edges are drawn in an order shuffled once, so any prefix is a fair sample: the
  thread publishes after a time slice and goes on until the picture is whole.
- A grid index of the nodes comes with each picture, for finding what is where.

## Not in the first version

Arrowheads (a movement can sound better one way than back, so the demo may
want them first), edge labels, dragging nodes (the layout interface then needs pinned
nodes), several selected nodes, collapsed groups, editing, layout on the GPU, and
changing a large topology in place (a change is a new topology).

## Follow-ups, outside this plan

- `Tree` does not scale. `TreeView::setRows()` takes every row and makes a path
  string for each, `setCursor()` measures every label (`widest()`), and
  `semanticParts()` makes a part for each shown row. A file system needs a model
  asked for children as they are opened, and should expose the cursor as a single semantic part.
- `Table` draws only the rows in view, but `semanticParts()` makes every row and
  cell. The cursor rule would fix it; `Driver::findPart()` and the tests that look
  a row up by name rely on the full list and need another way to find one.

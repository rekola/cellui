# Graph follow-ups

Separate the graph widget from how the graph is presented, before more graph features are added. None of this is built yet.

## The boundary

`Graph` draws its own tiles today: tile identities, margins round the view and rounding to 1024ths of a cell are all in
the widget. A backend that shows a graph in three dimensions can use none of it.

| Part | Holds |
|---|---|
| `Graph`, the widget | The model, the cursor, hover and press, commands, signals, semantics |
| The scene | Shapes anchored to nodes, and the links: no positions ([drawing-content.md](drawing-content.md), "Anchors") |
| `GraphPresenter`, from the display | The layout, the view or camera, projection, where labels go, picking, drawing, tiles and pictures |

- The display supplies the presenter, as it supplies `Charts` now. The widget never asks which backend it is on.
- There is one raster presenter, shared by every display that shows pictures or cells, with the present
  `SpringLayout`. No backend copies it. Another backend lays the graph out as it likes, in three dimensions too.
- The widget gives view changes as intents: pan, zoom at a point, fit, reveal a node.
- The widget knows the neighbours, so it moves along edges and by the model's order by itself.
- What depends on the layout is asked of the presenter: what is at a point, where a node is, and "move left". Nothing
  need be compatible, so the spatial commands may also go.
- Until the nodes are placed, a spatial request does nothing: the application never waits for a frame.
- The layout's controls (choosing it, stop, resume, `layout_settled`) become requests to the presenter and reports from
  it. Places kept across a new model, by `nodeKey()`, are its too.
- `GraphModel` is asked on the UI thread, so the render worker cannot call it. The content carries the labels: an
  immutable set, or, for a large graph, those the presenter has asked for.
- No interface for three dimensions, and no other layer, until something needs it.

## Scene content

Shapes with positions could not show a graph in three dimensions, and the widget has none to give. It states what is at or
beside which node, and the presenter places it.

1. **The presenter is split from the widget**, taking the graph from it directly and publishing pictures and cells, as
   the widget does now. Nothing in the scene changes.
2. **Anchored shapes**, later: the widget publishes them and the presenter moves to the render side. Tiles remain only
   where pictures do. Scrolling changes the view and no content.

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

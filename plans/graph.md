# Graph follow-ups

Keep Graph responsible for navigation and semantics. Keep drawing and tiling behind the backend boundary, sharing rendering code where possible.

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

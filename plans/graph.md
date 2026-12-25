# A graph control

`Graph`: a focusable control for node-link data, as `Table` is for rows. It
has a cursor, pan and zoom, and a layout that is an interface: a simple one is
built in, and ForceAtlas2 can be added through it. The steps below are built
(`Graph.h`, `GraphModel.h`, `GraphTopology.h`, `GraphLayout.h`, `GraphImage.h`),
the demo as synth's chord graph (`ChordGraphDialog`).

The first version draws small graphs, in the simplest way, on the UI thread. The
API is the one a million nodes need, so that getting there changes what is
behind it and no program that uses it.

The first use, and the demo, is in synth: the degrees of a scale and the chord
movements between them, some tens of nodes. There is no example here.

## What the API settles now

Each of these would break programs if it were added later.

1. **Nodes are `uint32_t` indices into flat arrays.** No object, string, plane or
   semantic part per node, and no call that takes or returns a list of all nodes.
2. **The topology is immutable and shared.** Any thread may read it; a change is
   a new one.
3. **Labels are asked for one at a time**, when they are drawn.
4. **A layout is a class of its own that works in rounds** on an array of
   positions, can be cancelled, and knows nothing of the widget or of threads.
5. **Nothing promises that a layout or a picture is ready when a call returns.**
   `setModel()` returns at once and `layout_settled` says when the layout is done,
   also in the first version, where that is soon.
6. **The semantics are the control and its cursor**, never a list of nodes.

How it is drawn, on which thread and with what index is not in the API.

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

## Data

`GraphTopology` is immutable and shared between threads
(`std::shared_ptr<const GraphTopology>`): the node count, the edges as pairs of
`uint32_t`, optional weights (0 to 1, how strong an edge is), and the adjacency in compressed rows (CSR), built
once. For a million nodes and five million edges that is about 85 MB.

`GraphModel` is what the control shows, asked on the UI thread, like `TableModel`:

```cpp
class GraphModel {
 public:
  virtual ~GraphModel() = default;
  virtual std::shared_ptr<const GraphTopology> topology() const = 0;
  virtual std::string label(uint32_t node) const = 0;      // only for labels in view
  virtual std::optional<uint64_t> nodeKey(uint32_t node) const { return std::nullopt; }
  // A palette index for each node, empty for one colour; and the palette. An
  // immutable array, since a drawing thread may read it one day.
  virtual std::shared_ptr<const std::vector<uint8_t>> nodeColors() const { return nullptr; }
  using Paint = std::variant<Color, Color StyleProvider::*>;  // a fixed colour, or a role of the theme
  virtual std::vector<Paint> palette() const { return {}; }
};
```

`modelChanged()` with the same topology redraws and keeps the layout. With a new
topology, the nodes whose keys are still there keep their positions and the
cursor its node.

## Layout interface

```cpp
class GraphLayout {
 public:
  virtual ~GraphLayout() = default;
  // `positions` holds where nodes already are; the others are not placed().
  virtual void start(std::shared_ptr<const GraphTopology> graph, std::span<GraphPoint> positions) = 0;
  // One round. False when there is nothing more to do. Returns early when `cancelled`.
  virtual bool step(std::span<GraphPoint> positions, const std::atomic<bool> & cancelled) = 0;
};
```

- The first version runs rounds on the UI thread, a few milliseconds of them a
  frame. Later they run on a thread that publishes copies of the positions.
- A layout that only places nodes (a pitch circle, a lattice of intervals, stored
  coordinates) does it in `start()` and returns false from the first `step()`.
- `Graph::setLayout(std::unique_ptr<GraphLayout>)`; `stopLayout()` and
  `resumeLayout()` for one that never settles by itself.
- "Plugin" means a class the program links and hands over. Nothing is loaded at
  run time.

**Built in: `SpringLayout`.** Nodes start on a spiral, in order, so there is no
random seed. Edges attract, and a cooling schedule ends it. In a graph of up to 512
nodes every node repels every other, so a small graph unfolds as a whole. In a
larger one a node is repelled only by those in the nearest cells of a uniform
grid, a crowded cell counting as one mass, and a round is O(nodes + edges): the
neighbourhoods come out right and the whole does not unfold.

**ForceAtlas2** is a separate class, added when a graph needs it. Its repulsion is over
the whole graph through a Barnes-Hut tree, O(n log n) a round, which is what
the built-in one lacks. It needs degrees and weights (both in the topology)
and state between rounds (its own). Write it from the paper (Jacomy et al., 2014),
not from Gephi's source, whose licence (GPL/CDDL) is not ours.

## Drawing: the first version

The whole graph is drawn whenever something changed, through `Charts`
(`drawGraph()`), so braille stays inside `cellui/term/`:

- with pictures, canvas lines and discs;
- in cells, braille lines with a glyph for each node over them.

An edge's weight is its width in a picture and its brightness in cells. The
cursor's edges are brighter than the others, so what leads on from the cursor
is read at a glance.

**Labels and the cursor** are on a child plane over the picture, since a picture
hides the text of its own plane. Labels go to the cursor, then its neighbours,
then the highest degrees, and one that would overlap is left out.

Zoom moves nodes apart and does not enlarge symbols or text. The view is a
continuous transform of the control's own (`Viewport` scrolls by whole cells over
a fixed extent), corrected for cells that are not square.

## Drawing: a million nodes, later

Not built until something needs it. It replaces the section above behind the same
API, and is written down to show that it can:

- A thread draws and publishes through an `ImageSlot`, or a `CellSlot` where there
  are no pictures.
- Zoomed out, nodes and edges are added into a density buffer on a logarithmic
  scale, a value a pixel or a braille dot. Close up it is lines and discs as now.
- Edges are drawn in an order shuffled once, so any prefix is a fair sample: the
  thread publishes after a time slice and goes on until the picture is whole.
- A grid index of the nodes comes with each picture, for finding what is where.

## Input

| Input | Action |
|---|---|
| Arrows | The nearest node that way, at least one cell away on the screen |
| Shift+arrows | The same, along an edge |
| Page Up/Down, Home/End | Previous, next, first, last node in the model's order |
| Enter | `activated(node)` |
| `+`, `-`, `0` | Zoom in, out, fit |
| Wheel, Shift+wheel, Ctrl+wheel | Pan, pan sideways, zoom at the pointer |
| Click | The node there; where a cell holds many, the one with the highest degree |
| Drag | Pan |

All are named commands (`graph-...`), as in `Tree`. `setCursor(node)`
brings a node into view, which is how a program's own search reaches one.
Signals: `selection_changed`, `activated`, `node_hovered`, `layout_settled`.

## Semantics

- `Role::Graph`, its value the number of nodes.
- One part, `Role::GraphNode`, for the cursor: named by its label, its value the
  degree, its id the node's key or index, with Select and Press. None without a cursor.
- `performPart()` takes the id of any node, listed or not, so a test or an
  accessibility client can go to one without the list existing.

`Table` does not do this yet: `Table::semanticParts()` makes a part for every row
and every cell. See Follow-ups.

## Tests

- Layouts, on properties and not coordinates: finite, repeatable, joined nodes
  nearer than others on average, `cancelled` obeyed, kept positions kept.
- The control, through `Driver`: arrows, edges, order, zoom, click, the cursor
  kept across a new topology.
- The API's promises, with a model of 100,000 nodes and no edges in view: moving
  the cursor and reading the semantics ask for no more labels than fit in view,
  and there is never more than one part.
- The gallery entry uses fixed positions, so the golden file holds no layout result.

## Steps

1. `GraphTopology`, `GraphLayout`, `SpringLayout`.
2. `Charts::drawGraph()`, pictures and cells. Check first that a child plane's text
   shows over a picture in kitty, Sixel and GTK, as `Dial` does over a small one;
   if not, the labels are drawn into the picture.
3. `Graph`: cursor, commands, pointer, view, semantics.
4. The demo in synth, after a bump of its cellui pin.

Later, when something needs it: ForceAtlas2; the drawing for a million nodes.

## The demo in synth

What it means is synth's: which nodes there are, the strength of an edge and
any layout of its own (a pitch circle, a lattice of intervals). It needs from
`Graph` a small topology with weights, labels that are note names, colours by
role, the cursor set from outside (the chord that sounds), and `activated` (play
it).

## Not in the first version

Arrowheads (a movement can sound better one way than back, so the demo may
want them first), edge labels, dragging nodes (the layout interface then needs pinned
nodes), several selected nodes, collapsed groups, editing, layout on the GPU, and
changing a large topology in place (a change is a new topology).

## Follow-ups, outside this plan

- `Tree` does not scale. `TreeView::setRows()` takes every row and makes a path
  string for each, `setCursor()` measures every label (`widest()`), and
  `semanticParts()` makes a part for each shown row. A file system needs a model
  asked for children as they are opened, and the cursor rule above.
- `Table` draws only the rows in view, but `semanticParts()` makes every row and
  cell. The cursor rule would fix it; `Driver::findPart()` and the tests that look
  a row up by name rely on the full list and need another way to find one.

# A graph control

`Graph`: a focusable control for node-link data, as `Table` is for rows. It
has a cursor, pan and zoom, and works on a million nodes. The layout is an
interface; a simple one is built in, and ForceAtlas2 is the first to be added
through it. A proposal, nothing built.

First use: synth shows the notes of an EDO as a graph (12 to 53 nodes). The
example here shows Zachary's karate club from a GraphML file. Both are tiny;
the design is for the large case, so that neither the API nor the threads have
to change to get there.

## Rules

1. **Nothing is done per node or per edge on the UI thread**, neither for input
   nor for a frame. That work is on worker threads. The UI thread touches the
   cursor, its neighbours up to a limit, and the labels in view.
2. **Nothing holds an object, a string, a plane or a semantic part per node.**
   The control keeps flat arrays and asks the model for a label when it draws it.
3. **The semantics are the control and its cursor.** The graph is one control;
   its only part is the node under the cursor.
4. **A picture is always bounded in time.** What cannot be drawn in time is
   drawn as a sample first and completed while nothing changes.

## Measured

One thread, 4-core cloud machine, 1,000,000 nodes and 5,000,000 edges,
throwaway code. "Local" edges join nearby nodes, as in a settled layout, except
about one in eight, which are random; "random" ones all are.

| Work | Local | Random |
|---|---|---|
| Uniform grid over the nodes | 23 ms | |
| Repulsion from the 9 nearest grid cells | 125 ms | 125 ms |
| Attraction along the edges | 71 ms | 71 ms |
| Scan of all edges against the view | 76 ms | 115 ms |
| Edges added into a 1920x1080 density buffer | 2.7 s | 13.7 s |
| Edges as canvas strokes (from 20,000) | 42 s | 237 s |

- A layout round is about 0.2 s, so a layout can be watched while it runs. It
  cannot run on the UI thread.
- Canvas strokes are for the zoomed-in view only.
- The density raster is limited by the pixels it touches, not by the number of
  edges, and is too slow to finish before showing something. Hence rule 4.
- An index of the edges is not needed at first: a scan is fast enough on a worker.

## Data

`GraphTopology` is immutable and shared between threads
(`std::shared_ptr<const GraphTopology>`): the node count, the edges as pairs of
`uint32_t`, optional weights, and the adjacency in compressed rows (CSR), built
once. For the graph above that is about 85 MB.

`GraphModel` is what the control shows, asked on the UI thread, like `TableModel`:

```cpp
class GraphModel {
 public:
  virtual ~GraphModel() = default;
  virtual std::shared_ptr<const GraphTopology> topology() const = 0;
  virtual std::string label(uint32_t node) const = 0;      // only for labels in view
  virtual std::optional<uint64_t> nodeKey(uint32_t node) const { return std::nullopt; }
  // A palette index for each node, empty for one colour; and the palette. An
  // immutable array, since the drawing thread reads it.
  virtual std::shared_ptr<const std::vector<uint8_t>> nodeColors() const { return nullptr; }
  virtual std::vector<Color> palette() const { return {}; }
};
```

`modelChanged()` with the same topology redraws and keeps the layout. With a new
topology, the nodes whose keys are still there keep their positions and the
cursor its node; the matching is done on the worker.

## Layout interface

```cpp
class GraphLayout {
 public:
  virtual ~GraphLayout() = default;
  // `positions` holds where nodes already are; the others are NaN.
  virtual void start(std::shared_ptr<const GraphTopology> graph, std::span<GraphPoint> positions) = 0;
  // One round. False when there is nothing more to do. Returns early when `cancelled`.
  virtual bool step(std::span<GraphPoint> positions, const std::atomic<bool> & cancelled) = 0;
};
```

- It knows nothing of the widget, planes or threads. The control calls it on its
  layout thread and publishes a copy of the positions between rounds, no
  more often than frames take them.
- A layout that only places nodes (a pitch circle, a lattice of intervals, stored
  coordinates) does it in `start()` and returns false from the first `step()`.
- `Graph::setLayout(std::unique_ptr<GraphLayout>)`; `stopLayout()` and
  `resumeLayout()` for one that never settles by itself.
- "Plugin" means a class the program links and hands over. Nothing is loaded at
  run time.

**Built in: `SpringLayout`.** Nodes start on a spiral, in order, so there is no
random seed. Edges attract, and a node is repelled only by those in the nearest
cells of a uniform grid, a crowded cell counting as one mass. A round is O(nodes +
edges), and a cooling schedule ends it. The repulsion is local, so a large
graph gets its neighbourhoods right but does not unfold as a whole.

**ForceAtlas2** is a separate class and a separate step. Its repulsion is over
the whole graph through a Barnes-Hut tree, O(n log n) a round, which is what
the built-in one lacks. It needs degrees and weights (both in the topology)
and state between rounds (its own). Write it from the paper (Jacomy et al., 2014),
not from Gephi's source, whose licence (GPL/CDDL) is not ours.

## Drawing

A drawing thread takes the latest positions, the view and the colours, and
publishes through what is there already: an `ImageSlot` where the display
shows pictures, else a `CellSlot`. `wanted()` holds it to one picture for each
frame taken, and `snapshot()` gives it size, scale and style. The display's
`Charts` hands out the renderer, so braille stays inside `cellui/term/`.

- **Overview:** nodes and edges are added into a density buffer, shown on a
  logarithmic scale. With pictures it is one value a pixel. In cells it is one a
  braille dot (2x4 a cell), the cell's colour saying how dense it is.
- **Close up**, when few enough edges are in view: canvas lines and discs, or
  braille lines and node glyphs.
- **Progressive:** the edges are drawn in an order shuffled once, so any
  prefix is a fair sample. The thread draws for one time slice, publishes
  with the brightness scaled for the share drawn, and goes on. A new view or new
  positions start it again. Several threads each fill a part of the buffer.
- **Labels, the cursor and its edges** are on a child plane over the picture,
  drawn on the UI thread, so moving the cursor does not redraw or resend
  the picture. A picture hides the text of its own plane. Labels go to the
  cursor, then its neighbours, then the highest degrees in view, and one that
  would overlap is left out. The candidates come from the drawing thread.
  A hub's edges past the limit are drawn by the drawing thread instead.

Zoom moves nodes apart and does not enlarge symbols or text. The view is a
continuous transform of the control's own (`Viewport` scrolls by whole cells over
a fixed extent), corrected for cells that are not square.

On a slow terminal link a running layout updates no more often than
`QualityBudget::chart_update_interval`, and shows only its result where
`reduced_motion` is set.

## Input

Each picture comes with a grid index of the nodes for the same positions, so
finding a node costs a few grid cells and never a scan.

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

The "one cell away" rule keeps an arrow key visible when thousands of nodes share
a cell. All are named commands (`graph-...`), as in `Tree`. `setCursor(node)`
brings a node into view, which is how a program's own search reaches one.
Signals: `selection_changed`, `activated`, `node_hovered`.

## Semantics

- `Role::Graph`, its value the number of nodes.
- One part, `Role::GraphNode`, for the cursor: named by its label, its value the
  degree, its id the node's key or index, with Select and Press. None without a cursor.
- `performPart()` takes the id of any node, listed or not, so a test or an
  accessibility client can go to one without the list existing.

`Table` does not do this yet: `Table::semanticParts()` makes a part for every row
and every cell. See Follow-ups.

## Tests

The threads are the control's, not the layout's or the renderer's: a test runs
both in line (`setThreaded(false)`) and gets the same result every time.

- Layouts, on properties and not coordinates: finite, repeatable, joined nodes
  nearer than others on average, `cancelled` obeyed, kept positions kept.
- The control, through `Driver`: arrows, edges, order, zoom, click, the cursor
  kept across a new topology.
- **Scale:** a model of a million nodes that counts its calls. Moving the
  cursor, panning and reading the semantics ask for no more labels than fit in
  view, and there is never more than one part.
- ThreadSanitizer over layout, drawing and closing the control while both run.
- The gallery entry uses fixed positions, so the golden file holds no layout result.
- `tools/graph_bench.cpp` makes a graph of a given size and times a round, the
  first picture, the whole picture and the UI thread's longest turn.

Targets at 1,000,000 nodes and 5,000,000 edges: the control's work in a UI turn
under 5 ms, a first picture within 100 ms of a pan or zoom. Not yet shown to be
reachable; step 3 measures them.

## Steps

1. `GraphTopology`, `GraphLayout`, `SpringLayout`, the grid index, and the benchmark.
2. Check that a child plane's text shows over an `ImageSlot`'s picture in kitty,
   Sixel and GTK. `Dial` does this over a small picture. If it does not, the
   labels are drawn into the picture.
3. The two renderers, progressive, on a thread; measure against the targets.
4. `Graph`: cursor, commands, pointer, view, semantics; the scale test.
5. `examples/graph.cpp` with `examples/data/karate.graphml` (34 nodes, 78 edges,
   a `club` for each), or a file named on the command line. GraphML is read in
   the example with pugixml, so the library gets no XML dependency. Nodes, edges
   and typed attributes are read; nested graphs and hyperedges are refused with a
   message. `cellui_example()` learns a library, an include and a data path.
6. synth: the notes of an EDO, after a bump of its cellui pin. Which notes an edge
   joins (fifths, thirds, a gamut's ratios) and any layout of its own (a pitch
   circle) are synth's.
7. ForceAtlas2.

synth needs steps 1 to 4 only.

## Not in the first version

Arrowheads, edge labels, dragging nodes (the layout interface then needs pinned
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

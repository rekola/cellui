# A concurrent scene: design proposal

A proposal, nothing built. It replaces two positions in
`concurrent-planes-notes.md` (see its Decisions). Names are placeholders.

## Goal and verdict on the starting position

A scene tree that is concurrent by construction: any thread may change it
through a small API, and no caller on any thread can put it in a broken state.
The image slot, writer snapshot, pausing, consumption and any-thread frame
request carry over: they are this design for one kind of node.

The starting position holds with these changes:

1. **Content is a value, structure is a command list.** Nodes are never read
   or written by callers. A caller holds a `Node`, a handle to a small shared
   state block (`NodeState`: id, `alive` flag, latest snapshot). The tree itself
   belongs to the compositor alone.
2. **Two capabilities.** `Node` (all operations) and `Publisher` (content and
   snapshot only; today's `ImageSlotWriter`). A `Publisher` cannot destroy,
   move or reparent anything, so a writer thread can be handed one safely.
3. **Lifetime is explicit.** Dropping a handle destroys nothing (handles are
   copied and handed between threads). `destroy()` ends a node and its subtree;
   the widget layer's `Plane` destroys its node in its destructor.
4. **Node size is explicit**, set by `resize()`; content carries its own size and
   is clipped to the node (padded blank if smaller). A layout change is a
   `resize()`, never a side effect of content.
5. **The text cursor is an `Effects` field**, not an operation; the display
   settings and the style snapshot are one root-only operation `display()`. So
   the API is the sketch's ten operations plus `display()`.
6. **Compositor calls no client code.** Today the shared-image registry's
   `render` closure runs inside compose; it moves to the client side (below).
7. **Commit order is the one source of truth** (a sequence number assigned in
   commit), so the whole scene state is a function of the commit log.

## 1. The API

```cpp
namespace cellui::scene {

struct Position { int row = 0, col = 0; };     // cells, relative to the parent
struct Size { int rows = 0, cols = 0; };

// Everything a node can look like besides its content; replaced whole.
struct Effects {
  int elevation = 0;                    // height above the parent, in steps
  int corner_radius_px = 0;
  std::optional<Border> border;         // colour, px, alpha
  bool casts_shadow = false, covers_borders = true;
  std::optional<Frost> frost;           // glass: tint
  std::optional<Backdrop> backdrop;     // blur, dim, tint over what is below
  std::vector<Band> bands;              // translucent strips, fractional rows
  std::optional<Blend> blend;           // mode, alpha over what is below
  double scroll_row = 0, scroll_col = 0; // fraction of a cell the node is shifted
  MouseCursor mouse_cursor = MouseCursor::INHERIT;
  std::optional<Caret> caret;           // text cursor: row, col, shape
  bool hit = false;                     // appears in the frame's hit areas
};

// One immutable value. Colours are resolved; positions are in the grid's own cells.
class CellGrid;                          // rows, cols, cells, text runs, pictures
using Content = std::variant<std::monostate,
                             std::shared_ptr<const CellGrid>,
                             std::shared_ptr<const Image>>;

struct NodeSnapshot {                    // immutable; what a writer draws with
  uint64_t generation;
  Size size;                             // the node's own, in cells
  SlotGeometry geometry;                 // scale, cell px, float or not
  std::shared_ptr<const void> style;     // opaque to the scene: the client's own
  bool wanted;                           // drawing is worth it now
};

class Publisher {                        // capability: content and snapshot only
 public:
  bool alive() const;                    // advisory
  std::shared_ptr<const NodeSnapshot> snapshot() const;
  bool wanted() const;                   // snapshot()->wanted, without the copy
  void publish(Content);                 // a one-operation commit
};

class Node {
 public:
  bool alive() const;
  std::shared_ptr<const NodeSnapshot> snapshot() const;
  Publisher publisher() const;
  uint64_t id() const;                   // never reused
};

class Transaction {                      // move-only; one thread
 public:
  Node create(Node parent);              // handle usable at once, in this transaction
  void destroy(Node);                    // the node and its subtree
  void reparent(Node, Node parent);
  void place(Node, Position);
  void resize(Node, Size);
  void show(Node, bool);
  void order(Node, int);                 // among siblings of equal height
  void effects(Node, const Effects &);
  void tag(Node, uint64_t);              // opaque owner tag
  void content(Node, Content);
  void display(const Display &);         // root only: settings and style snapshot
  uint64_t commit();                     // the commit's sequence number
};                                       // dropped uncommitted: nothing happens

class Scene {
 public:
  Node root() const;
  Transaction begin();                   // any thread
  FrameRequester & frames();             // existing: any-thread request()
};

}  // namespace cellui::scene
```

No operation returns an error, a pointer or a reference into the tree. The only
getters are on a handle: `alive()` and `snapshot()`.

### Semantics

- `commit()` takes a sequence number and appends the whole commit to one queue
  (a mutex held for a vector append, never while anything is applied; never waits
  for the compositor). It requests a frame. The compositor drains the queue at
  the start of a frame and applies commits in sequence order, each whole. Nobody
  else touches the tree, so there is no lock order to get wrong and a frame never
  sees half a commit.
- Last commit wins per property. Nothing is reported back (counters per reason
  for tests: `Scene::dropped()`).
- Ids come from an atomic counter in the scene, so `create()` needs no round
  trip. An operation naming a node whose `create` has not yet been applied (a
  handle passed on before its creator committed) is dropped: the creator's
  commit is ordered before any commit made after the handle was handed over.
- `content()` replaces the previous content. A commit holding `resize()` and
  `content()` for one node shows both in the same frame.
- Pure-content commits (a `Publisher`) coalesce in the queue: a second one for
  the same node, with no other commit for the node between, replaces the first
  in place. So a writer that ignores `wanted()` costs memory for one grid, not
  for a backlog. Structural operations are not coalesced.
- `Node` of a destroyed scene: every operation is dropped.

### What a caller could attempt, and why it is harmless

| Attempt | Result |
|---|---|
| Operation on a destroyed node | Dropped; counted. |
| Operation on a node whose create is not yet applied | Dropped; counted. |
| Operation on the root (`destroy`, `reparent`, `place`) | Dropped. Root keeps its size from `display()`. |
| `reparent` that makes a cycle (under itself or a descendant) | That operation dropped; the rest of the commit applies. |
| `reparent`/`create` under a dead node | Dropped (a create under a dead parent leaves the new node dead). |
| Two threads reparent the same node | Commit order decides; both whole. |
| One thread destroys a node another thread is publishing to | The publish is dropped when applied (`alive()` goes false; `wanted()` false). |
| `place`/`resize` with negative, zero or huge values | Clamped on apply (size to the screen's reach, place to a sane range); clipped when composed. |
| Content of a different size than the node | Clipped, or padded blank. |
| A grid with `rows*cols != cells.size()`, a text run or picture outside it | Rejected when a `CellGrid` is built (its constructor is the only way to make one); never reaches the scene. |
| Null or empty content | Node shows nothing. |
| A commit dropped uncommitted | Nothing. Handles it created are marked dead. |
| Commit from a thread that outlives the scene | Dropped; the handle holds the scene weakly. |
| Publishing 10 000 times a second | Coalesced; `wanted()` is false while the last is unconsumed. |
| Handing a `Node` to a thread that should only publish | It gets `publisher()`; that is all it can call. |
| A caller keeps a `Node` for ever | A few words: the state block. The tree node is gone with `destroy`. |
| Reading a node's geometry or content | Not possible; `snapshot()` is the only read, and it is an immutable value. |

### Honest list of what looks like a red flag

- `Node::alive()` reads an atomic in the handle's own state block, which the
  compositor sets. It reads no tree; it is advisory and racy by nature (the node
  may die a moment later), and every operation tolerates that. The one getter
  of "current state".
- The shared-picture store (`drawSharedImageAt`'s registry) is a second shared
  object: a mutex-protected map `key -> shared_ptr<const Image>`, outside the
  tree. The client asks it, renders if the answer is empty, and puts the picture
  in; the grid then holds `shared_ptr<const Image>` plus the key (for the kitty
  encoder's deduplication). The compositor never runs the render function. This
  is how the one place the compositor called client code goes away.
- `NodeSnapshot::style` is `shared_ptr<const void>`: the scene stores it and
  hands it out; it never reads it. The client casts it to its own
  `StyleProvider` snapshot (as writers do today).
- Not present: a pointer or reference into the tree, a UI-thread-only scene
  call, a pen or `putstr()` on a node, the compositor calling client code.

## 2. Where today's `BufferPlane` goes

Using the four groups in the notes' "The planes".

**1. Document-ish state**

| Today | Becomes |
|---|---|
| parent/children | scene: `create`, `reparent`. Widget layer keeps its own parent/child bookkeeping as plain UI-thread data (never read by the compositor). |
| position, size | scene `place`/`resize`; the `Plane` keeps the values it set (`getPosition()`, `getDim()` return them). |
| visible, elevation, mouse cursor, corner radius, border, scrim/backdrop, band, blend, frost, shadow, covers-borders, scroll fraction, caret | scene `Effects` (+ `show`) |
| owner widget (`owner()`, hit areas) | scene `tag` + `Effects::hit`; frame's `HitArea` is `{row, col, rows, cols, tag}`; the widget layer maps tag to widget (a table keyed by tag, `weak` entries; the listener model in `events-without-a-widget-tree.md` can map the same tag to a listener id instead) |
| name | widget layer (debug; `describe()` is built from the frame plus a tag-to-name lookup in the widget layer) |
| tooltip | widget layer: the service finds the widget under the pointer through the hit tag and asks it |
| reader (`showReader` etc.) | widget layer (`InlineEditor`'s own state, its text); the visible text cursor is `Effects::caret` of the node it is in |
| `offerKey()` | widget layer |

**2. Drawing state** (the pen `style_`, `putstr`, `putText`, `fill`, base colours)
→ the private surface, `SurfacePlane` (the old `BufferPlane` minus everything
else): a `CellBuffer`, the pen, a dirty flag, its `Node`. One thread. Themed base
colours are resolved when drawn: a theme change redraws and publishes.

**3. Content**

| Today | Becomes |
|---|---|
| `local_` (cells) | `CellGrid`, published when the surface is dirty |
| `images_`, `texts_` (pictures, proportional runs) | part of the grid value: they are positioned in its cells, clipped, scrolled and replaced with it, and one draw makes them together. The grid holds the tables; the compositor remaps indexes when stamping, as it does now |
| `slots_` | child nodes with image content; `ImageSlot` becomes a thin wrapper over a `Node`, `ImageSlotWriter` over a `Publisher` |

**4. Compositor state** (`layers_`, `elevations_`, `placements_`, `text_runs_`,
`hit_areas_`, `mouse_cursors_`, `borders_`, root-only settings, `shared_images_`,
`active_reader_`) → `Compositor` and the `Frame` it makes. Display settings
arrive through `display()` so they are in the commit log and in snapshots.

## 3. `collect()`, `compose()`, `refresh()`

- `refresh()` as a root plane method goes. `Application::present()` does:
  flush dirty surfaces into one transaction (one commit per turn),
  `compositor.frame()`, then `Backend::present()/presentTaking()` as now.
- `collect()` keeps its algorithm (paints by position, clip, height, tree order)
  over scene nodes instead of planes; ties in height break by `order`, then
  creation sequence, so the order is deterministic.
- `compose()` keeps its algorithm over `Content` values and `Effects`: stamp
  cells into the frame, set backdrops and scrolled planes aside as
  `BackdropLayer`s, build elevated areas, borders, text runs, cursors, hit
  areas. It also derives per node `wanted` (alive, effectively visible, not
  paused, consumed) and writes the snapshots: `pauseUnderBackdrop` becomes a
  derived flag, not a call.
- The result is a `Frame`: the composed `CellBuffer`, placements and `FrameInfo`
  as backends already receive them. The only change for backends is the hit area
  (`tag` in place of `Widget *` and a lifetime pointer). `Backend::present()`
  and `presentTaking()` keep their signatures.

## 4. What cannot be expressed afterwards

- **Reading a plane back.** `BufferPlane::cells()` has no non-test callers in
  `src/`, `include/` and `tools/` (tests read cells back). Tests read the
  surface's own buffer, or the frame through `TestBackend`.
- **`getPosition()`/`getDim()`/`screenPosition()`** (about 32, 97 and 44 uses):
  the `Plane` keeps the values it last set and adds its parents' up the chain it
  holds. They are the widget layer's own record, so no widget changes. This is
  exact as long as only the widget layer places widgets; a node placed by
  another thread has no widget with a position to ask.
- **`describe()`/`PlaneInfo`** built from the frame plus tag names.
- **Set-then-read-the-composed-result inside one call.** With the compositor on
  the UI thread, a commit followed by `frame()` in the same turn is seen. Nothing
  in `src/` is known to rely on anything more.
- **Nested modal loops** (`ModalDialog::showModal()` runs `EventLoop::run()`
  inside a handler). They need nothing: frames are made by loop turns, which call
  `present()`; a handler that has committed and entered the nested loop is
  applied at the nested loop's first frame. A modal's surfaces are ordinary nodes.
- **Scroll and backdrop layers** become `Effects` of their node. A scrolled
  node's content is one row larger than the node, as now; the compositor does the
  copy it does now (`ScrollContent`), from the immutable grid, so no copy is
  needed when the grid is unchanged between frames.
- **Anything that calls a plane method from a non-UI thread** stays impossible
  for a `SurfacePlane` and is possible only for nodes.

## 5. Latency and a later compositor thread

At first the compositor runs on the UI thread and drains the queue as the first
step of a frame, so a UI-thread commit followed by a frame in the same turn is
seen at once. That holds.

A compositor on its own thread needs only: `commit()` already returns a sequence
number; the compositor stamps each frame with the highest sequence it applied;
`Application` shows a frame only if the widgets that need it (a hit-test after a
layout change) accept a frame at or after the sequence they committed. Hit areas
come from the frame the user is looking at, which is more correct than today's.
The queue, snapshots and handles need no change.

## 6. Self-contained content

`Cell` already is, nearly: `fg`/`bg` are resolved `optional<Color>` (unset means
the display's default, resolved at compose), no style-provider reference.
Things in `Cell` that are indexes into per-frame tables (`image`, `text_run`)
become indexes into the grid's own tables. What changes: themed base colours in
`BufferPlane` and plane-level backdrop tints given as roles must be resolved when
drawn; a theme change means owners publish again, and a writer sees the new
`generation` (the style rides in `display()`).

## 7. Allocation

Every publish creates one immutable grid. Measured copy costs: 0.8 µs for 180
cells, 4.9 µs for 720, 16.6 µs for 2880 (`sizeof(Cell)` is 120). A pool is not
needed to start: a surface publishes only when dirty (setters set the flag), and
a typical screen changes a handful of small planes per frame. If a profile ever
shows it, a free list behind the `shared_ptr`'s deleter returns grids whose last
reference goes; nothing in the API changes. A second, larger saving is shrinking
`Cell` (interning `text`), also with no API change.

## 8. Cost per frame, typical screen

A 60 x 200 screen is 12 000 cells. Today compose stamps every visible plane's
cells into the frame (about 17 µs per 2880 cells, so about 70 µs for a full
screen); that stays. The addition is one copy per changed surface per change:
two or three planes of 700 to 2900 cells is 10 to 40 µs, once a plane changed,
and nothing for the rest. Per turn: one transaction (a few small allocations, a
mutex held for one append) and one drain. A dirty flag is enough: a plane that is
redrawn with identical cells every tick would republish; if that matters, compare
before publishing (a `memcmp` of 2880 cells is a few microseconds), inside the
surface and invisible outside.

## 9. `HeadlessPlane` (synth)

It implements `Plane` with every call doing nothing and no scene at all. It
stays so, and gets smaller: the reader methods and `offerKey()` leave `Plane` for
the widget layer, which leaves about seven pure virtuals (pen colours,
underline, erase, putstr, createChild, drawBorder, refresh). That a program with
no scene runs is itself a check that the widget layer does not depend on the
scene. (Headless needs the values and draws nothing, as the notes decided.)

## 10. Migration, each step leaving everything working and no widget changed

1. **Pull compositor state out of `BufferPlane`** into a `Compositor` and a
   `Frame`; `BufferPlane::refresh()` calls it. A pure refactor; every test the
   same, the gallery golden file unchanged.
2. **Add `scene::` types** (`Scene`, `Node`, `Publisher`, `Transaction`,
   `Content`, `CellGrid`) with the queue and a tree owned by a
   `SceneCompositor`, unused by anything. Unit tests for every operation and every
   row of the table above.
3. **Fold the image slots into nodes.** `ImageSlotState` becomes `NodeState`
   (`closed`/`allowed`/`paused`/`unconsumed` become derived and applied flags),
   `ImageSlot`/`ImageSlotWriter` wrap `Node`/`Publisher`. Every existing slot,
   consumption, pause and real-loop test passes unchanged.
4. **Shadow mode:** every `BufferPlane` also keeps a node and mirrors each
   setter into a transaction. The old path still composes; the scene composes
   too, and a debug check (on in CI) asserts the two frames are equal on every
   frame of every UI test, the gallery included. Nothing is switched.
5. **Switch composition to the scene.** Backends get the scene's frame. The
   plane's old fields are removed; `BufferPlane` becomes `SurfacePlane`, keeping
   the pen and its buffer, publishing when dirty. The hit area carries a tag.
6. **Move reader, tooltip and name out of `Plane`** into the widget layer; shrink
   `HeadlessPlane`.
7. **Open the scene to other threads** for plain nodes (a `Publisher` on a text
   scope: the "option (a)" case becomes a node with a grid, not a scratch plane).
8. (Not planned) A compositor thread.

## 11. A commit stream that can be logged and replayed

Yes. `Commit` is `{sequence, vector<Op>}`, `Op` a variant of plain structs
(`Create{id, parent}`, `Place{id, pos}`, `Content{id, ptr}` and so on); content
is held by pointer in memory and written to a log by hash plus a side blob store
(grids and pictures are immutable, so a hash is a name). A frame boundary is
logged as a marker with the highest sequence it applied. State is a function of
the log.

Record and replay test: record a UI test (gallery, a modal, a scrolled table)
on `TestBackend`; replay the log into a fresh scene and compositor, one frame per
marker; assert each replayed frame's cells, placements and hit areas equal the
recorded. Run the same on a log recorded from the multithreaded attack below
(replayed on one thread, in commit order, it must give the same final frame).
A bug report becomes a log file.

## 12. How the claim is proven

A `SceneFuzz` test, under TSan and under ASan/UBSan, repeated on many seeds:

- 6 to 8 threads, each with its own random sequence. They share one pool of
  handles (the test's only shared data, behind a mutex). Operations: create under
  any parent (dead included), destroy random subtrees, reparent at random
  (including cycles and the root), place and resize with extreme values, show,
  order, effects, tag, content with wrong sizes and null, `display()`, drop a
  transaction uncommitted, commit with many operations on the same node,
  `snapshot()`/`alive()` reads, publish through a `Publisher` of a node another
  thread is destroying.
- A compositor loop (UI thread, then a second variant on its own thread) draws
  frames at random intervals, including none during bursts.
- After every frame, `validate(frame)`: no crash, tree acyclic, every hit tag
  from a live node, composed size equal to the screen, no content from a
  destroyed node, heights sorted.
- An oracle: the commit log is replayed into a simple sequential model (a plain
  tree with no concurrency) and the final frame must equal the real one. So the
  concurrent run is checked against sequential semantics in the commit order.
- Lifetime cases: the scene destroyed while threads hold handles; handles
  outliving their nodes; a thread ending with an open transaction.
- Counters: every dropped operation has a reason, and the test checks the sum of
  applied and dropped equals the operations committed.

## Not part of this work

Replacing unconsumed pictures, retained content, moving planes from other threads
beyond nodes as above, the listener model (the owner tag does not rule it out:
the tag is an opaque `uint64_t` the widget layer, or a listener table, maps back).

## Open questions

- Hard cap on the commit queue (a thread that creates nodes without end): drop
  and count past a limit, or let `commit()` fail? The first keeps the API small.
- Whether `order` should also be applied inside one height, or only used when
  creation order is not what is wanted. Today it is tree order.
- Whether effects deserve being split so a change of only a caret does not copy
  the whole `Effects` (a few dozen bytes; probably not).

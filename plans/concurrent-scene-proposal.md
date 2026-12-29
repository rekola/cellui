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
5. **Caret and scroll offset are operations of their own** (they change with
   typing and every frame of a smooth scroll, and `Effects` holds a vector of
   bands). The display settings and the style snapshot are a root-only
   operation `display()` that only the application's `Owner` has. So the API is
   the sketch's ten operations plus `scroll`, `caret` and `display`.
6. **Compositor calls no client code.** Today the shared-image registry's
   `render` closure runs inside compose; it moves to the client side (below).
7. **Commit order is the one source of truth** (a sequence number assigned in
   commit), so the whole scene state is a function of the commit log.

## 1. The API

```cpp
namespace cellui::scene {

struct Position { int row = 0, col = 0; };     // cells, relative to the parent
struct Size { int rows = 0, cols = 0; };

// Everything a node can look like besides its content, scroll and caret;
// replaced whole. Changes rarely.
struct Effects {
  int elevation = 0;                    // height above the parent, in steps
  int corner_radius_px = 0;
  std::optional<Border> border;         // colour, px, alpha
  bool casts_shadow = false, covers_borders = true;
  std::optional<Frost> frost;           // glass: tint
  std::optional<Backdrop> backdrop;     // blur, dim, tint over what is below
  std::vector<Band> bands;              // translucent strips, fractional rows
  std::optional<Blend> blend;           // mode, alpha over what is below
  MouseCursor mouse_cursor = MouseCursor::INHERIT;
  bool hit = false;                     // appears in the frame's hit areas
};
struct Scroll { double rows = 0, cols = 0; };        // fraction of a cell the node is shifted
struct Caret { int row = 0, col = 0; CaretShape shape = CaretShape::BAR; };

// One immutable value. Colours are resolved; positions are in the grid's own cells.
class CellGrid;                          // rows, cols, cells, text runs, pictures
using Content = std::variant<std::monostate,
                             std::shared_ptr<const CellGrid>,
                             std::shared_ptr<const Image>>;

class StyleProvider;                     // forward-declared: the scene carries it, never reads it
struct NodeSnapshot {                    // immutable; allocated only when something in it changes
  uint64_t generation;
  Size size;                             // the node's own, in cells
  SlotGeometry geometry;                 // scale, cell px, float or not
  std::shared_ptr<const StyleProvider> style;
};

class Publisher {                        // capability: content and snapshot only
 public:
  bool alive() const;                    // advisory
  std::shared_ptr<const NodeSnapshot> snapshot() const;   // null until the create is applied
  bool wanted() const;                   // reads the handle's own atomics, see below
  bool publish(Content);                 // false: refused now (not ready, dead, not allowed, paused)
};

class Node {
 public:
  bool alive() const;
  std::shared_ptr<const NodeSnapshot> snapshot() const;
  Publisher publisher() const;
  uint64_t id() const;                   // never reused
  Transaction begin() const;             // a transaction can only name nodes of this node's scene
};

class Transaction {                      // move-only; one thread
 public:
  Node create(Node parent);              // handle usable at once; its snapshot is empty until applied
  void destroy(Node);                    // the node and its subtree; destroying a gone node is no drop
  void reparent(Node, Node parent);
  void place(Node, Position);
  void resize(Node, Size);
  void show(Node, bool);
  void order(Node, int);                 // explicit override among siblings of equal height
  void effects(Node, const Effects &);
  void scroll(Node, Scroll);             // changes every frame while scrolling
  void caret(Node, std::optional<Caret>);// changes with typing
  void tag(Node, uint64_t);              // opaque owner tag
  void content(Node, Content);
  uint64_t commit();                     // the commit's sequence number
};                                       // dropped uncommitted: nothing happens

// The application's own: a move-only token made with the scene, held by nobody else.
class Owner {
 public:
  Node root() const;
  OwnerTransaction begin();              // a Transaction that also has:
};
class OwnerTransaction : public Transaction {
 public:
  void display(const Display &);         // settings and the style snapshot
};
std::pair<Owner, FrameRequester &> makeScene(uint64_t max_nodes);

}  // namespace cellui::scene
```

There is no global `Scene::begin()`: a transaction is begun from a handle
(`Node::begin()`), so a thread that holds no handle cannot change anything, and
`display()` exists only on the transaction of the `Owner`, which only the
application holds. No operation returns an error, a pointer or a reference into
the tree. The only getters are on a handle: `alive()`, `snapshot()`, `wanted()`.

### Semantics

- `commit()` takes the queue mutex once and, inside that one critical section,
  takes the next sequence number and appends the commit, so queue order is
  sequence order. The mutex is held for a counter increment and a vector append,
  never while anything is applied, and never waits for the compositor.
- The compositor drains the queue and applies the operations of each commit in
  order, without interleaving another commit. Invalid operations are dropped
  individually; there is no rollback. The compositor drains the queue at the
  start of every loop turn that finds the queue non-empty, **not
  only when a frame is shown**: a pacer holding frames back therefore cannot let
  the queue grow. Applying changes the tree; showing a frame is separate.
- Coalescing: a pure-content commit (a `Publisher`'s) replaces an earlier
  *queued* pure-content commit for the same node if no queued commit that touches
  that node lies between them: the old entry is removed and the new one appended
  at the tail with its own sequence number, so the queue stays in sequence order.
  A writer that ignores `wanted()` costs memory for one grid per node.
- **No cap on the queue.** The cap is on live nodes: `makeScene(max_nodes)`; a
  `create` past it is dropped and counted (its handle is dead).
- Last commit wins per property. Nothing is reported back; counters per reason
  (`Owner::dropped()`).
- Ids come from an atomic counter, so `create()` needs no round trip.
- A commit that holds `resize()` and `content()` for one node shows both in the
  same frame.

### Rate limiting and refused publishes

The handle's state block (`NodeState`, shared by every handle to the node and the
compositor) holds atomics, as `ImageSlotState` does today: `ready`, `closed`,
`allowed`, `paused`, `pause_under_backdrop`, `unconsumed`, `has_content`, plus
counters. `wanted()` is `ready && !closed && allowed && !paused && has_content-ok
&& !unconsumed`: the same expression as `ImageSlotWriter::wanted()`, read from
those atomics, **not from the snapshot** (which no longer holds `wanted`).

1. **Rate limiting.** `publish()` sets `unconsumed` in the calling thread before it
   appends the commit, so the writer's next `wanted()` is already false and a
   writer cannot render again until the compositor has *consumed* the content.
   Consumed is when the content is composed into a frame, not when it is applied
   at a drain: `compose()` clears `unconsumed` for each node whose content it
   stamped, exactly where `load()` clears it today. A drain with no frame shown
   leaves the flag set, so a pacer that holds frames back still holds the
   writers back, as in the real-loop test (about one render per writer per frame
   at 15 Hz). The test is written against `ImageSlot`, which wraps this, and
   passes unchanged or the step is not done.
2. **Refused publishes.** I choose neither of the two options as stated, because
   today's rule is neither and the stale-meter tests assert it: a publish to a
   closed, not-allowed or paused slot is refused **at the call**, from the state
   block's atomics, and the writer is told (`publish()` returns false; the slot's
   `dropped` counter counts it). Holding content back while paused would show a
   stale reading after the resume, which is what the stale-meter tests exist to
   prevent; and a sequence to compare is needed only for what remains: a publish
   accepted and then dropped at apply because the node died in between, where the
   reading is moot (the writer's next `wanted()` is false for good). That race is
   counted (`dropped_at_apply`). If you prefer a sequence anyway, `NodeState`
   gets `applied_seq` and `Publisher::applied()` returns it; it costs nothing,
   but nothing needs it.
3. **A `Publisher` before its create is applied.** `create()` returns a node
   whose state block has `ready == false`. The rule: `snapshot()` is null,
   `wanted()` is false and `publish()` returns false until the compositor has
   applied the create and written the first snapshot (then `ready` is set, last).
   Callers tolerate a null snapshot: a writer's loop is `if (!p.wanted()) idle;`
   and so never touches it. What a `Publisher` handed out mid-turn sees, given
   the UI flushes one commit per turn: the UI hands it out, the writer thread
   sees nothing to do until the turn's commit has been applied (at the next
   drain, in the turn's frame at the latest), then the first snapshot appears and
   `wanted()` turns true. A widget that creates a node commits that create at
   once (a one-operation commit; its drain is the same turn), so the delay is one
   drain, not one turn. The destroyed-before-ready case is the same as destroyed.
4. **`display()` needs a capability.** As above: no global `begin()`, and
   `display()` only on `OwnerTransaction`.
5. **Drops from the widget layer are bugs.** Counters stay. Strict mode: a
   transaction begun from a thread with a `StrictScope` (or, in debug builds and
   tests, the UI thread by default) is marked strict; when the compositor applies
   a strict commit and an operation is dropped, it calls the scene's failure
   handler, by default `std::abort()` after writing the reason, the node id, the
   commit's sequence and operation index, and (debug builds) the source location
   captured in `begin()`. A test replaces the handler to record or throw.
   `destroy` of a node already gone (its parent was destroyed first, which a
   widget teardown does) is not a drop; anything else on a dead node is.
7. **`NodeSnapshot::style` is typed**: `shared_ptr<const StyleProvider>`,
   forward-declared. There is no layering reason for `void`: `StyleProvider` is in
   the same library. Corrected.
8. **Snapshots are allocated only on change.** The compositor keeps each node's
   current `shared_ptr<const NodeSnapshot>` and builds a new one only when its
   generation changes (size, geometry, scale, style, a resume from pause, allowed
   again). The flags are atomics written only when their value differs. A frame
   with nothing changed allocates no snapshot.
9. **Sequence and queue.** The same lock; queue order is sequence order (see
   Semantics). **The log records commits after coalescing and at apply time**, in
   apply order, so a replay sees what was applied; sequence numbers in it have
   gaps where a commit was superseded.

### What a caller could attempt, and why it is harmless

| Attempt | Result |
|---|---|
| Operation on a destroyed node | Dropped; counted (strict: fails loudly). |
| Operation on a node whose create is not yet applied | Applies in commit order: a node created in the same or an earlier commit is live. A handle passed on before its creator committed: dropped. |
| `Publisher` before its create is applied | `snapshot()` null, `wanted()` false, `publish()` false. |
| `destroy`, `reparent`, `place` of the root | Dropped. Root size comes from `display()`. |
| `reparent` that makes a cycle | That operation dropped; the rest of the commit applies. |
| `create`/`reparent` under a dead node | Dropped; the new node is dead. |
| Create past the node limit | Dropped; counted; the handle is dead. |
| Two threads reparent the same node | Commit order decides; operations do not interleave. |
| Destroy while another thread publishes | The publish is dropped at apply; `alive()` false; `wanted()` false. |
| `place`/`resize` with negative, zero or huge values | Clamped on apply; clipped when composed. |
| Content of a different size than the node | Clipped, or padded blank. |
| A malformed grid | Normalised by `CellGrid::make()`; oversized grids throw `std::length_error`. |
| Null or empty content | The node shows nothing. |
| A commit dropped uncommitted | Nothing; nodes it created are dead. |
| A transaction begun by a thread with no handle | Cannot be: `begin()` is on `Node`. |
| `display()` from any thread | Not callable: only the `Owner`'s transaction has it. |
| Commit after the scene is gone | Dropped; handles hold the scene weakly. |
| Publishing flat out | Coalesced; `wanted()` false while unconsumed. |
| Reading a node's geometry or content | Not possible; `snapshot()` is an immutable value. |

### Honest list of what looks like a red flag

- `Node::alive()` and `wanted()` read atomics in the handle's own state block,
  written by the compositor and `publish()`. They read no tree; advisory and racy
  by nature, and every operation tolerates a stale answer.
- The shared-picture store (`drawSharedImageAt`'s registry) is a second shared
  object: a mutex-protected map `key -> shared_ptr<const Image>` outside the
  tree. The client asks it, renders if empty, puts the picture in; the grid then
  holds the `shared_ptr<const Image>` plus the key. The compositor never runs the
  render function: the one place it called client code goes away.
- Not present: a pointer or reference into the tree, a UI-thread-only scene call,
  a pen or `putstr()` on a node, the compositor calling client code.

## 2. Where today's `SurfacePlane` goes

Using the four groups in the notes' "The planes".

**1. Document-ish state**

| Today | Becomes |
|---|---|
| parent/children | scene: `create`, `reparent`. Widget layer keeps its own parent/child bookkeeping as plain UI-thread data (never read by the compositor). |
| position, size | scene `place`/`resize`; the `Plane` keeps the values it set (`getPosition()`, `getDim()` return them). |
| visible, elevation, mouse cursor, corner radius, border, scrim/backdrop, band, blend, frost, shadow, covers-borders | scene `Effects` (+ `show`) |
| scroll fraction, caret | scene `scroll`, `caret` operations |
| owner widget (`owner()`, hit areas) | scene `tag` + `Effects::hit`; frame's `HitArea` is `{row, col, rows, cols, tag}`; the widget layer maps tag to widget (a table keyed by tag, `weak` entries; the listener model in `events-without-a-widget-tree.md` can map the same tag to a listener id instead) |
| name | widget layer (debug; `describe()` is built from the frame plus a tag-to-name lookup in the widget layer) |
| tooltip | widget layer: the service finds the widget under the pointer through the hit tag and asks it |
| reader (`showReader` etc.) | **not moved yet**: see "The reader" below. Its text, key handling and indicator are widget-layer in the end; the visible text cursor is the node's `caret` |
| `offerKey()` | widget layer |

**2. Drawing state** (the pen `style_`, `putstr`, `putText`, `fill`, base colours)
→ the private surface, `SurfacePlane` (the old `SurfacePlane` minus everything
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

- **Reading a plane back.** `SurfacePlane::cells()` has no non-test callers in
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
`SurfacePlane` and plane-level backdrop tints given as roles must be resolved when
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

1. **Pull compositor state out of `SurfacePlane`** into a `Compositor` and a
   `Frame`; `SurfacePlane::refresh()` calls it. A pure refactor; every test the
   same, the gallery golden file unchanged.
2. **Add `scene::` types** (`Owner`, `Node`, `Publisher`, `Transaction`,
   `Content`, `CellGrid`) with the queue, the state blocks and a tree owned by a
   scene compositor, used by nothing. Unit tests for every operation and every
   row of the table above.
3. **Shadow mode first.** Every `SurfacePlane` keeps a node and mirrors each setter
   into a transaction; each slot becomes a child node with image content next to
   its old `SlotAttachment`. The old path still composes and is what the backends
   get; the scene compositor composes too, and a check (on in tests and CI, off in
   release) asserts the two frames equal on every frame of every UI test, the
   gallery included. Nothing is switched.
4. **Fold the image slots into nodes.** `ImageSlotState` becomes `NodeState`;
   `ImageSlot`/`ImageSlotWriter` wrap `Node`/`Publisher`. The old compositor reads
   a slot's picture from the node (`loadSlots()` asks the scene compositor), and
   shadow mode checks it. Every slot, consumption, pause and real-loop test
   passes unchanged.
5. **Switch composition to the scene.** Backends get the scene's frame. The
   plane's old fields are removed; `BufferPlane` became `SurfacePlane`, keeping
   the pen and its buffer, publishing when dirty. The hit area carries a tag.
   *Done so far:* the frame is composed from the scene, which the planes write
   (a plane's node is made with it; place, size, shown, effects, scroll and raising
   are committed by the setters, and what is drawn is frozen at the refresh for the
   planes written to since the last, which the root keeps a list of); the plane
   compositor and the mirror that compared the scene with the planes are gone,
   contract tests on the commits in their place; the compositor is the presentation
   host's; the hit area carries the node's tag; the image slots are
   nodes (step 4 done: `ImageSlotState` and the loader are gone, `ImageSlotWriter`
   wraps a `Publisher`, a hidden plane disallows its slots). Step 5 is done (#200, #201, #232, #235, #236).
   Content is one immutable value, so a plane's cells go to the scene as a whole grid;
   sending one at every `putstr()` would copy the plane for each write. A surface
   publishes when dirty: the write marks it, and the refresh is the one point where
   what was written becomes content (`SurfacePlane::touched()`), the same rule a
   writer thread follows with its picture.
6. **Move the reader, tooltip and name out of `Plane`** into the widget layer;
   shrink `HeadlessPlane`.
7. **Open the scene to other threads** for plain nodes (a text scope: the
   "option (a)" case becomes a node with a grid, not a scratch plane).
8. A compositor thread: planned in [render-thread.md](render-thread.md).

**Why shadow mode comes before the slots.** Folding the slots first leaves a gap:
between that step and the switch nothing composes nodes, so the slot nodes would
be flat (no place, no parent) with the old compositor asking the scene for a
picture, and nothing would check that the scene composes anything correctly.
With shadow mode first, the scene composes every plane and slot from step 3 on,
and every later step is compared against the old path frame by frame.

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
- A `Publisher` used before its create is applied: a thread takes it from
  `create()` and calls `snapshot()`, `wanted()`, `publish()` in a loop while the
  compositor is held back; asserts a null snapshot, `wanted()` false, `publish()`
  false, no crash, and that after the apply it works.
- A writer that ignores `wanted()` while frames are capped (a 15 Hz pacer, the
  real loop on `TestBackend`): it publishes flat out. Asserts shown frames at
  most the cap, applied contents of that node at most one per shown frame plus
  one, live grids bounded by a small constant (instances counted), memory not
  growing, and the other nodes' writers, which do respect `wanted()`, still
  render about once per frame shown.
- Strict mode: the same random operations from a strict thread must call the
  failure handler exactly for the dropped operations, with reason and node id.

## Not part of this work

Replacing unconsumed pictures, retained content, moving planes from other threads
beyond nodes as above, the listener model (the owner tag does not rule it out:
the tag is an opaque `uint64_t` the widget layer, or a listener table, maps back).

## Decisions on the open questions

- No cap on the commit queue (dropping whole commits makes failures silent and
  order-dependent). The cap is on live nodes; commits are applied at every drain
  whether or not a frame is shown.
- `order` is an explicit override among siblings of equal height; tree order is
  the default.
- Scroll offset and caret are their own operations, not in `Effects`.

## The reader: what each backend does with it today

The reader is not a backend feature. It is a one-line field `SurfacePlane`
implements itself (a `LineEditor`, a child plane for the field, the "ESC-"
indicator) and the only thing a backend is told is `CursorRequest {visible, y,
x}`, which `Application` fills from the open reader (`cursorPosition()`: the
field's screen position plus its cursor column).

| Backend | Does today | Not done |
|---|---|---|
| Terminal | `FrameEncoder` shows the hardware cursor (`?25h`) and moves it to `y, x`; hides it when `visible` is false. The terminal's own input method sees that cursor, so its composition appears there. | Cursor shape |
| GTK window | Draws a 2 px bar in the text colour at the cell. A `GtkIMContext` simple context handles dead keys and compose sequences only: its `commit` becomes key events. | No `gtk_im_context_set_cursor_location`, no preedit string shown, so a real input method has no position and shows nothing |
| Win32 window | Draws a caret at the cell (`Window.cpp`). | No IME handling at all |
| `TestBackend` | Records `cursor()`. | |

So the `caret` operation (a position in the node's cells, a shape, translated by
the compositor to the screen cell of `CursorRequest`) can replace exactly what
exists: position and visibility for all backends, and a shape where a backend
wants one. It cannot replace what no backend has yet and a future IME needs:
the preedit text and its attributes, and the surrounding text for the input
method. That would be a second per-node value (`preedit`, shown at the caret by
the compositor) and is not designed here. The editing itself (text, selection,
completion, the indicator) is widget-layer state either way.

## Open questions

- Node limit: a fixed default (for example 100 000) or set by the application.
- Whether a `Publisher`'s refused publish should also say why (`PublishResult`)
  rather than a bool.

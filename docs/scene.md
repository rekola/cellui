# Concurrent scene tree

The scene tree is one of cellui's central design choices: **callers share handles and immutable data, not mutable pointers into a UI tree**. The scene owns the actual hierarchy, applies each commit whole, and a compositor makes frames from a copy of it. This avoids application-managed locks around the scene's structure.

This is the `cellui::scene` API (`cellui/scene/Scene.h`), not a promise that every `Widget` method is callable from any thread.

## Ownership and writers

- `makeScene()` creates an `Owner`, which owns the compositor side and root node.
- `Node` is a copyable, thread-shareable handle. A handle does not keep the scene tree alive, and operations against dead or foreign nodes are refused.
- `Transaction` records changes such as create, move, resize, reparent, visibility, content and effects. Committing applies them at once, under the scene's lock.
- `Publisher` accepts immutable `Content` from a producer. `snapshot()` returns an immutable `NodeSnapshot` containing the size, geometry, style and generation needed to draw.

A commit is applied on the thread that makes it, before `commit()` returns, and receives a sequence number. Commits do not interleave: `Owner::state()`, the copy a frame is made from, has each of them whole or not at all; **that does not imply all-or-nothing rollback on an invalid operation**. The lock is held for a commit or a copy and never while a frame is composed or shown, so a renderer that stalls holds up no writer.

Graphical painters may record a drawing with `graphics::Context` (see `cellui/Graphics.h`) and pass
`std::move(ctx).finish()` to `Plane::drawGraphicsAt()`. The immutable `Graphics` value is scene content, like
cells and pixels; only the compositor rasterises it. Drawing operations do not create hit regions or own
widgets. Plane hit areas and event dispatch remain independent.

The cells drawn on planes, and everything set on planes and slots, go to the scene in one commit at the end of `Application`'s frame step. A new `ImageSlot` or `CellSlot` therefore takes pictures from the next frame step on, which it asks for; closing one is heard by its writer at once.

### Why the structure cannot be corrupted by ordinary scene commands

Only a commit mutates parent/child links, one at a time. It prevents reparent cycles, rejects roots being moved or destroyed, checks that nodes belong to the same scene, bounds sizes and positions, and refuses creations past a node limit. Invalid operations are counted or, when using `StrictScope`, reported as programming errors; the default strict failure handler aborts.

This is a strong *structural safety* property, not general immunity from every bug. A failed operation does not roll back earlier successful operations; subsequent operations are applied if the failure handler returns. Callback lifetimes, external state, and widget-thread affinity remain application responsibilities.

## Immutable publication and backpressure

`CellGrid::make()` normalises dimensions and run references and returns a shared immutable grid. Both `CellGrid` and `CellBuffer` limit each dimension and the total cell count to `CellBuffer::kMaxCells` (4,194,304); exceeding the limit throws `std::length_error` before allocating the cells. A scene node may also hold an immutable image. Writers can check `Publisher::wanted()` to avoid producing a replacement before the previous content has been consumed. `publish()` returns whether the submission was accepted *at the call*: the node could die before a frame shows it. A node holds one content, the last, so a producer that publishes faster than frames are made piles nothing up.

Snapshots carry a generation number, so writers can redraw after a size, style or visibility change without reading the mutable tree. These signals are advisory snapshots, not synchronous locks on the scene.

## Separate ways to cross thread boundaries

`ThreadInbox::post()` is a general event queue for worker threads. It can allocate and briefly lock. `RealtimeRing` is a bounded single-producer/single-consumer queue for trivially copyable events of at most 64 bytes; posting does not allocate, lock or block, and can fail if full. Both dispatch events to widgets on the UI thread. They are **not** substitutes for scene content publication.

## Constraints and failure semantics

The `Owner` belongs to the application. Its calls may come from any thread while it lives; the log and the failure handler are called on the thread that committed, after the lock was let go. A handle can become invalid between `alive()` and `commit()`; callers must handle an operation being dropped. A refused `publish()` does not increment the publication counter. Stop producers when their scene is no longer needed.


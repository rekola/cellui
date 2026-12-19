# Concurrent scene tree

The scene tree is one of cellui's central design choices: **callers share handles and immutable data, not mutable pointers into a UI tree**. A compositor owns the actual hierarchy, applies queued operations, and produces frames. This avoids application-managed locks around the scene's structure.

This is the `cellui::scene` API (`cellui/scene/Scene.h`), not a promise that every `Widget` method is callable from any thread.

## Ownership and writers

- `makeScene()` creates an `Owner`, which owns the compositor side and root node.
- `Node` is a copyable, thread-shareable handle. A handle does not keep the scene tree alive, and operations against dead or foreign nodes are refused.
- `Transaction` records changes such as create, move, resize, reparent, visibility, content and effects. A committed transaction is queued under a mutex and later applied by the owner/compositor.
- `Publisher` accepts immutable `Content` from a producer. `snapshot()` returns an immutable `NodeSnapshot` containing the size, geometry, style and generation needed to draw.

The owner calls `drain()` on its compositor thread. Multiple threads may enqueue transactions. Each commit receives a sequence number and is processed in queue order. Operations within a commit are applied consecutively before the next commit; **that does not imply all-or-nothing rollback on an invalid operation**.

### Why the structure cannot be corrupted by ordinary scene commands

The compositor alone mutates parent/child links. It prevents reparent cycles, rejects roots being moved or destroyed, checks that nodes belong to the same scene, bounds sizes and positions, and refuses creations past a node limit. Invalid operations are counted or, when using `StrictScope`, reported as programming errors; the default strict failure handler aborts.

This is a strong *structural safety* property, not general immunity from every bug. A failed operation does not roll back earlier successful operations; subsequent operations are applied if the failure handler returns. Callback lifetimes, external state, and widget-thread affinity remain application responsibilities.

## Immutable publication and backpressure

`CellGrid::make()` normalises dimensions and run references and returns a shared immutable grid. Both `CellGrid` and `CellBuffer` limit each dimension and the total cell count to `CellBuffer::kMaxCells` (4,194,304); exceeding the limit throws `std::length_error` before allocating the cells. A scene node may also hold an immutable image. Writers can check `Publisher::wanted()` to avoid producing a replacement before the previous content has been consumed. `publish()` returns whether the submission was accepted *at the call*: a node could die before the compositor applies it. Pure content updates can be coalesced when a newer update supersedes an unprocessed one.

Snapshots carry a generation number, so writers can redraw after a size, style or visibility change without reading the mutable tree. These signals are advisory snapshots, not synchronous locks on the compositor.

## Separate ways to cross thread boundaries

`ThreadInbox::post()` is a general event queue for worker threads. It can allocate and briefly lock. `RealtimeRing` is a bounded single-producer/single-consumer queue for trivially copyable events of at most 64 bytes; posting does not allocate, lock or block, and can fail if full. Both dispatch events to widgets on the UI thread. They are **not** substitutes for scene content publication.

## Constraints and failure semantics

Only the owner/compositor thread should call owner-side operations that inspect or mutate its tree (`drain`, `consume`, `setPaused`, `describe`, etc.). Transaction calls enqueue instead of synchronously updating the displayed tree. A handle can become invalid between `alive()` and `commit()`; callers must handle an operation being dropped. A refused `publish()` does not increment the publication counter. Stop producers when their scene is no longer needed.


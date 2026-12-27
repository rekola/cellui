# Retiring the scene mirror: what is left

Step 4 of section 9 in `separation-semantics-testing-proposal.md`. Read from the code (`src/SceneMirror.cpp`,
`src/SurfacePlane.cpp`, `src/SurfacePresentation.cpp`). Delete this file when the mirror is gone.

## Already written through

A plane's node is made and destroyed with the plane. Its place, size, shown, order (`moveToTop()`), scroll, effects,
owner tag and caret reach the node in the setter, one commit each. No `Plane` call reparents, so there is no
reparent to write through; destroying a parent leaves its child planes detached (no node, setters do nothing).

## What `SceneMirror` still does

1. **Freezes what was drawn, at refresh.** For each plane on the root's dirty list it makes a `CellGrid` and sends
   it if it differs from the last one. A write-through surface does this too; it belongs to the surface.
2. **Reconciles picture nodes, at refresh.** It diffs each dirty plane's pictures against what it last sent and
   creates, places, sizes, orders and destroys their nodes. A picture's size depends on the cell size, so a display
   change marks every plane in the tree dirty. Also a freeze step that belongs to the surface.
3. **Polls the display.** Cell size, scale, HDR, default colours, smooth scroll and the style snapshot are plain
   fields of the root plane, compared at every refresh. The size is read from the target `CellBuffer`, not from the
   root plane. Write-through: the root's setters send `display()`.
4. **Verifies.** `verify()` walks the plane tree and compares it with `describe()`. It requires that the scene holds
   exactly the planes, their pictures and the slots, so a node made straight under a plane's node fails it.
5. **Hosts the presentation.** The last frame and the test for reusing it (`counters().applied` unchanged), the
   map from slot key to node, `consume()`, pause under a backdrop, the frame requester, `restyle()` and `SlotHost`.
   None of this is about the plane tree.

Two things a replacement must keep:

- A setter commits only a changed value: any applied operation makes the next refresh compose.
- `attachImageSlot()` applies the node before it returns, with the display already sent, so a writer can publish
  at once.

## Faults found on the way

- **Use after free.** A child plane orphaned by destroying its parent stays on the old root's dirty list if written
  to, and destroying the child does not take it off; the next refresh reads freed memory. Confirmed with
  AddressSanitizer.
- **Unbounded queue.** Commits are applied only by a refresh, a slot operation or a plane's destruction. Where
  nothing refreshes (a program with no screen), every changed setter value stays queued.

## Steps

1. Take an orphaned plane off the dirty list.
2. The surface freezes its own grid and pictures, and the root's setters write the display through. Check mode
   stays on.
3. A presentation host takes the compositor, the frame cache and slot consumption. Draining does not depend on a
   frame being composed.
4. Commit contract tests replace `verify()` and check mode; `SceneMirror` is deleted.

## To decide before step 3

`SurfacePlane(CellBuffer &, ...)` with `refresh()` is what `Application`, the tests and synth (its writer threads'
`CellCanvas`) compose through. Either that constructor keeps making a host of its own, and no caller changes, or
callers construct the host and it owns the root surface, and synth changes with it.

Batching the setters' commits into one per turn (section 9 says "batched ops") is not among the steps: it changes
no behaviour, and needs a flush rule before every slot attach and destroy.

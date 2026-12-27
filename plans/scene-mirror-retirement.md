# Retiring the scene mirror: what is left

Step 4 of section 9 in `separation-semantics-testing-proposal.md`. Delete this file when `verify()` is gone.

## Done

The plane tree writes its scene (`src/SurfaceScene.cpp`): a setter's commit is applied as it is made, a plane freezes
its own cells and pictures at refresh, and the root's display settings are marked by their setters and sent with that
refresh (not at once: the style snapshot must not be taken before the first frame). No `Plane` call reparents, so
there is no reparent to write through; destroying a parent leaves its child planes detached. The compositor, the last
frame and slot consumption are the presentation host's (`src/PresentationHost.cpp`).

## Left

Check mode (`src/SceneCheck.cpp`) still compares the scene with the plane tree, and requires that it holds exactly
the planes, their pictures and the slots, so a node made straight under a plane's node fails it. Commit contract
tests replace it.

Two things those tests must cover:

- A setter commits only a changed value: any applied operation makes the next refresh compose.
- `attachImageSlot()` applies the node before it returns, with the display already sent, so a writer can publish
  at once.

## Not done

`SurfacePlane(CellBuffer &, ...)` still makes its own presentation host, so no caller changed. Having callers
construct the host, with the host owning the root surface, would change synth too (its writer threads' `CellCanvas`).

The setters' commits are not batched into one per turn (section 9 says "batched ops"): it changes no behaviour.

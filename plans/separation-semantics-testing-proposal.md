# Semantics and testing follow-ups

## Composite controls

Check named actions, focus and modal scope across the menus, tables, forms and synth grids.
For live tables, use stable row keys and immutable model revisions so stale actions cannot
operate on replacement rows. Keep model queries independent of visible rows. Coordinate
large-model lookups with [Graph, Tree and Table](graph.md) and multiple roots with
[views and seats](views-outputs-seats-proposal.md).

Verify that snapshots can cross threads without widget pointers or callbacks to mutable
models. Before adding platform accessibility adapters, check keyboard and line access,
missing names, hidden controls and effective enabled state.

## Retiring TestBackend

1. Migrate synth's InteractiveUIFixture to the public testing Driver. Keep semantic assertions
   separate from drawing goldens. Preserve pointer drags, scheduled modal input, real-loop
   timing coverage and executable pipe tests. Run both suites until the replacement covers
   the same behavior.
2. Check stocks and other consumers before removing the installed TestBackend header.
   Keep the mock needed by the driver private. Test installed targets with a consumer build
   and verify scene-only builds without optional window dependencies.

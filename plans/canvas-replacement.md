# Proposal: replacing canvas

**Not approved, and not a dependency of the [Shapes migration](drawing-content.md).**
Canvas is the CPU raster implementation for that plan. A widget or scene type must not depend on its API.

Removing a dependency is not by itself a reason to replace working drawing and text code. First identify what keeping
canvas costs: measured maintenance or platform problems, correctness limitations, build/dependency costs or performance
that cannot be addressed within the current implementation. Compare with the cost and risks of keeping/fixing it, or
replacing only the part that causes the problem. A native GPU shape optimisation does not imply canvas removal:
the shared CPU path and text still have to work on every supported backend.

## What replacing it would involve

- The CPU renderer for Shapes must keep geometry, clipping, antialiasing, alpha, gradients, logical sizes and HDR
  appearance. Existing Pixels and cell scene content remain unchanged.
- Text is a separate substantial cost. Canvas is used by window and image-terminal glyph/run atlases
  (`GlyphSheet`, `TextRunSheet`), `CanvasRasterizer`, text measuring and picture labels. The present platform
  fonts and fallback on Cairo, Quartz and GDI+ must remain usable. Compare a shared FreeType/HarfBuzz
  implementation with native platform text (including Core Text and DirectWrite) before choosing. Application
  measurements and rendered advances, bearings, baseline, fallback, emoji, wide/combining and bidirectional text
  must agree. Worker and application own independent font resources.
- `Color` uses its mapping outside sRGB or past white. Float surfaces, scale/peak and readback
  (`NativeContext`), any remaining direct canvas consumers, build dependencies including synth, and test/TSan
  infrastructure also need a replacement or migration.

## Decision and acceptance

Inventory the actual remaining users after Shapes, measure the costs, and present alternatives with evidence
before approving implementation. Trial the hardest text and HDR cases on Linux, macOS and Windows. Require
visual/automated comparisons, no loss of supported features or spatial fidelity, bounded render-worker resources,
and no measurable regression in application latency. Only remove the dependency if the replacement has a
demonstrable net benefit and passes those checks. No replacement is scheduled or selected here.

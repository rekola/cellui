# Proposal: removing the remaining canvas dependency

**Not approved, and not a dependency of the [Shapes migration](drawing-content.md).**
The preferred Shapes implementation is a small, shared FP16 CPU geometry renderer, evaluated against canvas.
That work replaces geometry drawing, not necessarily every canvas dependency. A widget or Shapes scene type
must not depend on the canvas API. Keep the existing text rasterisation and colour mapping until replacement
is justified.

Removing a dependency is not by itself a reason to replace working drawing and text code. First identify what keeping
canvas costs: measured maintenance or platform problems, correctness limitations, build/dependency costs or performance
that cannot be addressed within the current implementation. Compare with the cost and risks of keeping/fixing it, or
replacing only the part that causes the problem. A native GPU shape optimisation does not imply canvas removal:
the shared CPU path and text still have to work on every supported backend.

## What would remain after geometry migration

- Text is the main remaining task. Canvas is still used by window and image-terminal glyph/run atlases
  (`GlyphSheet`, `TextRunSheet`), `CanvasRasterizer`, text measuring and picture labels. The present platform
  fonts and fallback on Cairo, Quartz and GDI+ must remain usable. Reuse cellui's existing glyph/run caching,
  layout and metrics code; replace only the lower-level font measurement and rasterisation that actually depend
  on canvas. Compare a shared FreeType/HarfBuzz implementation with native platform text (including Core Text and
  DirectWrite) before choosing. Application
  measurements and rendered advances, bearings, baseline, fallback, emoji, wide/combining and bidirectional text
  must agree. Worker and application own independent font resources.
- `Color` uses its mapping outside sRGB or past white. Preserve the existing colour mapping and output behaviour
  with numerical tests before moving or replacing that code.
- Inventory any remaining direct canvas consumers, including `NativeContext` (now mostly text once geometry is
  migrated), synth, build dependencies and test/TSan infrastructure. The new Shapes picture path needs no canvas
  geometry surfaces or readback; if the geometry trial fails, account for the remaining raster operations as well.

## Decision and acceptance

Inventory the actual remaining users after Shapes, measure the costs, and present alternatives with evidence
before approving implementation. Trial the hardest text and HDR cases on Linux, macOS and Windows. Require
visual/automated comparisons, no loss of supported features or spatial fidelity, bounded render-worker resources,
and no measurable regression in application latency. Only remove the dependency if the replacement has a
demonstrable net benefit and passes those checks. No replacement is scheduled or selected here.

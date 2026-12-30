# Proposal: removing the remaining canvas dependency

**Not approved, and not a dependency of the [Graphics migration](drawing-content.md).**
The Graphics migration first uses today’s canvas rasteriser and picture formats on the renderer side. After client
migration, the preferred replacement is a small, shared FP16 CPU geometry renderer, evaluated against canvas.
That work replaces geometry drawing, not necessarily every canvas dependency. A widget or Graphics scene type
must not depend on the canvas API. Keep the existing text rasterisation and colour mapping until the direct replacements have been verified.
The intended outcome is cellui-owned geometry plus a dedicated text library, not a second general-purpose canvas.

Removing a dependency is not by itself a reason to replace working drawing and text code. First identify what keeping
canvas costs: measured maintenance or platform problems, correctness limitations, build/dependency costs or performance
that cannot be addressed within the current implementation. Compare with the cost and risks of keeping/fixing it, or
replacing only the part that causes the problem. A native GPU drawing optimisation does not imply canvas removal:
the shared CPU path and text still have to work on every supported backend.

## Text: reuse, not replace the pipeline

GTK already uses Pango for cell text; Win32 uses DirectWrite. Vulkan uses shared `GlyphSheet` and
`TextRunSheet` atlases, but their low-level measuring/rasterisation (`CanvasRasterizer`, `TextRunRasterizer`)
still calls canvas. Terminal picture/backdrop rendering also calls canvas for text. Reuse the existing
cellui caches, text-run positioning and metrics interface. Change where they obtain shaped glyphs, advances
and bitmap coverage; do not write a font shaper or new atlas system.

Prefer a narrow shared text provider per platform, used for both cells and graphics labels across backends:

- **Linux:** extract the existing Pango functionality to a non-GTK-dependent provider. Pango handles
  layout, shaping and font fallback; PangoCairo can rasterise runs into offscreen Cairo surfaces, or try
  PangoFT2 for direct FreeType bitmap rendering. Neither requires retaining the canvas wrapper or GTK.
  Using Cairo for glyph masks/colour glyphs does not mean using it to render Graphics geometry.
- **Windows:** reuse the existing DirectWrite layout and metrics code; obtain bitmap coverage using DirectWrite's
  glyph rasterisation facilities.
- **macOS:** use Core Text for layout/metrics and bitmap glyph rasterisation with native facilities.
  Evaluate a shared Pango-based implementation on those platforms only if it reduces total complexity.

Start with the existing Linux Pango path and prove the extraction with the Vulkan atlas and the CPU text path.
Reuse coverage for Graphics text: glyph masks need not be HDR, and can be blended into the FP16 picture with
the requested HDR ink. Preserve colour emoji and other colour glyphs rather than treating every glyph as
a monochrome mask. Keep text at fractional coordinates, in logical sizes, with identical shaping, advance,
baseline, hinting and fallback on the measuring and drawing paths. The application measures locally and
the worker owns its own font-map/context/layout/cache resources; no synchronous worker requests.
Test simultaneous measurement and drawing, font/HiDPI changes, fallback, wide/combining and bidirectional
text, proportional runs, emoji and clipping, on all platforms. Do not make GTK removal depend on keeping
its widget instances as text resources.

## Other remaining dependencies

- `Color` uses its mapping outside sRGB or past white. Preserve the existing colour mapping and output behaviour
  with numerical tests before moving or replacing that code.
- Inventory any remaining direct canvas consumers, including `NativeContext` (now mostly text once geometry is
  migrated), synth, build dependencies and test/TSan infrastructure. The new Graphics picture path needs no canvas
  geometry surfaces or readback; if the geometry trial fails, account for the remaining raster operations as well.

## Decision and acceptance

Inventory the actual remaining users after Graphics, measure the direct text providers against the existing text
path, and verify any new build/runtime dependencies before removing canvas. Trial the hardest text and HDR
cases on Linux, macOS and Windows. Require
visual/automated comparisons, no loss of supported features or spatial fidelity, bounded render-worker resources,
and no measurable regression in application latency. Remove the dependency only after the direct replacements pass those checks and no remaining consumers require it.
The preferred text providers are the direction, not a commitment to a specific implementation before trials.

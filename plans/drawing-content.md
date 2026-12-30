# Drawing content in the scene, and no canvas

Widgets describe what they draw, the scene carries it, and whoever shows it rasterises it. None of this is built yet,
except that a plain trace is already rasterised in `trace_image` without canvas.

**In the end the canvas library is gone.** Everything is drawn through one of two APIs:

- **Pixels**, the present one (`drawImage()`, `drawHdrImage()`, `ImageSlot`), for what is pixel data by nature.
- **Shapes**, the new one, for everything with geometry.

No painter keeps a third way, and canvas is removed from the build, so synth no longer fetches it either.

## Why

- The application thread only lists shapes. The render worker ([render-thread.md](render-thread.md)) turns them into
  pixels, and a drawing replaced before the next frame is never rasterised.
- Vulkan draws shapes on the GPU, with no picture to upload.
- One rasteriser of our own gives the same pixels on every platform, float pictures included.

## Shapes

A third kind of scene content beside a cell grid and a picture: an immutable list, published like the others, clipped and
scrolled like a picture. Coordinates are in the plane's cells with fractions, colours linear Rec.2020, past white too.

| Shape | Used by |
|---|---|
| Rectangle, rounded or not | backgrounds, bars, meters, controls |
| Line through points, with a colour at each or a gradient, solid or dashed | traces, curves, graph edges |
| Area between a line and a base, with a gradient | traces |
| Circle and arc, filled or stroked | dials, knobs, lamps, graph nodes, marks |
| Filled path | controls |
| Text run | labels in any of them |
| Clip | all |

The list grows only where a painter needs it. What each painter uses of canvas is checked when it is moved.

## Who draws them

- **One CPU rasteriser** in cellui, for every display without its own: image terminals, tests, the windows.
- **Vulkan shaders.** Lines and gradients need antialiasing, and what is past white must be counted for bloom
  (`LitRegions.h`).
- **Cells** go on reading values: `Charts` picks the braille or block form from the data, not from shapes.

A widget does not change where it draws through `Charts`: `drawTrace()` keeps its arguments, and its picture version
publishes shapes. Tests compare the CPU and GPU versions with a tolerance, not pixel for pixel.

## Order

1. The content type, the CPU rasteriser and **traces**, the first user: they have their geometry and need no layout and no
   hit testing.
2. The Vulkan shaders.
3. The other painters, one at a time: sparklines and meters, waveforms, gauges and lamps, panel controls, the dial,
   the graph ([graph.md](graph.md)).
4. Heatmaps stay pixels: they are written directly, without canvas.
5. Text, then removing canvas.

## Text is the large part

canvas also draws all the text of the windows and picture terminals: the glyph atlases (`GlyphSheet`, `TextRunSheet`),
`CanvasRasterizer` (GTK, and the terminal's backdrop emulation), text measuring, and labels inside pictures. It gives the
platform's fonts and fallback on Cairo, Quartz and GDI+. Its replacement rasterises glyphs into Pixels and is drawn
through the Text run shape.

The Text run shape draws it, so this is work and no open question. Whether glyphs come from FreeType and HarfBuzz
everywhere or from each platform's own (Core Text, DirectWrite) is chosen at step 5, with emoji and fallback tried.

## What else leans on canvas

- `Color` uses its mapping of a colour outside sRGB or past white. That moves into cellui.
- Its surfaces for float pictures, and reading them back (`NativeContext`).
- Tests and `tools/tsan.supp` that name it.

## Done when

- Nothing includes `canvas/`, and `CMakeLists.txt` does not fetch it.
- Every painter publishes Pixels or Shapes.
- Text, colours and HDR look as before on each platform, compared by eye.
- Frame and application-thread times are measured before and after, on real windows and terminals.

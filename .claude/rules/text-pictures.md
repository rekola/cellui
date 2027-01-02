---
paths:
  - "include/cellui/{Color,ToneMap,Theme,StyleProvider,TextStyle,Utf8,Markdown,MouseCursor,Tooltip,TooltipService,Charts,Image,Picture,ImageScale,CellRasterizer,Dial,LineChart,Gauge,Plane}.h"
  - "include/cellui/*Image.h"
  - "include/cellui/Hdr*.h"
  - "src/*Image.cpp"
  - "src/Hdr*.cpp"
  - "src/{Color,Utf8,Markdown,Tooltip,TooltipService,Charts,PixelCharts,ImageScale,CanvasRasterizer,Dial,LineChart,Gauge}.cpp"
  - "src/NativeContext.*"
  - "src/text/*"
  - "src/raster/*"
  - "src/CoveragePainter.*"
  - "tests/{PathRasterizer,CoverageGraphics}Tests.cpp"
  - "tests/TextProviderTests.cpp"
  - "src/term/CellCharts.cpp"
  - "tests/{Color,Theme,Tooltip*,Hdr*,Heatmap*,Sparkline,CanvasRasterizer,Dial}Tests.cpp"
---

# Colour, text and pictures

## `Color`

- Linear Rec.2020 light as floats: 1.0 is SDR white, above it HDR, never negative.
- An sRGB display takes `toSrgb8()`. A colour in gamut and at or under white is encoded through tables; anything else is
  mapped by chroma reduction and a tone map (`Color.cpp`). An 8-bit canvas surface still maps with canvas' own code, and
  the two stay within a level of each other, or cells and pictures disagree (`ColorTests.cpp`).
- `mix()` is in linear light (the compositor, backdrops); `blend()` is a widget's tween in encoded sRGB, where the theme was
  tuned.

## Text

- `src/text/TextProvider.h` replaces canvas' text a step at a time (`plans/canvas-replacement.md`). On Linux it sets the
  proportional runs; cells and monospace runs are canvas'. `CELLUI_TEXT=canvas` brings canvas back.
- `Plane::putText(y, x, cols, text, TextStyle)` gives text a box of cells and lets the display lay it out: a `TextRun` in the
  system's proportional font where `DisplayInfo::proportional_text`, else cells. Overflow and alignment are the style's.
- Proportional text set left or right keeps 2 logical pixels from that edge (`TextMargin.h`), as a font of cells has its
  own padding; centred text does not. A text that fits its box only without the margin gives some of it up, not letters.
- A box may be several rows high with a font scale (`putText(y, x, TextBox, text, style, emphasis)`). Only a writer that
  asks gets one. Every cell of the box that lies in the plane is marked, so writing into any of them takes that cell from
  the box. Where the display does not draw the scale (`DisplayInfo::max_font_scale`, and
  `whole_font_scales` in a terminal) it is plain text on row `rows / 2`.
- A box may have any height. Marking, composing and drawing go over what shows of it, never over `box_rows`; the text
  sheet keeps the mask in tiles, and a window lays the text out once for the whole box and clips it, so what covers a
  part of it moves nothing.
- A selection takes a box of several rows as one line (`ComposedText::lineOf()`).
- The application never measures text by counting cells: `Plane::textWidth(text, face)` is how wide the display makes it, in
  cells and not whole ones. A dialog that wraps its text uses it. The answer is a `TextMeasure`'s, which the backend makes
  (`makeTextMeasure()`) and the application keeps until the next `DISPLAY` event: it has fonts of its own, so measuring never
  waits for what draws. `TextRunRasterizer` is the one place text is set, for measuring and for drawing; on Win32 it is `TextFormats`.
- A line with bold or italic parts is measured whole, with its ranges (`textWidth(text, style, emphasis)`): widths of its
  parts need not add up to it. Draw and measure cut the parts the same way (`src/TextParts.h`), and a line wraps only at
  a space.
- Weight (100 to 900) and slant are a `TextFace` given to `putstr()`/`putText()`, not plane state. The terminal writes bold
  from 600.
- `TextFace::zoom` is how much larger the text is drawn, up to what the display allows; a terminal ignores it. Text written in
  one call scales as one piece, and `zoom_joined` joins a call to the one before it.
- `putEmphasisedText()` has byte ranges with a weight, italics or colour of their own (`TextEmphasis`); `emphasisOf()` makes them of a `StyledLine`. The Vulkan window
  draws only the first colour.
- `utf8` does grapheme-aware width, truncation and padding, keeping flags and emoji ZWJ sequences whole. `markdown` is the info
  dialogs' tiny subset.

An application's own font file (`ApplicationFonts.h`) is applied by each path that picks fonts: canvas text is cut into
spans (`FontSpans.h`), Pango gets a family attribute, DirectWrite a private collection. A new path that draws text needs the
same. The terminal's cells cannot have it.

## The pointer and tooltips

- The pointer's shape is a plane attribute (`setMouseCursor()`); the backend shows the last requesting plane under it. A popup
  sets `DEFAULT` so its area isn't taken for what lies below.
- A tooltip is a declared property, `Widget::setTooltip(text)`, not behaviour in a widget. `Application::tooltips()` (the one
  `TooltipService`) shows it `kHoverDelay` after the pointer rests, or `kFocusDelay` after the focus arrives, once per
  arrival and not for a click. Any key, click, wheel or drag hides it.
- The service asks for no motion reports: where a terminal reports none, only the focus tooltip shows. A program with its own
  loop calls `tooltips().tick()` and waits for `due()`.

## Pictures

- `drawImageAt()`: one image per cell position. The same picture drawn again, even after `erase()` or elsewhere, keeps its key
  and version, so it is placed and not sent again. One scrolled partly out of view is drawn whole with a row clip, so its pixels
  don't change with the scroll.
- `drawSharedImageAt(row, col, ImageKey{kind, id}, ...)`: pixels that depend only on the key, rendered once and uploaded once
  however many places show them. `invalidateSharedImages()` empties the store for a new theme.
- `drawSharedImageFitted()` is for a picture with proportions of its own (icons, logos): the display scales it, and the caller
  knows nothing of cell pixels or the display's scale.

- Recordings are drawn by `src/CoveragePainter.cpp` (coverage from `src/raster/` and `src/text/`), in linear light;
  canvas draws only the text it has no provider for. `CELLUI_RASTER=canvas` has canvas draw them whole.
- `graphics::Context` records canvas-style drawing calls as immutable owned values. `drawGraphicsAt()` publishes
  the recording, and only the compositor rasterises it; drawing does not create hit regions. Add operations
  and state only when a migrated painter needs them.
- Lamps, pie/bar gauges, horizontal spans, knobs, upright faders, power buttons and dials share immutable drawings across placements and discrete
  states, not raster pixels. The compositor caches the rasters while the shared recording is alive (within its
  inactive-picture budget); shared placements reuse the raster version on Kitty too. Gauges, panel controls and dials record SDR
  colour intent as before, while lamps and sparklines retain HDR light. Polar pads publish a changing recording
  with their existing centered, bold labels; their hit handling is unchanged.

## Charts (`Charts.h`)

- The application asks `Charts` for a trace, heatmap, sparkline, graph or waveform row and the display draws it as it can.
  `Backend::createCharts()` supplies the display's; `Application::charts()` stays valid when the display changes. A background
  producer makes a renderer of its own.
- Pixel waveforms and sparklines publish immutable Graphics recordings, which the compositor rasterises. Other
  pixel chart painters still draw pictures directly. Cell versions are by hand (`term/CellCharts.h`), never through canvas.
  A window never substitutes the cell version.
- `trace_image` rasterises a plain trace (line and fill) itself, as a table draws dozens between two frames; one with marks, a
  cursor or dashed stretches goes through canvas.
- `drawTrace()` is the one line chart: tables, cards, `LineChart` and `ChartModal` go through it. `trace_image::sampleTrace()`
  is the one place that maps a value to a column, so pixels and braille agree on a time axis (`TraceLook`'s `at`, `domain`,
  `broken`).
- Seconds do not fit a float: a picture's print takes places as doubles.

## canvas

- `cellui::nativeContext()` (`src/NativeContext.h`) is the one place that names a canvas backend: Cairo, Quartz 2D on macOS,
  GDI+ on Windows. It is built with none of our warning flags.
- A painter draws on `nativeLinearContext()`: colours in linear Rec.2020, on a float surface where asked for and there is one,
  else 8-bit, so it draws the same colours either way.
- An `ImageData` handed to canvas is RGB straight-alpha unless tagged (`setFormat(ChannelOrder::BGR, true)` for premultiplied
  B, G, R, A). Renderers return RGBA.

## HDR pictures

- `readPicture()` gives a `Picture`: 8-bit `pixels`, or float `hdr` with `hdr_scale` and `hdr_peak`. The light is the floats
  times the scale: nothing multiplies a picture in a pass of its own, so every loop that reads one applies it. A change of scale
  is damage to the whole picture.
- A painter asks `Plane::hdrPictures()` and shows the result with `drawPicture()`. The windows of GTK and the terminals with a
  picture protocol have it; Win32 gets 8-bit pictures. Dials stay 8-bit on purpose: they are shared pictures.
- The display maps and blooms the light: on the CPU for a terminal (below), on the GPU for a window (`gtk.md`).

### Flattening for a terminal (`flattenHdr()`, `HdrBloom.h`)

- Stage A, `flattenEncoded()`: the light above white is blurred in linear light (a tight core and a wide halo, `kCpuBloom`) and
  added back; then scale, gamut and tone mapping and encoding, as floats with nothing rounded. A plain sum, so twice the excess
  is twice the glow. The glow stays inside the picture.
- Stage B, `quantiseEncoded()`: rounded to 8 bits with a dither that depends only on the pixel's place in the picture
  (`ditherNoise()`), so a picture always gives the same bytes and a value on a level stays on it.
- It runs once per version, not per frame. A picture whose `hdr_peak` is 1 or less skips the bloom.
- With a `HdrFlattenState` only the changed rectangle, grown by `hdrBloomReach()`, is computed again, and the result is
  bit-identical outside the damage.

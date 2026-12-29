---
paths:
  - "include/cellui/gtk/**"
  - "src/gtk/**"
  - "include/cellui/HdrSplit.h"
  - "src/HdrSplit.cpp"
  - "tests/{GtkWindow,HdrSplit}Tests.cpp"
---

# GTK window backend (`cellui/gtk/`)

GTK 4.10 or newer. A `GtkWindow` with one custom widget whose `snapshot()` draws the presented frame. Not done: per-plane
render nodes, input methods, HiDPI, native dialogs and menus.

## Drawing cells and text

- Each layer is drawn in bands of 4 rows, and only the part of a band that changed is made again: backgrounds as one node per
  band, text as Pango glyph nodes, pictures as `GdkTexture`s. So a chart changing every frame redoes no text.
- A glyph in a face is shaped once; another colour reuses its glyphs (`recolourText()`).
- The cell is whole pixels and the font is sized so its advance is exactly the cell's width. A glyph that fills its cell is cut
  at the edges and its outer pixel rows and columns filled, so there are no seams. One the monospace font lacks (31 and
  53-EDO accidentals) comes from another font, shrunk to the cell.
- Zoom (`kZoomMax`) is a transform on the cached node about the centre of its piece (`zoomRun()`).
- Cell text has no glow: a colour past white is drawn at white, which keeps the cell path cheap.

## Backdrops, scrolling and shadows

- Each layer is drawn, then the stack so far again under a GSK blur node and a dim.
- `StackCache` keeps the stack up to a backdrop as a texture once everything it is made of was the same for two frames
  (`FrameStats::stack_hits`), so a dialog scrolling over a blurred screen costs only the layer above. A layer over much of the
  screen (a scrim) is kept from its first frame and made again whenever its cells change, so an application whose screen changes
  under a dialog should change it all at one moment.
- Text with no background (`ElevatedArea::see_through`) is drawn again over the stack under it, not over itself.
- Shadows are two GSK outset shadows around each raised area, then the cells of every area as high or higher again over them, as
  one node under a clip (`paintedNode()`), never a walk over the cells for each area.

## HDR pictures

- `splitHdr()` cuts a float picture once per version on the CPU: the mapped 8-bit picture (dithered as a terminal's is), and a
  texture of the light past white. A picture without such light costs only the first.
- The bloom is blurred once per picture, size and cell height (`bloomTextures()`, `FrameStats::blooms`), never per frame. It may
  spill past the picture's cells. The core and the halo are blurred once, into one texture; the spill is that texture cut to the
  strips around the picture, so it costs no blur of its own.
- It is in encoded sRGB, screened over the picture with constants of its own (`kPictureCore*`, `kPictureHalo*`), unlike the
  terminal's linear `kCpuBloom`: the same picture looks different in the two, and changing one leaves the other alone. A linear
  one needs GTK 4.20 and is deferred until the GSK renderer is replaced.
- Screened over black inside the picture: the GL renderers screen a layer that is not opaque by its alpha twice.

## Input

- `GlibEventLoop` polls the main context's descriptors and the sources' in one `poll()`, by the context's own prepare, query,
  check and, in `serve()`, dispatch. The signal handlers queue events, and the window is ready while the queue is not empty.
- Keys are taken in the capture phase with real press, repeat and release. Only a dead key and those after it go through an
  input method context, and come out as one press and release.
- Motion is reported at each new cell, button held or not; the wheel is buttons 4 to 7; paste is Ctrl+Shift+V or Shift+Insert.
- **Native selection** (on while a dialog that `wantsNativeSelection()` is up): the window takes the left button itself, and the
  application hears nothing of it. A drag selects in reading order inside the raised plane it began in; Ctrl+C copies. The
  text is read from what is shown (`spotAt()`), never the blurred screen behind.
- **Caps Lock as a key** (`setCapsLockKey()`, a declared property): the key is always reported as `Key::CapsLock`. When the
  focused widget, or one around it, takes it and no palette or modal is open, `Backend::releaseCapsLock()` turns the lock off
  through XKB, on X11 only (`src/gtk/X11CapsLock.cpp`, a file of its own because Xlib's macros collide with the key names). On
  Wayland and in a terminal the lock toggles as usual. `DisplayInfo::caps_lock_key` says whether a hint may name the key.

## Measuring

`CELLUI_WINDOW_STATS=<file>` appends a line when the window closes: frames, late ticks, snapshot and whole paint times
(`FrameStats::paint_ms_*`, where a slow GPU shows) and the text laid out.

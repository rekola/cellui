---
paths:
  - "include/cellui/term/**"
  - "src/term/**"
  - "include/cellui/LinkStatus.h"
  - "src/LinkStatus.cpp"
  - "tests/{BackdropEmulation,Deflate,Discovery,FrameEncoder,FramePacer,GlyphMeter,ImageEncoder,InputParser,KittyImages,LinkStatus,PictureSettle,SubcellGlyphs,TerminalSession,TerminalWorker}Tests.cpp"
  - "tools/{pacing,e2e}/**"
  - "tools/{pacing_probe,sixel_bench,deflate_bench}.cpp"
---

# Terminal backend (`cellui/term/`)

`TermEvent`s and `Capabilities` (image protocol, kitty keyboard, query replies, dither) stay inside `term/`.
`docs/terminals.md` has what was verified in which terminal.

## Pieces

- `TerminalSession`: opens and closes the tty, and hands what was read to the two sides it is for.
- `TerminalOutput`: everything that is written. `TerminalInput`: everything that is read. `Restoration`: the signal handlers, and
  every `write()` to the tty.
- `InputParser`: keys, mouse, paste, focus and query replies, with a short grace for split sequences.
- `Discovery`: start-up queries with a deadline. True colour is also found by setting a 24-bit background and reading it back
  with DECRQSS; the scale is guessed from the cell size; light or dark, from the default colours, picks the theme.
- `FrameEncoder`: the frame's diff as escape sequences, at a colour depth from `TERM` or `CELLUI_COLORS`. At 16 and 8 colours
  the terminal's own text or background is sent as the default; with no colour a distant background is reverse video and quiet
  text dim. A foreground past white (`kLitBold`) is written bold while it is lit, so an application never asks a weight for a
  flash.
- The pointer's shape is set with OSC 22, which is why the terminal is asked for any-motion mouse reports.
- `CellCharts.h`, `SubcellGlyphs.h`, `GlyphMeter.h`: charts in glyphs. Sparklines use octants (only with `CELLUI_OCTANTS=1`),
  else sextants, else braille.

## Threads

- In an `Application` the render worker has `TerminalOutput` and a thread of the session's has `TerminalInput`. Without a worker
  (`CELLUI_TERMINAL_WORKER=0`, or a program that uses a session by itself) the caller's thread has both, by the same path.
- What crosses does so as values under one mutex: events to the application, with the generation shown and the time they were
  read, and `OutputNews` to the output, the last of each kind. `caps_.display` exists on each side, and each follows a new cell size.
- Nothing but a frame and what belongs to it is appended while the queue holds bytes (`writeNews()`), so a stalled terminal piles
  nothing up. One that took nothing for a second is `LinkStatus::stalled`.
- Every write goes through `restoration::write()`: a handler's restoration waits for the one under way, and none follows it.

## Scaled text (`TextBlocks`, `FrameEncoder`)

kitty's text sizing protocol (OSC 66), at whole scales only (`DisplayInfo::whole_font_scales`).

- `Discovery` writes a space with a width and one with a scale, and asks for the cursor before and after each: only a
  move of two cells for both counts. Not under tmux; `CELLUI_TEXT_SIZING=0` turns it off. The parser must expect each of
  those reports (`decCursorReports()`).
- A block is one cluster. `textBlocks()` places them, and the encoder and the backdrop's picture and colours all use it.
- Ordinary text must never meet a block on the screen: on a lower row the terminal moves it past the block. The encoder
  erases (ECH) each block that went or changed, marks its cells unknown, writes the cells, then the new blocks. A block
  not wholly showing is not sent, and its cells are blank. A run with a block over two backgrounds is written as cells.
- `tests/TextBlocksTests.cpp` has a model of the terminal that follows the protocol's overwrite rules; a change of the
  encoder is checked against it.
- Parts of blocks (to draw a covered one) are in no released kitty or published specification, and are not sent.

## Pictures (`ImageEncoder`)

- kitty graphics, iTerm2 inline images or Sixel. `Discovery::result()` is the one place that decides, and `CELLUI_PIXELS`
  overrides it.
- Under tmux (`insideTmux()`) kitty graphics are out whatever the query or `CELLUI_PIXELS` says: Sixel where reported, else none.
- Quality follows the link (`pictureQualityFor()`): FULL at FULL and ECONOMY, 64 colours at REDUCED, 16 at LOW and MINIMAL.
  Shared pictures of kind `icon*` always go out at the full register count, since they are sent only once settled.
- iTerm2 has no partial update and always sends the whole picture.

### kitty

- A shared picture is uploaded once and freed when its last place goes: kitty drops a picture no placement shows, and a
  placement of it then answers ENOENT, which sends it again.
- Where the terminal can (`Capabilities::kitty_graphics_animation`) a changed rectangle is edited in place (`editKitty()`, full
  quality and unstretched only); over 60 % of the picture goes up whole, and a refused edit turns edits off for good.
- Data is deflated by `term/Deflate.h`, sent raw when that saves under 10 % or the terminal refuses.
- Borders are placements of 1-pixel pictures, four per colour, uploaded once and freed only by `clear()`.
- Every id comes from `KittyImageRegistry`. When the terminal is restored (`close()`, signal handlers, `atexit`) each tracked id
  is deleted, never everything, and then the alternate screen is wiped where Sixel or iTerm2 pictures were drawn.

### Sixel

- A palette for each image: its exact colours where they fit the registers, else their median cut. Colours are put on Sixel's
  101 levels first, so two the terminal cannot tell apart are one register. One Sixel per visible rectangle; only the changed
  rows where that is smaller.
- A float picture arrives as stage A's floats and is snapped straight to the 101 levels (`snapEncodedToSixelLevels()`), with no
  stage B dither.
- A blurred backdrop has one palette of 64 for the whole of it (`makeGridPalette()`), each pixel mixing at most two registers.
  `CELLUI_BLUR_NOTOP2` and `CELLUI_BLUR_NOSHARED` turn parts of that off.

### Scrolling (`PictureSettle`)

A moved Sixel is sent again whole, which costs the encoder and the terminal as much as the link, so at every quality level the
pictures that move are hidden while they scroll. No widget knows.

- One move hides nothing. A second within `kMaxMoveGap` starts a run: the pictures that moved, and those that appear, are left
  out and their cells show the background.
- The run ends when the quiet time has passed: `kSettleDelay`, or one and a half times the last gap if that is longer.

## Backdrops (`BackdropEmulation`)

A terminal cannot blur, so cells are averaged with glyphs faded out, or with pictures drawn, blurred and stretched in tiles.
`backdropModeFor()` picks by link class: live, static (as when it appeared), cell blur only, or a flat dim.

## Pacing (`FramePacer`)

- `requestFrame()` is answered by the frame handler, when the pacer lets a frame start. Writes go through a non-blocking
  `OutputQueue`, and nothing is encoded while it holds bytes.
- Each frame is led and ended by a fence, `ESC[?6n`, whose replies acknowledge it. The time between them is the terminal taking
  in that frame alone: a bandwidth sample B when at least 10 ms, else only a lower bound. The lead fence's own delay is the
  response delay D, kept over 5 s. A terminal that answers no cursor query gets a fixed 4 fps.
- Only a saturation-grade sample (bytes in flight at least 0.75 B*D and `PacerConfig::grade_floor_bytes`, which is capped so a
  slow link keeps working) can lower the estimate; an application-limited one can only raise it.
- `QualityClassifier` turns bandwidth into a `QualityLevel` with hysteresis: 2 s down, 15 s up, a 1.5x margin.
- `Backend::framePace()` goes back with each frame, so an application's animations draw no faster than frames can be sent or encoded.
  A step for input does not wait for it.

## Tools

- ctest `cellui_pacing_harness` (`tools/pacing/run_assertions.py`) runs `cellui_pacing_probe` on a shaped pty (`ptylink.py`),
  and `cellui_pacing_harness_worker` some of its checks with the frames on a thread of their own. `--pacer-log FILE` writes a line per frame. `tools/pacing/real_terminals.py` runs an application in VTE,
  gnome-terminal, kitty and xterm on a virtual display.
- `tools/e2e/ptyscreen.py` runs a program under a pty and reads its screen through `pyte`, answering the start-up queries. It
  claims no kitty keyboard or pictures. Applications' own end-to-end scripts use it; ctest `cellui_ptyscreen` checks its replies.

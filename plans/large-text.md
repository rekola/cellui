# Large text: rows with a height and a font scale

**A plan, for review. Nothing of it is built.** Read at cellui `aada5c5`. Names of new functions are proposals.

Titles in a larger font, first in the Markdown information dialogs (`InfoDialog`, `InfoModal`), then in scrolling
text.

## Summary

| Question | Answer |
|---|---|
| Does a row with a height and a font scale work? | **Yes, recommended.** A writer writes one row and goes on to the next; nothing it does not write is covered or reserved |
| Where are the heights? | **In the plane alone** (`SurfacePlane`). Writer's rows become screen rows once, in `SurfacePlane::freeze()`. The scene's `CellGrid` stays a plain grid of screen rows; only its text runs say their scale and how many rows their box has |
| Why not in `CellGrid`? | Every loop of the compositor and every scroll layer of a backend would have to map rows. With the mapping in `freeze()` none does |
| Who draws large text? | Windows by themselves. A terminal with pictures as a picture, **which is new**: no terminal draws text as a picture today. Any other terminal at normal size in the same rows |
| Kitty's text sizing protocol? | It can do 1.4 in two rows, but only kitty draws it, and kitty has pictures. Pictures are preferred; the protocol is an optional last step |
| A dialog too large for the screen? | Normal headings first, and if it still does not fit, the text is cut, as today |
| What scrolls? | `ScrollBody`, which takes a height for each line. It is used for plain lines, not Markdown, so the work there does not depend on the Markdown renderer |

## What exists today

**Planes and runs.** A plane is a grid of cells (`local_`, a `CellBuffer`) and a list of text runs (`texts_`).
`SurfacePlane::putRun()` (`src/SurfacePlane.cpp`) does one of two things:

- where `proportional_text_` is set (the windows), it writes blank cells marked with a `TextRun`
  (`include/cellui/scene/VisualTypes.h`), whose box is one row: `box_row`, `box_col`, `box_cols`;
- elsewhere it writes the text as cells.

`DisplayInfo::proportional_text` is false in every terminal. Rows are addressed by number in each call; there is no
pen that moves down.

**From plane to scene.** `SurfacePlane::freeze()` (`src/SurfaceFreeze.cpp`) compares the cells and runs with the last
`CellGrid` and makes a new one where they differ. It is the only place where a plane's cells enter the scene. The grid
can already have more rows than the plane: a scrolled plane holds one row more (`overscan_`), a gliding one many more
(`extra_rows_`).

**Composition.** `SceneCompositor::composeNode()` stamps the grid's cells at the node's position, and `frameRun()`
moves the box of a run into the frame's coordinates. Clips, covers, lifts, borders, bands, pictures, scroll layers and
hit areas all count the grid's rows as screen rows.

**Markdown.** `markdown::layout()` (`src/Markdown.cpp`) wraps to a width with a `Measure` and returns
`std::vector<Line>`, a line being a vector of runs. A heading is all bold, and its level is dropped. Blocks are
separated by one empty line.

**The information dialog.** `InfoDialog::show()` (`src/InfoDialog.cpp`) wraps at `width - 4`. Its height is the number
of lines plus four (padding, title, gap, padding), at most `max_rows`. **Lines past that are not drawn**
(`infodialog_cuts_text_that_does_not_fit_the_rows` in `tests/InfoDialogTests.cpp`). `InfoModal::layout()` gives it a
width of `min(60, cols)` and the whole screen's rows, and centres it. `ModalDialog::relayout()` lays it out again on a
new size or style. `InfoDialog` is also used without the modal, as a popup.

**Scrolling.** `ScrollAxis` (`include/cellui/Viewport.h`) counts whole cells. `PlaneScroll` says "The rows are one
cell high", `ScrollBody::setCount()` takes the number of one-row lines, and `Plane::setScrollOffset()` shifts by less
than one cell. `ScrollBody` is what a dialog of scrolling text owns. `InfoDialog` does not use it.

### Where the brief and the code differ

| The brief | The code |
|---|---|
| A title is drawn through the path pictures of text use in terminals | There is none: `TerminalOutput` never reads `FrameInfo::text_runs`. What exists to build it from is `TextRunRasterizer`, which draws the masks for Vulkan, and the pictures that the terminal backend makes itself (`BackdropEmulation`) |
| The dialog expects its text to fit | It sizes itself to the text but cuts what the screen has no room for. That stays, after the fallback to normal headings |
| The heading's role and level in the semantics are unchanged | There are none: `Semantics.h` has no heading role, and `InfoModal` gives the Markdown source as its value. That stays as it is |
| The renderer's plain-text output | There is none. With no screen the source itself is printed. Unchanged |
| The dialog against its golden files | There are none. Only `tests/golden/gallery.txt` has an information dialog in it |
| The content is equally high on every display | True **for equal line breaks**. Proportional text already wraps elsewhere than cells do, so a paragraph can differ by a line today |
| Row numbers equal plane rows | Already not so for a scrolled plane, which holds more rows than it shows |

`TextFace::zoom` is something else: it enlarges cells about their centre for an animation and takes no room. It is not
used here.

## Considered and rejected

Each of these makes a writer know of rows it did not write:

- a run whose box covers the rows below it;
- a row span, or cells that belong to the row above;
- a double-height line that is written twice, or whose second row is skipped (the terminal's own DECDHL is one);
- a scaled layer over the plane, for which the writer leaves room.

## The design

### Data

```cpp
struct RowSize {
  int height = 1;            // whole cell rows, 1 or more
  double font_scale = 1.0;   // of proportional text runs in the row
  bool operator==(const RowSize &) const = default;
};
```

- `SurfacePlane` has a `std::vector<RowSize>`, empty while every row is 1/1: a plane without tall rows costs nothing.
- `TextRun` gets `double font_scale = 1` and `int box_rows = 1`, set from the row's size when the plane is frozen. Its
  defaulted `operator==` then tells a run that only changed size from the old one.
- `CellGrid` gets **nothing**. It holds screen rows, as now.

This differs from the brief, which puts heights in the cell grid too. The grid is what the worker, the compositor and
the backends read, and none of them asks which row the writer meant; only the application's thread does, and it has
the plane.

### Setting it

```cpp
// The size of a row, for what is written into it after. erase() makes every row 1/1 again.
virtual void setRowSize(int row, RowSize size);
int rowTop(int row) const;            // the first screen row, from the plane's top, of a writer's row
int rowAt(int screen_row) const;      // the writer's row that a screen row belongs to
int rowsThatFit() const;              // how many of the writer's rows are wholly within the plane
virtual double textWidth(const std::string & text, const TextFace & face, double font_scale) const;
```

- **The size is set before the row is written**, because on a terminal `putRun()` chooses between a run and cells by
  the row's scale. Setting another size for a row that has been written is an error that a debug build asserts.
- `erase()` resets, so a widget that erases and draws leaves no stale heights. `resize()` keeps them.
- `setRowSize()` calls `touched()`. `freeze()` looks at the cells only when they changed, so a change of sizes needs
  its own flag there. It gets a line in `tests/SurfaceCommitTests.cpp`.
- No other drawing call changes its signature. `putstr()`, `putText()` and the rest take the writer's row.

### Size

**Confirmed: a plane's size stays in screen rows.** `getDim()`, `resize()`, the node's size and everything that
centres or places a plane are untouched. The buffer keeps as many rows as now: each of the writer's rows is at least
one screen row high, so the plane never shows more of them than it has screen rows.

The consequence for a writer: in a plane with tall rows `getDim().first - 1` is no longer the last visible row. A
widget that fills its plane from top to bottom asks `rowsThatFit()` or adds up heights itself. A last row that fits in
part is clipped.

### From the writer's rows to screen rows

`freeze()` builds the grid for the scene from `local_` by going through the writer's rows and copying each into
`height` screen rows, until the grid is full:

- **Every screen row of a tall row has its cells' background**, `see_through`, blend, backdrop and lift. Rows after
  the first are `lift_joined`, so a lifted tall row is one raised area.
- **A run** marks its cells on all of the screen rows. `box_row` is the first of them, `box_rows` the height.
- **Cell text** is on one screen row; the cells above and below it are blank.

With no tall row it is today's path, with no copy.

### Text in a tall row

**A run** is measured at the row's scale, centred vertically in the row, and clipped to it. `TextRunRasterizer` and
the GTK window centre a run in its box already. It fits: a proportional run's font size is 0.72 of the cell's height
(`TextRunRasterizer.cpp`), so at 1.4 it is about one cell, with ascent and descent some 1.2 to 1.4 cells, in two rows.

A common baseline with the cell text was considered. It puts the title at the bottom of its row, so on a filled row it
looks low. The cost of centring is that a run and cell text in one tall row do not share a baseline; a writer puts one
or the other there.

**Cell text stays at normal size**, confirmed: 1.4 cells per character has no place on the grid. It is drawn on screen
row `height / 2` of the row, the lower one of two. A heading written as cells is then next to the text it heads, with
the free row above it. `Table` with rows of more than one cell puts its text on the same row (`y + row_height_ / 2`,
`src/Table.cpp`).

### What is placed by row

| | Rule |
|---|---|
| Text cursor (`setCaret()`) | The writer's row. Mapped to the row's text line. `setCaret()` commits at once today, so the mapped caret is committed in `freeze()` too, where sizes may have changed after it |
| Pictures, graphics, slots, bands | **Not in a plane with tall rows, at first** (asserted). Their rows are positions and sizes in cells at once, and no user needs both |
| Child planes | **Not at first** (asserted). A child's position is its node's, in screen rows; it would be right for a writer that uses `rowTop()` and silently wrong for one that does not |
| Hit areas | Untouched: they are whole planes, in screen cells |
| A pointer event | `Widget::localCell()` goes on giving the screen row within the plane. A widget with tall rows passes it through `rowAt()` |
| Selection | Made on the composed screen, so it needs no mapping. But a run that marks two rows must be **copied once**, and measured at its scale: `ComposedText::copy()` (`src/DialogSelection.h`) and its counterpart in `src/gtk/Window.cpp` (`runPiece()`, `selectedText()`) work row by row |

## The displays

`DisplayInfo` gets `bool scaled_text`: the display draws runs whose scale is not 1. Windows set it along with
`proportional_text`. A terminal sets it where it has pictures and a font to draw with. `putRun()` then makes a run
when `proportional_text`, or when `scaled_text` and the row's scale is not 1; otherwise it writes cells. `textWidth()`
follows the same rule, so **text is measured as it will be drawn**, and where the display does not scale, the scale
does not count.

`TextMeasure::width()` gets the scale as an argument. The measure of a terminal with pictures gives the cells' width
at scale 1 and asks `canvasTextMeasure()` otherwise.

### Windows

All three draw a run as one row today, and two would get a two-row run wrong:

| | Now | To change |
|---|---|---|
| Vulkan, `runQuads()` in `src/vulkan/Renderer.cpp` | Row by row, `slot(run, 1, marked columns)`; the run's box is not used. A two-row run would be drawn twice, one row high | One mask for the run's whole box, and a quad for each visible rectangle of its marks, with the matching part of the mask. `TextRunSheet::slot()` takes rows already; its key gets the scale |
| Win32, `Painter.cpp` | Row by row, `drawTextRun()` one cell high | The box's height, a clip to the marked cells, a font size for each scale in `TextFormats` |
| GTK, `appendTextRuns()` in `src/gtk/Window.cpp` | The run's box, clipped to the marked cells, but `placed ? 1 : box.rows` rows high | `box_rows`; the scale in the font size, in `RunKey` and in the run's print for damage. The fixed baseline stays for one row at scale 1 |

With the box's mask, Vulkan also stops laying a run out anew in what is left of its box when a popup covers part of
it, as GTK does already.

### Terminals with pictures

New, in `term/`, on the thread that makes the frames:

1. `TerminalOutput::sendFrame()` gets the frame's runs, and `Held` keeps them. Before the pictures are flattened, each
   run is drawn by a `TextRunRasterizer` of the terminal's cell size, in the run's colours **over its cells'
   background**, and added as an `ImagePlacement` over its box. The marked cells get its index.
2. From there it is a picture like others: `ImageEncoder` sends it as Kitty, Sixel or iTerm2 graphics, keeps it until
   it changes and leaves out what is covered. Keys are in a range of their own, as those of `BackdropEmulation` are.
   Pictures already drawn are kept by run, box size, colours and cell size.

Over the background, because Sixel has no partial transparency. A run on cells without a background uses the
terminal's reported one; if that is unknown, the text is written as cells.

**Written as cells by the backend**, at normal size on the row cell text has, cut to the box:

- a run under an active backdrop, which is made from cells;
- a run that reaches the screen's last row with Sixel or iTerm2, where neither draws pictures;
- a run that the rasteriser cannot draw.

What it costs: the title is in a sans-serif of the machine the program runs on, not in the terminal's font, and **the
terminal's own selection does not find text in a picture**. `InfoModal` leaves selecting to the terminal
(`wantsNativeSelection()`).

### Kitty's text sizing protocol

`OSC 66 ; s=…:w=…:n=…:d=…:v=… ; text ST`. A block is `s` rows high and `s × w` cells wide, and `n/d` is a fraction
(below 1) on top of `s`.

**1.4 in two rows is possible**: `s=2:n=7:d=10:v=2`, which is 2 × 0.7, centred vertically. `w` has to be given, or
each character gets a block of its own two cells wide and stands too far from the next. Ten narrow characters at 1.4
are 14 cells, which is exactly `w=7`, so text goes out in tens and only the last block has a gap after it. Wide
characters need shorter blocks. The font is the terminal's.

**Detection**: the cursor's position, `OSC 66;w=2; ` and the position, `OSC 66;s=2; ` and the position, in one go. A
move of two cells each time means that widths and scales are supported. `Discovery::queries()` would ask with `CSI
?6n`, as it does already, before its sentinel, and not where `preIdentified()`.

| Terminal | Scales | Kitty graphics |
|---|---|---|
| kitty 0.40 and later | Yes | Yes |
| Ghostty (sources, main branch) | No: parsed, then logged as unimplemented | Yes |
| foot (changelog) | No: only `w` | No, Sixel |
| WezTerm (changelog) | Not mentioned | Yes |
| others | Not verified | |

**Pictures are preferred where both exist**, for these reasons:

- The one terminal known to scale text has pictures, so the protocol adds no terminal.
- A picture can be cropped. A block cannot: writing any cell of its top row erases all of it, and text written to its
  lower rows skips past it. `FrameEncoder` writes changed cells one by one, so every popup over a title and every
  scroll would need handling of whole blocks.
- The same code measures and draws it as in a Vulkan window.

What speaks for the protocol is the terminal's own font and a title that can be selected. If that matters more, step 7
can be built, for titles that are wholly visible.

### Other terminals, and no screen

Any other terminal gets the text as cells in the same rows; `freeze()` has done all there is to do. Without a screen
the Markdown source is printed, as now.

### A tall row half out of view

| | Shown |
|---|---|
| Window | The visible part of the glyphs, also by parts of a cell while it glides |
| Terminal, pictures | The picture cropped by whole cells. Sixel pictures are left out while they move (`PictureSettle`) and come back when they rest |
| Terminal, text sizing | The block only when all of it is visible; otherwise the picture, or normal text where there are none |
| Terminal, cells | The row with the text if that one is visible, otherwise an empty row |

## Markdown and the information dialog

### Heading sizes

| Level | Height | Font scale | Weight |
|---|---|---|---|
| 1 | 2 | 1.4 | bold |
| 2 to 6 | 1 | 1 | bold, as today |

A second level at 1.2 takes as many rows as the first and is hard to tell from it. It can be added as a value in the
table when a text needs it.

### Layout

```cpp
struct Line { std::vector<Run> runs; RowSize size; };
using HeadingSizes = std::array<RowSize, 6>;   // all 1/1 unless given
std::vector<Line> layout(const Document &, int width, const Measure & = {}, const HeadingSizes & = {});
int screenRows(const std::vector<Line> &);     // the sum of the heights
```

`Measure` is given the scale with the run, so a heading wraps at its own. Each wrapped line of it is a row of the
heading's size. The empty line between blocks stays one row. Without heading sizes the result is today's, so the
direct caller in `Gallery.cpp` changes only in how it reads a line.

### The height of the dialog

`InfoDialog::show()` decides, as it alone knows both the text and the room:

1. Lay out with the heading sizes. If `screenRows() + 4 <= max_rows`, that is the dialog's height.
2. Otherwise, if a heading is tall, call the **same** `layout()` with every size 1/1.
3. If that does not fit either, the height is `max_rows` and the text is cut, as today.

Step 2 is not a second kind of layout: only the table of sizes differs. All headings change together, so that a dialog
never has two sizes of the same level. The dialog's width, its centring and the layout on a new screen size are
untouched. The dialog's own title ("About") is part of the box and stays at normal size.

The dialog sets the size of each row before writing it, and erases first, which it does not do today; without that an
old height would stay when it is shown again with another text. Popups that use `InfoDialog` get tall first-level
headings too.

## Scrolling

The first user is a details dialog of **plain lines with section headings in a `ScrollBody`**. It has no Markdown in
it, and its headings are ordinary `putText()` calls. So heights belong to `ScrollBody`, and a scrolling Markdown view
would be another user of the same.

- **The axis stays in screen rows.** Its content is the sum of the heights. `ScrollAxis`, `ScrollGlide`, the wheel,
  paging, `drawScrollbar()` and `ScrollbarDrag` are untouched, and the thumb is right without a change.
- **`ScrollBody::setRows(std::vector<RowSize>)`** beside `setCount()`, which stays for rows of one cell. `layout()`
  finds the line under the first screen row, and sets the sizes of the rows it has erased. The dialog's loop over
  `drawnRows()` from `firstLine()` stays as it is: both go on counting lines.
- **A first line that is partly above the view.** `setScrollOffset()` shifts by less than a cell, so a plane also
  needs `setRowCut(int screen_rows)`: `freeze()` leaves out that many screen rows at the top. A run that is cut this
  way has a negative `box_row`, and its marks say what shows. The cut is used when gliding too, so the reach that
  `PlaneScroll` holds needs no rounding to whole lines.
- **Finding a line.** `PlaneScroll::indexAt()` gives a screen row of the content and `ScrollBody` turns it into a
  line. The keys that find a moved row (`PlaneScroll::Key`) count rows; they are for lists, which keep rows of one
  height.
- **Large headings are kept when a scrolling dialog does not fit**: it scrolls. The fallback is only for a dialog that
  does not.

Lists (`Table`, `TreeView`, the palette, `ChoiceDialog`) get no tall rows from this. `Table::setRowHeight()` is one
height for all rows and stays.

With this in place `InfoModal` could also scroll what it now cuts. That is a change of its own, not part of this plan.

## What changes and what does not

| Changes | Stays untouched |
|---|---|
| `Plane.h`, `SurfacePlane`, `SurfaceFreeze.cpp` | `CellGrid`, `Scene`, transactions, `CellBuffer` |
| `TextRun`, `TextMeasure`, `DisplayInfo` (one field or argument each) | `SceneCompositor`: `frameRun()` copies the new fields as it is |
| `TextRunRasterizer`, `TextRunSheet`, `vulkan/Renderer.cpp`, `win32/Painter`, `win32/TextFormats`, `gtk/Window.cpp` | `GlyphSheet`, shaders, swapchains, `RenderWorker`, `FrameRenderer` |
| `DialogSelection.h` and the GTK window's selection | `InputDispatcher`, hit areas, `Widget::localCell()` |
| `Markdown`, `InfoDialog`, `Gallery.cpp` | `InfoModal`, `ModalDialog`, semantics, the line prompt |
| `term/TerminalOutput`, `term/Discovery` (and the terminal's measure) | `ImageEncoder`, `FrameEncoder`, `KittyImages`, unless step 7 is built |
| `ScrollBody`, `PlaneScroll` | `ScrollAxis`, `Glide`, `Scrollbar` |

## Work in progress that shares these files

| Work | Shared files | Order |
|---|---|---|
| Proportional runs set by the text provider (branch `claude/text-switch`, [canvas-replacement.md](canvas-replacement.md)) | `TextRunRasterizer`, `text/FreeTypeProvider.cpp` | **That first.** The scale multiplies one font size (`sizeOf()`), which that branch moves. Written before, it would be written for canvas and again for the provider |
| The geometry rasteriser (`claude/geometry-raster`) | None | Any |
| The 2D window ([gtk-removal.md](gtk-removal.md)), not built | It will draw `TextRun`s from `TextRunSheet` | It should draw a run's box from `box_rows` from the start, by the same rule as Vulkan |
| The removal of GTK | `gtk/Window.cpp` | If it comes first, the GTK part of step 2 is dropped. Until then it is small |
| Scrolling on the render worker, built for lists ([render-thread.md](render-thread.md)) | `PlaneScroll`, `ScrollBody` | In place. Step 6 builds on it |
| Dialogs that grow (open pull request 295) | `Plane.h`, `SurfacePlane`, `ModalDialog` | Any; small conflicts |
| Scrollbar reports (open pull request 382) | `Scrollbar.h`, `term/Discovery.cpp` | Before step 7 |

## Steps

Each leaves cellui, and applications that pin it, building and passing. Nothing looks different until step 3.

| # | Step | Waits for |
|---|---|---|
| 1 | **Rows.** `RowSize`, the calls on `Plane`, the mapping in `freeze()`, the caret. Cell text only | |
| 2 | **Runs at a scale.** `TextRun`, `TextMeasure`, `TextRunRasterizer`, `scaled_text`; Vulkan, Win32, GTK; copying a selection | 1, `claude/text-switch` |
| 3 | **Markdown and `InfoDialog`.** The information dialog works: large in windows, normal size in taller rows in every terminal | 2 |
| 4 | **Terminal pictures** | 2; useful after 3 |
| 5 | **The gallery** shows a tall row in cells and as a run | 3 |
| 6 | **Scrolling**: `setRowCut()`, `ScrollBody::setRows()` | 2, 4 for its terminal test |
| 7 | *Optional:* text sizing | 4, and a decision that it is wanted |

Between steps 3 and 4 a terminal shows a heading at normal size with a free row above it, which is also what it looks
like for good where there are no pictures.

## Tests

Written as a person uses the program, through `TestBackend` or the driver, where there is a screen to look at. None
asserts a colour or a font size.

| What | Where | Step |
|---|---|---|
| A plane with a tall row beside a normal plane: the normal one is as without it | `TestBackend` | 1 |
| The row after a tall one is directly below it: no row skipped, none covered, also for the last row and one that fits in part | `TestBackend` | 1 |
| Random heights: every screen row belongs to one of the writer's rows, and `rowAt(rowTop(r)) == r` | `SurfacePlane` | 1 |
| A plane without sizes gives the same `CellGrid` as before; `erase()` resets; a change of size alone is committed | `SurfaceCommitTests` | 1 |
| A click and the text cursor below a tall row are on the right row | driver | 1 |
| Measured width equals drawn width at 1 and at 1.4: the mask's ink ends within the width, for Latin, kerned and wide text | `TextSheetTests`, and each window's tests | 2 |
| A two-row run is drawn once; partly covered, the rest does not move | Vulkan, Win32, GTK tests | 2 |
| A selection over a large title copies it once | `DialogSelection` and GTK tests | 2 |
| A heading wraps at its scale, and `screenRows()` counts each of its lines at full height | `MarkdownTests`, with a measure made in the test | 3 |
| The dialog is as high as its text; one row too few and it has normal headings; fewer still and it is cut as today | `InfoDialogTests` | 3 |
| The same height on a cell display, a proportional one and a terminal with pictures, **for a text whose lines break alike** | `TestBackend` with three `DisplayInfo`s | 3, 4 |
| The dialog against new golden files: tall headings, and the fallback. Runs are not cells, so for a display with runs the file lists them with box and scale | `tests/golden/` | 3 |
| Terminal output with Kitty graphics, with Sixel and with neither; last row, backdrop and unknown background give text | terminal output tests | 4 |
| A popup over half of a title, and its removal | the same | 4 |
| Scrolling through a tall row by every offset, also half out of view: a window's layer and a terminal's cropped picture; `firstLine()`, the thumb and a click agree | `ScrollBody`, `SceneReplayTests` | 6 |
| Output with text sizing: blocks of the right width, none when partly visible; the answers to detection | `Discovery`, terminal output tests | 7 |

`tests/golden/gallery.txt` changes by one row in step 3, as its information dialog begins with a heading.

## Risks

- **Widgets that assume `getDim().first` rows** go wrong only if they set a size themselves, as no existing one does.
- **A large run falls back to cells on a terminal** after it was measured as a picture. A line of narrow letters can
  then be longer than its box and is cut. It needs a backdrop over it or the last row of the screen, so it is rare.
- **No font on the machine the program runs on** (a bare server, over SSH). `scaled_text` must come from a rasteriser
  that drew something, not from pictures alone.

## Open questions

1. Is it acceptable that a title drawn as a picture cannot be selected with the terminal's own selection, and is in
   another font than the rest of the terminal? If not, step 7 is needed in kitty, and elsewhere the title stays at
   normal size.
2. Is one large level enough, or should the second be 1.2 in two rows?
3. Should the box's own title be large instead of, or as well as, the text's first heading?
4. Should popups that use `InfoDialog` have large headings, or only `InfoModal`?
5. Should `InfoModal` scroll what it cuts, once step 6 is there?

## Sources

- [The text sizing protocol](https://sw.kovidgoyal.net/kitty/text-sizing-protocol/), for the keys, overwriting and
  detection
- [Ghostty](https://github.com/ghostty-org/ghostty), `src/terminal/stream.zig` and
  `src/terminal/osc/parsers/kitty_text_sizing.zig`
- foot's changelog, read from a mirror of its repository, and
  [WezTerm's](https://github.com/wezterm/wezterm/blob/main/docs/changelog.md)

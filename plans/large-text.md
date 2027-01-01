# Large text: rows with a height and a font scale

**Accepted, with the heights in the plane alone. Nothing of it is built.** Read at cellui `aada5c5`. Names of new
functions are proposals.

Titles in a larger font, first in the Markdown information dialogs (`InfoDialog`, `InfoModal`), then in scrolling
text.

## Summary

| Question | Answer |
|---|---|
| What is large text? | A row of a plane with a height in whole cell rows and a font scale. A writer writes one row and goes on to the next; nothing it does not write is covered or reserved |
| Where are the heights? | **In the plane alone** (`SurfacePlane`). The writer's rows become screen rows once, in `SurfacePlane::freeze()`. The scene's `CellGrid` stays a plain grid of screen rows; only its text runs say their scale and how many rows their box has |
| Why not in `CellGrid`? | Every loop of the compositor and every scroll layer of a backend would have to map rows. With the mapping in `freeze()` none does |
| Which headings are large? | Levels 1 to 3, in two rows, at 2, 1.5 and 1.2. Level 4 is as large as the text, 5 and 6 are smaller. The Markdown renderer decides, not who uses it |
| Who draws them? | The Vulkan and Win32 windows, and a terminal with kitty's text sizing protocol |
| And the other displays? | Terminals without the protocol, and the GTK window, show every heading at normal size in one row: **exactly what they show today** |
| A dialog too large for the screen? | Normal headings first; if it still does not fit, the text is cut, as today. Once it scrolls (step 7), it scrolls with large headings instead of both |
| What scrolls? | `ScrollBody`, which takes a height for each line. It is used for plain lines, not Markdown, so the work there does not depend on the Markdown renderer |
| GTK? | Kept as it is, with one changed signature. [Why](#the-gtk-window) |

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
| A title is drawn through the path pictures of text use in terminals | Not for a plane's text: `TerminalOutput` never reads `FrameInfo::text_runs`. Terminals have text in pictures in two other places, a blurred backdrop and the labels of charts and scopes, and both stay. Decided: no such path is made for headings; a terminal draws them by the protocol only |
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

**A heading drawn as a picture in a terminal** is rejected too: it would be in another font than the rest of the
screen, and could not be selected or copied.

That is about the text of planes only. **Text in the pictures a terminal shows today stays as it is**, as nobody
selects or copies it:

- what is behind a dialog, drawn and blurred by `BackdropEmulation` with `canvasRasterizer()`, its text included;
- the labels of scopes, charts, dials and polar pads, which are part of the drawing (`fillText()` in
  `src/GraphicsRasterizer.cpp`, `TraceImage.cpp`, `HeatmapImage.cpp` and others).

## The design

### Data

```cpp
struct RowSize {
  int height = 1;            // whole cell rows, 1 or more
  double font_scale = 1.0;   // a factor of the normal text size, for the row's proportional text; at most `height`
  bool operator==(const RowSize &) const = default;
};
```

- `SurfacePlane` has a `std::vector<RowSize>`, empty while every row is 1/1: a plane without tall rows costs nothing.
- `TextRun` gets `double font_scale = 1` and `int box_rows = 1`, set from the row's size when the plane is frozen. Its
  defaulted `operator==` then tells a run that only changed size from the old one.
- **The scale is at most the height.** At scale 2 a full block fills two rows exactly, so 2 is the largest for two
  rows; a smaller scale in the same rows has more room around it. `setRowSize()` asserts it and caps the scale.
- `CellGrid` gets **nothing**. It holds screen rows, as now.

The brief puts heights in the cell grid too. The grid is what the worker, the compositor and the backends read, and
none of them asks which row the writer meant; only the application's thread does, and it has the plane.

### Setting it

```cpp
// The size of a row, for what is written into it after. erase() makes every row 1/1 again.
virtual void setRowSize(int row, RowSize size);
int rowTop(int row) const;            // the first screen row, from the plane's top, of a writer's row
int rowAt(int screen_row) const;      // the writer's row that a screen row belongs to
int rowsThatFit() const;              // how many of the writer's rows are wholly within the plane
virtual double textWidth(const std::string & text, const TextFace & face, double font_scale) const;
virtual bool scalesText() const;      // DisplayInfo::scaled_text, as smoothScroll() is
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
- **A run** marks its cells on all of the screen rows. `box_row` is the first of them, `box_rows` the height. On a
  display that does not scale text, a run is treated as cell text instead: one row high, on the row that cell text
  has.
- **Cell text** is on one screen row; the cells above and below it are blank.

With no tall row it is today's path, with no copy.

### Text in a tall row

**A run** is measured at the row's scale, centred vertically in the row, and clipped to it. `TextRunRasterizer`
centres a run in its box already, and the protocol centres with `v=2`. It fits: a proportional run's font size is 0.72
of the cell's height (`TextRunRasterizer.cpp`), so at scale 2 it is 1.44 cells, with ascent and descent some 1.7 to 2
cells, in two rows. In a terminal the whole cell is scaled.

A common baseline with the cell text was considered. It puts the title at the bottom of its row, so on a filled row it
looks low. The cost of centring is that a run and cell text in one tall row do not share a baseline; a writer puts one
or the other there.

**Cell text stays at normal size**, confirmed: 1.4 cells per character has no place on the grid. It is drawn on screen
row `height / 2` of the row, the lower one of two. A title written as cells is then next to what follows it, with the
free row above. `Table` with rows of more than one cell puts its text on the same row (`y + row_height_ / 2`,
`src/Table.cpp`).

### What is placed by row

| | Rule |
|---|---|
| Text cursor (`setCaret()`) | The writer's row. Mapped to the row's text line. `setCaret()` commits at once today, so the mapped caret is committed in `freeze()` too, where sizes may have changed after it |
| Pictures, graphics, slots, bands | **Not in a plane with tall rows, at first** (asserted). Their rows are positions and sizes in cells at once, and no user needs both |
| Child planes | **Not at first** (asserted). A child's position is its node's, in screen rows; it would be right for a writer that uses `rowTop()` and silently wrong for one that does not |
| Hit areas | Untouched: they are whole planes, in screen cells |
| A pointer event | `Widget::localCell()` goes on giving the screen row within the plane. A widget with tall rows passes it through `rowAt()` |
| Selection | Made on the composed screen, so it needs no mapping. But a run that marks two rows must be **copied once**, and measured at its scale: `ComposedText::copy()` (`src/DialogSelection.h`) works row by row. In a terminal the terminal selects |

## The displays

| Display | Large text | A Markdown heading |
|---|---|---|
| Vulkan, Win32 | A run at its scale in the display's proportional font | Its level's size |
| Terminal with text sizing | The protocol, in the terminal's own font | Its level's size |
| Terminal without it | None | One row at normal size, bold, as today |
| GTK | None | One row at normal size, bold, as today |
| Line prompt, no screen | | The source is printed, as today |

`DisplayInfo` gets `bool scaled_text`, false unless a backend sets it. `putRun()` makes a run when
`proportional_text`, or when `scaled_text` and the row's scale is not 1; otherwise it writes cells. `textWidth()`
follows the same rule, so **text is measured as it will be drawn**, and where the display does not scale, the scale
does not count. `TextMeasure::width()` gets the scale as an argument.

A writer may ask for a tall row on a display that does not scale. Its text is then at normal size in a taller row. The
Markdown renderer never does that.

### Windows

Both draw a run as one row today and would get a two-row run wrong:

| | Now | To change |
|---|---|---|
| Vulkan, `runQuads()` in `src/vulkan/Renderer.cpp` | Row by row, `slot(run, 1, marked columns)`; the run's box is not used. A two-row run would be drawn twice, one row high | One mask for the run's whole box, and a quad for each visible rectangle of its marks, with the matching part of the mask. `TextRunSheet::slot()` takes rows already; its key gets the scale |
| Win32, `Painter.cpp` | Row by row, `drawTextRun()` one cell high | The box's height, a clip to the marked cells, a font size for each scale in `TextFormats` |

With the box's mask, Vulkan also stops laying a run out anew in what is left of its box when a popup covers part of
it.

### The GTK window

**It is kept, not deleted, and does not scale text.** It leaves `scaled_text` false, so the Markdown renderer gives it
today's layout and no run with a scale reaches it. For a writer's own tall row `freeze()` gives it an ordinary one-row
run. `Window.cpp` changes in one place: the signature of its `TextMeasure`, which ignores the scale.

Deleting it is more work than that: until the 2D renderer exists, a Linux machine where Vulkan does not open would
have no window, and the tests and CI jobs that use GTK would have to go or move first
([gtk-removal.md](gtk-removal.md)).

### Terminals with text sizing

[The protocol](https://sw.kovidgoyal.net/kitty/text-sizing-protocol/) draws text in blocks: `OSC 66 ;
s=…:w=…:n=…:d=…:v=… ; text ST`. A block is `s` rows high and `s × w` cells wide, and `n/d`, below 1, is a factor on
top of `s`. The pen's colours, weight and slant apply.

| Terminal | Scales text |
|---|---|
| kitty 0.40 and later | Yes |
| Ghostty (sources, main branch) | No: parsed, then logged as unimplemented |
| foot (changelog) | No: only `w` |
| WezTerm (changelog) | Not mentioned |
| others | Not verified; detection decides |

#### Detection

`Discovery::queries()` asks, where not `preIdentified()` and not on the Linux console, before its sentinel:

    CR  CSI ?6n   OSC 66;w=2;<space> ST  CSI ?6n   OSC 66;s=2;<space> ST  CSI ?6n

The cursor's column moves by two after the first block where widths are supported, and by two again after the second
where scales are. **Only both count**: foot moves once. `ingest()` keeps the columns of these three replies, which it
does not look at today; they are told from the reply to the `CSI ?6n` that starts the queries by their order. Fewer
than four replies mean no support. kitty answers the `?` form (`report_device_status()` in its `screen.c`). The
queries go to the alternate screen, which the first frame clears, so a terminal that prints them leaves nothing. tmux
does not pass the protocol on, and its cursor does not move. `Capabilities::display.scaled_text` is the result;
`CELLUI_TEXT_SIZING=0` turns it off, as `CELLUI_PIXELS` does for pictures.

#### Dividing text into blocks

`s` is the row's height, and `n/d` is scale / height, left out when it is 1. Without `w` each character would get a
block of its own, `s` cells wide, which is right only at a whole scale. So text goes out in **the smallest blocks that
come out even**: as many characters as fill a whole number of `s` cells at the scale.

| Level | Height, scale | Sent as | A block |
|---|---|---|---|
| 1 | 2, 2 | `s=2` | 1 character in 2 cells |
| 2 | 2, 1.5 | `s=2:n=3:d=4:w=3:v=2` | 4 in 6 |
| 3 | 2, 1.2 | `s=2:n=3:d=5:w=3:v=2` | 5 in 6 |
| 4 | 1, 1 | ordinary cells | |
| 5 | 1, 0.8 | `s=1:n=4:d=5:w=4:v=2` | 5 in 4 |
| 6 | 1, 2/3 | `s=1:n=2:d=3:w=2:v=2` | 3 in 2 |

- **The smallest**, because the terminal rounds its font's size and advance to pixels: an error starts again at each
  block, and a popup's edge takes out less text. The bytes do not matter; a heading is a few blocks.
- At a whole scale, ASCII goes out in one sequence without `w`; any other character has its own `w`, so that the
  terminal need not agree with us about its width.
- A block holds whole clusters (`utf8::clusters()`) and ends where the pen changes, as at an italic word. A
  double-width character counts as two and is never split.
- A block that is not full (the last one, one before a change of pen, one that a wide character does not fit) is
  rounded up to whole `s` cells. **Even spacing holds within a style**; after a short block there is a gap of less
  than `s` cells more than its text.
- Another scale, from a writer of its own, gets the nearest fraction with `d` up to 15, and the same rule.
- Control characters are taken out of the text, which has to be free of them.

#### Measuring

The text is in the terminal's font, so its width is a number of cells: the sum of its blocks. **One function divides
text into blocks, and both the terminal's `TextMeasure` and the encoder use it**, so measured and drawn width are
equal, rounding included. The run's alignment and its ellipsis work on the same blocks. At scale 1 it is the cells'
width, as today.

#### What the frame encoder does

A block cannot be changed in part. By the protocol, writing its first cell erases all of it, writing another cell of
its first row makes all of it spaces, and **text written to its lower rows is moved past it**. `FrameEncoder` compares
and writes cells one by one, so a popup over a title's lower row alone would be written in the wrong place. Therefore
`encode()` is also given the frame's runs, keeps the blocks it last sent, and does four things in this order:

1. **Finds this frame's blocks.** Those of every run with a scale, each with its place, text and pen. A block is
   *whole* when all its cells are on the screen and marked with its run, so nothing covers or cuts it.
2. **Erases every block of the last frame that is not there as it was**, with `CSI n X` (ECH) at its first cell, which
   removes the block. All its cells count as unknown afterwards.
3. **Writes the cells**, as today, except those of whole blocks. What was freed in step 2 is written here, whatever it
   is now.
4. **Writes the new whole blocks.** Nothing is written over them afterwards but pictures, whose cells are never part
   of a whole block.

An unchanged block is no bytes. Clearing the screen forgets the blocks with the cells.

| | What happens |
|---|---|
| A popup opens over part of a heading | The blocks it touches are erased, then its cells are written. The others stay |
| It closes | Their cells are blank again, and the blocks are written. Nothing else has to ask for it, as it follows from comparing with the last frame |
| **A block that is not whole** | **Its visible cells are blank**, in their own background. At most five cells beside a popup |

It is not written at normal size instead: a heading would show two sizes at once, and would change size when something
passes over it.

**Two cases write the whole run as cells at normal size**, on the row cell text has, because the run as such cannot be
a block:

- It is below an active backdrop (an open dialog's scrim). **The blur has to show the heading like the text around
  it.** `BackdropEmulation` draws what is below from its cells, and the cells of a run are blank, so without this the
  heading would vanish from the blur. It is done to the layers' cells before `BackdropEmulation::apply()`, which then
  needs no change, with pictures or without. The heading is blurred at normal size, not at its own; drawing it larger
  there would need `CellRasterizer` to take runs, and can be added if the difference shows.
- Its cells do not share one background. A block has only one.

`TerminalOutput` therefore hands on `FrameInfo::text_runs`, and keeps them in `Held` and for frames held back while
pictures settle.

### A tall row half out of view

| | Shown |
|---|---|
| Window | The visible part of the glyphs, also by parts of a cell while it glides |
| Terminal with text sizing | An empty row, by the rule for blocks that are not whole |
| Terminal without, or GTK | The row with the text if that one is visible, otherwise an empty row |

In a terminal content scrolls by whole rows, so a two-row heading comes in as: an empty row, then the heading. It goes
out the same way. Each step erases its blocks and writes them one row further, a few hundred bytes, in the same frame
as the rest.

## Markdown and the information dialog

### Heading sizes

| Level | Height | Font scale | Against the next level |
|---|---|---|---|
| 1 | 2 | 2 | 1.33 times as wide |
| 2 | 2 | 1.5 | 1.25 |
| 3 | 2 | 1.2 | 1.2, and a row higher |
| 4 | 1 | 1 | 1.25 |
| 5 | 1 | 0.8 | 1.2 |
| 6 | 1 | 2/3 | |

All are bold, as today. These are close to what browsers give headings without a style (2, 1.5, 1.17, 1, 0.83, 0.67),
moved to fractions that divide into small even blocks. Six levels cannot all be larger than the text and still be told
apart: between 1 and 2 they would be 15 % apart. Level 6 is small in a window with a small font (about 9 pixels in
cells 18 high); it is there to be complete, and the table is the one place to change it.

**The empty line after a block stays one row, after every heading too.**

### Layout

```cpp
struct Line { std::vector<Run> runs; RowSize size; };

// Wrapped to `width` cells as `plane`'s display sets it. Headings have their level's size, or normal size where the display does not
// scale text, and where the lines would take more than `max_rows` screen rows.
std::vector<Line> layout(const Document &, int width, const Plane & plane, int max_rows = kNoLimit);
int screenRows(const std::vector<Line> &);     // the sum of the heights
```

**The sizes are the renderer's, as bold is.** No caller passes any, `InfoDialog` included: a text with a level-1
heading gets a large one wherever it is rendered. The function that does the work takes a table of six `RowSize`s and
a `Measure`; it is internal (a private header, for the renderer and its tests), and today's public `layout()` with a
`Measure` goes. `Measure` is given the scale with the run, so a heading wraps at its own. Each wrapped line of it is a
row of the heading's size.

The renderer uses the table of all 1/1, the same function and no second kind of layout, when:

- the display does not scale text (`Plane::scalesText()`). The result is today's;
- the lines take more than `max_rows`;
- a word of a heading is wider than `width` at its scale. Words are not broken, so it would be cut; at scale 2 that is
  a word of more than 28 characters in the widest dialog.

All headings change together, so that one text never shows a level in two sizes.

### The dialog

`InfoDialog::show()` passes the rows it has, `max_rows - 4`, and is as high as `screenRows() + 4`. If that is still
too much it is `max_rows` high and the text is cut, as today. Its width, its centring and the layout on a new screen
size are untouched. **Its own title stays at normal size.**

It sets the size of each row before writing it, and erases first, which it does not do today; without that an old
height would stay when it is shown again with another text.

The gallery's Markdown section draws the lines into the page itself, which has pictures and child planes. It gets a
plane of its own for them.

### A dialog used as a popup

A dialog is modal and blurs what is behind it, to show that it cannot be reached. A popup does neither. `InfoDialog`
draws only the box; `InfoModal` adds the input and the scrim. So **an `InfoDialog` without `InfoModal` is the mistake
to look for**. All uses:

| Where | What it shows | |
|---|---|---|
| cellui, `InfoModal` | A title and Markdown | Right |
| cellui, `Application::showMessage()` (`examples/flight_booker.cpp`: "Booked") | A message to close, through `InfoModal` | Right |
| cellui, `Gallery` | A sample of the box, drawn in the page | Not a popup: a picture of a dialog |
| cellui, tests | The box itself, in `InfoDialogTests.cpp`; the rest use `InfoModal` | Right |
| synth, `InteractiveUI::showInfoDialog()` | "About" (a level-1 heading and paragraphs) and "Clip sample details" (a level-2 heading for each layer), through `InfoModal` | Right |
| **synth, `OutlineView::renderInfoPopup()`** | **"Details" of the row under the cursor: an instrument's or rhythm's name as a level-1 heading, a hint, a description** | **Wrong** |

The last one is a dialog in all but its looks. It is centred on the screen, and while it is open `OutlineView`
swallows every key, press and wheel step and reports itself as modal. But it has no scrim, so nothing says that the
rest cannot be reached.

**The fix is to make it the dialog it already is**: `outline-info` calls `showInfoDialog("Details", …)`. The popup's
own state goes: `info_open_`, `info_popup_`, `renderInfoPopup()`, `closeInfoPopup()`, `isModal()`, and the checks for
them in the input handlers and `InteractiveUI`. To mind:

- **A held preview note.** `OutlineView::keyUp()` stops it even with the popup open; a modal takes the release. The
  notes have to be released before it opens.
- It closes with Escape, Enter, `q` and C-g, no longer with `?` or a click, where a press now selects text. It is up
  to 60 columns wide instead of 40.

A popup that does not block was considered: it would follow the outline's cursor. That is another feature, and would
need a panel that is not a dialog's.

Then `InfoDialog` loses what was there for popups: the overlay elevation as its default, and the comment that says it
is used "as a details popup".

## Scrolling

The first user is a details dialog of **plain lines with section headings in a `ScrollBody`**. It has no Markdown in
it, and its headings are ordinary `putText()` calls. So heights belong to `ScrollBody`, and a scrolling Markdown text
is another user of the same.

- **The axis stays in screen rows.** Its content is the sum of the heights. `ScrollAxis`, `ScrollGlide`, the wheel,
  paging, `drawScrollbar()` and `ScrollbarDrag` are untouched, and the thumb is right without a change.
- **`ScrollBody::setRows(std::vector<RowSize>)`** beside `setCount()`, which stays for rows of one cell. `layout()`
  finds the line under the first screen row, and sets the sizes of the rows it has erased. The dialog's loop over
  `drawnRows()` from `firstLine()` stays as it is: both go on counting lines.
- **Plain lines with sizes of their own** ask `scalesText()` first, as the renderer does, if they want one row where
  the display does not scale.
- **A first line that is partly above the view.** `setScrollOffset()` shifts by less than a cell, so a plane also
  needs `setRowCut(int screen_rows)`: `freeze()` leaves out that many screen rows at the top. A run that is cut this
  way has a negative `box_row`, and its marks say what shows. The cut is used when gliding too, so the reach that
  `PlaneScroll` holds needs no rounding to whole lines.
- **Finding a line.** `PlaneScroll::indexAt()` gives a screen row of the content and `ScrollBody` turns it into a
  line. The keys that find a moved row (`PlaneScroll::Key`) count rows; they are for lists, which keep rows of one
  height.

Lists (`Table`, `TreeView`, the palette, `ChoiceDialog`) get no tall rows from this. `Table::setRowHeight()` is one
height for all rows and stays.

### The information dialog scrolls

After that, as a change of its own: the text of `InfoDialog` goes into a `ScrollBody`, under the title that stays.
`InfoModal` passes on the wheel, the scrollbar's drag and the keys (arrows, page, Home, End). The keys have to be
enough by themselves: while a terminal selects text natively it may report no mouse. A text that fits looks as before,
with no scrollbar.

**The order of fallbacks** is then:

| | Until then | Once it scrolls |
|---|---|---|
| 1 | The display does not scale text, or a heading's word is too wide: all headings at normal size | The same |
| 2 | The text fits: headings at their sizes | The same |
| 3 | It does not fit: all headings at normal size | **It scrolls, headings at their sizes** |
| 4 | It still does not fit: it is cut | Gone |

Normal headings for lack of room go, because their reason goes: a cut row could not be read at all, a scrolled one
can. Kept in between, they would make a dialog whose screen is made smaller go from large headings to normal ones and
back to large. `InfoDialog` then passes no `max_rows`, and the parameter of `layout()` goes with it.

## What changes and what does not

| Changes | Stays untouched |
|---|---|
| `Plane.h`, `SurfacePlane`, `SurfaceFreeze.cpp` | `CellGrid`, `Scene`, transactions, `CellBuffer` |
| `TextRun`, `TextMeasure`, `DisplayInfo` (one or two fields or an argument each) | `SceneCompositor`: `frameRun()` copies the new fields as it is |
| `TextRunRasterizer`, `TextRunSheet`, `vulkan/Renderer.cpp`, `win32/Painter`, `win32/TextFormats` | `GlyphSheet`, shaders, swapchains, `RenderWorker`, `FrameRenderer` |
| `DialogSelection.h` | `InputDispatcher`, hit areas, `Widget::localCell()` |
| `Markdown`, `InfoDialog`, `InfoModal` (step 7), `Gallery.cpp` | `ModalDialog`, `Scrim`, semantics, the line prompt |
| `term/Discovery`, `Capabilities`, `FrameEncoder`, `TerminalOutput`, the terminal's `TextMeasure`; new: the division into blocks | `ImageEncoder`, `KittyImages`, `BackdropEmulation`, `PictureSettle` |
| `ScrollBody`, `PlaneScroll` | `ScrollAxis`, `Glide`, `Scrollbar` |
| `gtk/Window.cpp`: one signature | The rest of the GTK backend |

## Work in progress that shares these files

| Work | Shared files | Order |
|---|---|---|
| Proportional runs set by the text provider (branch `claude/text-switch`, [canvas-replacement.md](canvas-replacement.md)) | `TextRunRasterizer`, `text/FreeTypeProvider.cpp` | **That first**, before step 3. The scale multiplies one font size (`sizeOf()`), which that branch moves. Written before, it would be written for canvas and again for the provider |
| The geometry rasteriser (`claude/geometry-raster`) | None | Any |
| The 2D window ([gtk-removal.md](gtk-removal.md)), not built | It will draw `TextRun`s from `TextRunSheet` | It should draw a run's box from `box_rows` from the start, by the same rule as Vulkan, and say `scaled_text` |
| The removal of GTK | `gtk/Window.cpp` | Any |
| Scrolling on the render worker, built for lists ([render-thread.md](render-thread.md)) | `PlaneScroll`, `ScrollBody` | In place. Step 6 builds on it |
| Dialogs that grow (open pull request 295) | `Plane.h`, `SurfacePlane`, `ModalDialog` | Any; small conflicts |
| Scrollbar reports (open pull request 382) | `Scrollbar.h`, `term/Discovery.cpp` | Before step 5 |

## Steps

Each leaves cellui, and the applications that pin it, building and passing. Nothing looks different until step 4, but
for the details dialog of step 1.

| # | Step | Waits for |
|---|---|---|
| 1 | **The details popup becomes a dialog**, in synth, with the cellui it has now. When it is merged, `InfoDialog` loses its popup default in cellui | |
| 2 | **Rows.** `RowSize`, the calls on `Plane`, the mapping in `freeze()`, the caret. Cell text only | |
| 3 | **Runs at a scale.** `TextRun`, `TextMeasure`, `TextRunRasterizer`, `scaled_text`; Vulkan and Win32; copying a selection | 2, `claude/text-switch` |
| 4 | **Markdown and `InfoDialog`**, with the fallbacks, and the gallery. Large headings in the windows; terminals and GTK as today | 3 |
| 5 | **Text sizing in terminals**: detection, blocks, measuring, the encoder | 4 |
| 6 | **Scrolling**: `setRowCut()`, `ScrollBody::setRows()` | 3; 5 for its terminal test |
| 7 | **The information dialog scrolls** | 4, 6 |

## Tests

Written as a person uses the program, through `TestBackend` or the driver, where there is a screen to look at. None
asserts a colour, or repeats the table of sizes.

| What | Where | Step |
|---|---|---|
| The outline's details open as a modal dialog over a scrim; Escape closes it; a preview note held while it opens does not go on sounding | synth's interactive tests | 1 |
| A plane with a tall row beside a normal plane: the normal one is as without it | `TestBackend` | 2 |
| The row after a tall one is directly below it: no row skipped, none covered, also for the last row and one that fits in part | `TestBackend` | 2 |
| Random heights: every screen row belongs to one of the writer's rows, and `rowAt(rowTop(r)) == r` | `SurfacePlaneTests` | 2 |
| A plane without sizes gives the same `CellGrid` as before; `erase()` resets; a change of size alone is committed | `SurfaceCommitTests` | 2 |
| A click and the text cursor below a tall row are on the right row | driver | 2 |
| A tall row on a display that does not scale has its text on one row at normal size, as cells and as a run | `SurfacePlaneTests` | 3 |
| Measured width equals drawn width at each scale: the mask's ink ends within the width, for Latin, kerned and wide text | `TextSheetTests`, `Win32TextTests` | 3 |
| A two-row run is drawn once; partly covered, the rest does not move | Vulkan and Win32 tests | 3 |
| A selection over a large title copies it once | `DialogSelection` tests | 3 |
| Each level is set at another width or height than the next, for the same text | `MarkdownTests` | 4 |
| A heading wraps at its scale, and `screenRows()` counts each of its lines at full height; an empty line follows each block | `MarkdownTests`, with a measure made in the test | 4 |
| On a display that does not scale, the dialog is the same, cell for cell, as before this plan | `InfoDialogTests` | 4 |
| The dialog is as high as its text; one row too few and it has normal headings; fewer still and it is cut; a word too wide gives normal headings | `InfoDialogTests` | 4 |
| The same height on every display that scales, for a text whose lines break alike; on the others, the height with normal headings | `TestBackend` with several `DisplayInfo`s | 4, 5 |
| The dialog against new golden files: large headings, no room, and a display that does not scale. Runs are not cells, so the file lists them with box and scale | `tests/golden/` | 4 |
| Detection: kitty's replies, foot's (widths only), none, an early end, and tmux's | `DiscoveryTests`, startup fixtures recorded anew | 5 |
| Blocks: every text comes back whole from its blocks, for random text with wide and combining characters and changes of pen; each is full but the last of a style; the sum of the cells is the measured width | new, beside `FrameEncoderTests` | 5 |
| The screen after any order of frames is the one a full redraw gives: popups over a heading's first row, second row, left and right half, opened, moved and closed. On **a model of the terminal that follows the protocol's rules for overwriting**, without which the test would pass where kitty fails | `FrameEncoderTests` | 5 |
| A partly covered block is blank; an unchanged heading sends nothing; a heading below a scrim is in what is blurred, as a picture and as cells; one over two backgrounds is written as cells | `FrameEncoderTests`, `TerminalSessionTests` | 5 |
| Without the protocol the output has no `OSC 66`, and its bytes are those of today | `TerminalSessionTests` | 5 |
| Scrolling through a tall row by every offset, also half out of view: a window's layer shows part of it, a terminal an empty row; `firstLine()`, the thumb and a click agree | `ScrollBodyTests`, `SceneReplayTests`, the terminal model | 6 |
| The information dialog scrolls to its last line by keys, wheel and scrollbar, with large headings; one that fits has no scrollbar | `InfoDialogTests`, driver | 7 |

`tests/golden/gallery.txt` is made on a display that does not scale, so it stays as it is.

By hand, in kitty: even spacing at each level in two fonts and sizes, and selecting and copying a heading. Neither the
protocol's text nor this plan proves how the terminal rounds.

## Risks

- **Rounding in the terminal.** A font scaled to 1.5 or 1.2 need not have an advance of that many cells to the pixel.
  The small blocks keep it from adding up; if it still shows, a level gets another fraction.
- **kitty has no synchronized output here** (`Discovery::result()` leaves it out on purpose). Erasing and writing
  blocks is one write, but a heading may flicker while it scrolls. To be looked at in step 5.
- **Widgets that assume `getDim().first` rows** go wrong only if they set a size themselves, as no existing one does.

## Sources

- [The text sizing protocol](https://sw.kovidgoyal.net/kitty/text-sizing-protocol/), for the keys, overwriting,
  erasing and detection
- [kitty](https://github.com/kovidgoyal/kitty), `kitty/screen.c`, for the reply to `CSI ?6n`
- [Ghostty](https://github.com/ghostty-org/ghostty), `src/terminal/stream.zig` and
  `src/terminal/osc/parsers/kitty_text_sizing.zig`
- foot's changelog, read from a mirror of its repository, and
  [WezTerm's](https://github.com/wezterm/wezterm/blob/main/docs/changelog.md)

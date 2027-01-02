# Large text: text boxes of several rows, with a font scale

**Accepted. Ready for review by the agent working on the code; nothing is built until that review is done.** Read at
cellui `5aceb39`. Names of new functions are proposals.

Titles in a larger font, first in the Markdown information dialogs (`InfoDialog`, `InfoModal`), then in scrolling
text.

## What the grid guarantees

1. Every box (a text run, a picture) starts and ends on cell boundaries, in both directions.
2. Every cell has one owner: its own character, or one box. Writing into a box's cell takes that cell from the box;
   the rest of the box stays.
3. Every box can be written as plain cells instead, and that is what a display without the capability shows.

How the design and today's code meet them:

| | Text runs | Pictures, unchanged by this plan |
|---|---|---|
| 1 | Yes. The box is whole rows and columns. What is inside is not on the grid: text has its own advances, and is centred | Yes. A picture takes every cell it reaches, also one it fills in part |
| 2 | Yes in the grid. But the Vulkan and Win32 windows then set the text **anew** in each row and stretch of cells that is left, from its first letter. Step 2 corrects that: what is left shows its part of the text, in place, as the GTK window does already | **In the composed frame only.** In a plane a picture lies over the cells, so a character written into them later does not show, and the picture stays |
| 3 | Yes, `putText()` does it | For a recorded drawing (`Graphics`), which the compositor replays as cells. A plain image shows nothing where there are no pictures; its widget has to draw something else |

"Cell boundaries" are those of the plane the box is in. A window may show a scrolling plane shifted by part of a cell,
with all its boxes.

## Summary

| Question | Answer |
|---|---|
| What is large text? | A text run whose box is several rows high, with a font scale. The writer asks for it by name and gives the rows |
| What changes in the grid? | `TextRun` gets `box_rows` and `font_scale`. A plane's rows stay screen rows, and nothing else about planes changes |
| Who knows of lines? | Who has them: the Markdown renderer and `ScrollBody` add up the heights of their lines |
| Which headings are large? | Levels 1 to 3, in two rows, at 2, 1.5 and 1.2. Levels 4 to 6 have the size of the text and a style each |
| Who draws them large? | The Vulkan and Win32 windows, and a terminal with kitty's text sizing protocol |
| And the other displays? | Terminals without the protocol and the GTK window show levels 1 to 3 at normal size in one row, told apart by style. Levels 4 to 6 have their styles everywhere |
| A change of style within a line? | One run, as today, and measured as one (step 1). In a window nothing snaps to a cell |
| A dialog too large for the screen? | Normal headings first; if it still does not fit, the text is cut, as today. `InfoModal` scrolls instead from step 6 |
| GTK? | Kept as it is, with one changed signature. [Why](#the-gtk-window) |

## What exists today

**Runs.** `SurfacePlane::putRun()` (`src/SurfacePlane.cpp`) writes proportional text, where `proportional_text_` is
set (the windows), as blank cells marked with a `TextRun` (`include/cellui/scene/VisualTypes.h`), whose box is one
row: `box_row`, `box_col`, `box_cols`. Everywhere else it writes cells.

**Composition.** `SceneCompositor` copies the marks that show, and `frameRun()` moves the box of a run into the
frame's coordinates. The box may begin outside the screen.

**Markdown.** `markdown::layout()` (`src/Markdown.cpp`) wraps to a width with a `Measure` and returns
`std::vector<Line>`, a line being a vector of runs. A heading is all bold, and its level is dropped. Blocks are
separated by one empty line.

**The information dialog.** `InfoDialog::show()` (`src/InfoDialog.cpp`) wraps at `width - 4` and writes each line with
one `putEmphasisedText()`. Its height is the number of lines plus four (padding, title, gap, padding), at most
`max_rows`. **Lines past that are not drawn.** `InfoModal::layout()` gives it a width of `min(60, cols)` and the whole
screen's rows, and centres it.

**Scrolling.** `ScrollBody` is what a dialog of scrolling text owns. It takes a number of one-row lines
(`setCount()`). `InfoDialog` does not use it.

## A line of several styles

### Today

**A line is one box holding rich text already, and nothing snaps to a cell.** `InfoDialog` puts the line's text into
one run, whose bold and italic parts are byte ranges (`TextEmphasis`), anywhere, also inside a word.
`TextRunRasterizer::draw()` cuts the text at the ranges and draws each part where the pen stopped after the one before
it. Win32 gives the line to DirectWrite as one layout with the ranges on it.

Measured with `TextRunRasterizer` in cells of 10 x 20 pixels, with this machine's proportional font:

| Text | Part | Begins at pixel | In cells |
|---|---|---|---|
| "A small **bold** word" | "A small " | 2 (the margin) | 0.2 |
| | "**bold**" | 57 | 5.7 |
| | " word" | 88 | 8.8 |
| "un*believ*able" | "un" | 2 | 0.2 |
| | "*believ*" | 20 | 2.0, by chance |
| | "able" | 61 | 6.1 |

At `aada5c5` the same parts began at 52 and 83: the space before a style was lost, and the bold word stood close to
the one before it. `01e1681` corrected that (pull request 385).

What is still wrong is around the run, not in it:

| | Today |
|---|---|
| **A line can break inside a word** | `layout()` makes a word of each part, and may put any word on a new line. "cc*dddd*" becomes "cc" and "*dddd*" on two lines |
| Measuring | By parts, and each has the margin of a whole text added. A line with two changes measures 4 pixels too wide, and wraps early |
| Spaces | Always regular. A heading "Two bold words" is five parts, as its two spaces are not bold |
| Selecting | `ComposedText::piece()` measures with the run's own face, so after a bold part the letters copied are not quite those marked |
| Cutting with an ellipsis | `draw()` measures the same way |
| Shaping | Each part by itself. That is right where the font changes, as no font has a kerning pair with another. Where only the colour changes a pair is lost |

### The change

**A line is measured as it is drawn: whole, with its ranges.** No new kind of run is needed, as `TextRun` carries its
parts.

- `TextMeasure::width()` takes the text, its `TextStyle`, its `TextEmphasis` and the font scale, and
  `Plane::textWidth()` the same. The margin is added once. Today's call for one face stays as the short form.
- The rasteriser and the measure set a line with one function. With `claude/text-switch` it is the provider's
  `shape(text, font, spans)`, which sets a whole line with its parts. It cuts at a change of colour too, and should
  cut only at a change of font and share the glyphs out by part afterwards.
- `layout()` breaks a line only at a space. A word is all its parts up to the next one.
- A space has the style of the words round it where both have the same, and is regular otherwise. A heading is then
  one part, unless it has italics in it.
- `ComposedText::piece()` and the ellipsis use the same measure.

A large heading is the same run at its scale: the parts follow each other in the same way, with each advance as much
larger.

## The design

### Data

```cpp
struct TextRun {
  ...
  int box_row = 0, box_col = 0, box_cols = 0;
  int box_rows = 1;          // the height of the box, 1 or more, with no limit
  double font_scale = 1.0;   // a factor of the normal text size, 1 or more and at most box_rows
};
```

`CellBuffer::Cell::text_run` marks the cells of all its rows, as it marks those of one today. `CellGrid`, the scene
and the transactions do not change, and `frameRun()` copies the new fields as it is.

**The scale is at most the height.** At scale 2 a full block fills two rows exactly. It may be less: the text then has
more room round it.

### Writing one

```cpp
// The cells a text is given: `rows` x `cols` from where it is put. Its font is `font_scale` times the normal size.
struct TextBox {
  int rows = 1, cols = -1;   // -1: to the plane's edge, as putText()
  double font_scale = 1.0;
};
virtual void putText(int y, int x, const TextBox & box, const std::string & text, const TextStyle & style = {}, const TextEmphasis & emphasis = {});
virtual double textWidth(const std::string & text, const TextStyle & style, const TextEmphasis & emphasis = {}, double font_scale = 1.0) const;
bool scalesText(double font_scale) const;   // whether the display draws it: DisplayInfo::max_font_scale
```

- **Only a writer that asks gets a box of several rows**, and it says how many. `putstr()`, `putText()` and
  `putEmphasisedText()` stay as they are.
- The box's cells become blank in the plane's current style, with its background, as a run's do today. A writer that
  wants a background over the whole width of both rows fills both rows.
- `y` may be negative, and the box may end below the plane: what lies in the plane is marked.
- Writing into one of its cells afterwards takes that cell from the box, in any of its rows.
- It calls `touched()`, and gets a line in `tests/SurfaceCommitTests.cpp`.

**Text in the box** is centred vertically, and its alignment and overflow are the style's. A proportional run's font
size is 0.72 of the cell's height, so at scale 2 it takes some 1.7 to 2 rows with ascent and descent.

**As plain cells.** Where `scalesText()` is false for the scale, the same call writes the text at normal size on row
`rows / 2` of the box, and blanks the other rows. That is guarantee 3, and it is one path for every display and every
limit. `textWidth()` follows the same rule, so text is measured as it will be drawn. At scale 1 text is on that row
too, as cells or as a run of one row, whatever the display.

**The font** does not matter: monospace text at a scale above 1 is a run as well, as it does not fit the grid.
`TextFont::MONOSPACE` is there already.

### Any height

A heading may take three rows, and other text may one day take thousands.

- Rows are `int`, and sums of them too. Nothing stores a row count in less.
- `putText()`, the compositor and the renderers go over **the cells of a box that are in the plane or on the screen**,
  never over `box_rows`. A box of 10 000 rows in a dialog of 30 costs 30 rows of marks.
- The windows draw only the parts of the text that show (below), and the terminal only the rows its text is on.
- The position of the text in the box is calculated from `box_row` and `box_rows`, which may lie far outside the
  screen.

**Rotated text** could be added to the box later. Nothing here rules it out, if three things are kept:

- That the scale is at most `box_rows` is checked in one place, `putText()`. For text that runs down it is the columns
  that count.
- Where the text lies in its box is said by what sets it, `TextRunRasterizer`, and no renderer assumes the middle
  rows.
- `textWidth()` is the length along the line.

What would have ruled it out is the first design: a height for a whole row of the plane would have given everything
beside such a text the same height.

### Selecting

`ComposedText` reads a selection row by row. A box of several rows is one line of it: **a press, or the pointer, on
any row of a box counts as on the first of its rows that shows.** The range is then as for a run of one row, the text
is copied once, and the tint marks the same columns in all the rows of the box. In a terminal the terminal selects.

## The displays

| Display | Font scale up to | Beyond it | Limit on the height |
|---|---|---|---|
| Vulkan, Win32 | No limit: what is outside the box or the screen is not drawn | | None |
| Terminal with text sizing | 7, the protocol's largest `s` | Plain cells | None: the blocks are as high as the text, not as the box |
| Terminal without it, GTK | 1 | Plain cells | None |
| Line prompt, no screen | | The source is printed, as today | |

`DisplayInfo` gets `double max_font_scale = 1`. It says both whether the display scales text and how far, and a
backend sets it.

### Windows

Both go row by row today and set the text again in each row and each stretch of marked cells. A box of two rows would
show its text twice.

**The text is laid out once, for its whole box**, and each rectangle of cells that shows gets its part of it. A popup
over a part of it then moves nothing.

| | Now | To change |
|---|---|---|
| Vulkan, `runQuads()` in `src/vulkan/Renderer.cpp` | `slot(run, 1, marked columns)` for each row | The mask of the box is made in tiles of at most 8 rows by 128 columns, counted from the box's corner. Only a tile that shows and has ink in it is drawn and kept. `TextRunSheet`'s key gets the scale, the size of the box and the tile. A heading is one tile, as a run is now |
| Win32, `Painter.cpp` | `drawTextRun()` for each row | One layout at the box's place, drawn with a clip for each rectangle that shows. `TextFormats` has a font size for each scale |

A box of thousands of rows with a line of text in it is one or two tiles. If all of it is ever ink, it is the tiles on
the screen.

One thing changes at normal size: where a part of a run is covered, its text is cut there. Today it is set anew in the
cells that are left. [The risks](#risks) say where that shows.

**Blur needs nothing of its own.** Both windows draw each layer below a scrim with its runs and then blur those
pixels, so a heading is blurred at its scale.

### The GTK window

**It is kept, not deleted, and does not scale text.** It lays a run out for its whole box already and clips it to the
cells that show, which is what step 2 gives the other two windows. It leaves `max_font_scale` at 1, so no box of
several rows reaches it. `Window.cpp` changes in one place: the signature of its `TextMeasure`, which ignores the
scale and measures by parts, as now.

Deleting it is more work than that: until the 2D renderer exists, a Linux machine where Vulkan does not open would
have no window, and the tests and CI jobs that use GTK would have to go or move first
([gtk-removal.md](gtk-removal.md)).

### Terminals with text sizing

[The protocol](https://sw.kovidgoyal.net/kitty/text-sizing-protocol/) draws text in blocks: `OSC 66 ;
s=…:w=…:n=…:d=…:v=… ; text ST`. A block is `s` rows high and `s × w` cells wide, and `n/d`, below 1, is a factor on
top of `s`. The pen's colours, weight and slant apply.

| Terminal | Scales text |
|---|---|
| kitty 0.40 and later | Yes; parts of a block from 1.0.0, which is not released yet |
| Ghostty (sources, main branch) | No: parsed, then logged as unimplemented |
| foot (changelog) | No: only `w` |
| WezTerm (changelog) | Not mentioned |
| others | Not verified; detection decides |

#### Detection

`Discovery::queries()` asks, where not `preIdentified()` and not on the Linux console, before its sentinel:

    CR  CSI ?6n   OSC 66;w=2;<space> ST  CSI ?6n   OSC 66;s=2;<space> ST  CSI ?6n   OSC 66;w=2:c=1;<space> ST  CSI ?6n

The cursor's column moves by two after the first block where widths are supported, and by two again after the second
where scales are. **Only both count**: foot moves once. After the third it moves by one where the terminal can draw
[part of a block](#what-the-frame-encoder-does), and by two or not at all elsewhere; the protocol gives this query for
it. `ingest()` keeps the columns of these four replies, which it does not look at today; they are told from the reply
to the `CSI ?6n` that starts the queries by their order. Fewer than the first four replies mean no support. kitty
answers the `?` form (`report_device_status()` in its `screen.c`). The queries go to the alternate screen, which the
first frame clears, so a terminal that prints them leaves nothing. tmux does not pass the protocol on, and its cursor
does not move. `max_font_scale` is the result, 7 or 1, and whether parts can be drawn is known in `term/` alone;
`CELLUI_TEXT_SIZING=0` turns it off, as `CELLUI_PIXELS` does for pictures.

#### Dividing text into blocks

**To everything above `term/` a heading is one text run.** Blocks are only how the encoder sends it. It cannot go out
in one piece: the protocol needs the width of fractional text in whole cells (`w`), and `w` is at most 7.

`s` is **the smallest whole number that is not below the scale and is odd or even as the box's height is**, so that a
block can stand in the middle of the box. (At scales above 6 there may be none up to 7; the text then stands half a
row off.) `n/d` is scale / `s`, left out when it is 1. The run is sent in the smallest blocks that come out even: as
many characters as fill a whole number of `s` cells.

| Level | Rows, scale | Sent as | A block |
|---|---|---|---|
| 1 | 2, 2 | `s=2` | 1 character in 2 cells |
| 2 | 2, 1.5 | `s=2:n=3:d=4:w=3:v=2` | 4 in 6 |
| 3 | 2, 1.2 | `s=2:n=3:d=5:w=3:v=2` | 5 in 6 |

- **The smallest**, because the terminal rounds its font's size and advance to pixels: an error starts again at each
  block, and a popup's edge takes out less text.
- At a whole scale, ASCII goes out in one sequence without `w`; any other character has its own `w`, so that the
  terminal need not agree with us about its width.
- A block holds whole clusters (`utf8::clusters()`). A double-width character counts as two and is never split.
- Another scale gets the nearest fraction with `d` up to 15, and the same rule.
- Control characters are taken out of the text, which has to be free of them.

#### A change of style in a block

A block has one pen, so it ends where the style changes, and the next begins on a cell that a block can begin on.
**That leaves a gap**, depending on how many characters the last block has:

| | Characters in the last block | Gap in cells | With parts of blocks |
|---|---|---|---|
| Level 1 | Any | None | None |
| Level 2 | 1, 2, 3, 4 | 0.5, 1, 1.5, none | 0.5, none, 0.5, none |
| Level 3 | 1, 2, 3, 4, 5 | 0.8, 1.6, 0.4, 1.2, none | 0.8, 0.6, 0.4, 0.2, none |

- **What a person sees.** At a space, a wide one: up to 3 cells in place of 1.5 at level 2, and 2.8 in place of 1.2 at
  level 3. Inside a word, a hole of up to one and a third letters.
- **It is rare.** A heading is all bold, its spaces too from step 1 on, so only italics in it change the pen.
- **Parts make it less than a cell.** A block's `w` is then cut to the cells that have text, with the key `c`, and the
  next may begin on any cell. Nothing else avoids it: a pen belongs to a block, and a block to whole cells.
- It is part of the run's width, so nothing overlaps or wraps wrongly.

#### Measuring

The width is a number of cells: the sum of its blocks, gaps included. **One function divides text into blocks, and
both the terminal's `TextMeasure` and the encoder use it.** The run's alignment and its ellipsis work on the same
blocks. At scale 1 it is the cells' width, as today.

#### What the frame encoder does

Nobody writes over half a heading on purpose, but it happens: the composed frame has whatever planes lie over it, and
a menu or a tooltip can begin at a heading's second row. That has to look as it does in a window, where the popup is
on top and the rest of the heading shows. Three rules of the protocol are in the way of a diff cell by cell:

- **Ordinary text written to a block's lower rows does not replace it.** The terminal moves the text to the right,
  past the block.
- **Ordinary text written to its first row removes all of it**, the part beside the popup too.
- **A heading that goes away can leave nothing to write.** In the frame its cells hold no characters, only the run's
  mark. Blank cells after it look unchanged, and the old heading would stay on the screen.

Therefore `encode()` is also given the frame's runs, keeps what it last sent of them, and does this:

1. It finds the blocks of every run with a scale, each with its place, text, pen and **the cells of it that show**: on
   the screen and marked with its run. The rows of a box above and below its blocks are blank cells.
2. A block of the last frame that is not there as it was, or does not show the same cells, is erased with `CSI n X`
   (ECH), which removes it whichever row it is written to; of a block drawn in parts, each part. Its cells count as
   unknown.
3. It writes the cells, as today. What lay over or under an erased block is written here, in its right place.
4. It writes the new and changed blocks: one that shows entirely as it is, **one that shows in part by its part**.

An unchanged block is no bytes. Clearing the screen forgets the blocks with the cells.

**Parts.** From kitty 1.0.0 a block can be drawn in part, with the keys `x`, `y`, `c` and `r`, exactly at the cursor.
The encoder sends one for each row of a block that shows, or two where a popup lies in the middle. **A terminal
without them cannot show part of a block at all.** There the cells that are left of it are blank in their own
background.

| | With parts | Without (kitty 0.40 to 0.51) |
|---|---|---|
| A popup over a heading's second row | On top; the first row shows above it | On top; the blocks it touches are blank above it |
| A popup over the middle of a heading | On top; the rest shows up to its edge | On top; up to five cells blank beside it |
| A heading half scrolled out | Its visible half | An empty row |
| The popup closes | The blocks are whole again | The same |

Such a rest is not written at normal size instead: a heading would show two sizes at once, and would change size when
something passes over it.

A run whose cells do not share one background is written as cells at normal size, on the box's text row: a block has
only one background.

`TerminalOutput` hands on `FrameInfo::text_runs`, and keeps them in `Held` and for frames held back while pictures
settle.

#### What is blurred behind a dialog

**A heading behind a dialog is blurred at the size it is shown.** `BackdropEmulation` draws what is below a scrim from
the cells alone, and the cells of a run hold no characters, so today's code would leave the heading out. `apply()` is
given the runs, and each of its ways needs them:

| | What changes |
|---|---|
| The blur is a picture (kitty has pictures) | `CellRasterizer::render()` also gets the runs, and draws each at its scale and height in the font it draws cells with, the characters spaced as the blocks are |
| The blur is colours of cells | `BackdropSource` takes the ink of the scaled characters that lie over a cell, where it now takes that of the cell's own character |
| Dimmed only, no blur | The text stays readable, so the heading stays a block, in dimmed colours |

A tile's fingerprint includes the runs in it, so a changed heading is drawn again. Where the blur replaces cells,
their run marks go, and with them the blocks: the sharp heading is removed in the frame that shows the blur, and comes
back when the dialog closes.

## Markdown and the information dialog

### The six levels

| Level | Rows, scale | Style at that size | Style at normal size |
|---|---|---|---|
| 1 | 2, 2 | Bold | **Bold, underlined, accent colour** |
| 2 | 2, 1.5 | Bold | **Bold, underlined** |
| 3 | 2, 1.2 | Bold | **Bold** |
| 4 | 1, 1 | **Underlined, normal weight** | The same |
| 5 | 1, 1 | **Italics, normal weight** | The same |
| 6 | 1, 1 | **Italics, muted colour, normal weight** | The same |

**The order is weight first, then decoration.** At normal size levels 1 to 3 are bold and levels 4 to 6 are not, and
within each three the decoration becomes less. None of 4 to 6 is bold, so each differs from a bold word in a
paragraph.

**Without colour** two pairs look alike: 1 and 2 at normal size, and 5 and 6, whose only difference is the muted
colour (`Theme::text_secondary`). A terminal without italics shows 5 as plain text and 6 as muted; one without
underline shows 4 as plain text, and 1 and 2 as bold. Each is still on a line of its own.

Italics inside levels 5 and 6 are upright, as a book sets them. Bold inside levels 4 to 6 is bold. Capitals were
considered and left out: they change what is copied, and not every letter has one.

**Levels 1 to 3 at normal size** are told apart at no cost in rows. Level 3 looks like bold text, on a line of its
own, as every heading does today. The styles belong to the normal size, whatever the reason for it: a display that
does not scale text, or a dialog without room on one that does.

**Underline is free for this.** The renderer knows no links: `parse()` takes headings, bold, italics and escapes, and
`[text](address)` is shown as it is written. Nothing else in it is underlined. If links come and are underlined, as is
usual, they need the accent colour too, and level 4 another style, as a link alone on its line would look like it without colour.

The renderer says what a style is by role (accent, muted), and who draws it takes the theme's colour. `Line` therefore
gets `underline` and `role` beside its runs.

**The empty line after a block stays one row, after every heading too.**

### Layout

```cpp
struct Line {
  std::vector<Run> runs;
  int rows = 1;
  double font_scale = 1.0;
  bool underline = false;
  Role role = Role::TEXT;    // or ACCENT, MUTED
};

// Wrapped to `width` cells as `plane`'s display sets it. Levels 1 to 3 have their size, or normal size where the display does not
// scale text, and where the lines would take more than `max_rows` screen rows.
std::vector<Line> layout(const Document &, int width, const Plane & plane, int max_rows = kNoLimit);
int screenRows(const std::vector<Line> &);     // the sum of the heights
```

**The sizes are the renderer's, as bold is.** No caller passes any, `InfoDialog` included. The function that does the
work takes the table of sizes and a `Measure`; it is internal (a private header, for the renderer and its tests), and
today's public `layout()` with a `Measure` goes. A heading wraps at its own scale, and each wrapped line of it has the
heading's rows.

The renderer lays out with every size 1/1, by the same function, when:

- the display does not scale text;
- the lines take more than `max_rows`;
- a word of a heading is wider than `width` at its scale. Words are not broken, so it would be cut; at scale 2 that is
  a word of more than 28 characters in the widest dialog.

All headings change together, so that one text never shows a level in two sizes.

### The dialog

`InfoDialog::show()` passes the rows it has, `max_rows - 4`, and is as high as `screenRows() + 4`. If that is still
too much it is `max_rows` high and the text is cut, as today. It writes each line with `putText()` at **the sum of the
heights before it**. Its width, its centring and the layout on a new screen size are untouched. **Its own title stays
at normal size.**

The gallery's Markdown section does the same in the page it has.

### Where the box is used

A **popup** opens when the pointer rests on something, and does not take the keyboard. A **dialog** is opened on
purpose and takes the input until it is closed. **Every use of `InfoDialog` is a dialog**, but for the gallery's
sample. cellui's popup by this definition is `Tooltip`.

| Use | Opened by | Keys while it is open | Closed by |
|---|---|---|---|
| `InfoModal`: `Application::showMessage()`, synth's "About" and "Clip sample details", and the about boxes of other applications | A command, a menu item or a button | All go to it. What had the focus keeps it, gets nothing, and has the keys again afterwards | Escape, Enter, `q`, C-g |
| synth's "Details" (`OutlineView::renderInfoPopup()`) | The command `outline-info`: `?` in the outline, its "Info" button, its context menu or the command palette. Never the pointer resting | All go to the outline, which drops them but for those that close it. Two are let through: a redraw and the release of a key, which ends a held preview note. The outline keeps the focus | `?`, Escape, C-g, a click anywhere, leaving the live view or hiding the outline |
| The gallery's sample | Nothing: it is drawn in the page | It takes none | |

Each is in the middle of the screen, and follows neither the pointer nor a widget. "Details" shows the row under the
outline's cursor, and the keys that move the cursor do not reach it meanwhile.

**Nothing changes in the "Details" box**, its names and its comments included. Its level-1 heading becomes large, as
the renderer does that.

## Scrolling

A dialog of plain lines in a `ScrollBody` is the first user; a scrolling Markdown text is another.

- **The axis stays in screen rows.** Its content is the sum of the heights. `ScrollAxis`, `PlaneScroll`, the wheel,
  paging and the scrollbar are untouched, and the thumb is right without a change.
- **`ScrollBody::setHeights(std::vector<int>)`** beside `setCount()`, which stays for lines of one row. It keeps the
  sums, and finds a line by halving, so a long text costs nothing per frame.
- After `layout()`, `firstLine()` is the line on the first row drawn and `lineCount()` how many to draw.
  **`rowOf(line)` is where to write it**, which is negative for a first line that is partly above the view. That one
  is an ordinary box that begins above the plane and is clipped.
- A line that gets its text as plain cells shows it on the row `rows / 2`, if that one is in view.

Lists (`Table`, `TreeView`, the palette, `ChoiceDialog`) keep rows of one height.

### The information dialog scrolls

After that, as a change of its own: `InfoModal` puts the text in a `ScrollBody`, under the title that stays, and gives
it the wheel, the scrollbar's drag and the keys (arrows, page, Home, End). The keys have to be enough by themselves:
while a terminal selects text natively it may report no mouse. A text that fits looks as before, with no scrollbar.

An owner that uses `InfoDialog` without `InfoModal` passes it no input, and its text is cut as before.

As built: while the display selects text itself, a press on the scrollbar is the dialog's
(`ModalDialog::pointerControl()`); a terminal then reports no mouse, so there it is the keys.

**The order of fallbacks** is then:

| | `InfoDialog`, and `InfoModal` until then | `InfoModal`, once it scrolls |
|---|---|---|
| 1 | The display does not scale text, or a heading's word is too wide: all headings at normal size, with the styles for it | The same |
| 2 | The text fits: headings at their sizes | The same |
| 3 | It does not fit: all headings at normal size | **It scrolls, headings at their sizes** |
| 4 | It still does not fit: it is cut | Gone |

Normal headings for lack of room go there, because their reason goes: a cut row could not be read at all, a scrolled
one can. Kept in between, they would make a dialog whose screen is made smaller go from large headings to normal ones
and back to large.

## What changes and what does not

| Changes | Stays untouched |
|---|---|
| `Plane.h`, `SurfacePlane`: one call and one measure | `SurfaceFreeze.cpp`, `CellGrid`, `Scene`, transactions, `CellBuffer`, `SceneCompositor` |
| `TextRun`, `TextMeasure`, `DisplayInfo` (one or two fields or arguments each) | `InputDispatcher`, hit areas, `Widget::localCell()`, the text cursor |
| `TextRunRasterizer`, `TextRunSheet`, `vulkan/Renderer.cpp`, `win32/Painter`, `win32/TextFormats` | `GlyphSheet`, shaders, swapchains, `RenderWorker`, `FrameRenderer` |
| `DialogSelection.h` | `ModalDialog`, `Scrim`, semantics, the line prompt |
| `Markdown`, `InfoDialog`, `InfoModal` (step 6), `Gallery.cpp` | `Table`, `TreeView`, `ChoiceDialog` |
| `term/Discovery`, `Capabilities`, `FrameEncoder`, `TerminalOutput`, the terminal's `TextMeasure`, `BackdropEmulation`, `CellRasterizer`; new: the division into blocks | `ImageEncoder`, `KittyImages`, `PictureSettle` |
| `ScrollBody` | `PlaneScroll`, `ScrollAxis`, `Glide`, `Scrollbar` |
| `gtk/Window.cpp`: one signature | The rest of the GTK backend |

## Work in progress that shares these files

| Work | Shared files | Order |
|---|---|---|
| Proportional runs set by the text provider (branch `claude/text-switch`, [canvas-replacement.md](canvas-replacement.md)) | `TextRunRasterizer`, `text/FreeTypeProvider.cpp` | **That first**, before the rasteriser's part of step 1 and before step 2. It sets a whole line with its parts, and it moves the font size that the scale multiplies. It was made before pull request 385 and has to take that in |
| The 2D window ([gtk-removal.md](gtk-removal.md)), not built | It will draw `TextRun`s from `TextRunSheet` | It should draw the tiles of a box from the start, as Vulkan does, and set `max_font_scale` |
| The removal of GTK | `gtk/Window.cpp` | Any |
| Dialogs that grow (pull request 295) | `Plane.h`, `SurfacePlane` | Any; small conflicts |

## Steps

Each leaves cellui, and the applications that pin it, building and passing.

| # | Step | What a person sees | Waits for |
|---|---|---|---|
| 1 | **A line measured whole**: `TextMeasure` with ranges, breaking only at spaces, the style of spaces, the selection, the ellipsis | No line breaks inside a word | `claude/text-switch` for the rasteriser's part |
| 2 | **Boxes of several rows**: `TextRun`, `TextBox`, `max_font_scale`, plain cells; Vulkan and Win32 by parts of the box; the selection; the gallery's runs as a golden file | Covered text stays in place ([risks](#risks)) | 1 |
| 3 | **Markdown and `InfoDialog`**: sizes for levels 1 to 3, the styles of all six, the fallbacks, the gallery | Large headings in the windows; six different levels everywhere | 2 |
| 4 | **Text sizing in terminals**: first [the trial in kitty](#the-trial-in-kitty), then detection, blocks, measuring, the encoder, the blurred backdrop | Large headings in kitty | 3 |
| 5 | **Scrolling**: `ScrollBody::setHeights()` | Nothing by itself | 2; 4 for its terminal test |
| 6 | **The information dialog scrolls** | Long texts can be read to the end | 3, 5 |

### The trial in kitty

**Nothing of step 4 has been tried in a running kitty**: what this plan says of it was read in its documentation and
source. The trial is the first part of the step and is done before the encoder is built. It needs nothing of the steps
before it, so it can be done earlier.

It is a small probe in `tools/`, which writes the sequences by hand and prints the replies. It is run in a released
kitty (0.40 or later), and for parts of blocks in one built from its main branch until 1.0.0 is out. What was seen,
with the version and the fonts, is written into this plan.

| Tried | What must be seen | What would change the design |
|---|---|---|
| **The detection queries**, in the alternate screen, and the replies | Four replies to `CSI ?6n`, in order. The column moves by 2 after `w=2` and by 2 more after `s=2`. After `w=2:c=1` it moves by 1 with parts and by 2 or 0 without. Nothing is left after the first clear | Another movement: other numbers to look for. No movement or no reply: support is taken from the terminal's name and version |
| **Even spacing** at each of the three levels, in two fonts and two sizes, on lines of narrow, wide and mixed letters | No seam where one block ends and the next begins: the gap between two letters there is at most a pixel from the same pair inside a block. The text is as wide as its cells, and no letter is cut at the top or bottom | A seam: blocks twice as long where `w` allows it, or another fraction for that level. If no fraction is even, the level gets scale 2 or stays at normal size in terminals |
| **Writing over a block's first row**, one cell of it | The whole block goes, its other cells become blank, and the new character stands where it was written | Only the cell goes, and the rest of the block stays: covered blocks need not be erased or sent in parts |
| **Writing over a lower row**, one cell of it | The block stays, and the character lands to the right of it | The character lands in its place and the block goes: the erasing first is not needed for what is covered, only for what goes away |
| **Erasing with ECH** (`CSI n X`), from the first row, from a lower row, and over only some of the columns | The whole block goes each time, nothing else changes, and what is written there next stands in its place | It works from the first row only: the erase is always sent there. It does not work: blanks are written over the first row instead. Neither works: the rows are cleared and sent again |
| **A block over two backgrounds**: cells of two colours, then a block across them | The block's own background fills all its cells, the empty part beside its text too | It leaves some cells as they were: they are painted before it. It keeps each cell's own background: such a heading can stay a block, and is not written as cells |
| **Parts of a block**, where there are any: each row, and each half | The part stands at the cursor, lined up to the pixel with the whole block | A shift: parts are used for rows only, or not at all, and the blocks stay blank where they are covered |
| **Replacing ten headings** sixty times a second, as scrolling does | No flicker | Flicker: synchronized output is used for these frames, which `Discovery::result()` leaves out for kitty today |

#### What was seen

kitty 0.45.0 (Ubuntu 26.04) on Xvfb, at 9 to 14 points, with DejaVu Sans Mono and Liberation Mono, by
`tools/text_sizing_probe.py`.

| Tried | Seen |
|---|---|
| Detection | Four replies at columns 1, 3, 5, 5: widths and scales, no parts |
| Even spacing | Level 1 even at every size. Level 2 uneven but at 10 and 13 points (11 / 9 pixels up to 14 / 18 between the same letters), level 3 but at 12 (9 / 6 up to 14 / 10): seams of up to 4 pixels |
| Writing over a block's first row | Only the block under the written cell goes (ASCII without `w` is a block a character), and the character lands where written |
| Writing over a lower row | The block stays, and the character lands past the adjacent blocks |
| ECH | Removes each block it touches, from the first row and from a lower one; text written there then stands in place |
| Two backgrounds | The block's own background fills all its cells |
| Parts | None in 0.45.0; not tried |
| Flicker | Not judged: screenshots cannot show it |

**What was built differs from the design above** in these:

- Terminals draw only level 1 large, at scale 2, and no fraction: `DisplayInfo::whole_font_scales`. No gaps arise.
- A block is one cluster, whose place, pen and erasing are its own.
- Parts are not sent, as there is no released kitty or published specification to build them against.
- A run is written as cells when the cells of one *block* differ in background, not those of the run.

If the blocks cannot be made even, or cannot be replaced cleanly, the step stops there: kitty keeps the headings at
normal size with their styles, and steps 5 and 6 go on without it.

## Tests

Written as a person uses the program, through `TestBackend` or the driver, where there is a screen to look at. None
asserts a colour, or repeats the table of sizes.

| What | Where | Step |
|---|---|---|
| A word with a change of style in it is never broken, at any width | `MarkdownTests` | 1 |
| A line's width is where its last part ends when drawn, for random places of bold and italics, also inside words; the margin is in it once | `TextSheetTests`, `Win32TextTests` | 1 |
| A part begins where the one before it ends, not at a cell | `TextSheetTests` | 1 |
| Selecting letters after a bold part copies those letters | `DialogSelection` tests | 1 |
| The guarantees, for random boxes and writes, heights from 1 to 5 and far beyond the plane: each cell has one owner; a write takes one cell and leaves the rest; no cell outside the box changes | `SurfacePlaneTests` | 2 |
| The same box on a display that does not scale, and one beyond a display's limit: plain cells on one row, the rest blank | `SurfacePlaneTests`, `TestBackend` | 2 |
| **A box three rows high**, and one of 10 000 rows begun above the screen and ended below it: each shows its text once, in the right place, or none where it is out of view | `SurfacePlaneTests`, Vulkan and Win32 tests, `FrameEncoderTests` (step 4) | 2, 4 |
| **The cost of a tall box**: the cells marked and the tiles made are as many for 10 000 rows as for a box as high as the screen | `SurfacePlaneTests`, `TextSheetTests` | 2 |
| A box partly covered, also in its middle: the rest does not move, and the text is not set twice | Vulkan and Win32 tests | 2 |
| **The gallery's runs against a new golden file**: the page composed as a window gets it, each run with its box and the cells of it that show. New samples in the page have text covered at its end, covered in its middle and cut by an edge | `GalleryTests`, `tests/golden/` | 2 |
| A selection over a large title, begun on either row, copies it once | `DialogSelection` tests | 2 |
| A new box of another size or scale is committed | `SurfaceCommitTests` | 2 |
| Each level differs from the next, by size, weight, slant, underline or role of colour, at its own size and at normal size. With the colour left out the same holds but for two pairs: levels 1 and 2 at normal size, and levels 5 and 6. Levels 4 to 6 differ from bold text too | `MarkdownTests` | 3 |
| A heading wraps at its scale, and `screenRows()` counts each of its lines at full height; an empty line follows each block | `MarkdownTests`, with a measure made in the test | 3 |
| On a display that does not scale, a text with levels 1 to 3 has the same characters in the same cells as before; only their style differs | `InfoDialogTests` | 3 |
| The dialog is as high as its text; one row too few and it has normal headings; fewer still and it is cut; a word too wide gives normal headings | `InfoDialogTests` | 3 |
| The dialog against new golden files: large headings, no room, and a display that does not scale. Runs are not cells, so the file lists them with box and scale | `tests/golden/` | 3 |
| Detection: kitty's replies with parts and without, foot's (widths only), none, an early end, and tmux's | `DiscoveryTests`, startup fixtures recorded anew | 4 |
| Blocks: every text comes back whole from its blocks, for random text with wide and combining characters, changes of pen, heights and scales; the sum of the cells is the measured width; a gap is never larger than the table says | new, beside `FrameEncoderTests` | 4 |
| The screen after any order of frames is the one a full redraw gives: popups over each row and each half of a heading, opened, moved and closed. On **a model of the terminal that follows the protocol's rules for overwriting**, with parts and without, without which the test would pass where kitty fails | `FrameEncoderTests` | 4 |
| A partly covered block shows its uncovered cells, and is blank where the terminal draws no parts; an unchanged heading sends nothing; one over two backgrounds is written as cells | `FrameEncoderTests`, `TerminalSessionTests` | 4 |
| Behind a dialog a heading is in the blur, over the rows and columns it is shown in, as a picture and as colours of cells; no block is left sharp; it comes back when the dialog closes | backdrop tests, `TerminalSessionTests` | 4 |
| Without the protocol the output has no `OSC 66` | `TerminalSessionTests` | 4 |
| Scrolling through lines of 1, 2, 3 and 200 rows by every offset: what shows is the same cut from the whole text; the thumb and a click agree | `ScrollBodyTests`, `SceneReplayTests`, the terminal model | 5 |
| The information dialog scrolls to its last line by keys, wheel and scrollbar, with large headings; one that fits has no scrollbar; `InfoDialog` alone still cuts | `InfoDialogTests`, driver | 6 |

By hand, in kitty, after step 4: the dialog with a heading of each level, one with a word in italics, a menu over a
heading, and selecting and copying a heading.

## Considered and rejected

- **A height for a row of the plane** (the first design here). The writer's rows were then not screen rows, so the
  plane had to map the text cursor, pictures, child planes and scrolling, or forbid them.
- A run whose box covers rows its writer does not know of; a row span; a second row that is skipped; a scaled layer
  over the plane. In each a writer has to keep clear of cells that nothing told it of. Here it gives the rows itself.
- **A heading drawn as a picture in a terminal**: it would be in another font than the rest of the screen, and could
  not be selected or copied. Text in the pictures a terminal shows today stays: what is behind a dialog, and the
  labels of scopes, charts, dials and polar pads.

## Risks

- **Rounding in the terminal.** A font scaled to 1.5 or 1.2 need not have an advance of that many cells to the pixel.
  The small blocks keep it from adding up, and [the trial](#the-trial-in-kitty) shows whether that is enough.
- **kitty has no synchronized output here** (`Discovery::result()` leaves it out on purpose). Replacing blocks is one
  write, but a heading may flicker while it scrolls. The trial looks at it.
- **Covered text looks different at normal size too** (step 2, the Vulkan and Win32 windows). Today the text is set
  anew in each stretch of cells that is left: it begins again at its first letter there, or gets its ellipsis or its
  alignment in the smaller space. Afterwards it is cut, and does not move. Text that is set from the left, has no
  ellipsis and is covered at its end looks the same either way. What could change:

| Where | Today | After step 2 |
|---|---|---|
| Any text beside a menu, a tooltip, a dialog or something dragged that covers a part of it | Ends in an ellipsis before it; begins again from its first letter after it | The part that is not covered, in place |
| Text whose box goes past the edge of the screen or of the plane that shows it: the last column of a grid or a table wider than its view, a `TreeView` scrolled sideways | Fitted into the cells that show | Cut at the edge |
| A widget that writes over the end of its own text. In cellui: `ChartModal` with no values, whose status stands between two dates, and `Dial` while text is being composed | The same as afterwards, as the dates fit and the dial's text has no ellipsis | The same, unless a date is longer than a third of the chart |

  `ChartModal` is the only widget that showed when cellui's tests were run with proportional text on and every run that
  lost cells in its own plane was listed; `Dial` was found by reading. A program's own widgets are not in that list. One
  that puts something over the end of a longer title should give the title only the cells it really has.

  **The gallery's golden file cannot show any of this as it is.** `gallery.txt` is the page in plain cells, where
  there are no runs, and no run in the page is covered. Step 2 therefore adds the golden file of runs and the samples
  named under [Tests](#tests), and is checked against both files. The file lists cells, not pixels, so the picture of
  the page that the Vulkan test can write (`vulkan_backend_shows_the_gallery_page_...`) is compared before and after
  the step too: only the new samples may differ.

## Sources

- [The text sizing protocol](https://sw.kovidgoyal.net/kitty/text-sizing-protocol/), for the keys, overwriting,
  erasing, parts and detection; its source on the main branch
- [kitty](https://github.com/kovidgoyal/kitty), `kitty/screen.c`, for the reply to `CSI ?6n`, and what ECH and writing
  over a block do
- [Ghostty](https://github.com/ghostty-org/ghostty), `src/terminal/stream.zig` and
  `src/terminal/osc/parsers/kitty_text_sizing.zig`
- foot's changelog, read from a mirror of its repository, and
  [WezTerm's](https://github.com/wezterm/wezterm/blob/main/docs/changelog.md)

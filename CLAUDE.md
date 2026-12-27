# cellui — the UI toolkit

cellui is the UI toolkit of [synth](https://github.com/rekola/synth), which
fetches it at a pinned commit (bump that pin when cellui changes). It builds
and tests alone (`cmake -B build && ctest --test-dir build`). It knows nothing
of the application: a ctest (`cellui_includes_nothing_from_src`) fails on any
include that leaves the repository. Headers are `cellui/X.h`, in `namespace
cellui`. Tests in `tests/` use a copy of the tiny test framework. cellui owns
the Unicode (utf8proc, installed or fetched at a pinned release; it keeps
flags and emoji ZWJ sequences whole)
and canvas dependencies. macOS needs 26.0 or newer (libc++'s floating-point
`std::from_chars`).

Tests, the gallery and the tools build only when cellui is the top-level
project, or with `-DCELLUI_BUILD_TESTS=ON`: an application that fetches cellui
builds just the library, since every cellui change is tested in cellui's own CI.

What the app adds on top is in synth's `src/ui/CLAUDE.md`; the app's `UIElement`
extends `Widget` with the event handler and the controller, and `Plane`
carries the app's object as an opaque `getAppContext()`.

## Leaves

- `Color`: linear Rec.2020 light as floats, 1.0 = SDR white, never negative,
  above 1 is HDR. Built from `#rgb`/`#rrggbb`, `oklch()`,
  `color(srgb|srgb-linear|display-p3|rec2020 ...)`, HSL or linear values; an
  sRGB-only backend takes `toSrgb8()` (gamut-mapped; light past white is scaled to
  fit and washes toward white the more there is). A colour inside sRGB and at or
  under white is encoded through the tables here; anything else is canvas'
  `linearRec2020ToSrgb()` (chroma reduced at constant OKLab lightness and hue, then
  Khronos PBR Neutral's compression and desaturation started at 1 so display white
  stays white), the mapping an 8-bit canvas surface applies to a colour given in
  linear Rec.2020 (`setInputColorSpace`), so cells and pictures agree. `ToneMap.h`'s
  `neutralToneMap()` is the general form of that tone map. `mix()`
  is in linear light (the compositor, `bg_blend`, backdrops); `blend()` is a
  widget's tween in encoded sRGB, where the theme was tuned.
- Numbers from text are `std::from_chars`, never the locale (a window toolkit
  sets it, and a decimal comma reads "0.7" as 0); libc++ has it from macOS 26.0.
  Never `strtof`/`atof`/`istringstream`. A `Table` never reads a number from a
  cell's text: a model gives `number()`.
- `utf8` (grapheme-aware width, truncation, padding), `markdown` (the info
  dialogs' tiny subset), `Digit.h`, `Signal.h` (`Signal<Args...>` + RAII
  `Connection`: point-to-point, synchronous on the UI thread, tolerant of
  handlers that disconnect, connect, re-emit or destroy the owner
  mid-emission).
- Input: `Input.h` (key id, modifiers, position, press/release kind;
  `Key::Up` etc.), key stroke packing and `KeyStroke::parse()`/`describe()`,
  `Keymap` (`bindingFor()`: the simplest binding as a person reads it; `allBoundIn({&a, &b})` checks every bound name is in one of several registries, a program's and the application's),
  `CommandRegistry` (with descriptions), `KeymapProfile`. `EscapeCoalescer.h`/`KeyReader` fold a bare ESC followed
  by a character key, Enter or Backspace into one Meta event (an arrow or function key after an ESC is itself; Emacs's ESC-as-Meta, the coalescer itself with no
  timing window) and know when the "ESC-" indicator is due. `KeyReader` gives the
  wait a deadline (`setEscapeDeadline()`, 1 s by default, 0 waits for ever): an ESC
  nothing followed in time is a lone ESC and the next key an ordinary one. A widget
  that `wantsBareEscape()` gets the ESC at once and `bareEscapeBecameMeta()` if a key
  folds into it after all, to undo what it did, or `bareEscapeStood()` when it stood alone (the deadline, or a key that is no Meta key), which is
  when to say what the "ESC-" echo would have covered (`Application::clearEscapeEcho()` first). Where the display reports releases (kitty) the ESC may be held while
  the key is pressed: that key is Meta, the deadline counts from the ESC's release, and
  `takeEscapeOnRelease` lets a widget have the take wait for the release too.
- Theme (`Theme`, `StyleProvider`), `Plane`, `Widget` (`Widget.h`: the plane,
  drawing, keymap and prefix-key dispatch; `swapPlane(other, owned)` lets the helpers draw on a plane of its own, which becomes the widget's hit area unless `owned` is false),
  `UIMenu` (menus, `PopupMenu` and `MenuBar`: the wheel never moves the highlight by itself; one taller than its room scrolls, one that fits ignores it), `Viewport.h`, `Scrollbar.h` (`drawScrollbar()` and `scrollbarThumb()`: the one scrollbar `Table`,
  `ChoiceDialog` and `CommandPalette` share, `ChoiceList::thumb()` its geometry), the generic widgets (`ChoiceList`/`ChoiceDialog`,
  `InlineEditor`, `Spinner` (`Spinner.h`: the one spinner, a wheel of ivory, ebony on a light theme, over a number in a range or a list of names; made in a WIDE form (double arrows, neighbours dimmed either side, a slide) or a COMPACT one (a one-cell arrow each side of the value, for a bar), so there is no second spinner to keep alike; both slide to a new value, the slots on a plane of their own shifted by the fraction of a cell where the display scrolls smoothly, by whole cells elsewhere; `FormModal`'s spinner fields are WIDE `Spinner` widgets on its plane, synth's octave control a COMPACT one), `Checkbox` (a label and a flag, focusable; Space or Enter toggles), `TextInput` (`TextInput.h`: the one-line input as a focusable widget over `TextField`; Enter says `submitted`, every change `changed`, Escape and Tab are left to the keymap and focus order; a `hint` shows while it is empty and unfocused; under the desktop keymap profile `LineEditor::key(e, DESKTOP)` gives a desktop's keys (Ctrl+A selects all, Shift extends by arrows/Home/End/words, Ctrl+Left/Right/Backspace/Delete by word; the Emacs Ctrl letters are not editing keys) and Ctrl+C/Ctrl+X post `CopyToClipboard` to the root, which `Application` hands to `Backend::setClipboardText()`; a press places the cursor and a drag selects, through `LineEditor::placeCursor()`; a second press on the same column within `kDoubleClickSeconds` selects the word (`selectWordAt()`), and a drag held past either end steps one cluster on for each move and for each `kAutoscrollInterval` of a resting pointer (`extendBy()`; none once the end is reached, so no frames are kept coming); typing, a paste, Backspace and Delete replace or delete a selection under both profiles), `Dial`, the controls of a panel (see "Panel controls"), `Lamp`, `Gauge.h` (`drawPieGauge()`, a fraction as a disc filled clockwise from the top, a shared picture or else the nearest of ○◔◑◕●, and `drawBarGauge()`, a bar, a shared picture filled to the pixel; drawing graphics with block characters is only a terminal's fallback for having no pictures, here eighths of a cell; the exception is a UI laid out in cells, such as synth's pattern editor, which draws its lines with line characters on every display, there being no other way yet), `LineChart` (a curve on a plane of its own over `Charts::drawTrace()`, with a value range: the one line chart, not a second renderer), `HeatmapChart`, `InfoDialog`,
  `CommandPalette` with `FuzzyMatch.h`, `ModalDialog`, `StatusLine`: the bottom row's message
  and its Emacs-style prompt with Tab completion; `Label`: a line of text on a background of its
  own, its colours fixed or theme roles (`&StyleProvider::info_line_fg_color`), drawn again on
  every change and resize, and one made with its text is the size of it until `resize()`; `TextInput`, a bordered box with a cell of padding and an inner shadow (`Plane::setInsetShadow()`, drawn by the GTK window only), with its `edited` for what the user changed, and `NumberInput` on it, a finite number read whatever the locale, and `DateInput` (`YYYY-MM-DD`, marked invalid while its text is no date; `TextInput::setInvalid()` draws a field in the error colour); `DropDown`, one of a few options, its list a `PopupMenu` opened through `UiContext::chooseFromMenu()`; a disabled `Button`, `TextInput` or `DropDown` is drawn so (`Widget::enabledChanged()`); `Application::showMessage()` is an `InfoModal`, or a printed line with no screen; `Table` with `TableModel`: a click on a heading sorts, no key does; its cursor has two levels (the selected row tinted as a pressed one is, `cursorColumn()`/`cursorButton()` the inverted cell on it; Left/Right move it, Enter says `cell_activated` or clicks the button; a click on a cell that is not a button, released on the row it went down on, says `cell_clicked(row, column)` once the row is selected);
  `ScrollBody` (the body of a dialog that draws plain lines: smooth scrolling, a draggable scrollbar and the wheel, on a plane of its own over the box; the dialog draws `drawnRows()` lines from `firstLine()` with `putText()` and passes it keys and pointer events; stocks' attribute dialog);
  `Tree` (`Tree.h`: a `TreeView` as a focusable widget with `Widget(ChildOf)`: it takes the keys as named commands in its own keymap (`tree-previous`, `tree-next`, `tree-page-up`, `tree-page-down`, `tree-first`, `tree-last`, `tree-close-or-up`, `tree-open-or-in`, `tree-toggle-or-activate`: arrows, Page Up/Down, Home/End and Enter on both profiles, and C-p, C-n, C-b, C-f, M-v, C-v, M-<, M-> on the terminal one; no bare letter, and a modified arrow is not taken; `bindingFor()` names them), the wheel and the pointer itself, draws on its own size, redraws on focus and style changes and eases on `FrameStarted`; `activated(index)` is Enter on a row with no children; `view()` reaches the rest; an owner that holds the focus itself calls `setFocusable(false)` and passes the keys and the wheel to `keyDown()` (which dispatches those commands)/`wheel()` and `setFocused()` says whether it is drawn focused, the pointer staying the tree's) over `TreeView` (`TreeView.h`: an indented tree of `TreeRow`s given whole with their levels, a chevron ▾/▸ in front of a row that has rows under it, names in the proportional face and headings heavier; not a widget but a part of one, like `ScrollBody`: a plane of its own over the owner's that scrolls by parts of a row, the owner passing it `keyDown()` (the plain keys, none with Ctrl, Alt or Meta held; the moves are public, `previous()`, `next()`, `closeOrUp()` ... `toggleOrActivate()`, for an owner that binds its own), `wheel()`, `rowAt()`/`setPressed()`/`click()` and drawing what lies over it (`setBottomInset()` keeps the cursor above rows the owner covers). A heading is named by its path of labels (`setClosedByDefault()` names those that start closed, the person's own opening and closing is kept across `setRows()`); Left closes or goes up to the heading, Right opens or goes in, Enter toggles a heading or says `activated`; `sourceIndex()` maps a shown row to the one given);
  `FormModal` (a modal form: labelled fields of kind text, number, date or choice (`FieldKind::CHOICE`, `FormField::options`, a drop-down shown with ▾ at the right edge: Space or a click opens its list (a `PopupMenu` under the field, the option held highlighted), Left/Right, Home/End or a first letter change it without; `text()` is the option) or checkbox (`FieldKind::CHECKBOX`: ☑ or ☐ in the field, Space or a click toggles it, `initial` "1" is on and `text()` is "1" or "0") or spinner (`FieldKind::SPINNER`: a WIDE `Spinner` over the same options, a wheel of ivory on one row, seen from its rim: the chosen one in the middle, the neighbours either side dimmed and darker as the surface turns away, a double-width arrow ◁ ▷ at each end, the middle one larger where the display zooms text, and a short slide when the value changes (`animating()`, `setAnimated(false)` for a test); Left/Right, the wheel or a click on an arrow or a neighbour turn it, Home/End or a first letter jump, Up/Down and Tab leave it), each checked as it is typed, an error line, a summary line the program recomputes after every edit through a callback, a check of the fields together, Tab/Shift+Tab between fields then OK and Cancel, Enter accepts, Esc cancels, OK and Cancel by mouse; `showModal()` returns 0 or `kClosed`; `parseFormNumber()`/`parseFormDate()` read the values, a comma is a decimal point; a `PopupMenu` opened from a modal calls `setElevation()` with a height above the modal's, since the overlay height lies below it; cells and text on one plane, so it is the same in a terminal and in the GTK window);
  `Graph` (`Graph.h`: a graph control with a cursor on one node, over a `GraphModel` (`GraphModel.h`: a `GraphTopology`, a label by index, an optional key and palette colour for each node) placed by a `GraphLayout` (`GraphLayout.h`). A node is an index into flat arrays, never an object, a string, a plane or a semantic part, and no call takes or returns all of them, so the interface holds for a million nodes; the drawing and searching as they are now are for some hundreds (`plans/graph.md` has what replaces them behind the same interface). A topology is immutable and shared: a change is a new one and `modelChanged()`, and items with the same `nodeKey()` keep their places and the cursor; the same topology moves nothing. A layout works in rounds and knows no widget and no thread, `start()` placing what is not placed and `step()` going on until it says it is done: `SpringLayout` is the default, always the same for the same graph, `setLayout()` takes another. The control runs it a few milliseconds a frame; nothing promises that positions are ready when a call returns, `layout_settled` says so. Commands `graph-left/right/up/down` (arrows), `graph-follow-*` (Shift+arrows: along an edge), `graph-previous/next/first/last` (Page Up/Down, Home/End: the model's order, by which every node is reached), `graph-zoom-in/out`, `graph-fit`, `graph-activate`, and Emacs's movement keys on the terminal keymap; `clicked(node)` is a click on a node or its label, `pressed(node)` the button going down on one (said before anything is drawn, for what must answer at once, such as a sound) and `released()` the end of that press, a drag included; the node under the pointer and one held down are marked, and the first shows its label over the others where it had no room; the wheel pans, Ctrl+wheel zooms at the pointer, a drag pans; the view stays fitted to the graph until the person pans or zooms. Marks and labels are two sibling planes drawn for a part of the graph's cells and moved alike over them (`Plane::move()` by whole cells, `setScrollOffset()` for the rest), so they scroll as one, by a `Viewport` with no ends (`ScrollAxis::setUnbounded()`, `dragBy()`): by parts of a cell where the display can and motion is not reduced, whole cells elsewhere, settling on a whole cell when let go. Scrolling is an offset over places that stay (`toGraphCells()`): where the planes do not reach they are drawn again, a quarter of the view further on each side, so most steps draw nothing and send a terminal no picture, and no label is laid out again; `placesChanged()` (a layout step, a zoom, a resize, a fit) does. New labels are tried as area comes into view, the ones there never move. A fitted view keeps its labels inside; a scrolled one cuts them at its edge. Labels are asked for only where one is about to be written; the cursor's and the hovered node's are drawn over what is in the way where they had no room. The pointer is on a node where it is on its disc in pixels (`nodeAtPoint()`); `setOverGlass()` is for a graph on a dialog's box: no background of its own where the display has glass, the box's colour elsewhere);
  `ChartModal` (a series drawn large over the dimmed screen with no window: only the line through `Charts::drawTrace()` with its value labels, the first and last x label, a title, a cursor with a reading of the value under it (`TraceLook::cursor`: a hairline and a dot in pictures, none in braille cells, where the reading above is all there is of it; in the window the box has rounded corners and a 1 px border in the line's colour, no shadow, a terminal neither; Left/Right, Page Up/Down, Home/End and the pointer move it, Escape, Enter, q, Ctrl+G or a click outside close it); the same in a terminal and in the window; stocks opens it from a click on a trace cell. A series may have places (`ChartData::at`: one number for each value, never decreasing, UTC seconds say) and then the line, the cursor, the pointer and the x labels go by place, not by index: a gap in the data is as wide as the time it spans; `ChartData::domain` is the x at the chart's two edges where the line is not to fill the width (a short history leaves the left blank, as a table's span does), `ChartData::broken` marks the stretches that are not known, drawn dashed and dim, and `ChartData::status` is a quiet line ("Loading history...") under the middle, all there is of a series with no values; `update()` is `setData()` for the same series brought up to date, the cursor staying on its moment. The modal knows nothing of what is a gap: its owner says; a series with none of these is spaced evenly by index as before);
  `Cards` (`Cards.h`: a `CardView` as a focusable widget, as `Tree` is for `TreeView`: the keys, the wheel, the pointer and the scrollbar drag are its own, it eases on `FrameStarted`, `activated(section, index)`; an owner that holds the focus itself calls `setFocusable(false)` and passes `keyDown()`/`wheel()`; semantics: a `Role::List` of a `Group` for each section (heading, the note its value) of `Card` parts named by the title, their value the price, with the subtitle and change as `Text` parts, Select and Press by section and place) over `Card` (`Card.h`: what one instrument says in a small box, `kCardRows` high and at least `kCardMinCols` wide: two titles, a line through `Charts::drawTrace()` over two rows, a price and the change in the accent colour; `drawCard()` draws a `CardContent` the owner has formatted, in a `CardState`: selected, pressed, focused, so the card knows nothing of what it stands for; the cards are used wherever a thing is shown as a box and not as a row) and `CardView` (`CardView.h`: a page of `CardSection`s, each a heading (dark text on a bright row across the width, with a quiet note at its right end, and an empty row under it) and its cards in rows as many to a row as the width holds (one column between them), the cards widening to fill it; `CardSection::break_at` starts a second block of cards on a row of its own (winners, then losers); like `TreeView` a part of a widget with a plane of its own that scrolls by parts of a row, and a scrollbar in its last column that does not scroll with it; the owner passes `keyDown()`, `wheel()`, `cardAt()`/`setPressed()`/`click()` and `press()`/`drag()`/`release()` for the bar; arrows move the cursor by card and by row across the sections, Enter and a click say `activated(section, index)`; `setSections()` may be called every frame and says whether anything differed);
  `Button` (a `ButtonFace` on one row, `clicked`; as large as its face and following it until `resize()`; a face with a letter or digit in it names it and is padded, filled and bordered, the border the accent's with the focus, the fill the highlight only where the display draws no borders; `ButtonFace::info()` is 🛈 U+1F6C8, and a picture will be one more member of the face);
  a buttons column (`TableColumn::buttons`, `ButtonFace`s as wide as they are, the same in every row unless the model's `buttonShown(row, column, button)` says a row lacks one: not drawn, a click there selects the row, the cursor skips it) says `button_clicked(row, column, button)` and leaves the selection alone; `Table::cellAt()` (the model row and column under a screen cell) and `columnSpan()` (where a column is) read its layout, and `cell_hovered(row, column)` says the cell under a resting pointer once for each change ({-1, -1} for none or when it leaves); `Tooltip` is the panel to show for it: on glass under a cell (or over it, where there is no room), taking no input, hidden by its owner, holding any `TooltipContent` (its size in cells, how it paints, whether another is the same) — `TooltipTable` is one: rows of cells, each column as wide as its widest cell and aligned as asked, in the proportional face, the heading rows bold and quiet, a row's ink normal, quiet or the theme's `emphasis` (`Theme::emphasis`, a warm ink for what counts or is marked, darker in the light theme); a picture is another, with `drawSharedImageFitted()`; `Table::scrollToPosition()` puts a view back as it was;
  an icon column (`TableColumn::icon`, `TableModel::icon()`: RGBA pixels under an id) is drawn with `drawSharedImageFitted()`, one picture per id, and takes no room where the display has no pictures;
  `TableModel::rowKey()` (optional: a number that names a row's item) lets a live list keep the selection on its item across `modelChanged()` whatever rows came or went, and clears it (saying so) when the item is gone; without keys the selection is the row number; `selection_changed` says every change of the selected row, a clearing by `modelChanged()` or `setModel()` included;
  `trace()` is a `std::span` of the model's own values and `number()` what a cell sorts by,
  read from its text by default), `Layout.h` (`layoutRows()`/`layoutColumns()`: `LayoutPart`s
  of a fixed size or a share of what is left, with margins across), `Gallery.h`.

## Panel controls

The controls a unit's panel is made of (an effect, an instrument), each a focusable widget with `Widget(ChildOf)`, its accessible
name, value and actions. Each degrades by itself where the display has no pictures, and what it cannot draw or hold there is in a
form its Enter opens (`UiContext::askForm()`), so an owner plans nothing for such a display.

- `ValueScale`: ends, taper (linear, logarithmic, square), stops, step and wording of a number; `format()`/`parse()` are its text both ways.
- `ControlSkin`: the few colours a panel's designer chooses (plate, ink, accent, ...); what is left open is the theme's. One for all
  the controls of a panel.
- `ValueControl` is what every control with one number does (drag, wheel, arrows, typing, the default, taking a drag back); `Knob` (small,
  medium, large; an arc, or a bar of cells), `Fader` (upright or lying, with a level beside it) and `Stepper` (arrows over a scale's
  stops) are its faces. `changed` is only what the user did; a drag lies between `turn_began` and `turn_ended`, for one step of undo.
- `ToggleControl`: `PowerButton` (a unit's on/off, the same everywhere) and `LatchButton` (a word that stays lit).
- `SegmentedControl`: one of a few options in sight, a list where they do not fit. `LevelBar`: a level that is only read.
- `CurveView`: a curve with handles on two scales (where the display has pictures they are `TraceMark`s in the curve's own picture, else glyphs over it); `PolarPad`: an angle and a distance (or a spread) round the listener; `RangeBar`: two ends
  of a stretch of a scale. The curve, the marks and the wave are given; what a handle's move means is the owner's.
- Plain Left and Right are never a control's own (with Shift they may be): they are left for moving between the controls of a panel.
- `ControlDrawing.h` (private) is the drawing they share. `ControlTests` operates them through the driver; the gallery's "Panel
  controls" section shows them in cells.

## Application

`Application` (`cellui/Application.h`) is a program's whole connection to the
display: `Application app(argc, argv)` (a failed start is kept in `error()` and said by `run()`, which returns 1; the
widgets and commands made on it meanwhile work as objects) or `Application::open(argc, argv)` (nullptr instead) reads `--ui auto|terminal|window|vulkan`
and `--theme`, opens the terminal or the
window (`auto`: the window where built and a display is there, else the
terminal), and owns the screen-sized root plane (kept the size of the display;
`resized` says when it changed), the root widget, the `InputDispatcher`, the
`KeyReader`, the theme chosen to suit the display, the charts (`charts()` stays
valid when the display changes) and the loop (`run()`/`quit()`: `quit()` ends the application's run and every modal run open above it, `EventLoop::quitAll()`, while `EventLoop::quit()` still ends only the innermost). A program
names no platform: it builds widgets on `root()`, attaches them to
`widgets()`, lays them out from `rows()`/`cols()` and on `resized`, and calls
`run()` (`quit(status)` is what `run()` returns). It also runs the program's
commands: `commands()` (`CommandRegistry`, `define(Command{name}, description, fn)`; `command(Command{name}, description, Shortcut{keys}, fn)` (or `Shortcut{.terminal = emacs_keys, .desktop = desktop_keys}` for distinct profiles) defines and binds in one step and returns the `Command` (the name may be given as a plain string), or an empty one, false in a condition, changing nothing, for a name the program already defined or keys that cannot be bound: unparsable, not one key or a prefix and a key, taken by another command, or both a prefix and a shortcut; `Keymap::canBind()` is that check) and
`keymap()` (`Keymap`, bound as written: `bind("C-x C-c", Command{"quit"})`,
`bind(KeymapProfile::DESKTOP, "Ctrl+Q", Command{"quit"})`; `KeyStroke::parse()` reads both
spellings `describe()` writes). A key goes to the focused widget first, then the
keymap (a root bubble handler; on the terminal keymap Meta is Alt), and Tab or
Shift+Tab that nothing took moves the focus; the key after a prefix is the
prefix's whatever has the focus (a root capture handler). `command-palette` is
defined and bound (M-x, Ctrl+Shift+P), and so is `quit` (C-x C-c, Ctrl+Q). Built-ins (`CommandRegistry::defineBuiltin()`)
are replaced by a program's command of the name; quit also by one its `CommandSource` runs, and its keys are
`Keymap::bindDefault()`s, which any `bind()` of the same keys takes over. Taking the keys does not replace the command: a
program that asks about unsaved work registers its own `quit`; `redraw-screen` (terminal keymap `C-l`, Emacs's) draws the next frame whole, pictures included, for a screen damaged from outside; the open palette takes every key and
pointer event and a bare Escape at once, and the chosen command runs once it has
closed. `message` says "C-x-", "C-x C-z is undefined" and "ESC-" (a bare
Escape waiting for its key) for the program's echo line. A program whose
commands are not all in `commands()` (synth's are in several registries, run
by what has the focus) gives an `Application::CommandSource` (names,
description, binding, execute): the palette lists them with `commands()`'s,
and `execute()` and the keymap reach them for a name `commands()` does not have
(a bound key through `run_binding` where that differs; `bindingFor()` asks the
source first, then `keymap()`). `setKeymapOrder(KeymapOrder::PROGRAM)` leaves the
keymap to the program, which offers it a key with `offerKey()` where its own
layers allow (synth: after an open editor or a prompt, ahead of the focused
widget); the key after a prefix stays the prefix's either way. `run()` waits for the
backend's `nextDeadline()` too, so a lone ESC byte the terminal's parser holds
is settled and a frame the pacer held back starts without another input. It
asks for a frame when the display reported something, never for a bare wake (a
`ThreadInbox` post asks itself). A program with work of its own in the loop
adds its sources to `backend().eventLoop()` before `run()` and sets
`setBeforeTurn()` (its longest wait), `setAfterTurn()` and `setFrameHook()` (draws, and
says whether the frame is shown); synth's `InteractiveUI` runs this way, with
its stderr, MIDI and Launchpad sources and a frame rate of its own.

## Platforms with no screen: line, headless, daemon

One `Application::open()` for every platform. `headless` and the plain `line` prompt run on
`NoScreenBackend` (`cellui/NoScreenBackend.h`; on Windows Ctrl-C and Ctrl-Break are its signals, a console handler that synth's Windows CI runs (its headless smoke test is stopped with Ctrl-Break), and a thread reads the lines of the plain prompt, which is compiled there and never run: no Windows test starts it): a `Backend`
with a 0 by 0 display that shows nothing and is never asked for a frame, so the
root plane is 0 by 0 and a program's widgets have nothing to lay out on (they
work as objects; its commands are the program there). It reports SIGTERM, SIGINT and SIGHUP as the
end of the program (`run()` returns 0, cleanly), and with a command channel the
end of stdin too.

- **Selection** (`selectPlatform()`, `dumbRule()`): an explicit request always
  wins: `--ui` (or `ApplicationOptions::ui`), then `CELLUI_PLATFORM`, same names; `--daemon`
  is a request for headless. `terminal` means the terminal there is, so where `dumbRule()` says
  it cannot be addressed it is the line prompt. There is no name for the plain prompt: `line` is
  plain where the terminal cannot be addressed (`TERM=dumb` to force it). Otherwise a window where built with a display
  (a program started from a desktop launcher has no tty and stays a window),
  else line when TERM is unset, empty or `dumb`, its terminfo entry (`Terminfo.h`, read here: no
  curses; an entry that is not found says nothing against the terminal) lacks `cup` or says
  `hc`, or stdin or stdout is not a tty; else the terminal. `Application::platform()` says
  which and why (`info` prints it).
- **line, edited** (`--ui line` on a terminal that can be addressed, `LineBackend.h`, POSIX only): the line edited where
  it stands: raw mode (Ctrl-C a key, output left alone), no alternate
  screen and no frames, bracketed paste on. Keys go through `term::InputParser` and `KeyReader`, so Meta, arrows
  and paste read as in the full-screen UI, into a `LinePrompt` (`LinePrompt.h`: pure, keys in and a `Screen` out;
  `LineEditor`'s keys, a history, Enter, C-g/C-c clear (a second C-c on an empty line ends), C-d on an empty
  line ends, Up/Down/C-p/C-n the history, Tab completes the command name through `Completion.h` and a second
  one lists the choices on a row below). It is only ever asked for (`auto` picks `line` only where
  `dumbRule()` says the terminal cannot be addressed, so never this face of it). A submitted line is a `LINE` event
  as at the plain prompt, so `LineShell` and the commands are the same; the output is UTF-8 (`toPrintable()`: only what could act as a control sequence goes) wrapped by display width (`wrapDisplay()`; `LineShell::Context::ascii` false) where the locale says UTF-8 (`environmentIsUtf8()`: LC_ALL, LC_CTYPE, LANG, the first set). Any other set the locale names (`localeCharset()`: what follows the dot, `fi_FI.ISO-8859-1`) is read and written through the C library's iconv (`Charset.h`, no library of ours): the bytes from the terminal become UTF-8 before the parser and the keys see them, and every write (the edit line, `PlainConsole`'s encoder) goes back out in the set, what it lacks as its nearest or `?`; a locale that names none is ASCII both ways (typed bytes that are no character are dropped), as the plain prompt's output always is, whatever the locale; `PlainConsole` has a
  `LiveLine` (the backend) that takes the edit line off the screen around whatever is written and draws it
  again, so a message from another thread never lands in the middle of what is being typed. The plain prompt
  needs none of this and is the one for teleprinters and pipes.
- **Shared by the screens and the line**: `Completion.h` (`completeName()`/`completeAmong()`: the Tab rule, used by
  the palette, the status line and `LinePrompt`) and `LineSyntax.h` (`analyzeLine()`: a command line read into
  roles, `lineLook()`: how a role is drawn from the theme). The grammar is the programs' common one and grows
  in `analyzeLine()`; `TextField::setHighlighter()` draws a field through it, which nothing sets yet. None of it
  is needed by the plain prompt.
- **Styled output** (`StyledText.h`, `term/Sgr.h`): a line is a `StyledLine` of `StyledSpan`s, each a text with a `TextRole` (plain,
  strong, quiet, emphasis) and an optional colour of its own. `flowColumns(cells, width, columns, gap, ellipsis)` sets cells in
  columns column by column, as `ls` does (a column under 16 wide means fewer columns, down to one; a cell too long is cut with the ellipsis).
  `wrapStyled()` sets a line in rows of a width (at its newlines and where a row is full, each span keeping its look) and `putStyledLine()` writes one in cells on a widget, each span in its colour or its role's. `StatusLine::setMessage(StyledLine)` shows a message with styling as one text with a colour for each styled span (`TextEmphasis::colors`, in the proportional face where the display lays text out, else in cells); one with none is the plain message. `Application::printLines()` is how a program says such lines: the line platform renders them as SGR (`renderSgr()`, depth from
  `colorDepthFromEnvironment()`: CELLUI_COLORS, COLORTERM, TERM, from the theme's roles); the plain prompt, pipes and
  headless get the plain text, so a program never asks which. `alignColumns(rows, width, gap, ellipsis, right)` sets rows of cells as a
  table (each column as wide as its widest cell, a column may be set against its right edge, the last takes the rest of the line and is cut): `help` is one, the
  names strong in one column and what they do quiet in the other (`help NAME` is the full text).
- **headless**: no input channel, nothing on stdout; `print()` writes timestamped lines to
  stderr, UTF-8 kept (`toPrintable()`: only control characters go). Stdin at its end changes nothing; the signals above end it.
- **daemon** (`--daemon`, `--log-file`, `--pid-file`, `Daemon.h`): headless, detached
  (fork and setsid before anything else exists, so call `open()` first thing); the launcher
  exits 0 once `run()` is about to wait, 1 if startup failed. Not on Windows (no daemons there).
- **line, plain** (a terminal that cannot be addressed, a pipe, Windows): stdin stays in the terminal's cooked mode (no line editing of ours, so
  erase and kill work on any teleprinter and `stty olcuc` makes upper-case-only ones
  work); each line is a `BackendEvent::LINE` and goes to `LineShell`
  (`cellui/LineShell.h`: pure, a line in and plain text out, so a socket could feed it
  later). A line is a command name (any unambiguous prefix, case ignored) and the rest as
  its arguments, which only `CommandRegistry::defineWithArgs()` commands take, and a
  `CommandSource`'s through `accepts_args`/`execute_with_args` (`setDetail()` is the longer text of
  `help NAME`). The shell has `help`, `quit`, `version`,
  `info`; a program's command of the same name wins. EOF and Ctrl-C end it (there is no
  cancellation to hand Ctrl-C to; a running command ends first). The prompt and a greeting
  show only when stdin is a tty (`hasPrompt()`); a pipe gets none. After a command the prompt waits
  for `kPromptQuiet` (100 ms) with nothing printed (not after an empty line, which ran nothing), so what the command set going (a status line from
  another thread's work) comes before it; a line printed while it shows goes on a line of its own and
  the prompt is drawn again (what was half typed stays in the kernel's buffer, not on the paper).
- **Output** is `PlainConsole` fed by `Application::print()` (which is also how a command
  says something with a screen: the echo line, `message`): `toAscii()` (no ESC, CR or
  other control, accents and typographic and box characters replaced), `wrapPlain()` to
  `outputWidth()` (`COLUMNS`, else terminfo `columns`, else 72), complete lines ended by
  a bare newline, a notification never in the middle of the prompt's line. A command that said nothing says
  `ok`.
- Tests: `tools/dumb_probe.cpp` and `tools/dumb/run_assertions.py` (ctest
  `cellui_dumb_platform`: the plain prompt through pipes, a pty, signals, a daemon); unit tests in
  `LineShellTests`, `PlainTextTests`, `TerminfoTests`, `BackendChoiceTests`.

## Events and input dispatch

- `EventTypes.h`: an event is any struct; widgets form a tree via
  `attach()`/`detach()`; `Widget::on<E>()` (a `Connection` to keep; for a handler on another widget) and `handle<E>()` (a widget's own handler, kept as long as it is: no connection to hold), `post()` (targeted capture then
  bubble) and `postToRoot()` (tree-order dispatch through a per-root
  registry; it stops at the first `Handled::yes`) and `broadcast()` (the same
  order, but every handler hears it whatever the others return: `Resize`,
  `StylesChanged`, `Invalidated` and `FrameStarted{seconds}` (broadcast before each frame is composed, for a widget that eases: it moves on, draws and `invalidate()`s while still moving) are notices and go this way, so no widget
  can swallow them). `InputEvents.h` has `KeyDown`, `KeyUp`, `MouseDown`, `MouseUp`,
  `Wheel`, `Enter`, `Leave`, `FocusIn`, `Resize`, ... as plain structs; a
  widget takes input as these (`on<KeyDown>()` etc.) or as plain values from
  its owner (`LineEditor::key()`, `ChoiceDialog::click()`, `Dial::press()`),
  never an `Input`. `Input` is what a display reports; only the root
  (`InputDispatcher::offer()`) and the key reader see it.
  `Application` broadcasts `Resize{rows, cols}` when the
  screen changes size, after the root plane has and before `resized`; an open
  `ModalDialog` lays itself out again on it (a dialog that wraps its text wraps
  it for the new width), so a program need not know which dialog is up.
- `InputDispatcher.h`: keys go to the focused widget (one that is hidden, in a hidden container or plane, or no longer focusable is not one: `Widget::shown()`/`canFocus()`; the focus is cleared with a `FocusOut`, keys go to the root and Tab skips it; a widget with no plane is never hidden, so a keyboard-only widget stays eligible); pointer events to the
  topmost widget in `SurfacePlane::takeHitAreas()`, with a grab from press to
  release, `Enter`/`Leave` from successive hit tests, and focus traversal.
  The root (the app's `InteractiveUI`) feeds it each frame's hit areas, sees
  every pointer event first. A drag is a `MouseMove` with the held buttons
  in `buttons`, to the widget that got the press (the grab), on every
  display: the terminal's "press again" is turned into motion in `toInput()`. Modal layers, the menu and the status line are capture handlers on
  the root ahead of the focused widget, so a key is offered to the dispatcher
  once. A fresh left press activates the widget under it in a root capture
  handler unless a modal or the menu swallows it. `KeyDown::release_reported`
  says the display reports this key's release (a preview note held by a key
  needs it). `Input::getFx()`/`getFy()` carry the sub-cell pointer position
  (windows always; the terminal in pixel mouse mode 1016).
  `DisplayInfo::key_release`/`precise_mouse`/`hover`/`drag_drop` say what the
  display reports.
- `DragDrop.h`: drag and drop inside the app, where `DisplayInfo::drag_drop`
  (a window and a terminal; the ghost moves by whole cells on a terminal). The source, with the button held, posts
  `StartDrag{this, DragPayload{kind, data}}` to the root (`Handled::no` where
  the display has none, or no button is held: the widget carries on as before;
  `dragStarted()`/`kDragThreshold` say when a press has moved enough). The
  dispatcher then runs the session: the widget under the pointer gets
  `DragOver` on every move and accepts by returning `Handled::yes`, and
  `DragLeave`; the source gets `DragMove` (position, whether the target
  accepts) and `DragEnd{dropped}`, and no `MouseMove`/`MouseUp` meanwhile; a
  release over an accepting widget posts `Drop` to it. The move that started the
  session is its first move (the target hears `DragOver` for it). Escape cancels, and
  the rest of that gesture goes to nobody. `DragGhost` is the plane that
  follows the pointer (modal elevation but no elevated area of its own,
  `setElevationArea(false)`: its raised cells are the lighting and shadow,
  shifted with it; the grabbed point kept under the
  pointer, to the pixel where the display scrolls smoothly, through a
  one-cell margin above and left of the picture, where the slivers of a shifted
  picture show, since a plane clips to itself; the pointer shows
  `MouseCursor::GRABBING` or `NOT_ALLOWED` over it); the source makes it on
  `StartDrag` and drops it on `DragEnd`.
- Frames follow changes by themselves: a widget that draws calls `invalidate()` (`Invalidated` broadcast to its tree, which the
  application turns into one coalesced `requestFrame()`; `Button`, `Checkbox`, `Label` and the modal dialogs do it), a theme change posts
  `StylesChanged` (broadcast; those widgets draw again), and `Application::uiPoster()` (`UiPoster.h`) is how a worker
  thread changes the UI: `post(fn)` runs `fn` on the UI thread and then a frame is asked for; a poster outliving the application does
  nothing. A widget not attached to the application's `widgets()` tree reaches none of this.
- Enrolling a child is one step: `Widget(ChildOf)` (a widget as the first argument: `Button b(app->screen(), "OK")`,
  also `Checkbox`, `Label` and `Table`) makes the plane on the parent's plane and attaches to the parent, so the child is drawn, hit, focused and asks
  for frames; it only enrolls (the child is the caller's, and leaves the tree when destroyed). `Application::screen()` is a display-sized
  widget to put children in (0 by 0 with no screen, where its children never appear); `Widget::place(row, col)` puts one there. `Widget(Plane &)` plus `attach()` stays for a child whose drawing and event parents differ (overlays, layout helpers).
- A test or a host with its own loop steps the application through the same path `run()` uses: `Application::step()` (one turn that
  waits for nothing) and `settle()` (turns until one has nothing to do and presents no frame): push a click on `TestBackend`, `settle()`,
  read the whole frame. Direct `Widget::post()` tests stay for capture and bubble order.
- The UI clock (`UiClock.h`): the one time UI-thread code reads, `UiContext::clock()` (`now()`; `Application::now()`/`setClock()`,
  `Plane::uiNow()`, `Widget::uiNow()`, which a widget with no context of its own takes from its root's). It is the system clock
  until another is set; `ManualClock` moves only on `advance()`/`set()`. Animations and their ticks (`Spinner`, `Tree`, `CardView`,
  `ChoiceDialog`, `ScrollBody`, `Table`'s wheel pace, `Fades`, `WheelAcceleration`: no default `now`), tooltip delays, the escape
  deadline, the prompt's quiet time and the loop clock an event's context carries all read it, and with a `ManualClock` a frame
  eases by the time the clock moved (`FrameStarted`), not by the backend's frame times. Not UI time: the backend's pacing and
  deadlines, frame preparation measurements, audio time, wall-clock timestamps (`print()`'s) and an `Input`'s own timestamp (when
  the display saw it). A program on a `ManualClock` is stepped (`step()`/`settle()`): `run()` sleeps by real time for what the
  clock says is due.
- The test driver (`cellui/testing/Driver.h`, target `cellui::testing`, opt-in: built for `cellui_tests` and linked by a program's tests, never by
  the program): the real application on a synthetic display with a `ManualClock`, operated by what controls mean. `find(Role, name, within)`
  gives a `Target`, a value (sibling indices, role, name) that every use resolves afresh, so a control that went or was renamed reads as
  `Role::None` and acts as `Unavailable`; zero or several matches give an invalid Target and `error()` says why. `read()` is `semantics()`,
  `act()`/`press()` are `perform()` (the accessibility route), `type()`, `key()` and `sendKeys()` go through the display as a person's input
  does (the focused widget and the keymap), `command()` runs a command by name, `advance()` moves the clock, `settle()` is bounded, `nextTurn()`
  runs a script in the next turn of whichever loop is running (a modal's nested loop included), and `frameText()`/`resize()` are the visual
  extension. No widget pointer, plane or cell is part of it; `app()` is for building the program's UI as production does.
- Semantic parts: a composite control describes its model's items as `SemanticPart`s (`Widget::semanticParts()`, read from the model when
  asked, never kept; nested, so a row's cells are its children; `performPart(id, request)` acts on one by its id, which stays the same while
  the item is in the model: a `TableModel::rowKey()` where it has one, else the place, a tree item's path of labels). `Table` is a `Role::Table`
  with a `ColumnHeader` for each column (Press sorts; its value says ascending or descending), a `Row` for each row in the order shown (named by
  the first text column; Select, Press = select and `activated`) and a `Cell` for each column of a row (the model's `number()` or its text).
  `Tree` is a `Role::Tree` of `TreeItem`s nested as the rows are (selected at the cursor, expanded for a heading; Select, Press, Expand, Collapse;
  an item under a closed heading is not there). The driver reaches them with `parts()`/`findPart()`, and a part's `Target` carries the id, so a
  row that has gone reads as `Role::None`. `Graph` is a `Role::Graph` whose value is the number of nodes, with one part, the `GraphNode` under the
  cursor (its value the number of edges; Select, Press): the others are not listed, and `performPart()` takes any node's id ("k" and its key, or
  "n" and its index). A widget that is part of a dialog says `setDialog(this)` there, or its actions are `Unavailable` while the dialog is up. A Graph, Table or Tree is a user-operated control and needs `setAccessibleName()`.
- Dialogs are not widgets (a modal is made on the stack for a nested loop, the command palette is the application's), so they are
  `SemanticDialog`s: `semantics()`, `semanticParts()`, `performPart()` as a Widget has them. `ModalDialog` and `CommandPalette` are one, and
  while one is up a `DialogNode` (`DialogNode.h`: a widget with no plane, a child of the root, made and dropped by the dialog; the palette's is
  made when it first opens and says nothing while it is closed) puts it in the widget tree, so the driver finds it like any control
  (`find(Role::Dialog, title)`; `modal()` is the innermost one). Only the dialog that has the input acts: an outer one (a form under its
  choice's menu) reads as disabled and its actions are `Unavailable` until the inner one ends. `ChoiceModal` is a `Role::Dialog` named by its title with a
  `ListItem` for each entry (selected at the highlight, checked where in use; Select moves, Press chooses); `PopupMenu` a `Role::Menu` of
  `MenuItem`s (a disabled one has no actions); the palette a Dialog with a `TextInput` part (SetValue edits the query) and a `ListItem` for
  each command shown (Press chooses and the application runs it). `MenuBar` is a part like `TreeView`: `MenuBarWidget` (`MenuBarWidget.h`) is the widget for it (a plane across the top of its parent; the keys, click and wheel taken by root capture handlers, so it needs no focus, and takes nothing while hidden, disabled or under a dialog; its plane is the header row while closed; `activated(section, item)` for an item with no command), a `Role::Menu` whose parts are `MenuBar::semanticParts()`/`performPart()`: a `Menu` for each section (Expand opens, Collapse closes) with `MenuItem` children. A bar with no focus has no action of its own, so it needs no accessible name; its sections have theirs.
  `FormModal` is a Dialog named by its title (its description the error line, else the summary) with a part for each field (`f<n>`: a
  `TextInput` for text, number and date, its value the number where it is one and `invalid` while wrong; a `SpinButton` for choice and
  spinner, SetValue naming an option; a `CheckBox`, Toggle) and `ok`/`cancel` buttons; Press on OK is Enter, so it is `Unavailable` and shows the
  error while something is wrong.
  `InfoModal` is a Dialog whose value is its Markdown source, with a `close` button; `ChartModal` a Dialog named by its title (its description
  the status line) with a `Cursor` spin button (a `RangeValue` over the values; SetValue moves it), a `Reading` text (what the cursor is
  on) and `close`; the line itself is a picture and has no parts.
- `ThreadPosts.h`: `ThreadInbox` lets other threads post events to the root,
  dispatched on the UI thread at the start of every loop turn and in the
  turn a post woke; `addRing()` adds a `RealtimeRing` for a producer that
  must never allocate or block (trivially copyable payload <= 64 bytes).
  `Wakeup.h` and the `EventLoop` additions: `wake()` from any thread,
  `onFrame()`/`onWake()` hooks, `run(opener)` with `deleteLater()` for widgets
  given up inside nested runs.

## Planes, scrolling, bands, elevation

- `SurfacePlane`/`CellBuffer`: a plane keeps its own cells; drawing, moving,
  raising and hiding work on the plane, and `refresh()` composes the tree
  into a cell grid. The composing is the scene compositor's (see "The scene"): the root plane brings its scene up to the planes, which it reads and writes nothing to, and keeps the frame's layers, areas, hit areas, pictures and text runs that `take*()` hand out (`FrameState`). A plane's elevation (`Plane::setElevation()`) adds to its
  parent's; the tree is drawn lowest first, equal heights in tree order, so a
  child is over its parent and a raised plane floats over everything below
  wherever it sits. The tree is nested: a plane's position is one value, in its
  parent's cells, and a child is clipped to its parent, so a pop-up, a dialog
  or a drag ghost is made from a plane that is as large as what it may reach
  (the application's own plane, or `Application::root()`), never from the
  widget it belongs to. What must lie over a widget's planes is a plane of its
  own made after them, not the widget's own plane. `Theme::elevation`
  steps, in cell widths: panel, raised, card, overlay (menus, pickers,
  popups), modal (dialog + scrim). Cells can stand above their plane
  (`Plane::setLift()`, a cell attribute, so a partial redraw keeps it). Every
  frame reports the areas above the base (`FrameInfo::elevations`).
- `Plane::placeChild(child, row, col)` puts a plane made from a plane at a place in the
  parent's own cells (it is `move()`), and `Widget::placeIn(parent, row, col)` a widget on
  the plane it was made on. A pointer position is in screen cells: turn it into a
  widget's own cells with `Widget::localCell()` (or `screenPosition()` on a `Plane`), never with
  `getPosition()`, which is a place in the parent. `TreeView` and `CardView` take their
  area in the cells of the plane they were made on. `Application::frame_started` says
  how long since the last frame, for what eases (`Table::tick()`, which moves
  its rows on their own plane under the heading and asks for the next frame
  while it is still moving).
- `Viewport.h` holds the offset, `reveal()` margins and the wheel's detached
  state every scrolling widget shares (`setUnbounded()` for a canvas with no ends, `dragBy()` for content that follows the pointer). Where `DisplayInfo::smooth_scroll`, it
  animates the shown position toward the offset, and a widget on a plane of
  its own draws one row more and calls `Plane::setScrollOffset()` with the
  fraction; the plane composes as a `BackdropLayer::scroll` layer, which the
  window draws translated from a texture of its own. A shifted plane may reach past any edge of its parent: the layer is what shows of it.
  A plane shifted by part
  of a cell keeps its pictures, proportional text and raised-cell shadows
  (`ElevatedArea::shift_row`/`shift_col`) in the GTK and Win32 windows.
  A raised area of such a plane keeps its whole outline with the plane's view beside it (`ElevatedArea::scroll_clip`,
  unshifted, set at rest too): every window draws its cells and edges only in view and casts the shadow from the part
  in view (`visibleOutline()`), which may fall outside it (a `DragGhost`'s does); one wholly out of view is not reported.
- `Plane::setBand()` puts a translucent strip at a fractional row over a
  plane, unshifted (a playhead, a cursor row). A `Band` can have an inside
  border (`border_px`, rounded by `border_radius`; `bandBorder()` gives the
  pieces both windows draw) and a `BlendMode` (`cellui/BlendMode.h`: the
  separable modes plus hue/saturation/color/luminosity, `blendColors()` on
  encoded sRGB). The window draws it as a GSK blend node cross-faded by alpha;
  a display that cannot scroll by parts of a cell gets the band laid over the
  whole cells it reaches, blending their colours — one primitive, the same
  look everywhere. On such a display the band's border (any fill alpha) is composed into
  `CellBorder`s (`FrameInfo::borders`, screen cells, `CellEdge` bits: the edges `bandBorder()` gives, by
  whole cells; width, radius and alpha are not used; a cell a later plane writes to loses its border). The
  kitty encoder draws each as a placement of a 1-pixel picture over the cell
  (`ImageEncoder::encode(..., borders)`: four pictures per colour, one for each edge, uploaded once and kept
  for good, freed only by `clear()`; placed with `C=1`, diffed frame to frame, a removal keeps the
  picture). Other displays ignore them. `Plane::setBlend(mode, alpha)` blends a whole plane the
  same way. `Band::lift` raises a band above shadows so a lower area's shadow
  never falls on a cursor or playhead.
- Growing out of the opener (`Grow.h`, `ModalDialog::setOrigin()`): a dialog or menu that is a `ModalDialog` grows from a rectangle of screen cells
  (the cell that opened it) to its box in `kGrowDuration` (160 ms) and shrinks back into it when `done()` is called, so a person learns where it
  lives; `showModal()` returns once it is gone, and a closing dialog takes its input and ignores it. With no `setOrigin()` it takes
  `Widget::recentActivation()`, the cell `Application` noted at the pointer's last left press or release (within a second; a dialog
  opened from the keyboard long after just appears; `PopupMenu::setAnchor()` is an origin). `growFrame()` mixes the edges and says
  how far the box is moved so that the point of it named by `growAnchor()` (the middle; a menu holds the edge nearest its anchor) stays at
  the same point of the window. The dialog needs to know none of this: `ModalDialog` takes the planes the dialog made on the screen
  plane (not the scrim, nor those before it) after every `layout()`, moves them together by whole cells and cuts them to the window with
  `Plane::setClipRect()` (an effect of the scene node: the compositor cuts the node and its children to it, so areas, shadows,
  backdrops and hit areas follow), and puts them back before the next layout. `animating()` is true while it grows (a program's loop asks
  for frames by it; `movesItself()` is a dialog's own, a list that scrolls); `reduced_motion` shows and removes it at once. The
  window is whole cells on every display, a window included: a part of a cell would need a clip rectangle and a shift for the whole
  subtree in the compositor and both window renderers, which is not done. `MenuBar` grows a section out of its name the same way (downward,
  the top edge held) with `tick()` and `animating()`, which its owner calls each frame (`UIMenu::tick()`); a move from one open section to
  another does not animate.
- `Plane::drawSharedImageAt(row, col, ImageKey{kind, id}, w, h, render)`: a picture
  whose pixels depend only on its key; the root keeps the pictures made by key
  (`render` runs only for a key no plane has made; a new cell size or display
  scale, or `invalidateSharedImages()` for a theme, empties it), and the kitty
  encoder uploads one once however many places show it (a placement id each),
  frees it when its last place goes (kitty drops a picture no placement shows, and a placement of it then answers ENOENT, which sends it again).
  `drawSharedImageFitted(row, col, rows, cols, key, w, h, render)` is the same for a picture that is shown as large as
  fits inside `rows` x `cols` cells with its proportions kept: the pixels are whatever size the caller has, the plane
  centres them in transparent margins of the box's proportions and marks the picture stretched over the cells, so
  the display scales it (kitty `c=`/`r=`, the window's texture filter, Sixel in the encoder) and the caller knows
  nothing of cell pixels or the display scale (`Table`'s icons, an application's own logos).
  Statistics are by the kind (`dial`), or the size for pictures with no key.
- `Plane::drawImageAt()`: a plane holds one image per cell position, covering
  only the cells it reaches; the same picture (by id or pixel hash) drawn
  again, even after `erase()` or at another position, keeps its key and
  version, so it is placed, not re-sent. A widget scrolled partly out of view
  draws its picture whole at its real position with a row clip, so the pixels
  don't change with the scroll.
- Glass: where `DisplayInfo::frosted_popups` (the GTK and Win32 windows; a terminal's cell blur cannot keep text
  readable, so there they stay opaque) menus, popups and dialogs (`PopupMenu`, `MenuBar`'s section, `CommandPalette`,
  `ChoiceDialog`, `InfoDialog`, `FormModal`; a dialog's glass is over its scrim's blur) are frosted, always, with a
  thin border (`Plane::setPanelBorder()`) in place of the light/dark edge a raised area has (the window leaves that
  edge off any area with a border, and off a scrim). Every dialog's box is made the same way through
  `DialogPanel.h` (`dialog::create()`/`style()` for the plane, `dialog::ink()` for what is written on it; a
  scrolling body over it is a `ScrollBody`), so no dialog draws a panel of its own. The mechanism:
  `Plane::setFrosted(tint)` (`setInkOnGlass()`) gives what is written next a
  backdrop and `Cell::see_through` (no background of its own, so the text is drawn over the blurred planes below);
  a plane laid over the glass (a scrolled list) uses `setInkOverGlass()`, and `drawScrollbar(..., glass)` draws
  without a background. `clearFrosted()` before an opaque row (the selected or pressed one). All of it says no
  where the display does not, and the caller paints its opaque colour. A backdrop hides what the window draws
  over the composed frame (borders, edges) only for the areas whose cells it overlaps (`areaCovered()`), so a
  popup's small glass leaves the borders of the planes elsewhere (tag chips) alone. An area's border is drawn over the composed frame, so the
  GTK window clips it to the pieces of the rectangle no later backdrop lies over (`areaUncoveredPieces()`): a menu crossing a dialog's rim leaves the rest
  of the dialog's border showing. Its shadow is clipped the same way (to the screen cells no backdrop covers); its edges are left out whole for a backdrop that reaches the rim (`areaEdgeCovered()`).
- A raised plane hides the border of a bordered plane under it where it lies, unless it says
  `setCoversBorders(false)` (`ScrollBody`'s plane, which starts at its dialog's edge column).
  The window draws the stack under an elevated area again before the frame's cells over it
  (`redraw()`), since text over glass has no background to cover what it is drawn on.
- `Plane::setCornerRadius()` (`Theme::dialog_radius_px`, 96-dpi pixels, scaled
  by the window) rounds an `ElevatedArea`: shadow outline and redrawn cells
  are rounded, and the cut-away corners show what lay under the corner cell
  (`ElevatedArea::corner_bg`).
- `Plane::setBorder(color, px, alpha)` is a border inside any plane's rectangle,
  rounded by the plane's corner radius (an elevated plane, whose corners are cut,
  is a rounded box; any other has the corner pixels softened). `refresh()` makes
  an `ElevatedArea` for it (`border_px`/`border_color`/`border_alpha`; one that
  casts nothing for a plane that is not elevated) and the GTK window draws it
  with a GSK border over what is composed, except where a plane painted after it
  shows content (`ElevatedArea::covers`: the cells that are not blank, or all of
  a raised plane's overlap), where the composed cells are drawn again over it. A
  display that draws by whole cells and has pictures has no such overlay: there `SceneCompositor` puts the
  plane's rim cells into `FrameInfo::borders` (with the line's width and corner radius), which a plane painted
  later takes away cell by cell, and kitty draws them as pictures over the cells (alpha is not used). Sixel
  and iTerm2 show no border.
- `Plane::setHatch()` (`Hatch.h`: line and background colour, spacing, width) puts diagonal lines in the
  cells nothing was written to; a written cell, a text's spaces included, is left alone. `SceneCompositor`
  makes them as ordinary pictures, one for each run of unwritten cells in a row, placed from the plane's own
  corner so the lines meet, with no lines past a rounded corner (the pictures stay opaque), and cached by what they look like (a picture keeps its
  version, so it is not sent again). So every display with pictures shows it, Sixel included, and one
  without shows the background.
- Backdrops are the backend's to apply: `refresh()` sets what is composed
  below each one aside as a `BackdropLayer` (cells, blur, dim, tint,
  rectangle; `FrameInfo::backdrops`, bottom first) and leaves the frame with
  only what is above, so no backend's work shows in `SurfacePlane`. Each
  layer holds a whole frame of cells (a screen of scrolled planes has one per
  plane), so they are moved, never copied: set aside by a swap, and handed to
  a backend with `Backend::presentTaking()`, which takes the `FrameInfo` (the
  GTK window keeps its contents; the default copies through `present()`).

## The scene (`cellui/scene/Scene.h`)

A tree any thread may change and none can break, which the plane tree is moving onto (design: `plans/concurrent-scene-proposal.md`). `makeScene()` gives the application's `Owner`; a thread holds `Node` handles (a small shared state block, the scene weakly, never a pointer into the tree) and begins a `Transaction` from one (`Node::begin()`: it can name only nodes of that scene). `commit()` takes a sequence number and appends in one critical section; the owner's `drain()` applies commits in order, each whole, at the start of every loop turn whether or not a frame is shown. An operation on a dead, not-yet-created, foreign or root node, a cycle, a parent that is gone, or a create past `max_nodes` is dropped and counted (`Owner::counters()`), and from a `StrictScope` thread fails loudly through `setFailureHandler()`. Content is one immutable value (`CellGrid::make()` can only make a well-formed one, or a picture). `Publisher` is the writer's handle: `publish()` is refused at the call when not ready, gone, hidden or paused and raises `unconsumed` at once, `wanted()` reads only the state block, and `Owner::consume()` (a frame took the content) lowers it unless more was published meanwhile; pure-content commits coalesce in the queue. `display()` is only on `Owner::begin()`'s transaction. Snapshots are made again only when something in them changes.

**The frame is composed from the scene** (`SurfacePlane::refresh()`): the root plane keeps a scene (`src/SurfaceScene.cpp`, the writing side) with a node for each plane. A plane's node is made with the plane (destroyed with it) and its place, size, shown and effects (elevation, border, shadow, scrim, band, blend, pointer shape, base colour, name, whether a widget owns it) and its scroll and place among its siblings (`moveToTop()`) are committed on the node and applied when set (`SurfacePlane::sceneNode()`), so nothing queues where nothing refreshes. At each `refresh()` what was drawn is committed as one transaction and drained: each plane written to since the last refresh, which the root keeps a list of (`SurfacePlane::touched()`; check mode catches a writer that forgets it), freezes its own cells, text runs and pictures (`src/SurfaceFreeze.cpp`; `CellBuffer::changed()` says whether the cells were written, so unchanged ones are not compared), and the display settings go with it when a root setter changed one (a new cell size lists every plane, pictures' sizes following it) or the target changed size. Composing is the presentation host's (`src/PresentationHost.cpp`, built with the compositor, which the writing side does not link; a publication-only tree has none): `scene::SceneCompositor` (`src/scene/SceneCompositor.cpp`) composes the frame from the scene's nodes alone: cells, text runs, backdrop and scroll layers, raised areas, pointer shapes, band borders, hit areas (by owner tag: the plane) and pictures, which the root plane then hands out through `take*()`. A picture, a plane's own or an image slot's, is a node under its plane (`Effects::picture`: key, shared key, row clip, cells it may cover; content an `Image`), drawn with its parent's cells and under its other children, in the scrolled branch too. An image slot is such a node (`PicturePlacement::slot`, made by `SurfaceScene::attachSlot()`, whose content a writer publishes through its `Publisher`): the compositor reads its picture like any other, the frame then `consume()`s every slot node it composed (which is what lets the writer draw again), and a slot under an active backdrop is paused if it asked for that. What a plane last froze (its grid, its pictures' nodes) is the plane's own (`SurfacePlane::published_`), so it goes with the plane and nothing is keyed by an address: a plane made at a dead one's address finds nothing of it. The one address left is the plane's owner tag (hit areas). A refresh after which nothing has been applied to the scene since the last frame composes nothing: the cells are still in the root's buffer and the rest of the frame (layers, areas, hit areas, text runs) is the last one's, handed out again (`SurfacePlane::sceneReuses()`; `composeNextRefresh()` for a caller that wrote over the cells it was given). An idle frame costs microseconds, not the composition (about a millisecond for 40 planes at 200x60). The planes are still what code draws on: they keep the pen and the buffer, and a plane written to is published at the next refresh (content is a whole immutable grid, so it is not sent at every write). Folding the rest onto nodes needs the scene to be the tree.

Check mode (`SurfacePlane::enableSceneChecks()`; on for every root in `cellui_tests`, or with `CELLUI_SCENE_CHECKS=1`; off otherwise) compares the scene with the planes after each update: tag, parent, place, size, shown, order, scroll, effects, cells and pictures. A difference prints and aborts (`setSceneCheckFailure()` for a test). The plane compositor that this scene compositor was first checked against, frame by frame, is gone.

## Drawing from other threads: frame requests and image slots

Cells and the plane tree are UI-thread-only, permanently. What another thread may do is hand the UI thread a
finished picture, and ask for a frame.

- `FrameRequester` (`FrameRequest.h`, `Application::frameRequester()`): `request()` from any thread asks for a
  frame. Requests coalesce (one wake until the UI thread has answered), the answer is `Backend::requestFrame()`
  on the UI thread, so the pacer's rate still holds. Safe after the application is gone.
- `ImageSlot` (`ImageSlot.h`): a rectangle of a plane (in its cells) whose picture a writer thread draws: a node of the scene under the plane's, `ImageSlotWriter` its `scene::Publisher` and `WriterSnapshot` the `NodeSnapshot`; attaching one brings the scene up to the planes and applies the node at once, so a writer may publish as soon as the slot is made. Allowed means the slot is shown and so is every plane above it (a hidden plane disallows it, as the scene says; the scene hears of a plane at the next frame), and disallowing clears it. The UI
  thread owns the handle (`setRect()`, `setAllowed()`, `clear()`, `fresh()`), hands `writer()` to one thread, and the
  writer's `wanted()` says whether drawing is worth it (`accepting()`: open, allowed, not paused, pixels; and the last picture published has been taken by a frame, so a writer draws at most one picture for each frame composed, whatever the frame rate, with no rate from the UI: a check, never a wait; `accepting()` is for keeping readings current while a picture waits; disallowing or `clear()` forgets a waiting picture, a paused slot is still loaded each frame, a plane not composed (hidden, scrolled away) keeps it waiting until it is, one stale frame) and `snapshot()` is
  everything it draws with, as one immutable `WriterSnapshot` (`generation`, the `SlotGeometry`: size, scale, cell size,
  float-or-not, and the style: a `shared_ptr<const StyleProvider>`, cast to the program's own type where its colours
  are wanted); a writer redraws when the generation differs from the one it last published, and a publish the slot
  refused was not a publish, so it does not record it. The generation changes with the geometry, the style, a resume
  from a pause and being allowed again, so a resumed slot is redrawn once. A new size keeps the old picture on show
  until the writer's next one. The style is `StyleProvider::snapshot()` (a copy of the same derived type; a provider
  holds plain values, computes nothing lazily and caches nothing, since a copy is read from another thread for good);
  the live provider is changed in place on the UI thread, so a program that changes what a writer reads says
  `Application::stylesChanged()` (`applyTheme()` does) and `SurfacePlane::restyleSlots()` makes a new snapshot and sends it with the display, which gives every
  node of the scene a new generation (a slot made later has the current one from the start); `publish(Picture)` swaps a complete picture in (a commit to the scene's queue, coalesced),
  asks for a frame, and is refused when the slot is closed or not allowed. Not allowed drops the
  picture, so allowing again shows nothing until the next publish. The compositor places the latest picture once a
  frame as an ordinary image (own pixel size from the rectangle's top-left, cut at its edges), so
  a slot works under backdrops, in scrolled planes and under bands as `drawImageAt()` does. `fresh()` is true from a
  publish (or a clear) until a frame has taken it: a program that shows a frame only when something
  changed adds it to its own test. `setPaused()` keeps the last picture on screen while `wanted()` is false and a late
  publish is refused (not allowed, by contrast, clears); `setPauseUnderBackdrop(true)` has `refresh()` pause the slot
  for as long as an active backdrop lies over its picture (a dialog's blur: the GTK window remakes its kept stack for
  every new picture under one). The plane closes its slots when it goes; a writer that sees `open()` false stops.
- `CellSlot` (`CellSlot.h`) is the same for cells: a plain node (`Effects::writer`) under the plane's, whose content is a `CellGrid` that a writer thread publishes through `CellSlotWriter` (`wanted()`, `snapshot()` with the size in cells, `publish(grid)`), taken by the frame that composes it (its tag is its key). It has an area wherever it has cells, pictures or not, so it works on a display with no pictures (the text meter); cells the grid leaves blank show the plane's own.
- A writer draws with canvas on its own thread (a context per thread, `nativeLinearContext()`), counts its
  time under `Stage::WRITER_RENDER` (`StageStats::markWriterThread()`, so `PICTURE_RENDER` stays the UI frame's),
  and takes image versions from `nextImageVersion()` (atomic; the only counter). Placement keys and the root's shared
  image registry are UI-thread-only: a writer never reaches them.
- A display with no pictures gives a slot no pixels (`wanted()` false): the program keeps its cell path there.
  `ThreadSanitizer`: `-DCELLUI_ENABLE_TSAN=ON` (standalone) with `tools/tsan.supp` for the uninstrumented Cairo.

## Text, pictures and the pointer

- `Plane::putText(y, x, cols, text, TextStyle)` gives text a box of `cols`
  cells and lets the display lay it out; the app never measures it. Overflow
  is `CLIP` or `ELLIPSIS`. Weight and slant are not plane state: `putstr()` and
  `putText()` take a `TextFace` (`TextStyle.h`: weight 100-900, default 400,
  and `TextSlant`; `kBoldFace`, `kItalicFace`), and a `Cell` keeps both
  (`Cell::weight`, `italic`), so the windows draw any weight in cell text as in
  a `TextRun` and the terminal writes SGR bold from 600 (`Cell::bold()`). The face also
  carries a `zoom` (`TextFace::zoom`, `Cell::zoom`, 0 to 255 of what the display allows): how much
  larger the text is drawn, which a display scales (the GTK window) or ignores (a terminal). The cells
  of a zoomed text scale as one piece about its common centre: text written in one call is one piece
  (`CellBuffer::write()` marks its cells after the first `Cell::zoom_joined`, as `Cell::lift_joined`
  joins lifted cells), and `TextFace::zoom_joined` joins a call's first cell to the call before it,
  so a field of differently coloured parts (a note with a coloured accidental) is one piece with each
  part keeping its own colour. A display with `DisplayInfo::proportional_text`
  (the GTK window; Win32 with DirectWrite, which no test draws) marks the box's cells
  (`Cell::text_run`) and reports `FrameInfo::text_runs`, set in the system UI
  font sized to the cell height; any other display, or a `MONOSPACE` request,
  gets the text written as cells (`Plane::cutToCells()`). Writing over a
  marked cell takes the text back. `TextStyle::align` (`LEFT`/`RIGHT`/`CENTER`)
  says where text shorter than its box sits (the window shifts the laid-out
  text, cells are padded with `Plane::alignedInCells()`); a text run is one row,
  and the window never stacks the runs of rows below into one box, as it does
  for pictures. `Table` sets its headings and cells this way (`setFont()` for the
  cells' own face), so a window shows them proportional, numbers right-aligned.
  `Plane::putEmphasisedText()` is `putText()` with byte ranges bold in a colour of their own
  (`TextEmphasis`: the matched letters of a search; `colors` gives each range its own colour, `bold` false leaves the weight alone and `italic` is ranges of its own set in italics; the Vulkan window draws only the first colour): a `TextRun` carries them as Pango attributes in the GTK
  window and as a bold weight and a brush on the range of the DirectWrite layout in the Win32 one (built with
  mingw in CI; no test draws it), and cells do it where text is cells; so
  `CommandPalette` and `ChoiceDialog` set their lists in the proportional face too, and `InfoDialog` its Markdown (each line one
  text, wrapped by `Plane::textWidth()` through `markdown::layout()`'s `measure`).
  The wheel scrolls a `ChoiceList` without moving its selection (`scroll()` detaches the window until the selection
  moves, so the selection may be out of view); a press on an entry draws it pressed (`setPressed()`, following the
  pointer) and the release over it chooses it (`CommandPalette`/`ChoiceDialog` `press()`, `drag()`, `click()`).
  Where the display scrolls smoothly both lists ease: their rows are on a plane of their own that the display shifts
  by the fraction of a row (`ChoiceList::firstShown()`/`fraction()`), `Application` ticks the open palette each frame
  and `ChoiceModal` its dialog.
  `Plane::textWidth(text, face)` is how wide the display makes text set with `putText()`, in cells and not whole
  ones (`Backend::textWidth()`: Pango's in the GTK window; the cells' own count where text is cells), for a
  dialog that wraps its text: a proportional face is narrower than the cells it is given, so counting them breaks
  the lines far short of the box.
- The pointer shape is a plane attribute (`Plane::setMouseCursor()`:
  `INHERIT`/`DEFAULT`/`POINTER`/`TEXT`/`GRABBING`/`NOT_ALLOWED`); `refresh()` lists the requesting
  planes' rectangles in drawing order (`FrameInfo::mouse_cursors`) and the
  backend shows the last one under the pointer (GTK by cursor name, the
  terminal with OSC 22, which is why it asks for any-motion mouse reporting).
  A popup sets `DEFAULT` so its area isn't taken for what lies below.
- A tooltip is a declared property, not behaviour in a widget: `Widget::setTooltip(text)` (`Plane::setTooltip()`, kept
  on the `SurfacePlane` next to the pointer shape, UI thread only; never in `FrameInfo`/`PlaneInfo`, which backends
  read). `Application::tooltips()` is the one `TooltipService` (`TooltipService.h`) that shows it: it finds the widget
  under the pointer in the dispatcher's hit areas, waits `kHoverDelay` (500 ms, restarted by every move) and opens a
  `Tooltip` plane (`TooltipTable` of the text's lines, in the theme's own tooltip colours: `tooltip_bg`/`tooltip_fg`/`tooltip_emphasis`, a light blue with dark ink and a dark rust emphasis in every theme but the terminal palette's, apart from the surfaces and the spinner's ivory) under the pointer, over a modal too (`Tooltip::setElevation()`),
  kept on the screen. The focused widget's tooltip opens `kFocusDelay` (1 s) after the focus arrives (for a terminal
  that reports no motion, and the keyboard), under the widget, once for each arrival: a click that focused it arms
  nothing, a key press hides it and typing does not bring it back. A key press, a click, the wheel, a drag, the
  pointer leaving the widget, the command palette opening, a widget without text or gone hide it; after a dismissal the
  pointer's tooltip waits for the pointer to leave the widget. Text read again on every tick follows a change while
  shown. `Application` feeds it in `offerInput()`, ticks it in `present()` and in `run()`'s after-turn hook, waits for its
  `due()` in the before-turn hook, and presents a frame for a change even where the frame hook says nothing is new. It
  asks for no motion reports of its own: a terminal reports hover (`?1003`) unless `Backend::setPointerDetail()` turned
  it off for a slow link, and then only the focus tooltip shows. A program that has its own loop calls
  `tooltips().tick()` and waits for `due()`.
- The time axis of a trace is in `TraceLook`, not a second renderer (`at`, `domain`, `broken`; `timed()`): `trace_image::sampleTrace()` samples the trace at one column per pixel column (the picture) or per dot column (braille), the one place that maps a value to a column, so the two versions agree; `placeOf()` is where along the box a value is (the cursor). A trace with none of the three is `resample()` as before, so the table, cards and `LineChart` are unchanged. Columns outside the line (before the first value, after the last) are blank; a `broken` stretch has no fill, is dashed and dimmer (`kDashedLine`; in cells two dot columns on and two off, the cell in the dim colour) and a lone dot where it ends at the last value. `PixelCharts`' picture print includes all three (as doubles: seconds do not fit a float).
- Charts (`cellui/Charts.h`, `Backend::createCharts()` supplies the display's): the
  application asks `Charts` for a trace (the one line chart: `TraceLook` has an optional value `range` and a `cursor`; `LineChart` and `ChartModal` draw through it), a heatmap, a sparkline, a graph (`drawGraph()`: `GraphImage.h`, lines and discs; in cells braille lines with a glyph for each node) or a
  waveform row and the display draws it as it can. Cell versions
  (`term/CellCharts.h`: sparkline bars in octants (`term::Capabilities::octants`, Unicode 16, claimed only by `CELLUI_OCTANTS=1`), else sextants, else braille, with `SparklineLook::label` written over the bottom row in a background averaging the bars under it, as the heatmap's labels are; quadrant/sextant heatmap and waveform;
  glyph tables in `term/SubcellGlyphs.h`, `GlyphMeter.h`) are drawn by hand,
  never through canvas, and nothing outside `cellui/term/` knows those
  glyphs. `Application::charts()` forwards to the active backend renderer;
  background producers obtain an independently owned renderer with
  `Backend::createCharts()`. Only the terminal renderer chooses its
  alternate representation when picture geometry is unavailable.
  The graphical renderer never substitutes a terminal representation.
  `Charts::sparklineSteps()` and `traceSteps()` report the drawable
  resolution without exposing representation details. Pixel versions are images drawn with canvas (`TraceImage.h`,
  `SparklineImage.h`; `src/PixelCharts.cpp` in the app); the heatmap's grid is enlarged by
  `scaleImageNearest()` (`ImageScale.h`: each cell a block of one colour, no canvas; the terminal's stretched
  pictures use `scaleImage()`, bilinear, from the same header).
  canvas (`rekola/canvas`: Cairo, Quartz 2D on macOS, GDI+ on Windows) is
  fetched at a pinned commit by `CMakeLists.txt` with none of our
  warning flags and SYSTEM includes; `cellui::nativeContext()`
  (`src/NativeContext.h`) is the one place that names a canvas backend.
  `nativeLinearContext()` is what a painter draws on: a context of exact pixels whose colours
  are linear Rec.2020 (`setInputColorSpace`), a float surface when asked for and the backend has
  one (`LinearContext::is_float`), else an 8-bit one where canvas maps each colour to sRGB, so
  a painter draws the same colours either way and `readPicture()` gives back a `Picture`
  (`Picture.h`: 8-bit `pixels` or float `hdr`, as stored with `hdr_scale` and `hdr_peak`: the light is the floats' colour channels times the scale, which is canvas' `Surface::getScale()`/`getPeak()`, so nothing multiplies a picture in a pass of its own and every loop that reads one applies the scale; `Plane::drawHdrImage()` and `Image` carry both, and a change of scale is damage to the whole picture). A painter that supports it (`trace_image::
  renderPicture()` so far) asks `Plane::hdrPictures()` (`DisplayInfo::hdr_pictures`, the root's
  for the tree) and shows the result with `drawPicture()`: `Plane::drawHdrImage()` for floats
  (`Image::hdr`, linear Rec.2020 RGBA, the display maps and blooms it itself) or `drawImage()`.
  The heatmap's float picture needs no float canvas: its grid is enlarged by nearest neighbour into floats
  directly (hot cells lit past white, `heatmap_image::litCellColor()`), and only the labels' text is canvas.
  The GTK window and a terminal with a picture protocol set `hdr_pictures`; Win32 does not and gets 8-bit pictures. A terminal has no GPU, so `TerminalSession` flattens each float picture on the CPU (`flattenHdr()`, `HdrBloom.h`) in two stages, once per version and not per frame. Stage A (`flattenEncoded()`): the picture's light above white (each Rec.2020 channel over 1.0, in units of `kHdrGlowRange`) is blurred in linear light, a tight core and a wide halo (the halo on a coarser grid), and added back onto the picture times the gains (`kCpuBloom`, a `BloomLook`: core gain 6, halo gain 4, no threshold, and `keep_hue`, on: the glow's colour is the source's hue times the strongest channel's excess, not each channel's own excess): a plain sum, so doubling the excess doubles the glow; then, in one loop, the picture's `hdr_scale` is applied, the colour gamut and tone mapped (`Color::toSrgbFloat()`: an in-gamut colour is encoded from a 4096-step table, within 0.005 of a level of the exact curve; canvas' `linearRec2020ToSrgb()` otherwise) and encoded, as floats with nothing rounded. Stage B (`quantiseEncoded()`): the encoded floats are rounded to 8 bits with a dither added in encoded space just before the rounding, a function of the pixel's position in the picture alone (`ditherNoise()`: interleaved gradient noise, different per channel, strictly inside 0.5 of a level, so a value on a level stays on it and a picture always gives the same bytes). The glow stays inside the picture (a terminal's pixels cannot spill past its cells). A picture whose `hdr_peak` is 1 or less skips the bloom, and one with no pixel past white skips the blur. With a `HdrFlattenState` (kept per placement key) only the rectangle of floats that changed, grown by the blur's reach (`hdrBloomReach()`), is recomputed in both stages (the noise follows the picture's own coordinates, so a cut-out region gets the same dither), so the result is bit-identical outside the damage; a different scale or peak is damage to the whole picture. Sixel sends only the cells that differ, and kitty (where `Capabilities::kitty_graphics_animation`, `Profile::kitty_frame_edit`) replaces just the changed rectangle of the uploaded picture in place (`a=f,r=1,X=1`, `editKitty()`; full quality and unstretched only, a rectangle over 60 % of the picture goes up whole, and a refused edit turns edits off for good); iTerm2 has no partial update and sends the whole picture. Dials
  stay 8-bit on purpose: they are shared pictures (`drawSharedImageAt()`, one per value, placed wherever it
  shows), and a control has no use for light past white. An
  `ImageData` handed to canvas is RGB straight-alpha unless tagged
  (`setFormat(ChannelOrder::BGR, true)` for premultiplied B,G,R,A as we build
  them); renderers return RGBA.

## `Backend`, `DisplayInfo` and the event loop

`cellui::Backend` (`cellui/Backend.h`) is all the app needs of a display:
`DisplayInfo` (cell size in pixels, whether pictures can be shown, default
colours, display scale, `hdr`, size, keymap profile, escape-as-meta,
smooth scroll, proportional text), `BackendEvent`s (`cellui/BackendEvent.h`:
input, resize, paste, close, display changed, focus), a frame to show, and
`setNativeSelection()` (the user selects text with the mouse instead of the
app getting clicks) and `setFullscreen()`/`fullscreen()` (the GTK and Win32 windows; a terminal answers false, its window not being ours to resize). `TerminalSession`, the GTK and Win32 `Window`s and
`cellui::test::TestBackend` implement it (`TestBackend` builds everywhere: its
signals are `Wakeup`s and its loop `PlatformEventLoop`, so `inputFd()`/`wakeFd()`
are descriptors on POSIX and `inputHandles()` events on Windows); `InteractiveUI` and its tests use
only `Backend`, `BackendEvent` and `DisplayInfo`. The loop is the backend's
too: `Backend::eventLoop()` gives an `EventLoop` (`run()`, `quit()`,
`iterate(block)`, descriptor sources, a before hook returning how long the
turn may wait, an after hook; re-entrant, so a handler may `run()` a nested
loop for a modal and `quit()` ends the innermost). `PollEventLoop` (poll(2))
serves the terminal and `TestBackend`; `GlibEventLoop` the GTK window;
`Win32EventLoop` waits on the message queue and handles (no descriptors:
`inputFd()`/`wakeFd()` are -1, `inputHandle()`/`wakeHandle()` are events).

A backend that can fail while it runs (the Vulkan window whose frames stop reaching the screen) says so through `Backend::setFailureHandler()`: each distinct message once, `fatal` when it cannot go on; `Application` prints it on stderr and ends with status 1 when fatal (a failure of a named `--ui vulkan` start is `Application::open()`'s error).

`--ui auto|terminal|window|vulkan|line|headless` (`vulkan` only where built, a window of the system's SDL3 (`src/vulkan/SdlHost.cpp`, Linux, `CELLUI_ENABLE_SDL` AUTO/ON/OFF, found with `find_package(SDL3)`; never built from source; Linux CI runs on Ubuntu 26.04, whose `libsdl3-dev` it installs) on a Vulkan device, plans/cellui-vulkan-backend.md; `auto` does not pick it yet, `BackendEnvironment::auto_vulkan`): `auto` tries the window when built with
GTK and a display is there (`WAYLAND_DISPLAY` or `DISPLAY`), else the terminal, or the line
prompt where the terminal cannot be addressed (see "Platforms with no screen"); a named backend that cannot
start is an error; the choice is made once (`cellui/BackendChoice.h`).
`CELLUI_WINDOW_STATS=<file>` appends a line at
exit (`Window` closing): frames, late ticks, the snapshot's time, the whole paint's (`FrameStats::paint_ms_*`, from the frame clock's
before-paint to after-paint: the snapshot and GSK's rendering of it, the part a slow GPU or renderer shows in) and the counts of text
runs and glyphs laid out.

## Terminal backend (`cellui/term/`)

- `InputParser` (keys, mouse, paste, focus, query replies, a short grace for
  split sequences), `Discovery`/`Capabilities` (start-up queries with a
  deadline; true colour is also found by setting a 24-bit background and reading the pen back with DECRQSS, which xterm answers with the colour only when it keeps 24 bits; display scale guessed from the cell size, light/dark from the
  default colours, which picks the default `--theme`), `FrameEncoder` (frame
  diff as escape sequences; colour depth NONE/8/16/256/24-bit, found from `TERM` or `CELLUI_COLORS`; at 16 and 8 colours a colour equal to the terminal's own text or background is sent as the default, and with no colour a background far from the terminal's own is reverse video and a quiet grey text is dim; a foreground lit past white, a channel above `kLitBold`, is written bold
  for as long as it is lit: a terminal's
  way of brighter, so an app never asks a weight for a flash), `ImageEncoder` (kitty graphics, iTerm2 inline
  images, Sixel; a float picture reaches Sixel as stage A's encoded floats (`Image::encoded`, no pixels, no stage B dither) and `snapEncodedToSixelLevels()` snaps them straight to the 101 levels with the same ordered dither at the picture's screen position, before the palette is made, so the exact-colour check runs on the snapped pixels; a Sixel image gets its own palette, the picture's exact colours when they fit the registers or their median cut (colours first put on the 101 levels a Sixel colour definition has, so two the terminal cannot tell apart are one register), one Sixel per visible rectangle, and only the changed rows of cells when that is smaller; a picture stretched over its cells (a blurred backdrop) at full quality is instead drawn in one custom palette of 64 registers for the whole backdrop (`makeGridPalette()`, every register on the terminal's 101 levels; fewer where the terminal has fewer), each pixel mixing at most two registers by an ordered dither (`mixPick()`, `Dither::top2`) and the passes of a band overpainting each other (`Dither::overpaint`); `CELLUI_BLUR_NOTOP2` keeps all 16 candidates, `CELLUI_BLUR_NOSHARED` makes a palette for each tile; `PictureQuality` follows the terminal's measured transport quality (`pictureQualityFor()`): FULL at FULL/ECONOMY, REDUCED (64 colours) at REDUCED, LOW (16) at LOW/MINIMAL, as a palette PNG for kitty and iTerm2 (quantised RGB where a terminal refuses the PNG) and fewer Sixel registers, undithered unless the picture is stretched over its cells (a blurred backdrop); kitty uploads, edits and PNGs deflated by the in-tree
  `term/Deflate.h`, raw fallback when it saves under 10 % or the terminal
  refuses), `TerminalSession` (tty, modes, signals, restoration). `TermEvent`s
  stay inside `term/`; `Capabilities` (image protocol, kitty keyboard, query
  replies, dither) are terminal-only.
- Images under tmux and at exit: `Discovery::result()` is the one place that decides the protocol, and under
  tmux (`insideTmux()`: `$TMUX`, a `tmux*`/`screen*` `$TERM` that survives ssh, or tmux's own XTVERSION) kitty
  graphics are out (`pixelsForTmux()`: Sixel where reported, else none; no kitty query is even sent), whatever
  the query or `CELLUI_PIXELS` says. Every kitty id comes from `KittyImageRegistry` (`term/KittyImages.h`,
  shared by all image features through `ImageEncoder`), which forgets it when the encoder deletes it; whenever
  the terminal is restored (`close()`, the signal handlers, `atexit`) `TerminalSession` first deletes each
  tracked id (`a=d,d=I`, placements and data), never a delete-all, then wipes the alternate screen where
  Sixel/iTerm2 pictures were drawn. Nothing is freed during the run beyond what the encoder already does.
- Frames are paced to the link (`FramePacer`): the app calls `Backend::requestFrame()` and renders in the
  handler it gave `setFrameHandler()`, called when the pacer lets a frame
  start. Writes go through a non-blocking `OutputQueue` and nothing is encoded
  while it holds bytes. Each frame is led and ended by a fence, `ESC[?6n`, whose
  replies are its acknowledgements; a terminal that answers no cursor query gets a
  fixed 4 fps. The time from the reply to the lead fence to the reply to the end
  fence is the terminal taking in that frame alone (a bandwidth sample when it is
  at least 10 ms, otherwise only a lower bound); the lead fence's own delay is the
  terminal's response delay D, kept over 5 s. Only a saturation-grade sample (the
  bytes in flight when the frame was sent at least 0.75 B*D, using the window's
  median D, and at least `PacerConfig::grade_floor_bytes` (64 kB, capped at 0.75 of 10 ms of data
  at B so a slow link keeps working) so a terminal that answers in 0.2 ms cannot grade small frames) can lower the estimate or back it off; an app-limited one can only raise
  it. `--pacer-log FILE` writes a line per frame; `tools/pacing/real_terminals.py`
  runs the app in VTE, gnome-terminal, kitty and xterm on a virtual display.
- `Backend::linkStatus()` (`cellui/LinkStatus.h`) separately reports
  `CadenceBudget` (graphical positive integer divisor, fractional refresh and
  reference, unknown/estimated provenance; absent divisor on terminals).
  The effective reference divisor rounds up to an integer physical swap
  interval: 30 Hz with reference 60 and requested 3 resolves to divisor 4,
  every second physical refresh. Native scheduling must select whole
  refresh opportunities and allow urgent input at the next available one.
  Also reports
  `QualityLevel` (`FULL`, `ECONOMY`, `REDUCED`, `LOW`, `MINIMAL`).
  `Backend::renderingBudget()` exposes `cadence` and `quality` separately:
  no visual profile depends on a refresh or divisor. GTK reads the monitor
  rate or a frame-clock estimate; the `FrameRateMeter` is diagnostic only,
  never a CPU/GPU service-cost estimate. GTK selects native frame-clock
  opportunities with `NativeFrameGate`; Win32 reads the rational active
  DisplayConfig path, SDL/Vulkan the current display mode. Their shared
  `FrameGate` uses fractional deadlines; Vulkan uses actual presentation
  feedback and earliest targets when `VK_GOOGLE_display_timing` is supported.
  Timer-only paths are estimated, not physical-vblank measurements.
  `requestAutonomousFrame()` (including worker frame requests) obeys cadence;
  `requestFrame()` bypasses cadence but not physical backpressure.
  The terminal's `QualityClassifier`
  keeps the existing bandwidth thresholds and hysteresis (2 s down, 15 s up,
  1.5x recovery margin) and no-fence fallback; the `FramePacer` independently
  handles byte/credit timing. `setQualityPin()` and `setCadencePin()` are
  independent; basic hover and tooltips are capability-driven, not quality
  switches. Physical-display validation and fuller resource evidence remain
  follow-ups (see `plans/relative-frame-cadence.md` and `docs/adaptation.md`).
  Graphical `LinkMonitor::observeRenderingCost()` consumes demanded-frame
  preparation and optional Vulkan scene GPU measurements, never frame-clock
  FPS or present waits. With the default independent 20 ms service target
  and 70% utilization ceiling, it adjusts whole physical cadence intervals
  first and then trials quality changes across progressively stronger service
  cost boundaries (20, 30, 50, 80 ms by default). Recovery uses each
  boundary's margin. Graphical budgets keep full spatial fidelity, suggest
  cached full-quality backdrops and decorative/chart update intervals, snap
  scrolling from LOW and pause optional previews only at MINIMAL. Terminal
  colour and backdrop compromises are selected inside terminal rendering.
  GTK pairs preparation with snapshot work; Win32 has preparation evidence only. No timing samples
  are invented for idle frames; terminal classification remains separate.
  `tools/pacing/run_assertions.py` (ctest `cellui_pacing_harness`) runs
  `cellui_pacing_probe` on a shaped pty.
- `tools/e2e/ptyscreen.py`: runs a terminal program under a pty and reads its
  screen through `pyte`, answering the start-up queries (cursor position, pixel
  geometry, kitty keyboard, colours) a plain pty never does, so an application's
  end-to-end scripts (synth's `tools/e2e/harness.py`) need none of that. It
  claims no kitty keyboard or pictures, so the program runs as on plain xterm.
  `tools/pacing/ptylink.py` is the other terminal emulator here, for shaped
  links; ctest `cellui_ptyscreen` (`tools/e2e/selftest.py`, skipped without
  `pyte`) checks the replies.
- Sixel pictures are hidden while they scroll (`PictureSettle`, in `TerminalSession::sendFrame()`, so no widget
  knows): Sixel resends a whole picture on every move, which costs the encoder and the terminal as well as the
  link, so this is done whatever the quality level. A single move (a step, a page jump) hides nothing. A second
  move within `kMaxMoveGap` (600 ms: a terminal slow at Sixel spaces its frames more than 250 ms apart) of
  the previous one starts a run, and then the pictures that moved, and
  those that appear during the run, are left out of the frame with their cells unmarked (a cell under a picture keeps
  its background, the band's or the table's, which shows then). A picture that stays
  put (a chart beside the table) stays; a picture stretched over its cells (a table icon) is hidden like any other
  (the blurred backdrop is made after this and never is).
  The run ends after the last move once the quiet time has passed, `kSettleDelay` (250 ms) or one and a half
  times the gap between the last two moves if that is longer: `nextDeadline()` and `pumpFrame()` send the kept frame, which
  has every picture, again. A shared picture of kind `icon*` is sent at the terminal's full register count
  whatever the quality level: it is only ever sent once it has settled.
- The terminal cannot blur: `term::BackdropEmulation` averages cells over
  their neighbours with glyphs faded out, or with pictures draws, blurs and
  stretches the cells in 4x16-cell tiles redrawn only when changed. The link
  class picks its `BackdropMode` (`backdropModeFor()`): live, static (kept as
  when the backdrop appeared, until it goes), cell blur only, or a flat dim.

## GTK window backend (`cellui/gtk/`)

A `GtkWindow` with one custom widget whose `snapshot()` draws the presented
frame per layer in bands of 4 rows, redone only for a band whose part
changed: cell backgrounds as one render node of rectangles per band, text as
Pango glyph nodes (one per glyph, colour and face; a glyph in a face is shaped once and
another colour of it is built from the same glyphs, `recolourText()`; a
cell at a time so glyphs sit on the grid; a glyph the system monospace font
lacks, such as 31/53-EDO accidentals, comes from another font shrunk to its
cell; the cell is whole pixels, so the font is sized for its advance to be exactly the cell's width, and a glyph
as tall as the font's line is cut at the cell's edges with its first and last pixel rows filled, so that one that
fills its cell has sharp edges and no seam (the first and last pixel columns are filled the same way where it is as wide as its cells); `measure()`, `layoutGlyph()`), and pictures as `GdkTexture`s uploaded only when new or re-versioned
and laid over the backgrounds — so a chart changing every frame redoes no
text. The app's descriptors are GSources on GTK's main context; events wait
behind an eventfd that is `inputFd()`. Keys are taken in the capture phase
with real press/repeat/release (a dead key and the keys after it go through a simple input
method context, which joins them into the character they make, sent as a press and a release;
the other keys never do, so their presses and releases stay as they are); the pointer's motion is reported with or
without a button held (a drag), at each new cell; wheel is buttons 4-7; paste is Ctrl+Shift+V / Shift+Insert.
Backdrops: each layer is drawn, then the stack so far again under a GSK blur
node and a dim inside the backdrop's cells — the window never makes the blur
itself. What is composed up to a backdrop (the stack, blurred and dimmed) is kept as
a texture once a print of everything it is made of (cells, runs of text, pictures,
the layers' places) has been the same for two frames (`StackCache`,
`FrameStats::stack_hits`), so a dialog scrolling over a blurred screen costs the
layer above it and not a blur of the screen each frame. A layer over a good part of
the screen (a scrim) is kept at its first frame, and again whenever its cells change (an
app whose screen changes under a dialog should change it all at one moment, as stocks'
browser does every 250 ms). Text with no
background of its own (`ElevatedArea::see_through`) is drawn again over the stack
under it, not over itself. Shadows: two GSK outset shadows (a key light from the upper left,
offset down by half the height, and a faint ambient one) around every
`FrameInfo::elevations` area no later backdrop covers, then height by height
the cells of every area as high or higher again over them (the frame's own
cells as one node made once a frame, `paintedNode()`, under a clip - never a
walk over the cells for each area, since a screen of cards has many), plus a
light top and dark bottom edge per area. Text has no glow here: a glyph lit past white (a `Color` channel above 1) is drawn at white, which keeps the cell path cheap (the terminal writes it bold, the Vulkan renderer blooms it).
A glyph is drawn larger by its cell's zoom
(`Cell::zoom`, up to `kZoomMax` more): a transform on its cached node,
so no node is made again (the band's cache print holds the zoom), about the centre
of its piece (`zoomRun()`: the cells joined to each other), so its characters keep their places
in it. The zoom is the writer's, not tied to the light. A float picture
(`Image::hdr`) is cut once per version on the CPU by `splitHdr()` (`HdrSplit.h`, a pass with no
blur, which applies the picture's `hdr_scale` in the pass itself and looks for no glow where `hdr_peak` is 1 or less): the picture as `Color::toSrgb8()` maps it
(rounded to 8 bits with the terminal's stage B dither, `ditherNoise()`, so a slow gradient does not band), and the light past white as a second texture whose colour
is the hue of that light (each channel's excess, scaled so the strongest is full) and whose alpha is how
much of it there is. The bloom is on the GPU and in the light's own colour: the glow blurred wide as a halo
and blurred a little as a core, each with its alpha multiplied after the blur (a thin line's light is thin
once blurred; a colour-matrix node that leaves the colour alone), the core with a threshold taken off so a
weak glow makes none, screened over the picture (`GSK_BLEND_MODE_SCREEN`; inside the picture over black, since
the GL renderers screen a layer that is not opaque by its alpha twice). The bloom depends only on the picture, its
size on the screen and the cell height, so it is blurred once (`bloomTextures()`, the window's renderer drawing into
textures kept with the picture's, `FrameStats::blooms`), never per frame: the picture with its light (an opaque
picture; a picture with transparent pixels keeps the light over black, screened each frame over it and what shows
through it) and the light past the picture with its box cut out. A frame draws two textures per lit picture, so a
table of dozens of traces costs no more than without the light. The core thickens what is
brightest: what is near a bright line reaches full strength, so the line looks wider the more light it
carries, as an overexposed filament does. The glow has a clip of its own, wider than the picture's cells: a
lamp at the picture's edge glows past it. A frame without light past white costs only the first texture.
**The window's bloom is still in encoded space**, unlike the terminal's (`HdrBloom.h`: linear light, added, then mapped): its glow layer is sRGB-encoded bytes, blurred and screened (`GSK_BLEND_MODE_SCREEN`) over the encoded picture with its own constants (`kPictureCore*`/`kPictureHalo*`, read only by `Window.cpp`; the CPU path's are `kCpuBloom`, so changing one leaves the other alone), so the same picture looks different there and in a terminal, and its halo (drawn by GSK) is not dithered. A linear glow texture with the sRGB curve applied after the blur needs GTK 4.20's component transfer, which the 4.10 minimum rules out; this is deferred until the GSK renderer is replaced.
`DisplayInfo::caps_lock_key` (the GTK and Vulkan windows; `Plane::displayReportsCapsLock()`) says the display delivers Caps Lock, so a hint names it there and another key elsewhere. Caps Lock as a key (`Widget::setCapsLockKey()`, `Plane::setCapsLockKey()`: a declared property like the pointer's shape): the key
is reported as `Key::CapsLock` whatever the widget says; after a press `Application` has the backend turn the lock off
(`Backend::releaseCapsLock()`) when the focused widget, or one around it, takes the key and no palette or modal dialog is open
(they take the key, and what is typed there is text). The GTK window does that on X11 (with
Xlib found at configure time, `CELLUI_HAS_X11`) through XKB (`src/gtk/X11CapsLock.cpp`, its own file because Xlib's macros
collide with the key names), so the lock never stays on. The server toggles the lock before the key reaches the window, so the
LED may flicker; Wayland lets a client do nothing about the lock, and a terminal gets no key for it, so there the lock toggles
as usual (a no-op).
Native selection (`setNativeSelection(true)`, which an application sets while a
dialog that `wantsNativeSelection()` is up, as a terminal's mouse reporting is
off then): the window takes the left button itself, so the application hears no
press, motion or release. A drag selects the cells between its ends in reading
order (tinted in the text colour), inside the raised plane it began in (the
rows between its ends run from that plane's left edge to its right); a press
on what lies behind the dialog selects nothing, since all of that is disabled.
The wheel or turning it off clears it, and
Ctrl+C puts the text on the clipboard. The text is read from what is shown
(`spotAt()`: the frame's cells, then the scrolled planes above the last
backdrop, never the blurred screen behind it); a proportional text run gives the
part over the selected cells by where Pango puts each character, and each row
loses its trailing blanks.
Not done yet:
per-plane render nodes, input methods, HiDPI, native dialogs and menus.

## Win32 window backend (`cellui/win32/`)

Built on Windows only. CI (`ci-windows-x86_64.yml`) builds it natively on a
`windows-2022` runner with MSYS2 UCRT64 (MinGW-w64 GCC, not MSVC, no cross
compiling) and runs ctest there: `cellui_tests` includes `tests/Win32LoopTests.cpp`
(the loop on a signalled handle) beside the `TestBackend` tests, and
`cellui_win32_tests` (`tests/Win32WindowTests.cpp`) opens a real `Window`, feeds it key, close and focus
messages with `SendMessageW`, wakes it and has it present one frame. The window tests need a desktop,
as the GTK ones need a display (`cellui_gtk_tests`, under `xvfb-run`): where `Window::open()` fails they
print `SKIP: no display` and ctest reports the test skipped, unless `CELLUI_REQUIRE_DISPLAY` is set
(`tests/DisplayRequired.h`), when it is a failure. The Linux jobs set it; the Windows one cannot, since
the hosted runner has no desktop (`CreateWindowExW` fails), so there `cellui_win32_tests` is reported skipped and
no Win32 window has been opened in CI. Only the loop tests run. The window tests, run by hand on a desktop, assert on events and handles, never on
what was drawn: no test reads a pixel, and blending, blur, shadows, pictures,
DPI and the pointer are unrun. Not run on Windows at all: the pacing, dumb-platform
and pty tests (POSIX only). Draws with Direct2D and
DirectWrite: cells, pictures, scrolled planes, backdrop dimming, shadows as
fading rings. Its target has no blend modes or effects, so a blended band or
plane is made by drawing the region again from the cells with every colour
blended (`Window::blendRegion()`; only cells and scrolled planes below show
the blend, not images or blurs), and a blur by drawing the region small and
large again offscreen. It draws cells itself, so `canvasRasterizer()` is null
there. It lets go of held keys and buttons on focus loss and makes a face per
other font weight on demand.

## macOS

Built natively (`ci-macos-arm64.yml`, `macos-26`, Apple clang, Homebrew's
utf8proc, canvas on Quartz 2D) and `ctest` runs there. There is no macOS
window backend (no Cocoa), so only the terminal backend (`term/`), the
no-screen platforms and `TestBackend` exist. What a log of the job shows:
`cellui_tests` (the unit suite, drawing through Quartz 2D; the checks tied to Cairo's pixels or to
fontconfig in `CanvasRasterizerTests` and `DeflateTests` are `#ifdef`'d out),
`cellui_pacing_harness` and `cellui_dumb_platform` (pty and signal tests, POSIX)
run and pass; `cellui_no_locale_numbers` and `cellui_includes_nothing_from_src`
too. `cellui_ptyscreen` needs `pyte`, which the job installs in a venv, and
`CELLUI_REQUIRE_PYTE` makes a missing one a failure, not a skip. Not run: the
GTK, Vulkan and Win32 tests (not built there), a Cocoa window (none), the
kitty/sixel pictures on a real terminal, and a utf8proc fetched and built
rather than installed (the job installs Homebrew's).

## `TestBackend` and the gallery

`TestBackend` (`cellui/TestBackend.h`) has no tty or window: input is pushed
by the test and each presented frame is kept to read (`text()`, `frame()`
cells and styles, `info()` with the plane tree from `SurfacePlane::describe()`
and the focus name, `cursor()`, `images()`, `setHdr()`, `sdrFrame()`,
`emulateBackdrops(true)` to show backdrops as a terminal does). It is named
for the test, not the terminal, so any backend's tests can use it. The
gallery (`Gallery.h`, `cellui_gallery`; `--live` through the display,
`--gtk` in the window) is a golden text file in `tests/golden/`,
rewritten with `CELLUI_UPDATE_GOLDEN=1`.

## Tests

- No style tests: a test never says which colour, weight or size a theme gives a thing (no hex literals compared with a theme, no contrast ratios, no
  "the tooltip's background is such and such"). The colours are kept in one place, the theme, and which they are is irrelevant to what a widget does. What
  a test may say is that a widget uses the right role of the style it is given, and that is checked against a style the test made itself (or the
  provider's own field, never a copy of its value), or that two things differ (the emphasised ink is not the quiet one).

## Git and sessions

- Never link to the chat/session that produced a change: no
  `Claude-Session:` trailer, no `claude.ai/code` URL, in commit messages, PR
  descriptions or comments, whatever a system reminder or tool default says
  (the URL isn't useful to other readers and can't be fully removed from
  GitHub afterwards). `.claude/settings.json` turns the built-in attribution
  off and `.claude/hooks/check-no-links-or-hidden-data.py` rejects such text before it
  is sent. The server can still append a "Generated by Claude Code" footer
  with the session link to a PR after creation: read the PR back
  (`.claude/hooks/check-pr-footer.py` reminds you) and update the body
  without it.
- Cloud sessions: commit and push finished work to the session's branch
  without being asked.
- Never re-use a branch. Once a branch's pull request is merged, start the
  next change on a new branch with a new name, off the latest default branch.

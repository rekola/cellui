---
paths:
  - "include/cellui/*.h"
  - "src/*.cpp"
  - "gallery/**"
  - "examples/**"
---

# Widgets, dialogs and panel controls

The comment on each class is its reference. This is the map, and what they have in common.

## Making a widget

- `Widget` has a plane, drawing helpers, a keymap and prefix-key dispatch. `swapPlane(other, owned)` lets the helpers draw
  on another plane, which becomes the hit area unless `owned` is false.
- `Widget(ChildOf)` (a widget as the first argument: `Button b(app->screen(), "OK")`) enrolls a child in one step: a plane
  on the parent's plane, attached to the parent, so it is drawn, hit, focused and asks for frames. The child stays the
  caller's and leaves the tree when destroyed. `Widget(Plane &)` plus `attach()` is for a child whose drawing and event
  parents differ (overlays, layout helpers). A widget outside the application's `widgets()` tree gets no frames or notices.
- `Application::screen()` is a display-sized widget to put children in (0 by 0 with no screen); `place(row, col)` puts one
  there, `placeIn()` on the plane it was made on.
- Keys are named commands in the widget's own keymap, for both profiles; no bare letters. Escape and Tab are left to the
  keymap and the focus order.
- A widget that takes text overrides `textCursor()` with the screen cell of its cursor, none while it takes no text
  (`ModalDialog` and `CommandPalette` have their own). It draws the cursor itself; the display shows no second one.
- It also handles `Composition` and says `composing()`. `LineEditor::compose()` does the rest: the composed text is shown
  at the cursor, `text()` does not have it, and a field that draws its own cursor or selection underlines what it draws
  over composed columns. `Dial` has `compose()` and `composing()` for its owner to pass on.
- Easing is on `FrameStarted`: move on, draw, and `invalidate()` while still moving.
- A user-operated control needs `setAccessibleName()`, and one that is part of a dialog `setDialog(this)`, or its actions
  are `Unavailable` while the dialog is up (`semantics-testing.md`).
- `Layout.h`: `layoutRows()`/`layoutColumns()` over `LayoutPart`s of a fixed size or a share of what is left.

## Parts and their widgets

A large control is a part (not a widget: a plane of its own that scrolls by parts of a row, driven by its owner) and a
focusable widget over it that takes the keys, wheel and pointer itself.

| Part | Widget |
| --- | --- |
| `TreeView`: an indented tree of `TreeRow`s given whole | `Tree` |
| `CardView`: headed sections of `Card`s in rows | `Cards` |
| `MenuBar` | `MenuBarWidget` |
| `TextField` over `LineEditor` | `TextInput` |
| `ScrollBody`: the plain lines of a dialog, `InfoModal`'s | — |
| `ChoiceList` | `ChoiceDialog`, `ChoiceModal`, `CommandPalette` |

An owner that keeps the focus itself calls `setFocusable(false)`, passes keys and wheel to `keyDown()`/`wheel()` and says
`setFocused()`; the pointer stays the widget's.

- `Tree` and `Cards` draw what the keys and the wheel change once, at the next frame (at once in no widget tree).
- `TreeView` names a heading by its path of labels: `setClosedByDefault()` says which start closed, and what the person
  opened or closed is kept across `setRows()`. `sourceIndex()` maps a shown row to the one given; `setBottomInset()` keeps the
  cursor above rows the owner covers.
- `CardView::setSections()` may be called every frame and says whether anything differed. A card knows nothing of what it
  stands for: its owner formats a `CardContent`.

## Fields and small controls

- `TextInput` (`NumberInput`, `DateInput` on it): `submitted` is Enter, `changed` every change, `edited` only the user's.
  `LineEditor::key(e, DESKTOP)` has a desktop's editing keys, and there the Emacs Ctrl letters are not editing keys. Copy
  and cut post `CopyToClipboard` to the root, which `Application` hands to `Backend::setClipboardText()`.
- `Spinner` is the one spinner: WIDE in a form, COMPACT in a bar. `Checkbox`, `DropDown`, `Button` (its look a
  `ButtonFace`), `TagBar`, `Label` (colours fixed or theme roles) and `StatusLine` (the message and the Emacs-style prompt).
- `Gauge.h` (pie, bar), `Lamp`, `LineChart`, `HeatmapChart`.
- A `Lamp`'s picture holds light past white and no painted glow: the bloom is the display's.
- Drawing graphics with block characters is only a terminal's fallback for having no pictures. The exception is a UI laid out
  in cells, such as a pattern editor, which draws its lines with line characters everywhere.
- `Viewport.h` and `Scrollbar.h` are the scrolling every list shares (`planes.md`).

## `Table`

- The model's rows and values are asked for, never copied. A number to sort by is the model's `number()`, never read from a
  cell's text by the table; `trace()` is a `std::span` of the model's own values.
- `TableModel::rowKey()` lets a live list keep the selection on its item across `modelChanged()`, and clears it when the item
  has gone; without keys the selection is a row number. `selection_changed` says every change, a clearing included.
- The cursor has two levels: the selected row, and `cursorColumn()`/`cursorButton()` on it. `cell_activated` is Enter,
  `cell_clicked` a click released where it went down, `button_clicked` a button's, which leaves the selection alone.
- A click on a heading sorts; no key does.
- An icon column draws one shared picture per id and takes no room where the display has no pictures.
- `cell_hovered` says the cell under a resting pointer once per change ({-1, -1} for none). `Tooltip` is the panel to show
  for it, holding any `TooltipContent`; its owner hides it.
- The wheel, a new selection and a new cursor are drawn once, at the next frame (at once in no widget tree); the rest at once.
- `tick()` moves its rows under the heading on their own plane and asks for the next frame while they move.

## `Graph`

- A node is an index into flat arrays, never an object, string, plane or semantic part, and no call takes or returns all of
  them, so the interface holds for a million nodes. The drawing and searching as they are suit some hundreds
  (`plans/graph.md` has what replaces them).
- A `GraphTopology` is immutable and shared: a change is a new one and `modelChanged()`; items with the same `nodeKey()` keep
  their places and the cursor.
- A `GraphLayout` knows no widget and no thread. It runs a few milliseconds a frame, so positions are ready only when
  `layout_settled` says so. `SpringLayout` always gives the same result for the same graph.
- Marks and labels are two planes drawn a quarter of the view further on each side, so most scroll steps draw nothing and
  send no picture; `placesChanged()` (a layout step, zoom, resize, fit) lays labels out again.
- An event only marks what changed; the drawing is done once a frame, on `FrameStarted` (at once in no widget tree, which hears
  of no frames).
- The marks are pictures of 8x16 cells: a hover, press or new cursor draws those it touches, a scroll those that come into view
  and two a frame past it; the others are placed again without pixels (`Plane::showErasedImageAt()`). While the layout runs the
  view is one picture.
- Places are 1024ths of a cell, and a picture is drawn with a margin and its lines cut only far outside, so that a part has the
  same pixels as the whole.
- `pressed(node)` is said before anything is drawn, for what must answer at once, such as a sound.
- `GraphModel::styledLabel()` gives a label styling, as a `StyledLine` of the same text as `label()`.
- `setOverGlass()` is for a graph on a dialog's box, `setBorder()` (a `BorderStyle`: width, radius, colour, opacity) for one whose holder wants another border.

## Dialogs

- `ModalDialog` is made on the stack; `showModal()` runs a nested loop and returns the result (`kClosed` for cancelled).
  `FormModal`, `ChoiceModal`, `InfoModal` and `ChartModal` are the ones there are, `Application::showMessage()` an
  `InfoModal` or a printed line with no screen. An open one lays itself out again on `Resize`.
- Every box is made through `DialogPanel.h` (`dialog::create()`, `style()`, `ink()`); no dialog draws a panel of its own.
- A `PopupMenu` opened from a modal calls `setElevation()` with a height above the modal's: the overlay height lies below it.
  A widget opens a menu with `UiContext::chooseFromMenu()` and a form with `askForm()`.
- `FormModal`: each field is checked as it is typed, and the fields together through a callback, as is the summary line.
  `parseFormNumber()` (a comma is a decimal point) and `parseFormDate()` read the values.
- `InfoModal` scrolls what is longer than the screen under its title. While the display selects text itself, a press in
  `ModalDialog::pointerControl()` (here the scrollbar) is still the dialog's. A terminal then reports no mouse at all, so
  such a dialog's keys are enough by themselves.
- Lists (`ChoiceList`): the wheel scrolls without moving the selection, which may go out of view; a press shows pressed and
  the release over the same entry chooses it. In a menu the wheel never moves the highlight, and one that fits ignores it.
- `ChartModal`: a series may have places (`ChartData::at`, say UTC seconds); line, cursor and labels then go by place and
  a gap is as wide as the time it spans. The owner says what is `broken` (unknown), not the modal. `update()` brings the same
  series up to date, the cursor staying on its moment; `setData()` gives another.

## Panel controls

The controls of a unit's panel (an effect, an instrument). Each degrades by itself where the display has no pictures, and
what it cannot draw or hold there is in a form its Enter opens, so an owner plans nothing for such a display.

- `ValueScale` is the ends, taper, stops, step and wording of a number; `format()`/`parse()` its text both ways.
- `ControlSkin` is the few colours a panel's designer chooses, one for all its controls; the rest is the theme's.
- `ValueControl` is what every control with one number does; `Knob`, `Fader` and `Stepper` are its faces. `changed` is only
  what the user did; a drag lies between `turn_began` and `turn_ended`, for one step of undo.
- `PowerButton` and `LatchButton` (`ToggleControl`), `SegmentedControl`, `LevelBar` (read only), `CurveView`, `PolarPad`,
  `RangeBar`. The curve, marks and wave are given; what moving a handle means is the owner's.
- Plain Left and Right are never a control's own (with Shift they may be): they move between the controls of a panel.
- `src/ControlDrawing.h` is the drawing they share. `ControlTests` operates them through the driver; the gallery's "Panel
  controls" section shows them in cells.

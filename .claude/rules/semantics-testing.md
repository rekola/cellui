---
paths:
  - "tests/**"
  - "gallery/**"
  - "include/cellui/testing/**"
  - "src/testing/**"
  - "include/cellui/{TestBackend,Gallery,Semantics,DialogNode}.h"
  - "src/{TestBackend,Gallery}.cpp"
  - ".github/workflows/ci*.yml"
---

# Semantics and testing

## Semantics

- A control says what it is: role, accessible name, value and actions (`semantics()`, `perform()`).
- A composite control describes its model's items as `SemanticPart`s (`semanticParts()`, read from the model when asked, never
  kept; nested). `performPart(id, request)` acts on one by an id that stays the same while the item is in the model: a
  `TableModel::rowKey()` where there is one, else the place; a tree item's path of labels.
- `Graph` lists only the node under the cursor; `performPart()` takes any node's id ("k" and its key, or "n" and its index). A
  picture has no parts: `ChartModal`'s line is reached through its `Cursor` and `Reading`.
- Dialogs are not widgets but `SemanticDialog`s. While one is up a `DialogNode` puts it in the widget tree. Only the dialog that
  has the input acts: an outer one reads as disabled and its actions are `Unavailable`.
- `MenuBarWidget` has no action of its own, so it needs no accessible name; its sections have theirs.
- `FormModal`'s fields are parts `f<n>`; Press on OK is Enter, so it is `Unavailable` while something is wrong.

## The driver (`cellui/testing/Driver.h`, target `cellui::testing`)

- The real application on a synthetic display with a `ManualClock`, operated by what controls mean. It is linked by tests, never
  by a program.
- `find(Role, name, within)` gives a `Target` resolved afresh at each use: a control that went reads as `Role::None`. Zero or
  several matches give an invalid one, and `error()` says why. `parts()`/`findPart()` reach a control's items.
- `act()` and `press()` take the accessibility route; `type()`, `key()` and `sendKeys()` go through the display as a person's
  input does; `command()` runs one by name.
- `advance()` moves the clock and `settle()` is bounded. `nextTurn()` runs a script in the next turn of whichever loop is
  running, a modal's nested one included. `modal()` is the innermost dialog.
- No widget pointer, plane or cell is part of it. `frameText()` and `resize()` are the visual extension.

## `TestBackend` and the gallery

- Frames made by the render worker are tested with `tests/StallingBackend.h`, whose own functions read what was shown.
- `TestBackend` has no tty or window: a test pushes input and reads each presented frame (`text()`, `frame()`, `info()`,
  `cursor()`, `images()`). `emulateBackdrops(true)` shows backdrops as a terminal does. It builds everywhere.
- Push a click, `settle()`, read the whole frame: the same path as `run()`.
- The gallery (`Gallery.h`, `cellui_gallery`) is a golden text file in `tests/golden/`, rewritten with
  `CELLUI_UPDATE_GOLDEN=1`.

## Test programs

- `cellui_tests` is the unit suite. `cellui_scene_tests`, `cellui_compositor_tests` and `cellui_widget_tests` link only their own
  layer, so they fail to link when one reaches into another.
- `cellui_gtk_tests` and `cellui_vulkan_tests` run under `xvfb-run` where it is there. A window test with no display is reported
  skipped, or fails under `CELLUI_REQUIRE_DISPLAY`, which the Linux jobs set (`tests/DisplayRequired.h`).
- `cellui_pacing_harness`, `cellui_dumb_platform` and `cellui_ptyscreen` drive programs on a pty (POSIX; the last is skipped
  without `pyte`).
- Linux x86-64 CI runs on Ubuntu 26.04, for its `libsdl3-dev`.

---
paths:
  - "include/cellui/*Event*.h"
  - "include/cellui/{Input,InputDispatcher,KeyReader,EscapeCoalescer,KeyStroke,KeyStrokeNames,Keymap,KeymapProfile,Shortcut,Command,CommandRegistry,Signal,DragDrop,ThreadPosts,UiPoster,Wakeup,UiClock,Widget,WheelAcceleration}.h"
  - "src/{KeyReader,EscapeCoalescer,KeyStrokeNames,ThreadPosts,Wakeup,Widget}.cpp"
  - "tests/{Event,Input,KeyReader,EscapeCoalescer,Keymap,ThreadPosts,UiClock,Widget}Tests.cpp"
---

# Input, events and time

## Keys

- `Input` is what a display reports (key id, modifiers, position, kind). Only the root (`InputDispatcher::offer()`) and the
  key reader see it: a widget takes the structs of `InputEvents.h` (`on<KeyDown>()`) or plain values from its owner.
- `KeyStroke::parse()` reads both spellings that `describe()` writes (`C-x`, `Ctrl+X`). `Keymap::bindingFor()` gives the
  simplest binding as a person reads it; `allBoundIn({&a, &b})` checks every bound name is in one of several registries.
- There are two profiles, terminal (Emacs) and desktop (`KeymapProfile`).
- A window and a terminal with the kitty protocol report Shift as a key of its own (`isShiftKey()`; the terminal the other
  modifiers too). No modifier is a keystroke: it leaves a pending prefix as it is.
- A pending prefix is echoed ("C-x-") only after a second without its second key.

### Escape as Meta

- `KeyReader` (over `EscapeCoalescer.h`) folds a bare ESC followed by a character key, Enter or Backspace into one Meta event,
  as Emacs does. An arrow or function key after an ESC is itself. The coalescer has no timing window; the reader adds a
  deadline (`setEscapeDeadline()`, 1 s, 0 for ever) after which the ESC stands alone.
- A widget that `wantsBareEscape()` gets the ESC at once, then `bareEscapeBecameMeta()` if a key folds into it (undo what was
  done) or `bareEscapeStood()` when it stood alone. The latter is when to say what the "ESC-" echo would have covered, after
  `Application::clearEscapeEcho()`.
- Where the display reports releases (kitty), a key pressed while ESC is held is Meta, the deadline counts from the ESC's
  release, and `takeEscapeOnRelease` makes a widget's take wait for it too.

## Where text is taken

- Each frame the application asks what has the input for its text cursor: the palette, else the modal dialog, else (with no
  prompt open) the focused widget's `textCursor()`. `CursorRequest::takes_text` carries the cell to the backend. Nothing is
  set on a plane, so nothing is left behind by a field that lost the focus or went.
- A field draws its own block cursor, so its request is not `visible`: a terminal shows no cursor there, as before. A prompt
  (`Reader`) has no block and shows the display's caret. `Dial`'s entry, which has no focus of its own, puts a
  `CaretShape::HIDDEN` caret on its plane.
- Text an input method is still composing comes as `BackendEvent::Type::COMPOSITION` and goes, as `Composition`, where
  text is taken: the palette, a dialog (`compose()`), a `Reader`, else the focused widget. When that changes, the field
  no longer says `composing()` or the window loses the focus, the application sends the old one an empty `Composition`
  and sends the backend a `ClearComposition`. No field has to do that itself.

## Events

- An event is any struct; widgets form a tree with `attach()`/`detach()`. `handle<E>()` is a widget's own handler, kept as long
  as it is; `on<E>()` returns a `Connection` to keep, for a handler on another widget.
- `post()` goes to a target: capture down, bubble up. `postToRoot()` goes in tree order and stops at the first
  `Handled::yes`. `broadcast()` reaches every handler whatever the others return, and is for notices: `Resize`,
  `StylesChanged`, `Invalidated`, `FrameStarted{seconds}`.
- `Signal<Args...>` with an RAII `Connection` is point to point and synchronous on the UI thread. It tolerates handlers that
  disconnect, connect, re-emit or destroy the owner while it emits.
- `Resize` is broadcast after the root plane has its new size and before `Application::resized`.
- `invalidate()` broadcasts `Invalidated`, which the application turns into one coalesced `requestFrame()`.

## Dispatch (`InputDispatcher.h`)

- Keys go to the focused widget. One that is hidden (itself, a container or a plane) or no longer focusable loses the focus
  with a `FocusOut`, keys go to the root and Tab skips it. A widget with no plane is never hidden.
- An event carries the number of the frame that was on the screen when it was collected (`BackendEvent::generation`), and a
  pointer event is tested against that frame's hit areas (`FrameFeedback`), not against a newer one's.
- Pointer events go to the topmost widget in those areas, with a grab from press
  to release and `Enter`/`Leave` from successive hit tests. The root sees every pointer event first.
- A control that acts when it is let go asks `Widget::pointerOver(event)`, which goes by those areas too (`MouseUp::over`), and
  not by its own place: it may have moved since.
- Modal layers, the menu and the status line are capture handlers on the root, ahead of the focused widget, so a key is
  offered to the dispatcher once. A fresh left press activates the widget under it unless one of those swallows it.
- A drag is a `MouseMove` with the held `buttons`, to the widget that got the press, on every display: the terminal's "press
  again" is turned into motion in `toInput()`.
- `KeyDown::release_reported` says this key's release will come. `getFx()`/`getFy()` are the position within the cell
  (windows, and terminals with mouse mode 1016). `DisplayInfo::key_release`, `precise_mouse`, `hover` and `drag_drop` say
  what the display reports.

## Drag and drop (`DragDrop.h`)

- With the button held, the source posts `StartDrag{this, DragPayload{kind, data}}` to the root once `dragStarted()` says the
  press has moved enough. `Handled::no` means the display has none, and the widget carries on as before.
- The widget under the pointer gets `DragOver` on every move, the starting one included, and accepts by returning
  `Handled::yes`; then `DragLeave` or `Drop`. The source gets `DragMove` and `DragEnd{dropped}`, and no `MouseMove`/`MouseUp`.
- Escape cancels, and the rest of that gesture goes to nobody.
- `DragGhost` is the plane that follows the pointer, made by the source on `StartDrag` and dropped on `DragEnd`. It is at
  the modal elevation with `setElevationArea(false)` (its raised cells are the lighting), and has a one-cell margin above and
  left for the slivers of a picture shifted by part of a cell. On a terminal it moves by whole cells.

## Other threads

- `Application::uiPoster()`: `post(fn)` runs `fn` on the UI thread and then asks for a frame. It does nothing once the
  application is gone.
- `ThreadInbox` posts events to the root, dispatched at the start of every loop turn and in the turn a post woke. `addRing()`
  adds a `RealtimeRing` for a producer that must never allocate or block (trivially copyable, at most 64 bytes).
- `EventLoop::wake()` works from any thread. `run(opener)` with `deleteLater()` is for widgets given up inside nested runs.

## The UI clock (`UiClock.h`)

- `UiContext::clock()`, `Application::now()`, `Plane::uiNow()` and `Widget::uiNow()` are the one time UI-thread code reads:
  animations, tooltip delays, the escape deadline, the prompt's quiet time. It is the system clock until `setClock()`.
- With a `ManualClock` a frame eases by the time the clock moved. Such a program is stepped (`step()`/`settle()`): `run()`
  sleeps by real time for what the clock says is due.
- Not UI time: the backend's pacing and deadlines, frame preparation measurements, audio time, wall-clock timestamps and an
  `Input`'s own timestamp.

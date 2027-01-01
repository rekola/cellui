---
paths:
  - "include/cellui/{Application,Backend,BackendChoice,BackendEvent,BackendRequest,BackendState,DisplayInfo,EventLoop,PollEventLoop,PlatformEventLoop,CommandRegistry,Command,Shortcut,CommandPalette,LinkStatus,CadenceBudget,RenderingBudget,FrameGate,UiContext}.h"
  - "src/{Application,BackendChoice,EventLoop,PollEventLoop,CommandPalette,LinkStatus}.cpp"
  - "tests/{Application,BackendChoice,EventLoop,CommandPalette,LinkStatus,FrameGate,RenderingCost}Tests.cpp"
  - "examples/**"
---

# `Application`, `Backend` and the loop

## `Application`

- It is a program's whole connection to the display. `Application app(argc, argv)` keeps a failed start in `error()`, and
  `run()` then says it and returns 1; `Application::open()` gives nullptr instead. It reads `--ui` and `--theme`.
- It owns the screen-sized root plane, the root widget, the dispatcher, the key reader, the theme, the charts and the loop. A
  program names no platform: it builds widgets on `root()` or `screen()`, lays them out from `rows()`/`cols()` and on
  `resized`, and calls `run()`.
- `quit(status)` ends the application's run and every modal run open above it (`EventLoop::quitAll()`); `EventLoop::quit()`
  only the innermost.
- `run()` asks for a frame when the display reported something, never for a bare wake.
- A program with work of its own adds sources and timers to `eventLoop()`; `setBeforeTurn()`, `setAfterTurn()` and
  `setFrameHook()` (draws, and says whether the frame is shown) are for what belongs to every turn.
- `step()` is one turn, `step(StepMode::WAIT)` one that sleeps until there is something to do: with `quitting()` and
  `exitStatus()` a program can drive the loop `run()` drives. `settle()` turns until nothing is left to do.
- `frame_started` says how long since the last frame.

## Commands and keys

- `command(Command{name}, description, Shortcut{keys}, fn)` defines and binds in one step. It returns an empty `Command`,
  changing nothing, for a name already defined or keys that cannot be bound (`Keymap::canBind()`).
- `commands()` (`define()`) and `keymap()` (`bind()`) do the halves. Built-ins (`defineBuiltin()`, `bindDefault()`) give way
  to a program's own: `quit` (C-x C-c, Ctrl+Q), `command-palette` (M-x, Ctrl+Shift+P), `redraw-screen` (C-l).
- Taking the keys of `quit` does not replace the command: a program that asks about unsaved work defines its own `quit`.
- A key goes to the focused widget, then the keymap, and a Tab that nothing took moves the focus. The key after a prefix is
  the prefix's whatever has the focus. `setKeymapOrder(KeymapOrder::PROGRAM)` leaves the keymap to the program, which offers it
  a key with `offerKey()`.
- `message` says "C-x-", "C-x C-z is undefined" and "ESC-" for the program's echo line.
- The open palette takes every key and pointer event; the chosen command runs once it has closed.
- A program with several registries gives an `Application::CommandSource`: the palette lists its commands too, and `execute()`
  and the keymap reach them for a name `commands()` does not have. `bindingFor()` asks the source first.

## `Backend`

- All the application needs of a display: `DisplayInfo` (what it can do), `BackendEvent`s, a frame to show, clipboard,
  `setNativeSelection()` (the user selects text and the application gets no clicks), `setFullscreen()` (windows only).
- `TerminalSession`, the `Window`s, the Vulkan `Backend`, `NoScreenBackend` and `test::TestBackend` implement it.
- **While it runs the application asks the backend nothing.** `takeState()` gives it a `BackendState` at the start, and events
  carry what changed: `RESIZE`, `DISPLAY` (a whole `DisplayState`: size, `TextMeasure`, charts), `LINK`, `FULLSCREEN`,
  `VISIBLE`.
  `Application` keeps the last and answers `display()`, `linkStatus()`, `renderingBudget()` and `fullscreen()` from it, so what
  was asked for a moment ago shows only once the loop has turned. New state of a backend goes this way too, never by a call.
- What it wants done is a `BackendRequest`, a value without an answer (`send()`): the clipboard, full screen, the pins, pointer
  detail, native selection, a full redraw. `Application` has a function for each. Whether a display can go full screen is
  `DisplayInfo::fullscreen`.
- A backend implements `readEvents()`; `poll()` fills in a `DISPLAY` event, joins sizes that follow each other, and adds `LINK`
  and `FULLSCREEN` where they differ from what was last told. An event of the backend's own goes through `report()`.
- `LinkStatus::revision` goes up with a change worth showing, and only then `Application::link_changed` is emitted. `LINK`,
  `FULLSCREEN`, `VISIBLE` and `FAILURE` ask for no frame.
- **While `VISIBLE` says the window cannot be seen, what moves waits**: a frame asked for from within a frame
  (`requestFrame()` in `FrameStarted`) and every `requestAutonomousFrame()` are kept for when it is seen again. One that new
  data or an event asks for is made. Only the Vulkan window says so; the others are taken to be seen.
- One that fails while it runs reports a `FAILURE`, each message once; `Application` prints it and ends with status 1 when it
  is `fatal`.
- `Backend::eventLoop()` gives the `EventLoop`: `PollEventLoop` (the terminal, `TestBackend`, Vulkan), `GlibEventLoop`,
  `Win32EventLoop`.
- A backend is a source of its loop like any other: it implements `prepareWait()`, `checkWait()`, `cancelWait()` and `readEvents()`,
  and its events go to `setEventHandler()` one at a time, so that those behind the one that opened a dialog reach the dialog.
  What it waits for and how is known to nothing else.

## The event loop (`EventLoop.h`, `EventSource.h`)

- One turn: every source says what it waits for (`prepare()`), one wait for them all, `check()`, `dispatch()` in the order they
  were added. Each gets its own `Wait` entries back; several sources may watch one descriptor.
- A source is in the loop while its `Connection` lives: keep it. Removing one in a handler, its own too, is safe.
- What was prepared is checked or cancelled, whatever ends the turn (`Turn`, by its destructor). A source removed by another's
  `prepare()` is out of the wait.
- A handler may `run()` a nested loop for a modal. A source whose handler is running is left out of it unless it is
  `reentrant()`, which the backend's input, the wakeup and the application's deadlines are.
- Timers go by the UI clock. A repeating one keeps its phase and skips what it missed.
- A platform's loop overrides `wait()`, which calls no handler, and `serve()` where it has a queue of its own (GLib's context,
  window messages): that runs once every source is checked, and what it gave one (`pending()`) goes out in the same turn. A new kind of thing to wait for is a source, not a new virtual.

## Choosing one (`BackendChoice.h`)

- `--ui auto|terminal|window|vulkan|line|headless`, else `CELLUI_PLATFORM` with the same names. The choice is made once, and a
  named backend that cannot start is an error.
- `auto` is Vulkan where built, else the window, where a display is there (`WAYLAND_DISPLAY`, `DISPLAY`), else the terminal, or the line
  prompt where the terminal cannot be addressed (`no-screen.md`). One that cannot start (no hardware
  Vulkan device) gives way to the next.

## Cadence and quality

`docs/adaptation.md` is the full account, `plans/relative-frame-cadence.md` the open follow-ups.

- `linkStatus()`/`renderingBudget()` report two separate things: `CadenceBudget` (a whole divisor of the refresh;
  none on terminals) and `QualityLevel` (`FULL`, `ECONOMY`, `REDUCED`, `LOW`, `MINIMAL`). No visual profile depends on the
  refresh or the divisor. `setCadencePin()` and `setQualityPin()` are independent.
- `requestAutonomousFrame()` (animations, worker requests) obeys the cadence; `requestFrame()` bypasses it, but not physical
  backpressure.
- The effective divisor rounds up to a whole swap interval: at 30 Hz with reference 60, a requested 3 becomes 4.
- `NativeFrameGate` selects GTK's frame-clock opportunities; `FrameGate` uses fractional deadlines for Win32 and Vulkan, the
  latter with presentation feedback where `VK_GOOGLE_display_timing` is there. Timer-only paths are estimates.
- A window's `LinkMonitor::observeRenderingCost()` takes the preparation of demanded frames and optional GPU times, never
  the frame rate or present waits, and makes up nothing for idle frames. Against a 20 ms target at 70 % use it lengthens the
  cadence first, then tries lower quality at cost boundaries of 20, 30, 50 and 80 ms.
- Windows keep full spatial fidelity at every level. Scrolling snaps from LOW, optional previews pause only at MINIMAL.
- GTK pairs preparation with snapshot work; Win32 has preparation only. The terminal classifies its link separately
  (`terminal.md`). Hover and tooltips follow capabilities, not quality.
- `CELLUI_LATENCY_STATS=<file>` has an `Application` append its latencies when it ends (`LatencyStats.h`): input and rendering
  apart, each with its median, 99th percentile and maximum. An event's wait in the system's queue is not in them.

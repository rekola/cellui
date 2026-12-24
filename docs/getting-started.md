# Getting started

cellui separates **the application's widgets and commands**, **the scene they draw**, and **the backend** that receives input and presents the result. The public headers live under `cellui/`.

## Choose a backend

`cellui::Application app(argc, argv);` selects and opens the available presentation backend (`run()` returns 1 and says why if none could be started). The backend supplies display capabilities: cell size, colour, text and image support, input precision, and graphical effects. The application should query what the display provides rather than infer it from the operating system.

A terminal can be fully interactive without pixels. A graphical window uses the *same* widgets and commands, drawing the same cell layout with richer effects when available.

## First app

See the [small button application in the README](../README.md#a-small-application). The relevant concepts are:

1. `Application` owns the event loop, the root widget and the display backend.
2. Widgets attach to the widget hierarchy, receive focus and occupy rectangles measured in cells.
3. Commands are named actions; a `Keymap` binds them to keys and a button or menu item can invoke them by name.
4. `Signal` connects local notifications to observers. Keep the returned `Connection` alive.
5. The event loop receives backend input, dispatches events and presents changed frames.

## Commands as the interaction model

Define application actions as named commands. Bind keyboard shortcuts and menu items to those commands rather than implementing separate action handlers for each presentation. This also makes actions accessible through the command prompt on dumb terminals. Every application should expose its essential operations as commands.

Register a command once; what comes back is the command, for widgets to invoke:

```cpp
auto increment = app.command("increment", "Increase the counter",
                             {.terminal = "C-x i", .desktop = "Ctrl+I"}, [&] {
  app.print("Count: " + std::to_string(++count));
});
```

The description belongs to the command registry and appears in command help and the palette; the command itself is just its stable identifier. The shortcut takes separate terminal (Emacs) and desktop keys, or a single shared one (`{"i"}`). Pass `{}` for no shortcut. A name the program already defined, or keys that cannot be bound, give an empty command, which is false in a condition.

`quit` is built in (`C-x C-c`, `Ctrl+Q`). Register a command of that name to replace it, to ask about unsaved work for instance.

Create a control bound to the command:

```cpp
cellui::Button button(app.screen(), "Increment", increment);
button.place(2, 2);  // row, column
```

There is no need to ask whether there is a screen: with none (`app.hasScreen()` is false) the widget works as an object and never appears. A button is as large as its face, and follows it when `setFace()` changes it, until `resize()` gives it a size.

`Command` distinguishes the application action from the button face. Where a button is made before its command (whose handler refers to it), attach it afterwards with `button.bind(command)`; `button.unbind()` clears it. A button can still emit `clicked` for local observers; an application action does not need a signal connection.

Bind an additional keyboard shortcut to an existing command with the same `Command` type:

```cpp
app->keymap().bind("i", cellui::Command{"increment"});
```

For a menu bar or a popup menu, give an item its command:

```cpp
cellui::MenuBar::Item increment{.label = "Increment",
    .command = cellui::Command{"increment"}};
cellui::PopupMenu::Item quit{.label = "Quit", .command = cellui::Command{"quit"}};
```

Menu items display their commands’ effective shortcuts in the active keymap profile, obtained from the application’s keymap or command source. Do not copy key bindings into menu items. For other controls, use `app->bindingFor(command)` to look up the effective binding or `shortcut.describe(profile)` to format a shortcut value. Named menu items invoke their commands after the menu has closed. Items without a command remain ordinary selections by index. A menu bar reports only unnamed choices through `takeActivated()`; a popup returns the chosen index, whether or not its command ran. Do not execute a named item's command again when handling its selection.

## Drawing

A `Plane` describes a cell rectangle, its text, colours and optional images. Planes form layers and can request scrolling, backdrops, elevation and other effects. The `SurfacePlane` compositor produces a `CellBuffer` that a backend renders as terminal output or a window frame. Rendering choices are deliberately delegated to the backend.

Use cell-based dimensions for interaction and layout, and images where a display supports them. Text and graphical features that are absent should have meaningful fallbacks.

## Input and events

Widgets use `KeyDown`, `KeyUp`, mouse, wheel, focus, enter and leave events. A keyboard target is the focused widget; pointer events are hit-tested against drawn regions. Pointer coordinates may include fractional cells where precise input is available. The [events guide](events.md) explains capture, bubble, signals and cross-thread delivery.

## Background work

Do not call ordinary widget methods or emit widget signals from worker threads. For worker notifications use `ThreadInbox`; for real-time producers use `RealtimeRing` where a bounded, nonblocking delivery path is required. To update the rendering scene from other threads, use [scene transactions and publishers](scene.md).

## Testing

`TestBackend` accepts simulated input and provides output frames without requiring a terminal or display server. `cellui_gallery --plain` provides a text-only preview; the gallery has a golden-output test.

## Next steps

Read [Backends and rendering](backends.md) to understand display trade-offs, [Concurrent scene tree](scene.md) for cross-thread rendering, and [Adaptive displays](adaptation.md) before reacting to slow links.

# Events, signals and cross-thread communication

cellui uses three complementary mechanisms. They solve different routing and lifetime problems.

| Mechanism | Where it runs | Typical use |
| --- | --- | --- |
| `Signal<Args...>` with `Connection` | Synchronously on the UI thread | A widget reports a local notification to an observer. |
| `Widget::post()` and `postToRoot()` | Dispatched on the UI thread | Targeted keyboard/pointer input, focus and app-wide notifications. |
| `ThreadInbox` and `RealtimeRing` | Producers run on other threads; handlers run on the UI thread | File I/O, timers, audio-status events and worker results. |

## Signals

A `Signal` is owned by an object that emits it. Listeners store a move-only `Connection`, which disconnects when destroyed. Emission is synchronous and handlers execute in connection order. Do not emit widget signals from worker threads.

For application actions, bind buttons and menu items to named commands instead of connecting signals to command-execution lambdas. See [Commands as the interaction model](getting-started.md#commands-as-the-interaction-model).

## Routed widget events

A posted event is an ordinary C++ struct. `post(event)` targets a widget: capture handlers execute from root toward it, then bubble handlers execute toward the root. A handler can stop delivery by returning `Handled::yes`. `postToRoot(event)` delivers an untargeted notification to interested handlers in tree order.

`InputDispatcher` selects input targets: keys go to the focused widget, pointer input is hit-tested against the drawn widget regions, and a drag keeps its initial target until release. Where supported, coordinates include fractional cell positions.

## Cross-thread delivery

A worker may `ThreadInbox::post(event)` to request UI-thread event dispatch. That queue may allocate or briefly lock and can be bounded. A real-time producer that cannot block can instead use a preallocated `RealtimeRing` (one ring per producer, events at most 64 bytes and trivially copyable). When the ring is full, `post` returns false; the producer chooses how to handle that loss. These queues give no global ordering across one another.

For modifying rendering scene contents without bouncing all commands through the widget loop, see [scene.md](scene.md).

## Event loop

There is one loop, `app.eventLoop()`, and everything that can wake the program is a source of it: the display's input, posts from other threads, timers, and whatever the application adds. `app.run()` drives it. cellui knows nothing of what the application's descriptors belong to.

```cpp
// A socket, a pipe, an audio or MIDI device's descriptor (on Windows an event's HANDLE).
cellui::Connection device = app.eventLoop().addSource(fd, [&] { readAll(fd); });

// Several descriptors that belong together, each with what it is waited for.
std::vector<cellui::Wait> waits{ { in_fd }, { out_fd, cellui::Ready::WRITE } };
cellui::Connection link = app.eventLoop().addSource(waits, [&](std::span<const cellui::Wait> ready) {
  if (any(ready[0].ready)) receive();                          // the same entries, in the same order
  if (any(ready[1].ready & cellui::Ready::WRITE)) send();
});

cellui::Connection clock = app.eventLoop().addTimer(std::chrono::seconds(1), [&] { tick(); });
```

**Lifetime.** Keep the `Connection`: the source is in the loop until it is disconnected or destroyed. A handler may disconnect any source, its own included; one that is removed while it waits for its turn is not run, and a new one joins in with the next turn. A `Connection` may outlive the loop.

**Readiness** is level-triggered, so a handler takes what made it ready, or is called again. `HANGUP` (the other end is gone; there may still be something to read), `FAILED` and `INVALID` (not an open descriptor) are reported whether asked for or not, and stay until the source is removed. A negative descriptor is never ready. Several sources may wait on one descriptor, and each is run. On Windows a handle must be a manual-reset event, and a loop waits on at most 63 different ones.

**Order.** Every source that is ready runs once in a turn, in the order they were added, so none keeps another from its turn. How long a handler takes is the application's to answer for: nothing else runs meanwhile.

**Timers** go by the UI clock, which a test can move. A repeating timer keeps the phase it started with: called late, it does not move the later calls, and what was missed is skipped, not made up for.

**Nested loops.** A handler may open a dialog, which runs the same loop until it is answered. The other sources go on being served in it; the source whose handler it was is not entered a second time, except the display's input, which the dialog needs. `deleteLater` is for objects that a handler further out may still be using.

A source with a condition or a deadline of its own implements `EventSource` (what to wait for, whether it is ready, what to do) and is added with `add()`.

A program that must keep the outer loop drives the same one a turn at a time, in place of `run()`:

```cpp
while (!app.quitting()) app.step(cellui::StepMode::WAIT);
return app.exitStatus();
```

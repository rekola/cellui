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

`EventLoop` supports wakeups from other threads, frame/wake hooks and nested loops for modal interfaces. Use `deleteLater` for objects that may still be referenced by an active event-handler stack or nested loop. Tests can drive these mechanisms with `TestBackend`.


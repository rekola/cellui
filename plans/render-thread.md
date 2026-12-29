# A render thread

**Design proposal, after several rounds of review. No thread is built.** What it needs of the event loop and of waiting for SDL is a change of its own, [#321](https://github.com/rekola/cellui/pull/321). Split out of
[views-outputs-seats-proposal.md](views-outputs-seats-proposal.md), so that it can be built alone: it needs one output, one seat and
no panes. It is based on reading the sources at cellui `9066998`, of SDL 3.4.2, Mesa 26.0.3 and libxcb 1.17, and on the small programs under [Tried](#tried).

## Summary

| Question | Answer |
|---|---|
| What is separated? | The **application thread** runs events, application code and widgets, and writes to the scene. The **render worker** copies the scene, composes the copy and shows it |
| For which backends? | **Every interactive one, the terminal included.** It is a rule, not something to be measured first |
| What passes between them? | Commits one way, events the other. Neither side waits for the other |
| When is a frame drawn? | At each opportunity the backend's frame gate gives, if the scene changed or the window needs its picture again: **one** frame, of the newest state. Else nothing |
| Can commits outrun the display? | Yes, and it does no harm: a commit never draws |
| Must widgets wait for a frame to be shown before they draw again? | No |
| What if rendering stalls? | Input goes on arriving and the application goes on running. Nothing queues up for the renderer: a commit changes the scene at once, and the next frame shows what it is by then |
| Which thread runs what? | The application stays on the thread that made it, `main()`'s in an ordinary program. cellui starts the others by itself |
| What does a program have to change? | Nothing. `main()`, `Application app(argc, argv)` and `app.run()` are as before |

## The rules

1. **The application thread never waits for output**: not for composing, a fence, a swapchain image, a compositor, or a terminal that does not read. What it shares with the worker is one lock, held while the nodes are copied and never while anything is composed or waited for.
2. **Collecting input never waits for rendering or the GPU.** The one exception is a toolkit that gives its input to the thread that draws (GTK).
3. **Nothing the application does requires that a frame was shown.** What comes back from the renderer is information.
4. **Asynchronous rendering is automatic.** An ordinary sequential `main()` gets it on every backend, with no callback and nothing about threads in the API.
5. **cellui adds no needless latency of its own**: not by freezing and publishing to the scene, rendering, pacing, or waiting in a backend. How responsive its own handlers and drawing are is the
   application's affair, and what it needs depends on what it does.

Exceptions, as they present no frames: the line prompt and headless. The test driver and `TestBackend` compose on the calling thread, so that tests stay
deterministic; the threaded arrangement has tests of its own.

## Today

One thread does all of it. `Application::presentFrame()` ticks the animations, lets widgets draw, refreshes the planes (freeze, commit, apply, compose) and
calls `Backend::presentTaking()`, which draws and may wait for the GPU and the swapchain. An event that arrives meanwhile waits for the whole of it.

The scene has most of what is needed: any thread commits, each commit is applied whole and in order, content is immutable, a frame is composed from the
nodes alone, and the writing side (`SurfaceScene`) does not link the compositor (`PresentationHost`).

## The threads

```
input thread              application thread                 render worker
  collect, stamp    --->    events -> handlers, which draw
  never waits               frame step: animations, hooks
                            one commit  --->  [ scene ]  --->  gate opens, a frame is due?
                                              short lock         copy the nodes, unlock
                                                                 compose, show
                            hit areas, frame report  <---        after composing, after showing
```

Three roles. One thread can have two of them, and the application's never has the drawing. Other threads (slot writers) commit as today.

| | Application thread | Render worker | Input thread |
|---|---|---|---|
| Widgets, planes, focus, dialogs, commands, `UiClock` | all | | |
| Event loop | posts, timers, the application's own sources | the gate, output that can be written | the platform's |
| Scene, under its lock | `scene::Owner`, `Node` handles, transactions | Copies the nodes, says which contents it took | |
| Compositor, last frame | | all | |
| Frame gate, cadence, link and quality measurements | the last values | the live ones | |
| Window: size, scale, HDR state, full screen | the last values | the last values | the live ones |
| Text measuring | its own font objects | its own fonts and atlases | |

### Placement, inside cellui

The application is on `main()`'s thread on **every** backend. What differs is what cellui starts beside it.

| Backend | Platform's rule | The application's thread | Started by cellui |
|---|---|---|---|
| **Vulkan on SDL** | Creating, sizing and destroying windows, and waiting for events, "only on the main thread" [3]; `SDL_PushEvent()` from any | Application, window, input | Render worker |
| **Terminal** | None | Application | Render worker, which has all writes; a reader, which has all reads |
| **Win32** | A window's messages go to the thread that created it, which must pump them [2]. That need not be the main thread | Application | Window thread: input and drawing |
| **GTK**, on Linux only | All calls from the thread that called `gtk_init()` [1] | Application | GTK's thread: input and drawing |

**Vulkan.** `SdlHost::show()` waits without a limit for a fence and for a swapchain image, so it goes to a render worker. For the rest two arrangements keep the rules above:

| | Two threads | Three threads |
|---|---|---|
| Rendering and GPU waits hold up the application or input | Never | Never |
| When an event is acted on | When the application's loop gets to it | The same |
| Where it waits until then | In the system's queue; its stamp is the display server's time (below) | In cellui's queue |
| **A sequential `main()`** | **As before** | Impossible: SDL needs the main thread for itself, so the application has to start on another, from a callback |
| Window calls | Direct | Messages to the main thread |
| Lifetime of window and surface | On one thread with the application | Handed between three |

**Two threads are the default**, as they keep programs simple and an event is acted on no later. Three stay possible behind an optional start function, if something ever needs it; they are not planned.

*Waiting for two things* (built). The application's loop has to wait for SDL and for the application's own sources. `SDL_WaitEvent()` waits for nothing but SDL, so the loop does not call it: the backend is a source of the loop like any other, gives it the
descriptor of the display server's connection, and pumps SDL when that can be read. There is one wait for everything, no helper thread, and the 8 ms polling is gone. Before each wait SDL has taken in all that its connection holds, so an empty descriptor
means that nothing is there. On Wayland any thread may read the connection, so each wait is announced (`wl_display_prepare_read()`) and followed by the read or its cancellation. What SDL does by the clock and shows on no descriptor gets a deadline, only while it matters:
its own key repeat on Wayland, an input method on D-Bus, a late change of the focus on X11. Should a compositor or driver turn up with which this fails, `SDL_WaitEvent()` with a small thread that waits for the descriptors can take its place inside the backend.

*X11: a second connection for Vulkan* (built). A Vulkan driver reads the connection its surface was made with, and not only while cellui is inside a call: Mesa has a thread of its own for each swapchain (`x11_manage_event_queue()`), which waits there for each
present to complete. If it reads a key, the key lies in xcb's queue while SDL sleeps on a socket that is empty. Waking the application after the worker's own waits does not help, as the worker is not the one that waits. So on X11 cellui makes the surface with
`vkCreateXcbSurfaceKHR()`, on a connection of its own and with the number of SDL's window. Nobody but SDL then reads SDL's connection, and no wake or sliced wait is needed. The connection is opened after `SDL_SyncWindow()`, when the server has the window, and
is closed after the surface and before the window. On Wayland a surface cannot be shared between connections, and need not be: `wl_display_prepare_read()`, which SDL and the drivers use, is made for several readers.

*The time of an event.* On X11 SDL stamps an event with the time it was taken from the queue (`X11_GetEventTimestamp()` has a FIXME that says so), which for an application that was busy is far too late. cellui takes the server's time from the event itself
(`SDL_SetX11EventHook()`) and maps it to its own clock by the smallest difference seen between the two, with a wrap at 32 bits. On Wayland SDL uses the compositor's time already. An event without a time has that of its collection.

*What the worker may not call.* `SdlHost::makeSwapchain()` and `show()` now ask SDL for the window's size and flags, its HDR state, its display and the refresh rate, and the pointer shape and the input method's area are set from the composed frame. SDL allows
these on the main thread only. The worker gets the first group as values with the size, and sends the second back.

**Terminal.** Output is non-blocking already (`OutputQueue`), but encoding a frame, above all its pictures, runs on the UI thread, and so do pacing and everything that polls the descriptor until it can be written. The worker gets all
writes, pointer shapes and modes included. Reading is on a thread of its own because it feeds two sides: keys go to the application, and replies go to the worker with **the time they were read**. If the application read them, a busy
application would look like a slow link and lower the quality; if the worker did, a key would wait for a picture being encoded.

*Signals.* A termination signal restores the terminal from its handler. Today `OutputQueue::flush()` and `writeBlocking()` block those signals while they write, which holds for the calling thread only: with a worker the handler can run on `main()`'s thread
in the middle of a sequence. So the writer sets an atomic flag around each `write()` and looks at another before it. The handler sets that one, waits for the first to clear, a tenth of a second at most (`nanosleep()` is allowed there), and then restores. The writer goes on
blocking the signals for itself, so that it never waits for itself. A crash in the writer restores at once. As a sequence can also be cut where the descriptor took only half of it, which is so today, the restoration begins with CAN and ST, which end a sequence
that was left open.

**GTK and Win32.** One thread both draws and gets the input, so a key that arrives while the window draws is delivered after that draw. With GTK this cannot be avoided, as input and GSK nodes belong to the same thread; composing the cells
could move to a worker before it, if that is a large part of a frame. Win32 could draw to its swapchain on a worker as Vulkan does; that is a later refinement.

GTK's documentation calls the thread of `gtk_init()` "the main thread", but its rule is that it is always the same one. A small program with GTK 4.14 on X11 (Xvfb) had GTK on a second thread while `main()` was kept busy for three seconds: it drew about
60 frames a second, got every key, and closed cleanly, in every run. On Wayland (Weston) it did the same. cellui builds the GTK backend on Linux only, so macOS, where windows belong to the main thread, is not
concerned. A program that uses GLib itself must leave the default main context to cellui's thread while the backend is GTK.

## When a frame is drawn

The render worker keeps two flags. *Changed*: the scene is not the one last composed. *Due*: the window needs a picture. A commit sets both. Only *due* is set when the window was exposed, has a new size, output or HDR state, or lost its surface, or when a
frame came out as skipped or failed. When the gate opens:

1. *Due* is clear: nothing is copied, composed or shown.
2. *Due* is set: clear both, copy the nodes if *changed* was set, compose, show. Without a change the last composed frame is shown again.
3. The frame was not shown (`Shown::SKIPPED`, `FAILED`): *due* is set again, for the retry the backend decides on now (`retry_at_`). A minimised window waits for its size.

So a change is never lost with the frame that was to show it. Ten commits between two frames are one frame with the state of the last. A commit during step 2 is in the next frame. The rate is bounded by the display and never by the number of commits.

**The gate stays the one each backend has:**

| Backend | Opportunity |
|---|---|
| GTK | The frame clock's tick (`NativeFrameGate`) |
| Vulkan, Win32 | `FrameGate`: a schedule estimated from the refresh rate, with its hard minimum interval |
| Terminal | `FramePacer`: the link can take a frame. There is no vsync |

**Waiting for a FIFO swapchain image is not a vsync callback.** An image can be there at once when the queue is empty, and the wait says nothing of when a frame is
seen. So the gate decides *whether and when* to draw, and the wait is only something the worker may have to go through. The nodes are copied **after** the
image was acquired, so that a frame that had to wait shows the newest state. Real presentation times (`VK_KHR_present_wait`) could improve the estimate later.

**Idle.** With nothing due the worker sleeps, and a native clock's ticks stop after a few empty ones, as in the GTK backend now (`kLingerTicks`). The next commit
starts them again.

**Cadence and quality** keep their policy and move with the gate. Load is met first in time and then in space: autonomous frames become rarer (the cadence divisor)
before anything is drawn with less, and frames that follow from input skip the divisor but never the hard limit. For this a commit says which it is:
`commit(bool ask_frame)` becomes *none, autonomous* or *urgent*, and the most urgent one since the last frame counts. A slot writer's publish is autonomous.

**Two costs, each with its own remedy.** The two threads work at the same time, so their costs are not added. Each is compared with the target of `observeRenderingCost()` by itself:

| Too slow | What helps, in this order |
|---|---|
| Render worker, GPU, link | A longer cadence; then what makes a frame cheaper to compose, draw or send |
| Application's frame step | A longer cadence for the autonomous steps; then what makes a step cheaper: `chart_update_interval`, `decorative_update_interval`, previews, `reduced_motion` |

A window keeps its full fidelity at every level already, so most of what its levels change saves the application's time. To judge by the worker alone would leave those without a measurement. The cadence is the longer of the two, and `RenderingBudget` stays one
value with the lower of the two levels for each item.

## The application thread

### The frame step

Widgets go on drawing at once: `setText()` writes cells when it is called, in the handler. What changes is where that goes. Today `Plane::setPosition()` commits and applies at once and cells are frozen at `refresh()`, so a worker's frame could fall between the two and show a
plane at its new place with its old cells. So everything written since the last commit is collected in **one open transaction**, and a *frame step* closes it. The step is the first half of today's `presentFrame()`:

1. The frame hook; if it says that nothing is new, the step ends here and what was written stays for the next one, as now. A tooltip that changed goes on without its consent, as now, and so does a slot that was opened or changed.
2. The animations' tick (`FrameStarted`, `frame_started`), the tooltips, the palette.
3. `setBeforeRefresh()`'s hook.
4. The cells of the planes written to are frozen, and the transaction is committed.

A step comes at the end of a turn in which a frame was asked for, after **all** waiting events were handled, so a burst of them is one step. It needs no answer from the renderer. A nested loop (a dialog) has steps of its own, and the first of them commits what its opener had
drawn, as today. This is right with one thread as well, and is done first.

A step is not interrupted. Its parts 2 and 3 can run the application's code, and a handler run between them could open a dialog, whose steps would commit a half-drawn screen. What the toolkit itself adds to a step is freezing, for written planes only, and the commit.

**How often.** A step that nobody will see is wasted, and a mouse can report a thousand times a second. The limits are on the application's own clock, plain numbers with a default, so if the renderer never answers, nothing stops:

- *Autonomous*: not more often than the cadence last reported.
- *Urgent*: at once if none was made for a quarter of the refresh interval, and never so often that steps take more than half of the thread's time. A whole interval here would be a second wait on top of the gate's, up to two refreshes in a drag.

The numbers are a proposal, to be checked with the instruments of step 1.

### The hooks of `Application`

Nothing here changes for a program that has none of them. For one that does:

| Hook | Then |
|---|---|
| `setFrameHook()` | Called at the start of a frame step, on the application's thread. It draws and may refuse, as now. No longer in step with the gate: the limits above decide how often |
| `frame_started`, `setBeforeRefresh()` | In the step, as above |
| `setBeforeTurn()`, `setAfterTurn()` | Unchanged, for each turn |
| `present()` | A frame step at once. It returns when the commit is made, not when the frame was shown |
| `step()`, `settle()` | One turn. With a test backend that composes on the calling thread they present as now; otherwise they end with the commit |
| `eventLoop()` | The application's own loop, with its sources and timers as now. `backend().eventLoop()` is the same one |
| A loop of one's own | `step(StepMode::WAIT)` until `quitting()`, as now |

### Animations

They are stepped by the application's clock and not by a frame being made. A frame report has the time and period of the display's refresh, and the timer adjusts its phase to them,
so that steps fall evenly between frames. Without reports it runs on with the last values. A hidden window is reported as such and pauses them.

Scrolling and fading are properties of a node (`Scroll`, `Effects`). A later step lets the render worker ease them: the application commits a target, and it stays smooth while the
application is busy.

## A stalled renderer

A GPU driver, a compositor or a terminal can stop taking frames for seconds. Then:

- **Nothing piles up.** `commit()` applies its operations to the scene at once, under the scene's lock, on the thread that commits. The scene holds one value of each kind for each live node, however many commits there were, and a node that is gone is gone.
  The worker holds the lock only to copy the nodes (`Owner::state()`), whose contents are shared pointers. That took 11 µs for 100 nodes and 0.12 ms for 1000. It composes and waits without it. What was replaced is freed after the lock was let go, and the log and the failure
  handler are called then too.
- **A frame says what it took.** After composing, the worker marks the contents that were in its copy, by their publish number. What was published meanwhile stays unconsumed.
- **Slot writers** stop by themselves: `wanted()` is false while the last picture was not taken.
- **Events to the application** are not affected.
- **Requests** to the worker (a pin, a redraw) keep only the last of each kind.
- The application hears that nothing was shown for a second, as link status, and can say so on another output or in its log. It recovers without help: the next frame has the newest state.

**A stalled application** is the other case. Input is kept in order. Presses, releases and text are never dropped or reordered. Between two of them, pointer motion keeps only the last
position, wheel steps are added up, and a held key's repeats are counted in one event. The window shows its last scene again when it is exposed.

*Considered and dropped:* a queue of commits that the worker applies, folded into one state when it grows too long. The folded state is a second scene with a second set of the rules in `Core::apply()`, which must agree with the first for ever, and slots would become ready only when
the worker gets to them. The lock costs the application one copy of the nodes at worst.

## What comes back

- **Input**, stamped when it was collected with the time and with the **generation** of the frame then on the screen.
- **Pointer shape areas and the caret's place**, where the platform sets the pointer or an input method's area on another thread than the worker (SDL).
- **Hit areas**, with the generation of the frame they belong to, sent before that frame is shown and only when they changed.
- **Frame reports**: generation, time, period. Only the latest is kept.
- **Size, focus, display, link status, failures**, as `BackendEvent`s. The application keeps the last values and answers `rows()`, `display()`, `linkStatus()` and `fullscreen()` from them.

**Hit-testing goes by generation.** There is no order between an event from one thread and hit areas from another. The worker publishes the generation it has shown (an atomic
number), the input thread stamps each pointer event with it, and the dispatcher tests the event against that generation's areas. The areas are sent first, so they are there. Where the application collects its own input (SDL), a stamp put on then would be too late, so the display server's time of the event is compared with the times at which the last generations were shown. An event without such a time is tested against the frame shown when it was collected. Those older than the
last event's are dropped; should very many pile up while the application is busy, the ones that no waiting event names go first. An area names its widget by an owner tag, which finds nothing once
the widget is gone, and an open dialog refuses what is not its own, as now. Presented is not quite seen: FIFO can hold a frame for a refresh or two, and only presentation feedback would tell.

What is a call into the backend today (`setClipboardText()`, `setFullscreen()`, `releaseCapsLock()`, the pins, `setPointerDetail()`) becomes a message the other way. `setFullscreen()` answers at once from
a capability, and the size follows as an event.

## Latency: whose it is

| | Responsible |
|---|---|
| Freezing and committing, the limits on frame steps, composing, encoding, pacing, waiting for the GPU, a display or a terminal | cellui: rule 5 |
| Handlers, hooks, drawing the application does itself, what it reads as sources of its loop | The application. One that needs low latency keeps them short, or moves long work to a thread of its own. One that does not may choose otherwise |

A render worker does its part by taking everything after the commit off the application's thread. It is no substitute for application code that is quick to respond, and neither is a third thread.

**Measured apart.** Every event has the time it was collected. *Input latency* is from there to the application's own mark that it acted (`InputLatency::mark()`, for a note when it is scheduled), and *render
latency* is from a commit to the frame that shows it. They are counted separately, with the worst case and not only the mean, since one hides the other in a sum.

## What has to change

| Today | Then |
|---|---|
| `SurfaceScene` calls `drain()` after each commit of its own; others wait in the queue | `commit()` applies, under the scene's lock. The queue, `drain()` and the coalescing go |
| Attaching a slot returns with its node applied, so a writer may publish at once | The node becomes ready with the commit of the next frame step, which opening or changing a slot asks for. Closing one is heard by its writer at once, or a program that closes a slot and joins the writer would wait for ever. It does not depend on the renderer. A publish before that is refused, as one to a hidden node is, and readiness raises the generation, which makes the writer draw again |
| `ImageSlot` and `CellSlot` read `allowed()` and `alive()` straight after changing them | They read what they last asked for |
| `PresentationHost` belongs to the root plane; `SurfacePlane::take*()` hand out its frame | It belongs to the render worker. The root plane has no frame |
| `FrameInfo::planes` and `focus` (diagnostics, for the backends that want them) | Sent with the commit |
| `Backend::textWidth()` uses the renderer's shaper (Vulkan) or the window's Pango context (GTK) | A `TextMeasure` made by the backend and used by the application thread, with font objects of its own and the same font and cell size (with Pango each thread has a font map of its own [4]). A `DISPLAY` event that says the cell changed brings a new one |
| `recordFramePreparation()` adds the UI's time to the renderer's | Two costs, each with its own remedies |
| The worker's part of `SdlHost` asks SDL for size, HDR state and refresh rate, and sets pointer and text area | Values sent to it, and values it sends back |
| Signals are blocked by the thread that writes to the terminal | The handler and the writer agree through two flags |
| `FrameStarted` is sent by the frame being made | Sent by the application's clock |
| `Backend::poll()` is public, for a driver that hands events on itself | Protected: programs and their tests take events from the loop |
| The backend makes the event loop that the application adds its sources to, and is a source of it | The same where the application's thread has the platform's input (Vulkan). Elsewhere the application's loop is a plain one, its source is the queue of events, and the platform's loop is the backend's affair |
| `StageStats` measures one thread | Its stages are counted for each thread |

What does not change: how a widget is written and when it draws, `Plane`'s drawing calls, `ImageSlotWriter`, `UiPoster`, `showModal()`, and that widgets, planes and cells belong to the application's thread.

## The program

The counter from `examples/`, before:

```cpp
int main(int argc, char ** argv) {
  cellui::Application app(argc, argv);
  cellui::Label value(app.screen(), "0");
  value.place(1, 2);
  cellui::Button button(app.screen(), "Count");
  button.place(1, 10);
  int count = 0;
  auto counting = button.clicked.connect([&] { value.setText(std::to_string(++count)); });
  return app.run();
}
```

After: **the same, letter for letter**, with rendering on its own thread. For comparison, what three threads for SDL would have asked of every program:

```cpp
int main(int argc, char ** argv) {
  return cellui::runApplication(argc, argv, [](cellui::Application & app) {
    cellui::Label value(app.screen(), "0");
    // ...
    return app.run();
  });
}
```

It is one level deeper, has a reference to an object made elsewhere, and raises the question of which thread the function is on. Nothing in the platforms asks for it.

**The constructor** picks the backend, starts its threads and waits until the display is there, so `display()`, `rows()` and measuring text work at once, as now. Waiting here is no breach of rule 1: nothing runs yet. If the display cannot be opened, `run()`
returns 1 and says why, as now. **The destructor** ends the threads (below).

**What the platforms do ask for:**

| Platform | Constraint | For the program |
|---|---|---|
| SDL | Made and run on the main thread | None if `Application` is made in `main()`. Made on another thread, the Vulkan backend says why it cannot start, and `auto` takes the next one |
| A macOS window, if there is one later | The same | The same |
| GTK, Win32, terminal | None | None |
| All | Widgets belong to the thread that made the `Application`, as now (`owners` in `Widget.cpp`) | As now |

A test backend given to `Application` composes on the calling thread, unless the test asks for a worker.

## Resizing

The thread that has the window reads the size and sends it by value to the worker, and to the application where that is another thread. It waits for neither.

- The worker makes a new swapchain for the new size, and shows the last scene in it until a commit for that size comes. At the edges this can be seen for a frame.
- The application lays out and commits. The size is part of the commit (`scene::Display`), so a frame never mixes two.
- While a window is dragged, Windows and macOS keep the pump inside the platform's own loop. An event watch (`SDL_AddEventWatch()`) forwards sizes from there. Only the latest size counts.

## Lifetime and shutting down

**The native surface.** With SDL the application's thread makes window and surface before the worker starts. The worker owns device and swapchain. A lost surface is made again by request: the worker destroys its swapchain, asks that
thread for a surface and goes on when it comes, while the application handles other events. The window outlives the surface, and the surface the swapchain.

**The order at the end:**

1. `run()` has returned, or an exception passes. Widgets declared after the `Application` go first, as in any C++ program, and slot writers find their nodes gone.
2. `~Application()` closes the scene and the event queue: later commits do nothing, later events are dropped.
3. The worker is told to stop. It finishes the frame it is in, waits for the device to be idle, and destroys swapchain and device. The terminal's worker writes what restores the screen and the modes.
4. The thread that has the window destroys the surface and then the window, and the terminal's reader stops. All are joined and the destructor returns.

**A worker that does not stop** is waited for two seconds. Output to a terminal is non-blocking, so this can only be a thread inside a driver or a toolkit. After that nothing it could be using is destroyed: window, surface, connection and device are left to the end of the process, and the
worker is detached and keeps its own hold on what it uses. The destructor returns, so `main()` goes on and saves what it saves after `run()`. An ordinary exit would then run static destructors and unload the driver under the thread that is still in it. So in this case alone cellui registers
a last handler (`on_exit()`), which runs before everything registered earlier, flushes the standard streams and calls `_exit()` with the status given. Most static destructors do not run then. It is said on stderr.

**A display that fails** while running sends a fatal failure, as now, and the application decides. **A window closed by the person** is an event like any other.

## What it costs

- **Latency**: a change committed just after the gate opened is shown at the next opportunity, and an urgent one may have waited a quarter of a refresh for its frame step.
- **A lock**, and a copy of the nodes for each frame that has a change.
- **Memory**: a second set of font objects, and for a moment two versions of what changed.
- **Complexity**: errors of order and lifetime that one thread cannot have. The thread sanitizer and "commits one way, events the other" are the defence.

## Steps

Each leaves everything working. A backend whose step has not come yet runs on one thread, as after step 4. The work is finished when **every** interactive backend has its step, and the
mixed state in between is not a goal.

| # | Step | Mostly in |
|---|---|---|
| 1 | **Instruments** (built): input latency and render latency, apart, and the stages between. For comparison, and not to decide whether to go on. The time an event lies in the system's queue is not in them until a thread of its own reads it, or the display's time of it is used | `LatencyStats.h`, `Application.cpp` |
| 2 | **The frame step and its one commit; `commit()` applies under the scene's lock**; slots no longer count on being applied at once (built; the limits on how often a step is made come with the two loops of step 4) | `scene/`, `SurfacePlane.*`, `SurfaceScene.*`, `ImageSlot.*`, `CellSlot.*`, `Application.cpp` |
| 3 | **The application asks the backend nothing**: values from events, commands as messages, `TextMeasure` | `Backend.h`, `Application.*`, the backends |
| 4 | **Cut `presentFrame()` in two**, still on one thread, exchanging only the scene and events. Two loops, animations on the application's clock, hit areas by generation, the two costs | `Application.*`, `PresentationHost.*`, `EventLoop.h`, `InputDispatcher.*` |
| 5 | **The threads, on a test backend that can stall**: started and ended by `Application`, shutting down | `scene/`, `Application.*`, tests |
| 6 | **Vulkan**. First, with a hardware driver of Mesa and with NVIDIA's: the second X connection, and the application's wait on Wayland while the driver is stalled (see [Acceptance](#acceptance)) | `vulkan/` |
| 7 | **Terminal** | `term/` |
| 8 | **GTK**, then **Win32** | `gtk/`, `win32/` |
| 9 | **Scrolling and fading on the render worker** | `scene/`, `ScrollView` and what else eases |

## Acceptance

A backend's step is done when these hold. Each is measured with the instruments of step 1 as the **99th percentile and the maximum**, held up and not held up: the median hides just what is looked for.

| Held up | Required |
|---|---|
| The renderer, for 100 ms at a time | Key and mouse handlers run as soon as without it |
| A terminal's output: the other end does not read | The application's events and sources are served |
| GTK's drawing | The application's events and sources are served. Its *input* waits for the draw, as GTK gives both to one thread |
| Vulkan: `vkAcquireNextImageKHR()` and the fence, with a hardware driver, on X11 and on Wayland | The application's events and sources are served |
| Any of these, with a descriptor of the application's (a MIDI device's) written to meanwhile | Its handler runs as soon as without it |
| Nothing, and nothing changes | No frame, no polling, the loop asleep |

**Wayland is the one that can fail.** `wl_display_read_events()` waits until every thread that has announced a read of the connection has read or called it off. The driver's thread announces reads of the same connection, so one that then waited for
something else, a fence say, would hold up the application, in `checkWait()` or in SDL's own pump, which reads the same way (`Wayland_PumpEvents()`), and two threads would not be independent after all. A driver that only polls the connection between the two is woken by the same data and does no harm. The trials below had software rendering
and a reader of our own that behaves, so they do not show it. It is tried first, before the rest of step 6 is built:

- with a stand-in, which announces a read, waits 100 ms and calls it off: this has to show up in the measurement;
- with Mesa's and NVIDIA's drivers, a hidden window and one that is covered, where compositors withhold the frame callbacks a FIFO acquire waits for.

If a driver does it, there is no small remedy: a reader thread beside SDL would not help, since SDL's pump reads too, and a Wayland surface cannot be given a connection of its own. What is left is to give SDL and its window the main thread and the application
another, for the programs and drivers concerned, by the optional start function above. That would change `main()` for them, so it has to be known before the rest of the step is built.

## Tests

In CI, without a display and under the thread sanitizer, unless it says otherwise.

**Stalls**
- The renderer is held inside a frame. Keys and mouse buttons go on reaching the application, in order, press before release, each within a bound that does not depend on the hold. On the test backend, and with SDL under Xvfb with the
  worker held in `show()`, and there also with keys sent while a present completes, on X11 and Wayland, with nothing but the key to wake the application.
- Held for a hundred thousand commits: the scene has the size of its live nodes, and the first frame afterwards equals that of a run that was never held.
- A terminal whose other end does not read: the application's loop goes on turning, and the newest state is shown when reading goes on.
- The application is held: presses, releases and text come through complete and in order, and motion as its last position.
- Under a steady stream of urgent requests, frame steps take no more than half of the time, and frames go on.

**Frames**
- Many commits before the gate opens give one frame, with the last state. Nothing due: no frame, and the ticks stop. A commit while a frame is composed is in the next one.
- A turn that moves a plane and writes its cells is never seen half done, with a frame forced between any two calls.
- A frame that was skipped or failed is shown later without another commit, and so is an exposed window's.
- Commits from several threads while the worker copies: every frame has each commit whole or not at all. A publish between the copy and the mark stays unconsumed.
- Under rising load the cadence goes down before the quality. A slow frame step changes only what the application does, a slow worker only what it draws.
- A frame hook that refuses: nothing is committed, and what was written is in the next frame.
- The final frame equals the driver's, which has no threads, for the gallery's pages.

**Order and lifetime**
- A click while a new layout waits to be shown goes to what was on the screen, also when the hit areas and the click come from different threads.
- A slot attached and published to at once shows its picture without a second request.
- Font metrics of the application's thread equal those the renderer draws with.
- A key that waited for a busy application has the time it was pressed, on X11 and Wayland.
- A termination signal at any point of a frame being written to a terminal: the restoration is not inside a sequence, on a pty, whichever thread gets the signal.
- A source that stays readable wakes the loop once for each turn, not more.
- Resizing at every point of a frame; a surface lost while the application is busy.
- Every program in `examples/` runs unchanged on every backend, with frames made off its thread.
- Ending in each state: idle, drawing, stalled, hidden, a dialog open, an exception. A terminal has its modes back in all of them. Also with a worker that never comes back: the process ends with the status `main()` returned.

## Relation to the views proposal

- Panes and views (its steps 1 to 5) neither need this nor are needed by it. Its step 6, "the loop is the application's", is part of step 4 here.
- Its step 7 (`Presentation`, several outputs) is easier afterwards: an output is then a render worker with a scene and a gate. Until then there is one.
- The VR host and remote sessions use the same cut: commits one way and events the other.

## Tried

Small programs, not kept in the repository. All on software rendering, so they say what the threads do and nothing of a GPU.

| Question | Result |
|---|---|
| X11 (Xvfb), SDL 3.4.2: keys sent while another thread waits for a present's completion with the call Mesa uses, on **SDL's connection** | 170 of 500 not delivered within 60 ms. Each came as soon as `SDL_PushEvent()` woke the loop |
| The same with the completion on a **connection of its own** | 500 of 500, the slowest after 0.9 ms |
| Vulkan surface on a connection of its own, with SDL's window (llvmpipe) | 400 frames presented without an error. This driver does not wait for completions, so it shows only that the surface works |
| Two keys that waited 301 and 151 ms for the application, X11 | SDL's times were 301 and 151 ms late. The server's times, through the hook, were 150 ms apart, as they were sent |
| GTK 4.14 on a second thread, `main()` busy for 3 s, Wayland (Weston 13) | Three runs: 179 or 180 frames, 20 of 20 keys, closed cleanly |
| The waiting as built, SDL 3.4.2, on X11 (Xvfb) and Wayland (Weston 13): a frame every refresh, or each held up for 100 ms; 100 to 300 keys | All of them, in order, on both. While frames are made half arrive within 1 ms; behind a stall they wait for its end, as there is one thread |
| The same with a second thread reading the Wayland connection 25 000 times a second | 300 of 300 keys |
| Idle | Less than one turn a second on both, 125 with the polling |
| Key repeat; an application's descriptor written to by another thread | Repeats at the server's rate on both, none after the release. The descriptor's handler runs after 0.1 ms (median) |
| Copy of a scene's nodes (`Owner::state()`) | 100 nodes 11 µs, 1000 nodes 0.12 ms, 10000 nodes 1.8 ms (medians) |

None of this shows that a hardware driver cannot hold up the application on Wayland ([Acceptance](#acceptance)). Not tried: hardware drivers, NVIDIA's among them; GNOME and KDE; an input method (on Wayland through D-Bus or `text-input-v3`).

## Decided in review

- Every interactive backend renders asynchronously, the terminal too, without a measurement as a condition.
- SDL and Vulkan: rendering and GPU waits hold up neither the application nor SDL's input. Two threads and three are equally acceptable for latency. *Proposed: two, as they leave `main()` as it is.*
- Latency-critical applications are responsible for their own responsiveness, and cellui for adding none.
- A sequential `main()` stays the ordinary way, with nothing about threads in the API. A function given to cellui to start the application may exist as an option, and is not planned.
- Widgets do not wait for a frame to be taken before they draw.

## Open

1. **Two seconds** for a worker that does not stop. *Proposed as a start.*
2. **How often urgent frame steps are made**: a quarter of the refresh interval and half of the thread's time. *Proposed, to be checked with step 1's instruments.*
3. **A driver that refuses a surface on another connection than the window's.** *Built so: the surface is then made on SDL's connection, which is looked at every 8 ms.*

## Sources

1. GTK 4, [questions about GTK](https://docs.gtk.org/gtk4/question_index.html)
2. Win32, [messages and message queues](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues)
3. SDL 3, [`SDL_CreateWindow()`](https://wiki.libsdl.org/SDL3/SDL_CreateWindow), [`SDL_WaitEvent()`](https://wiki.libsdl.org/SDL3/SDL_WaitEvent), [`SDL_PushEvent()`](https://wiki.libsdl.org/SDL3/SDL_PushEvent) and
   [`SDL_AddEventWatch()`](https://wiki.libsdl.org/SDL3/SDL_AddEventWatch)
4. PangoCairo, [the default font map](https://docs.gtk.org/PangoCairo/type_func.FontMap.get_default.html)

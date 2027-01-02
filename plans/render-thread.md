# A render thread

**Approved, all steps, in the order given and each subject to its acceptance tests. Steps 1–5 are in place, and step 6 is built: the Vulkan window can make its frames on the render worker. It now does so by default on eligible Vulkan windows (`CELLUI_VULKAN_WORKER=0` opts out). Step 7 is built ([as built](#scrolling-on-the-worker-as-built-in-step-7)), and so are step 8, the terminal ([as built](#the-terminal-on-the-worker-as-built-in-step-8)), and step 10, Win32, which did not have to wait for step 9 ([as built](#win32-on-the-worker-as-built-in-step-10)); real-screen acceptance tests remain open, and the default is an early-development decision, not a claim that those tests have passed.** The GTK backend is being removed and is not part of it ([gtk-removal.md](gtk-removal.md)). What it needs of the event loop and of waiting for SDL is a change of its own, [#321](https://github.com/rekola/cellui/pull/321). Split out of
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

## What holds without exception

1. **Rendering causes no wait in the application, on any interactive backend.** Where a platform makes that hard, another way of showing is looked for, and no exception is taken.
2. **Memory and queues are bounded, however long rendering stalls**, and rendering never makes the application's incoming events pile up.
3. **Input reaches what the person aimed at**, also where the scene on the screen moves without the application.

How many threads there are inside is cellui's own affair and may change. That a program is simple to write is not.

## The rules

1. **The application thread never waits for output**: not for composing, a fence, a swapchain image, a compositor, or a terminal that does not read. What it shares with the worker is one lock, held while the nodes are copied and never while anything is composed or waited for. (On Wayland the 2D window has a second, of the same kind.)
2. **Collecting input never waits for rendering or the GPU.**
3. **Nothing the application does requires that a frame was shown.** What comes back from the renderer is information.
4. **Asynchronous rendering is automatic.** An ordinary sequential `main()` gets it on every backend, with no callback and nothing about threads in the API.
5. **cellui adds no needless latency of its own**: not by freezing and publishing to the scene, rendering, pacing, or waiting in a backend. How responsive its own handlers and drawing are is the
   application's affair, and what it needs depends on what it does.
6. **Everything that belongs to rendering has a bound** that does not depend on how long the other side is stalled: commits, requests, reports, buffers, records ([A stalled renderer](#a-stalled-renderer)). **The queue of incoming events is the exception, and has none**: keys, clicks and text are never dropped, and nobody can promise both that and a bound while the
   application takes no events. It can grow only while the *application* is busy, never because of rendering, as the application waits for none.

Exceptions, as they present no frames: the line prompt and headless. The test driver and `TestBackend` compose on the calling thread, so that tests stay
deterministic; the threaded arrangement has tests of its own.

## Today

One thread does all of it. `Application::frameStep()` ticks the animations, lets widgets draw, freezes and commits; then `FrameRenderer` composes and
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
| **Vulkan on SDL** | Creating, sizing and destroying windows, and waiting for events, "only on the main thread" [2]; `SDL_PushEvent()` from any | Application, window, input | Render worker |
| **2D on SDL**, where there is no Vulkan ([gtk-removal.md](gtk-removal.md)) | The same | Application, window, input | Render worker, which draws into memory and shows it on the window *(to be tried)* |
| **Terminal** | None | Application | Render worker, which has all writes; a reader, which has all reads |
| **Win32** | A window's messages go to the thread that created it, which must pump them [1]. That need not be the main thread | Application | Window thread, which has the input; render worker |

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

**2D on SDL.** The worker draws the frame in memory and shows it itself, as a Vulkan driver does: on Wayland it attaches `wl_shm` buffers to SDL's surface, on an event queue of its own, and on X11 it puts shared-memory images to SDL's window, on a connection of its own. The main thread has no part in a frame. SDL keeps the window, its
decorations, input, size and scale. On Wayland both threads send requests for one surface, so a second short lock keeps SDL's pump and the few requests that show a frame apart. It is never held while anything is drawn or waited for. **This is a design that depends on trials and is not verified**: they are the first thing done in step B of the removal, and
what happens if one fails is written there too ([gtk-removal.md](gtk-removal.md#the-trials)).

**Terminal.** Output is non-blocking already (`OutputQueue`), but encoding a frame, above all its pictures, runs on the UI thread, and so do pacing and everything that polls the descriptor until it can be written. The worker gets all
writes, pointer shapes and modes included. Reading is on a thread of its own because it feeds two sides: keys go to the application, and replies go to the worker with **the time they were read**. If the application read them, a busy
application would look like a slow link and lower the quality; if the worker did, a key would wait for a picture being encoded.

*Signals.* A termination signal restores the terminal from its handler. Today `OutputQueue::flush()` and `writeBlocking()` block those signals while they write, which holds for the calling thread only: with a worker the handler can run on `main()`'s thread
in the middle of a sequence. So the writer sets an atomic flag around each `write()` and looks at another before it. The handler sets that one, waits for the first to clear, a tenth of a second at most (`nanosleep()` is allowed there), and then restores. The writer goes on
blocking the signals for itself, so that it never waits for itself. A crash in the writer restores at once. As a sequence can also be cut where the descriptor took only half of it, which is so today, the restoration begins with CAN and ST, which end a sequence
that was left open.

**Win32.** The window has a thread of its own, which pumps its messages and does nothing else, so that a drag of its edge or a menu, for which Windows runs a loop inside the message pump, holds up only that thread. Drawing goes to a render worker, as with the
others, and rule 2 has no exception. Presenting to a swapchain may send a message to the window's thread and wait for the answer, which comes, as that thread never waits for the worker.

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
| Vulkan, 2D on SDL, Win32 | `FrameGate`: a schedule estimated from the refresh rate, with its hard minimum interval. For 2D on Wayland also the compositor's frame callback: while one is outstanding, only a new size or an exposed window is drawn |
| Terminal | `FramePacer`: the link can take a frame. There is no vsync |

**Waiting for a FIFO swapchain image is not a vsync callback.** An image can be there at once when the queue is empty, and the wait says nothing of when a frame is
seen. So the gate decides *whether and when* to draw, and the wait is only something the worker may have to go through. The nodes are copied **after** the
image was acquired, so that a frame that had to wait shows the newest state. Real presentation times (`VK_KHR_present_wait`) could improve the estimate later.

**Idle.** With nothing due the worker sleeps until the next commit.

**Cadence and quality** keep their policy and move with the gate. Load is met first in time and then in space: autonomous frames become rarer (the cadence divisor)
before anything is drawn with less, and frames that follow from input skip the divisor but never the hard limit. For this a commit says which it is:
`commit(bool ask_frame)` becomes *none, autonomous* or *urgent*, and the most urgent one since the last frame counts. A slot writer's publish is autonomous.

**Two costs, each with its own remedy.** The two threads work at the same time, so their costs are not added. Each is compared with the target of `observeRenderingCost()` by itself:

| Too slow | What helps, in this order |
|---|---|
| Render worker, GPU, link | A longer cadence; then what makes a frame cheaper to compose, draw or send |
| Application's frame step | A longer cadence for the autonomous steps; then what makes a step cheaper: `chart_update_interval`, `decorative_update_interval`, previews, `reduced_motion` |

A window keeps its full fidelity at every level already, so most of what its levels change saves the application's time. To judge by the worker alone would leave those without a measurement. The cadence is the longer of the two, and `RenderingBudget` stays one
value: on a display each item follows the cost it is made of (backdrops, pictures and pointer shapes the worker's, the rest the application's), and on a terminal's link, which both relieve, the lower of the two levels.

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
so that steps fall evenly between frames. Without reports it runs on with the last values. A step that is a little late draws for the time it was due at, so that it does not move by more than its share. A hidden window is reported as such and pauses them.

**Steps on one clock and frames on another make an even movement uneven.** A step a little late misses its frame: that frame shows the old position, and the next one makes up for it with twice the distance. With one thread the step is part of the frame, so a late step is a late frame and moves by
as much as the time that passed. So until the worker eases, a scroll moves *less* evenly than today when the application has other work. A small model of both arrangements shows it ([Tried](#tried)); adjusting the phase helps an application that is idle and not one that is busy.

Scrolling and fading are properties of a node (`Scroll`, `Effects`), so the worker can ease them: the application commits a target or a speed with the time it starts, and the worker works out the position for the time at which its frame will be seen. The position then does not depend on when the application
ran. This is step 7, directly after Vulkan. What it needs:

- The rows that come into view have to be drawn before they do. The application draws a margin beyond the edge, and the worker stops at the margin's end if the application is busy for longer than it lasts.
- The worker reports the position it showed, so that a drag or a key that starts from it does not jump.
- A pointer event is tested where the row was in the frame it belongs to: the hit areas of a frame carry its scroll positions.

What an application moves itself, cell by cell or by drawing a picture, stays on its own clock.

## A stalled renderer

A GPU driver, a compositor or a terminal can stop taking frames for seconds. Then:

- **Nothing piles up.** `commit()` applies its operations to the scene at once, under the scene's lock, on the thread that commits. The scene holds one value of each kind for each live node, however many commits there were, and a node that is gone is gone.
  The worker holds the lock only to copy the nodes (`Owner::state()`), whose contents are shared pointers. That took 11 µs for 100 nodes and 0.12 ms for 1000. It composes and waits without it. What was replaced is freed after the lock was let go, and the log and the failure
  handler are called then too.
- **A frame says what it took.** After composing, the worker marks the contents that were in its copy, by their publish number. What was published meanwhile stays unconsumed.
- **Slot writers** stop by themselves: `wanted()` is false while the last picture was not taken.
- **Events to the application** are not affected: it goes on taking them, so a stalled renderer makes none pile up.
- **Buffers and swapchains** have a fixed number, those the platform has not given back included. A new size replaces the one asked for before it. With none free the worker makes no frame and sleeps; the first one afterwards has the newest size and scene.
- **What is kept for hit-testing** has a fixed number of entries ([What comes back](#what-comes-back)).
- **Requests** to the worker (a pin, a redraw) keep only the last of each kind.
- The application hears that nothing was shown for a second, as link status, and can say so on another output or in its log. It recovers without help: the next frame has the newest state.

**A stalled application** is the other case. Input is kept in order. Presses, releases and text are never dropped or reordered. Between two of them, pointer motion keeps only the last
position. Wheel steps and a held key's repeats are all kept ([why](#steps-that-waited)). The window shows its last scene again when it is exposed. What a person types and clicks meanwhile is kept, without a limit (rule 6).

*Considered and dropped:* a queue of commits that the worker applies, folded into one state when it grows too long. The folded state is a second scene with a second set of the rules in `Core::apply()`, which must agree with the first for ever, and slots would become ready only when
the worker gets to them. The lock costs the application one copy of the nodes at worst.

## What comes back

- **Input**, stamped when it was collected with the **generation** of the frame shown last, and with its time: the display server's where it has one.
- **Pointer shape areas and the caret's place**, where the platform sets the pointer or an input method's area on another thread than the worker (SDL).
- **Hit areas**, with the generation of the frame they belong to, sent before that frame is shown and only when they changed.
- **Frame reports**: generation, time, period. Only the latest is kept.
- **Size, focus, display, link status, failures**, as `BackendEvent`s. The application keeps the last values and answers `rows()`, `display()`, `linkStatus()` and `fullscreen()` from them.

**Hit-testing goes by generation.** There is no order between an event from one thread and hit areas from another. The worker publishes the generation it has shown, whoever collects a pointer event stamps it, and the dispatcher tests the event against that generation's areas. They are sent before the frame is shown, so they are there.
An area names its widget by an owner tag, which finds nothing once the widget is gone, and an open dialog refuses what is not its own, as now.

**A click must never act on the wrong item without anyone noticing.** While only the application moves things, the generation at collection is nearly always right: a busy application changes nothing on the screen. With easing on the worker (step 7) it is not. The application is busy, the person clicks a row, the worker scrolls on, and the application collects the click
and stamps it with a frame shown long after. On SDL, where the application collects its own input, this is the ordinary case and not a rare one. So **the time of the event decides there**, and this belongs to step 7:

- The worker keeps a record for each generation in which an area or a scroll position changed: its number, the time it was shown, and those positions. The time of an event is the display server's, mapped to our clock as described [above](#the-threads). The event belongs to the last generation shown at that time.
- **The record has a fixed length**, 1024 entries as a start, seven seconds at 144 Hz. It fills slowly, as nothing is added while nothing moves, and easing stops at the margin when the application is busy.
- The event carries that generation's scroll positions, and the list works out from them which row was there. If the list's rows were changed since (inserted, removed, sorted), it looks up the item that was shown and not the row's number.
- **In doubt nothing is activated.** That is so when the event is older than the record, when it has no usable time, or when the generations within the error of its time (a refresh or two without presentation feedback) name different items. The press then goes to the scrolled area, where it stops the movement, as a press on a moving list does elsewhere. Its release activates
  nothing.

Where a thread of its own collects input (Win32, the terminal), an event waits for nobody and the generation at collection is as good, but the same record settles the refresh or two that a frame is on its way. For a terminal nobody knows when it showed a frame, so the doubt is counted from the time the frame was written.

*The test is made to provoke it* ([Tests](#tests)): the first version of step 7 is run with the stamp at collection alone, which should fail, and then with the record. If against expectation it does not fail, the record is not built. The worker is enabled by default during development; this test remains required before step 7 is accepted.

### One picking and dispatch path

Extend the owner tag of a hit with an optional element identity when a widget has separately interactive
parts. An ordinary button needs only the owner. A node marker and its label, for example, can name the same
element under the graph's owner tag. A published hit description or a hit resolved by the backend/presenter
uses the actual presented geometry, clipping and stacking order and the generation/time rules above.
Do not test a delayed event against newer geometry. Share immutable hit data across generations where possible;
keep the history bounded as above. No synchronous query of a worker or GPU readback is needed.

The existing input dispatcher delivers events on the application thread, including press, release, cancellation
and hover, and the widget decides whether to invoke its click or other action. No application callback or widget
pointer is stored in the scene or run by the renderer. Resolve owner tags and element identities against the
current model (stable item keys or revision-scoped identities), including after handlers that can change either.
Press captures an active gesture; release or cancellation must end it exactly once even if the pointer is no
longer over the element or the hit is stale. Focus/capture loss, model replacement and widget destruction must
not leave an active press behind. A lost or ambiguous hit never activates another item; modal and focus rules
still apply. Keyboard and semantic actions use the same widget actions without requiring a visual hit.

The machinery for worker-owned motion is part of step 7 of this plan; ordinary widgets need no new element IDs.
The
[drawing-content plan](drawing-content.md) uses this contract for independent hit regions and later layout-backed
drawings. Graphics commands are not hit regions. Neither the render-thread migration nor the first graphics
recordings need the new element identities or graph topology.
Test an ordinary button and a separately identified part with a delayed click while the scene moves, including
replacement of the model from a handler and cancellation of a captured press. In all cases input and release
handling must continue while the renderer is stalled.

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
| `Backend::textWidth()` asks the renderer's atlas (Vulkan), which needs a device | A `TextMeasure`: a font, a cell size and font objects of its own, owned by the application's thread. Measuring and the atlas use the same platform text provider and configuration, with thread-owned font objects; the provider and sheet migration belong to [canvas replacement C2/C3](canvas-replacement.md#steps-and-trials), not a second render-thread glyph refactor. The existing canvas adapter is transitional. On Windows it is DirectWrite, whose factory may be shared by threads. A terminal counts cells. A `DISPLAY` event that says the cell changed brings a new one |
| `recordFramePreparation()` adds the UI's time to the renderer's | Two costs, each with its own remedies |
| The worker's part of `SdlHost` asks SDL for size, HDR state and refresh rate, and sets pointer and text area | Values sent to it, and values it sends back |
| Signals are blocked by the thread that writes to the terminal | The handler and the writer agree through two flags |
| `FrameStarted` is sent by the frame being made | Sent by the application's clock |
| `Backend::poll()` is public, for a driver that hands events on itself | Protected: programs and their tests take events from the loop |
| The backend makes the event loop that the application adds its sources to, and is a source of it | The same where the application's thread has the platform's input (Vulkan). For the terminal and Win32 the application's loop is a plain one and its source is the queue of events. On Linux there is then one kind of loop, the one on descriptors; only Win32 has another: its loop goes on serving the thread's message queue, for what a program itself has there, though no window of cellui's is on it |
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
| Win32, terminal | None | None |
| All | Widgets belong to the thread that made the `Application`, as now (`owners` in `Widget.cpp`) | As now |

A test backend given to `Application` composes on the calling thread, unless the test asks for a worker.

## Resizing

The thread that has the window reads the size and sends it by value to the worker, and to the application where that is another thread. It waits for neither.

- The worker makes a new swapchain for the new size, and shows the last scene in it until a commit for that size comes. At the edges this can be seen for a frame.
- The application lays out and commits. The size is part of the commit (`scene::Display`), so a frame never mixes two.
- While a window is dragged, Windows and macOS keep the pump inside the platform's own loop. An event watch (`SDL_AddEventWatch()`) forwards sizes from there. Only the latest size counts.

## Lifetime and shutting down

**The native surface.** With SDL the application's thread makes window and surface before the worker starts. The worker owns device and swapchain. A lost surface is made again by request: the worker destroys its swapchain, asks that
thread for a surface and goes on when it comes, while the application handles other events. The window outlives the surface, and the surface the swapchain. The 2D worker has its buffers, callbacks and event queue, or its X11 connection, in place of these, and lets go of them before the window is destroyed.

**The order at the end:**

1. `run()` has returned, or an exception passes. Widgets declared after the `Application` go first, as in any C++ program, and slot writers find their nodes gone.
2. `~Application()` closes the scene and the event queue: later commits do nothing, later events are dropped.
3. The worker is told to stop. It finishes the frame it is in, waits for the device to be idle, and destroys swapchain and device. The terminal's worker writes what restores the screen and the modes.
4. The thread that has the window destroys the surface and then the window, and the terminal's reader stops. All are joined and the destructor returns.

**Ordinary shutdown** is the four steps above. cellui registers no exit handler, calls no `exit()`, and leaves the end of the process to the program.

**An emergency is something else, and the program decides about it.** A worker that has not stopped after two seconds can only be inside a driver, as output to a terminal is non-blocking. It cannot be ended from outside. cellui then does only what is safe, and says it:

1. Nothing the worker could be using is destroyed: window, surface, connection and device stay until the process ends. The worker is detached and keeps its own hold on them. The driver's library is not unloaded.
2. One line on stderr, and the **stuck-renderer handler**, if the program has set one (`setStuckRendererHandler()`), on the application's thread, from the destructor.
3. The destructor returns, and `main()` goes on.

| The program | What happens |
|---|---|
| Sets no handler | An ordinary exit, which runs its exit handlers as far as it gets, while a thread is still in the driver. **It may crash or hang while the process ends**, after `main()` has returned |
| Sets one | Its choice: log, save, and return as above, or end the process at once with a status of its own (`std::_Exit()`), knowing that its exit handlers do not run |

cellui never ends the process by itself, and never deliberately keeps the program's exit handlers from running. An earlier version of this plan did, with `on_exit()`. That overrode the application in silence, and only with glibc. A stuck driver may still keep them from running.

**Not promised**: that the process ends with the status `main()` returned while a driver is stuck. Ordinary shutdown keeps it, on every platform. In the emergency it depends on the C library and the driver. Windows ends other threads before it cleans up, Linux does not. Each platform is tried with a worker that never returns, and the documentation says what was found.
A program for which the status matters more than its exit handlers sets the handler.

What a program must save, it saves after `run()` or in a destructor inside `main()`. Neither is affected.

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
| 6 | **Vulkan**. First, with a hardware driver of Mesa and with NVIDIA's: the second X connection, and the application's wait on Wayland while the driver is stalled (see [Acceptance](#acceptance)). **Built, on by default where eligible; hardware acceptance open** | `vulkan/` |
| 7 | **Scrolling and fading on the render worker** (was step 9), **with hit-testing by the time of an event**. **Built for lists; what is left is [below](#scrolling-on-the-worker-as-built-in-step-7)** | `scene/`, `Viewport` and what else eases, `InputDispatcher.*` |
| 8 | **Terminal**. **Built, on by default** ([below](#the-terminal-on-the-worker-as-built-in-step-8)) | `term/` |
| 9 | **2D on SDL**, once its trials are passed and it is built (steps B1 and B2 of the removal) | the SDL host, the 2D renderer |
| 10 | **Win32**. **Built, on by default, before step 9; tried in CI and under Wine, by nobody at a real screen** ([below](#win32-on-the-worker-as-built-in-step-10)) | `win32/` |

### One thread, as after step 4

The two loops and the application's own clock are switched on by `Backend::framesApart()`, which only the test backend says yet, and later each backend whose step has come. Elsewhere the frame step stays a part of the frame, made when the gate opens. On one
thread a clock of its own would gain nothing, since the application waits for the renderer all the same, and it would cost an even scroll, for the reason given under [Animations](#animations): a late step has to be a late frame. For the same reason the costs of the
two halves are added there and are one figure, as they are one thread's.

What holds on every backend: the halves share the scene and what comes back, and nothing else; a step that changes nothing makes no frame; and a pointer event is tested against the frame that was on the screen when it was collected.

Since step 7 a move and a release say whether the pointer was on the widget they go to, by the same frame. A `Button` that moved between the press and its handling compared the release with the place it had by then, and activated nothing.

### The worker, as built in step 5

`RenderWorker` is a thread with an event loop of its own, on which the backend's gate is, and a `FrameRenderer`. `Application` starts it where `Backend::framesOnWorker()` says so and ends it first of all in its destructor. What a backend's step has to do is say so, and keep what `beginFrames()`, the present calls, `endFrames()`, the pins and `linkStatus()` use for that thread alone.

- To the worker goes the last of each kind: that a frame is due, that it is to be shown anyhow, one request of each type. From it come the link's status, the frame reports, the hit areas and failures.
- **A writer's publish wakes the worker itself**, and the application as well, for programs that draw on such a request. So a picture is shown while the application is busy.
- The worker has a hold of its own on the scene (`scene::FrameSource`), so one that is stuck cannot use what is gone.
- **Selecting text in a dialog** crosses the cut as values: the range goes with the commit, the composed text comes back with the frame, and each side checks by itself that the text under the range is still the one it was chosen in.
- A frame that has been on its way for a second is told as `LinkStatus::stalled`. The application looks a second after it asked for a frame, and not at every frame.
- Asynchronous signals are blocked in the worker, so their handlers run on the threads there were before.

### Vulkan on the worker, as built in step 6

- **SDL stays on the application's thread, all of it.** Size, scale, HDR state, refresh rate and whether the window is minimised go to the worker by value with the window's events, the newest only. The output's HDR state, the place of the text cursor and the pointer shapes come back the same way, and wake the application only when they changed.
- **On Wayland the worker presents with mailbox and waits for a frame callback of its own**, on an event queue of its own, in its own loop. While one is outstanding it makes no frame, but for a window that was resized, shown or exposed. So a hidden window's worker sleeps where it can be told to end, and not inside the driver. X11 keeps FIFO.
- The device and all that belongs to it goes on the worker as well, when it ends: a driver that hangs then hangs a thread that can be left behind. The window of one that is left behind is hidden first.
- **With NVIDIA's own driver the frames stay on the application's thread**, whatever is asked, until `tools/driver_wait` has been run with it. `CELLUI_VULKAN_WORKER=force` overrides that, for trying it. A window whose Vulkan surface had to share SDL's X11 connection has no worker either.

One program on one machine (llvmpipe, 60 Hz, 8 s each), a descriptor of its own written every 7 ms while it draws at 60 Hz, 99th percentile and maximum of how late its handler ran:

| | One thread | Worker |
|---|---|---|
| X11 | 6.5, 10.2 ms | 0.4, 2.8 ms |
| Wayland (mutter 46.2) | 7.1, 8.7 ms | 0.6, 2.9 ms |
| X11, each frame held for 100 ms | seconds: it falls behind | 0.3, 1.2 ms |
| Wayland, each frame held for 100 ms | seconds | 0.4, 3.1 ms |

As many frames were shown either way: 58 a second, and 9 when held.

The trial of the driver has run on Intel and NVK. Left to do: runs of the worker itself on real screens, Intel's first; NVIDIA's own driver; and the even scroll against today's figure. Both ways remain in one build and can be compared on any machine with `CELLUI_VULKAN_WORKER=0`.

`backend()`'s own accessors for what the worker has are not for a program any more.

### Scrolling on the worker, as built in step 7

- **The position is a function of the time.** A commit holds from, to and start (`ScrollGlide`), and both sides work the position out. As the easing is exponential, a movement begun anew from where it is goes on as if it had not been. So the worker has nothing to report for a key
  or a drag to start from. The one case in which the two would differ, an application busy for longer than the rows last, is settled by the same rule on both sides: the view waits at the last row there is.
- **The margin** is the view's height, or 8 rows if that is more, in the direction of the movement. A page is one drawing. The application draws the next rows when half of it is left.
- `Table`, the choice dialog, the palette, `ScrollBody`, `TreeView` and `CardView` use it through `PlaneScroll`, and the cursor bands that ease go the same way. The scrollbar's thumb stays the application's.
- **Columns go the way rows do**, so `TreeView` scrolls sideways on the worker. `Graph` moves both ways at once; the view may go as far as its tiles are drawn, which is where it will be in 0.1 s, and a view's size at most. While its layout runs every frame has a new picture, and it
  moves by the application's steps. A drag puts it where the pointer is and is a position at rest.
- **A hidden or minimised window pauses what moves** (`BackendEvent::VISIBLE`, which the Vulkan and Win32 windows send): a frame asked for from within a frame waits until the window is seen, and one that new data asks for is made.
- **Frames are for times on the grid of refreshes**, and not for when the thread woke up.
- **The record of frames was needed.** With the stamp at collection alone, the test named a wrong row for 16 of the events made during one scroll. With the record it names the right one or none. An event that came within two refreshes of a frame belongs to both, and where they differ nothing is activated.
- A `Table` finds a row that was sorted elsewhere, or had others put before it, by its key. The other lists take a change of their rows as doubt.

Even scroll, a list on the test backend at 60 Hz (no renderer and no display, so this is the arrangement alone), handlers of random length every 23 ms:

| Handlers, mean | One thread: deviation, refreshes without a frame | Worker |
|---|---|---|
| none | 0.4 %, 0 of 114 | 0.9 %, 0 of 197 |
| 5 ms | 11.5 %, 2 of 100 | 1.5 %, 0 of 197 |
| 12 ms | 11.7 %, 21 of 106 | 3.6 %, 0 of 197 |

The first frame of each scroll is not in these figures. When they were taken it favoured one thread, whose first step after a rest counted up to 0.1 s of the rest as movement, so a scroll by 9 rows began with a jump of 7. That is mended since: the first tick of a movement counts for a 60th of a second at most.

The mean of *d* was 1.01 to 1.05 here, as the timer that stands for the display is a little slow, so this is no acceptance: that wants a real display.

Not built: fading, for which no plane of cellui's has a use yet.

**Why easing moved.** With step 6 alone the measure for an even scroll below is not met in the model: it has 21 % where one thread has 14 %, and 59 % where it has 47 %. Steps 6 and 7 still go one after the other. The Vulkan worker is on by default during early development; its scroll and clicks still need to be measured as in [Acceptance](#acceptance) and [Tests](#tests). The terminal gains from 7 as well: its frames are irregular by nature.

**The removal of GTK** has steps of its own, in [gtk-removal.md](gtk-removal.md). None of the steps here waits for it, but its last step, the deletion, waits for step 9 with its acceptance tests. Until it is gone the GTK backend runs on one thread.

### The terminal on the worker, as built in step 8

- `TerminalSession` is cut in two: `TerminalOutput` is the worker's, `TerminalInput` the reader's. Without a worker (`CELLUI_TERMINAL_WORKER=0`) one thread has both, by the same code.
- **The reader stamps what it reads** with the time and the generation shown, and folds pointer motion that the application has not taken yet into its last position. Wheel steps and a held key's repeats stay events of their own ([why](#steps-that-waited)).
- **A reply has the time it was read**, so a busy application or a long encode is not taken for a slow link.
- **Between frames only the last of each kind waits**: the clipboard, the mouse modes, the pointer's shape, the cell size asked for. They are written when the queue is empty, so a terminal that reads nothing makes none pile up. After a second without progress the link's status says `stalled`.
- **Animations follow the link** by a value that comes back with each frame (`Backend::framePace()`): what the link needs for such a frame, or what making it took, a quarter of a second at most. Steps for input do not wait for it.
- **A first frame of a few bytes no longer sets the pace.** The worker can draw before the application's first commit. That frame's 16 bytes gave a bandwidth of 1000 B/s, which later samples could only double each time, so the first full screen held the next frame back for seconds. An estimate that is only a bound now limits no sample.
- **Signals** as designed above. A restoration also waits for room, half a second at most, where a full terminal used to cut it short.
- **The session's owner restores the modes, not the worker**, once both threads have ended. A terminal that is slow to read is then waited for as before, instead of being left in its modes after the two seconds of a stuck worker.

One program on a pseudo-terminal that reads at once, a 600x400 picture that changes with every frame, 6 s each, a descriptor of its own written every 7 ms: how late its handler ran.

| | One thread, 99th percentile and maximum | Worker | Frames, one thread and worker |
|---|---|---|---|
| kitty | 25.3, 46.5 ms | 0.3, 1.1 ms | 209, 211 |
| Sixel | 95.5, 120.9 ms | 0.3, 1.3 ms | 60, 61 |
| Text only | 0.3, 1.4 ms | 0.3, 1.0 ms | |

**Open**: hit areas belong to a frame from the time it was handed to the queue. On a slow link it is seen later, when its fence is answered; a click in between is taken for the new frame, as it was with one thread. The worker has been looked at in a real terminal, with nothing found wrong; a slow link has not been reported on.

### Steps that waited

The design said that wheel steps are added up and a held key's repeats counted in one event. Measured before it was built, the events were not what cost: all that waited are taken in one turn and shown in one frame. `Table` drew itself for each of them, 1.5 ms a step at 50x200 cells, so 1000 steps took 1.7 s. It now draws
once a frame, as `Graph` does, and they take 5 ms. A count in the event would have to be honoured by every widget and key binding, and one that forgot would move too little.

`Tree` and `Cards` did the same: 100 steps took 716 ms in a tree of 20 000 rows, which also measured every label again at each, and 92 ms in 2000 cards. Both now take 2 ms.

What did go wrong: **a notch was timed when it was taken**, so slow ones that waited together passed for a quick spin, and ten moved 28 rows. `Wheel` now says when it was turned, and `WheelAcceleration` goes by that.

### Win32 on the worker, as built in step 10

- **The backend could not open a window before this step**, on any Windows: its window procedure answered the messages of the window's creation with a handle it did not have yet, and the creation failed. CI said "no display" and skipped the tests. So there is no earlier behaviour to compare with. The first picture showed text runs painted over by the backgrounds of their own cells, which is mended.
- `WindowThread` has the window, `Painter` draws. The window's thread is there in both ways; `CELLUI_WIN32_WORKER=0` moves only the frames.
- **The window's thread waits for nobody.** Others wait for it in three places: opening, closing, and hiding a window whose worker is stuck, half a second at most.
- **Sizes**: each goes by value to both threads, and only the last counts. The worker resizes its target and shows the last scene again until the application has committed one of that size.
- **Requests** (clipboard, full screen, the pointer's shape) go to the window's thread, the last of each kind, and are done even if the program ends right after.
- **Pointer motion** that the application has not taken yet is folded into its last place; Windows did that while the messages waited in its queue.
- **A change of scale or of the system's colours** is a `DISPLAY` event, so the application's cells follow it. The application was not told before.
- **`VISIBLE`** says hidden and minimised. A window that is covered, or on another virtual desktop, does not say so.
- The application measures text with DirectWrite formats of its own (`TextFormats`, which `Painter` uses too). It counted cells when this step was built; that followed as a change of its own.

A handler that is to run every 7 ms and presents a frame each time, for 4 s, under Wine on Xvfb, with 40 ms added to each drawing: how late it ran. The application's thread drawing (`CELLUI_WIN32_WORKER=0`), then the worker.

| | One thread, 99th percentile and maximum | Worker | Frames, one thread and worker |
|---|---|---|---|
| At rest | 40.7, 40.7 ms | 2.6, 2.9 ms | 93, 93 |
| While the window is moved | 41.2, 41.2 ms | 2.4, 3.1 ms | 92, 94 |
| Nothing added, at rest | 2.0, 3.2 ms | 3.0, 5.0 ms | 572, 225 |
| Nothing added, moved | 0.9, 1.6 ms | 3.0, 13.4 ms | 572, 226 |

**Open**: a person at a real Windows screen: how the edge looks while it is dragged, as the worker's picture can be a size behind, and what presenting costs.

## Acceptance

A backend's step is done when these hold. Each is measured with the instruments of step 1 as the **99th percentile and the maximum**, held up and not held up: the median hides just what is looked for.

| Held up | Required |
|---|---|
| The renderer, for 100 ms at a time | Key and mouse handlers run as soon as without it |
| A terminal's output: the other end does not read | The application's events and sources are served |
| Vulkan: `vkAcquireNextImageKHR()` and the fence, with a hardware driver, on X11 and on Wayland | The application's events and sources are served |
| Any of these, with a descriptor of the application's (a MIDI device's) written to meanwhile | Its handler runs as soon as without it |
| Nothing, and nothing changes | No frame, no polling, the loop asleep |

**An even scroll.** The latencies above say nothing of how a movement looks, so it has measures of its own. A list scrolls at a constant speed for 400 frames. For each frame that should come, *d* is how far the content on the screen moved, as a share of speed times the time that frame covers: 1 is right, 0 is no movement, 2 is a jump. Three figures belong together, as each
alone can be perfect for a wrong movement:

| Figure | Says | Required |
|---|---|---|
| **Mean of *d*** | Whether the speed is right. An even scroll at half the speed, or none at all, has no deviation either | 1 ± 0.01 |
| **Total distance** | Whether anything was lost on the way | Speed times time, to within one frame's movement |
| **Standard deviation of *d***, with the 1st and 99th percentile | Whether it is even | Below |

It is taken with the application idle, and with handlers of random length every 23 ms, 5 ms and 12 ms on average.

| Standard deviation | One thread (model) | Required |
|---|---|---|
| Application idle | 0 % | Not above today's figure on the same machine by more than 2 points |
| Handlers of 5 ms | 14 % | Not above the figure for the idle application by more than 2 points |
| Handlers of 12 ms | 47 % | The same, while the margin of drawn rows lasts |

**A lower cadence on purpose is not a fault.** *d* is taken for each frame the cadence asks for, so half the rate with twice the step is even. A refresh *without* the frame that was due is a missed one. Those are counted apart, and so are changes of the cadence during the run. The divisor is always given with the result.

**Submitted is not shown.** *d* needs the time at which a frame was seen, from presentation feedback (`wp_presentation`, `VK_GOOGLE_display_timing` or `VK_KHR_present_wait`, the Present extension). Where there is none, the time of the present stands in, and the result is marked **approximate**: it shows what cellui did and not what the person saw. A step is not accepted on
approximate figures alone.

**At several refresh rates**: 59.94, 60, 74.97, 119.88, 143.86 and 165 Hz, by the clock of the test backend, and on real screens at those we have. One that is no whole number finds a period that was rounded, which at 60 Hz goes unseen. A display with a variable rate is run too and reported apart.

"Today" is taken on the same machine, before step 6 is switched on. On a software renderer (Weston) the time covered by each frame step already varies by 1 %, 22 % and 43 % in the three cases. Until step 7 a backend with a worker is compared with today; the early Vulkan default does not change the acceptance criteria.

**Wayland is the one that can fail.** `wl_display_read_events()` waits until every thread that has announced a read of the connection has read or called it off. The driver's thread announces reads of the same connection, so one that then waited for
something else, a fence say, would hold up the application, in `checkWait()` or in SDL's own pump, which reads the same way (`Wayland_PumpEvents()`), and two threads would not be independent after all. A driver that only polls the connection between the two is woken by the same data and does no harm. The trials below had software rendering
and a reader of our own that behaves, so they do not show it. It is tried first, before the rest of step 6 is built:

- with a stand-in, which announces a read, waits 100 ms and calls it off: this has to show up in the measurement;
- with Mesa's and NVIDIA's drivers, a hidden window and one that is covered, where compositors withhold the frame callbacks a FIFO acquire waits for.

The program is there: [`tools/driver_wait`](../tools/driver_wait/README.md), with a command for each driver. On software rendering (Mesa 25.2.8's llvmpipe, SDL 3.4.2, Weston 13 and Xvfb) it showed:

| | Application's own descriptor, 99th percentile | Server's events, 99th percentile |
|---|---|---|
| Stand-in, Wayland | 79 ms | 100 ms |
| Worker in the driver for 5 s, hidden or minimised, Wayland | 0.5 ms | 0.9 ms |
| Worker in the driver for 0.1 s a frame, Wayland, X11 | 3.5, 0.2 ms | 0.8, 0.4 ms |
| The surface on SDL's connection, on one of its own, X11 | 16, 0.2 ms | 11, 0.7 ms |

**On hardware, Mesa does not do it, as far as it has run**: Intel Iris Xe, Mesa 25.2.8, SDL 3.5.3, GNOME on Wayland, FIFO, 8 s each. And NVK, Mesa's driver for NVIDIA GPUs, on an RTX A500 with the same versions, all runs, in a mutter nested in the session. The two share their window code. **NVIDIA's own driver has not been tried.**

| Intel Iris Xe | Application's own descriptor, 99th percentile | Server's events, 99th percentile |
|---|---|---|
| Driver idle | 0.2 ms | 0.7 ms |
| Stand-in | 78 ms | 99 ms |
| A frame each refresh | 0.2 ms | 1.5 ms |
| Worker in `vkQueuePresentKHR()` for 7.9 s, window hidden | 0.2 ms | 1.3 ms |

| NVK, nested | Application's own descriptor, 99th percentile | Server's events, 99th percentile | Longest in the driver |
|---|---|---|---|
| Wayland: driver idle, stand-in | 0.3, 78 ms | 0.7, 100 ms | |
| Wayland, FIFO: hidden, minimised, covered | 0.2 ms | 14, 13, 0.7 ms | 7.9, 7.7, 8.0 s, and it did not end while hidden or minimised |
| Wayland, mailbox: the same three | 0.2 ms | 6, 13, 0.6 ms | 0.2 ms |
| Wayland, frames of 100 ms: FIFO, mailbox | 0.2 ms | 1.2, **97 ms** | 194, 98 ms |
| X11: minimised, covered, frames of 100 ms | 0.2 ms | 0.5 ms | 1.0, 1.0, 0.1 s |

| Intel Iris Xe, all runs, nested, 2027-01-01 | Application's own descriptor, 99th percentile | Server's events, 99th percentile | Longest in the driver |
|---|---|---|---|
| Wayland: driver idle (FIFO, mailbox), stand-in | 0.2, 0.2, 84 ms | 5.8, 0.7, 99 ms | |
| Wayland, FIFO: hidden, minimised, covered | 0.2, 0.2, 0.1 ms | 6, 10, 0.7 ms | 7.9, 7.8, 8.0 s, and it did not end while hidden or minimised |
| Wayland, mailbox: the same three | 0.3, 0.2, 0.3 ms | 8, 9, 3 ms | 0.4 ms |
| Wayland, frames of 100 ms, FIFO: `busy`, `busy-done` | 0.3, 0.4 ms | **150, 147 ms** | 320, 181 ms |
| Wayland, frames of 100 ms, mailbox: `busy`, `busy-done` | 0.4, 0.3 ms | **126, 334 ms** | 137, 187 ms |
| X11: minimised, covered, `busy`, `busy-done` | 0.2, 0.2, 0.3, 0.3 ms | 0.6, 0.5, 0.9, 0.9 ms | 1.0, 1.0, 0.2, 0.1 s |

In `resize` the application's own descriptor took 4.6 ms (FIFO) and 7.4 ms (mailbox), all else as with NVK. The nested window may have been covered during the first runs, `idle` and `stand-in` with FIFO, which show no frames. From `visible` on it was not: that showed 481 frames in 8 s, and `busy` 78, where a covered window gets about one a second.

**The late answers are not the application's**: its thread was free in every run but the stand-in, with no read of the connection above about 1 ms, and the compositor's answer came late, by about the time the GPU took or more.

**Nor is it that the picture was not finished**, which was the first guess: on Intel `busy-done` waits for the GPU before it presents, and the answers were as late. What fits is that the compositor draws on the same GPU. Its own work, and the thread that answers, then wait behind frames of 100 ms, whoever made them and whenever they were handed over. X11 does not show
it, since Xwayland answers there and draws nothing for it. That is an inference: no run keeps the GPU busy without presenting, and none was made outside a nested mutter. Whether the 97 ms with NVK have the same reason is open, as `busy-done` was not run there.

**So presenting only finished frames is no remedy, and the worker needs no change for it.** What helps is frames that take the GPU a few milliseconds, and a lower quality where they take longer. How long those of cellui take on this GPU has not been measured here.

**The worker itself is the problem on a hidden Wayland window.** With FIFO, Mesa waits in `vkQueuePresentKHR()` for the compositor's callback for the frame before, without an end, where the compositor lacks `wp_fifo_v1`. A window that is hidden or minimised gets none. The application is free, but its worker cannot be ended: each program closed like that would take the two seconds of a stuck
worker and leave its thread behind. Showing the window again did not free it on Weston either.

**So on Wayland step 6 uses mailbox instead of FIFO**, which did not wait there in any of these runs, and the worker keeps the pace itself with a frame callback of its own, as the 2D window is to do. The callback has run on mutter and Weston with software rendering, not yet on hardware.

**A window that is left behind has to be hidden first, on Wayland.** SDL exports every window (xdg-foreign), and mutter 46.2 uses freed memory when a client ends without withdrawing that (`meta_wayland_xdg_exported_destroy()`). It took down a GNOME session during the trial. Hiding the window withdraws it, so `SdlHost` does that when its worker is stuck, before the program goes on to its
end. A cellui program that is killed or crashes on such a compositor does the same harm today, as any SDL program does.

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
- The even scroll of [Acceptance](#acceptance), on the test backend with a clock the test moves, at each of the refresh rates and at divisors 1, 2 and 3: every *d* is 1 with the application idle, and with it held for less than the margin lasts, and the total distance is right. A scroll at half the speed, one that stands still and one with a dropped frame fail it.
- A presentation target that gives no buffer back for a hundred thousand commits and a thousand sizes: the number of buffers stays at its limit, and one frame of the newest size follows when it does.
- Many commits before the gate opens give one frame, with the last state. Nothing due: no frame, and the ticks stop. A commit while a frame is composed is in the next one.
- A turn that moves a plane and writes its cells is never seen half done, with a frame forced between any two calls.
- A frame that was skipped or failed is shown later without another commit, and so is an exposed window's.
- Commits from several threads while the worker copies: every frame has each commit whole or not at all. A publish between the copy and the mark stays unconsumed.
- Under rising load the cadence goes down before the quality. A slow frame step changes only what the application does, a slow worker only what it draws.
- A frame hook that refuses: nothing is committed, and what was written is in the next frame.
- The final frame equals the driver's, which has no threads, for the gallery's pages.

**Order and lifetime**
- A click while a new layout waits to be shown goes to what was on the screen, also when the hit areas and the click come from different threads.
- **A click on a list that the worker scrolls while the application is busy.** On the test backend, step by step and without chance: the application is held in a handler; frame *n* is shown with row 7 under the pointer; the click comes with that time; the worker eases on by three rows and shows *n* + 1 to *n* + 10; the application is let go and collects the click. The time and the item are known, so **row 7 is activated**: neither row 10 nor none passes.
  Nothing is activated only where there is real doubt or no item any more, each a case of its own: the row removed meanwhile, a click within the error of its time of two frames that name different rows, one older than the record, an event without a time. If the two frames name the same row, it is activated. The same with SDL under Xvfb, with the server's time.
- A slot attached and published to at once shows its picture without a second request.
- Font metrics of the application's thread equal those the renderer draws with.
- A key that waited for a busy application has the time it was pressed, on X11 and Wayland.
- A termination signal at any point of a frame being written to a terminal: the restoration is not inside a sequence, on a pty, whichever thread gets the signal.
- A source that stays readable wakes the loop once for each turn, not more.
- Resizing at every point of a frame; a surface lost while the application is busy.
- Every program in `examples/` runs unchanged on every backend, with frames made off its thread.
- Ending in each state: idle, drawing, stalled, hidden, a dialog open, an exception. A terminal has its modes back in all of them. The status is the one `main()` returned.
- A worker that never comes back: the handler runs once, `main()` goes on and returns, and a handler that ends the process does so with its status. What an ordinary exit then does, the program's exit handlers included, is recorded for each platform and not asserted.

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
| The waiting as built, SDL 3.4.2, on X11 (Xvfb) and Wayland (Weston 13): a frame every refresh, or each held up for 100 ms; 100 to 300 keys | All of them, in order, on both. While frames are made half arrive within 1 ms; behind a stall they wait for its end, as there is one thread |
| The same with a second thread reading the Wayland connection 25 000 times a second | 300 of 300 keys |
| Idle | Less than one turn a second on both, 125 with the polling |
| Key repeat; an application's descriptor written to by another thread | Repeats at the server's rate on both, none after the release. The descriptor's handler runs after 0.1 ms (median) |
| Even scroll, a model with real threads and sleeps in place of drawing, 60 Hz, 400 refreshes: deviation of *d* idle / 5 ms / 12 ms | One thread 0 / 14 / 47 %. Two threads, clocks 0.3 % apart 5 / 33 / 64 %. Two threads, phase adjusted 1 / 21 / 59 %. Eased by the worker 0 / 0 / 0 %. Run again with the mean: 0.998 to 1.000 in every case, so all of them keep the speed and differ only in evenness |
| Step 2, commits under the lock: the scene's fuzz tests against the sequential oracle | Several threads: 120 seeds, and 30 under the thread sanitizer. Strict order: 60 and 15. No difference and no warning. The scene destroyed under its users: under the sanitizer too |
| Step 2: the whole test suite under the thread sanitizer, without the pacing harness, which measures times | 13 of 13, no warning |
| An input method: IBus and Fcitx 5 on X11, IBus on GNOME 46 on Wayland (`text-input-v3`) | They compose in the SDL window where the focused field has a caret. Details in [gtk-removal.md](gtk-removal.md) |
| Step 5: a program on the stalling test backend whose worker never comes back, Linux with glibc | `main()` goes on after 2 s; its exit handlers and static destructors run and its status (5) is kept. With a handler that calls `std::_Exit(7)` the status is 7. The thread waits on a condition variable there, not in a driver |
| Copy of a scene's nodes (`Owner::state()`) | 100 nodes 11 µs, 1000 nodes 0.12 ms, 10000 nodes 1.8 ms (medians) |

None of this shows that a hardware driver cannot hold up the application on Wayland ([Acceptance](#acceptance)). Not tried: hardware drivers, NVIDIA's among them, KDE, and showing the 2D renderer's frames from a worker.

## Decided in review

- Every interactive backend renders asynchronously, the terminal too, without a measurement as a condition.
- SDL and Vulkan: rendering and GPU waits hold up neither the application nor SDL's input. Two threads and three are equally acceptable for latency. **Two is the preferred design**, as it leaves `main()` as it is. If the trials on real hardware show that it cannot meet the requirements, that is reported back before anything else is built.
- Latency-critical applications are responsible for their own responsiveness, and cellui for adding none.
- A sequential `main()` stays the ordinary way, with nothing about threads in the API. A function given to cellui to start the application may exist as an option, and is not planned.
- Widgets do not wait for a frame to be taken before they draw.

- The GTK backend goes: it alone gives input and drawing to one thread, and cellui uses none of its widgets.
- Hit-testing uses generations. Which one an event belongs to is decided by its time where the worker moves things by itself, if the test for it fails without. In doubt nothing is activated.
- Showing frames on the application's thread is no fallback for any backend.
- Time is given up before looks, on every backend with a window.
- cellui never ends the process and never deliberately keeps the program's exit handlers from running. With a stuck driver nobody can promise that they run, or that the process ends normally.

## Open

1. **Two seconds** for a worker that does not stop, and the name and form of the handler. *Proposed as a start.*
2. **How often urgent frame steps are made**: a quarter of the refresh interval and half of the thread's time. *Proposed, to be checked with step 1's instruments.*
3. **A driver that refuses a surface on another connection than the window's.** *Built so: the surface is then made on SDL's connection, which is looked at every 8 ms.*

## Sources

1. Win32, [messages and message queues](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues)
2. SDL 3, [`SDL_CreateWindow()`](https://wiki.libsdl.org/SDL3/SDL_CreateWindow), [`SDL_WaitEvent()`](https://wiki.libsdl.org/SDL3/SDL_WaitEvent), [`SDL_PushEvent()`](https://wiki.libsdl.org/SDL3/SDL_PushEvent) and
   [`SDL_AddEventWatch()`](https://wiki.libsdl.org/SDL3/SDL_AddEventWatch)

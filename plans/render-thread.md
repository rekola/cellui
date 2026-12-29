# A render thread

**Design proposal, second version, after a first review. Nothing here is built.** Split out of
[views-outputs-seats-proposal.md](views-outputs-seats-proposal.md), so that it can be built alone: it needs one output, one seat and
no panes. It is based on reading the sources at cellui `9066998` and the platforms' documentation; nothing was measured for it.

## Summary

| Question | Answer |
|---|---|
| What is separated? | The **application thread** runs events, application code and widgets, and writes to the scene. The **render worker** owns the scene, composes it and shows it |
| For which backends? | **Every interactive one, the terminal included.** It is a rule, not something to be measured first |
| What passes between them? | Commits one way, events the other. Neither side waits for the other |
| When is a frame drawn? | At each opportunity the backend's frame gate gives, if anything was committed since the last frame: apply all of it, draw **one** frame. Else nothing |
| Can commits outrun the display? | Yes, and it does no harm: a commit never draws |
| Must widgets wait for a frame to be shown before they draw again? | No |
| What if rendering stalls? | Input goes on arriving and the application goes on running. What waits for the renderer is bounded by the size of the scene |
| Which thread runs what? | cellui decides for each platform. An application gives `runApplication()` a function and is told nothing of it |

## The rules

1. **The application thread never waits for output**: not for composing, a fence, a swapchain image, a compositor, or a terminal that does not read.
2. **Collecting input never waits for output**, and where the platform allows it not for the application thread either.
3. **Nothing the application does requires that a frame was shown.** What comes back from the renderer is information.
4. **An application behaves the same on every backend.** Thread placement is not in the API.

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
  collect, stamp    --->    events -> handlers
  never waits               widgets draw
                            end of turn: one commit   --->   pending commits
                                                             gate opens, something pending?
                                                               apply all, compose, show
                            hit areas, frame report  <---    after composing, after showing
```

Three roles. On some platforms one thread has two of them. Other threads (slot writers) commit as today.

| | Application thread | Render worker | Input thread |
|---|---|---|---|
| Widgets, planes, focus, dialogs, commands, `UiClock` | all | | |
| Event loop | posts, timers, the application's own sources | commits, the gate, output that can be written | the platform's |
| Scene | `Node` handles, transactions | `scene::Owner`, compositor | |
| Frame gate, cadence, link and quality measurements | the last values | the live ones | |
| Window: size, scale, HDR state, full screen | the last values | the last values | the live ones |
| Text measuring | its own font objects | its own fonts and atlases | |

### Placement, inside cellui

| Backend | Platform's rule | `main()`'s thread | Others |
|---|---|---|---|
| **Vulkan on SDL** | Creating, sizing and destroying windows, and waiting for events, "only on the main thread" [3]; `SDL_PushEvent()` from any | Window and input | Application; render worker |
| **Terminal** | None | Application | Render worker, which has all writes; input thread, which has all reads |
| **Win32** | A window's messages go to the thread that created it, which must pump them [2]. That need not be the main thread | Application | Window thread: input and drawing |
| **GTK** | All calls "from the same thread" that initialised it [1] | GTK: input and drawing | Application |

The application is on `main()`'s thread where that is safe, and cellui says nowhere that it is.

**Vulkan.** Three threads. `SdlHost::show()` waits without a limit for a fence and for a swapchain image, so it cannot share a thread with
`SDL_WaitEvent()`. The main thread waits in `SDL_WaitEvent()`, which replaces both the display's descriptor and the 8 ms polling thread, and is woken by
`SDL_PushEvent()` with an event of cellui's own (`SDL_RegisterEvents()`) when it is asked for something: full screen, clipboard, text input area, pointer shape, the end.

*The alternative, kept open but not built:* two threads, with SDL's events and the application both on the main thread and the render worker as above. It is there in case carrying it out, porting it, or
the lifetime of window and surface speaks against three. Only one of the two is made and maintained.

| | Three threads | Two threads |
|---|---|---|
| Rendering and GPU waits hold up the application or input | Never | Never |
| A long handler or widget redraw holds up collecting input | No | **Yes.** Events wait in the system's queue, are stamped late, and the input tap waits as well. Input latency must then be measured from SDL's own event time |
| Application on `main()`'s thread | No | Yes |
| Window calls | Messages to the main thread | Direct |
| Waiting | Two waits: `SDL_WaitEvent()` and the application's loop | One loop has to wait for SDL and for the application's sources: the display's descriptor, or polling where there is none |

Nothing outside `vulkan/` knows which it is: the API, the commits and the events, with their stamps, are the same.

**Terminal.** Output is non-blocking already (`OutputQueue`), but encoding a frame, above all its pictures, runs on the UI thread, and so do pacing and everything
that polls the descriptor until it can be written. The worker gets all writes, pointer shapes and modes included. Reading is on a thread of its own because it feeds
two sides: keys go to the application, and replies go to the worker with **the time they were read**. If the application read them, a busy application would look
like a slow link and lower the quality; if the worker did, a key would wait for a picture being encoded.

**GTK and Win32.** One thread both draws and gets the input, so rule 1 holds and rule 2 only in part: a key that arrives while the window draws is delivered after that
draw. With GTK this cannot be avoided, as input and GSK nodes belong to the same thread; composing the cells could move to a worker before it, if that is a large
part of a frame. Win32 could draw to its swapchain on a worker as Vulkan does; that is a later refinement.

GTK initialised on a thread other than `main()`'s, with the application on `main()`, may work on Linux. It would have to be tried, is not portable, and gains
nothing that an application can see. Not planned.

## When a frame is drawn

The render worker keeps one flag: *something was committed since the last frame*. When the gate opens:

1. The flag is clear: nothing is applied, composed or shown.
2. It is set: clear it, apply every pending commit, compose once, show once.

Ten commits between two frames are one frame with the state of the last. A commit during step 2 is in the next frame. The rate is bounded by the display and
never by the number of commits.

**The gate stays the one each backend has:**

| Backend | Opportunity |
|---|---|
| GTK | The frame clock's tick (`NativeFrameGate`) |
| Vulkan, Win32 | `FrameGate`: a schedule estimated from the refresh rate, with its hard minimum interval |
| Terminal | `FramePacer`: the link can take a frame. There is no vsync |

**Waiting for a FIFO swapchain image is not a vsync callback.** An image can be there at once when the queue is empty, and the wait says nothing of when a frame is
seen. So the gate decides *whether and when* to draw, and the wait is only something the worker may have to go through. Pending commits are applied **after** the
image was acquired, so that a frame that had to wait shows the newest state. Real presentation times (`VK_KHR_present_wait`) could improve the estimate later.

**Idle.** With nothing pending the worker sleeps, and a native clock's ticks stop after a few empty ones, as in the GTK backend now (`kLingerTicks`). The next commit
starts them again.

**Cadence and quality** keep their policy and move with the gate. Load is met first in time and then in space: autonomous frames become rarer (the cadence divisor)
before anything is drawn with less, and frames that follow from input skip the divisor but never the hard limit. For this a commit says which it is:
`commit(bool ask_frame)` becomes *none, autonomous* or *urgent*, and the most urgent one pending counts. The cost they judge is the render worker's alone. The
application's time overlaps with it and is reported apart: a slow widget is not a reason to draw with less.

## The application thread

### One commit for each turn

Today a setter such as `Plane::setPosition()` commits and applies at once, and cells are frozen at `refresh()`. With a render worker a frame could fall between the
two and show a plane at its new place with its old cells. So all that a turn of the loop writes goes into **one transaction**, committed at the end of the turn: the
properties in the order they were set, then the cells of the planes written to. A turn of a nested loop (a dialog) ends in a commit too, so what its opener had drawn is
shown, as today. This is right with one thread as well, and is done first.

### When widgets draw

At the end of a turn in which something was invalidated, after **all** waiting events were handled, so a burst of them is drawn once. No answer from the renderer is needed.

To save work, drawing is also limited by the application's own clock: not more often than the refresh interval last reported, and for autonomous changes the cadence last
reported. The first change after a pause draws at once. Both are plain numbers with a default, so if the renderer never answers, nothing stops.

### Animations

They are stepped by the application's clock and not by a frame being made. A frame report has the time and period of the display's refresh, and the timer adjusts its phase to them,
so that steps fall evenly between frames. Without reports it runs on with the last values. A hidden window is reported as such and pauses them.

Scrolling and fading are properties of a node (`Scroll`, `Effects`). A later step lets the render worker ease them: the application commits a target, and it stays smooth while the
application is busy.

## A stalled renderer

A GPU driver, a compositor or a terminal can stop taking frames for seconds. Then:

- **Pending commits are folded.** The queue merges only repeated publishes to one node today. Beyond a fixed number of waiting commits, `append()` folds them into one
  pending state: the last value of each property and content of each node, nodes that were created and destroyed again left out. It holds at most one value of each kind for each
  node that lives or that the renderer still has to remove. Folding gives the state that applying them in order gives, and an operation is still judged, dropped and counted in that order.
- **Slot writers** stop by themselves: `wanted()` is false while the last picture was not taken.
- **Events to the application** are not affected.
- **Requests** to the worker (a pin, a redraw) keep only the last of each kind.
- The application hears that nothing was shown for a second, as link status, and can say so on another output or in its log. It recovers without help: the next frame has the newest state.

**A stalled application** is the other case. Input is kept in order. Presses, releases and text are never dropped or reordered. Between two of them, pointer motion keeps only the last
position, wheel steps are added up, and a held key's repeats are counted in one event. The window shows its last scene again when it is exposed.

## What comes back

- **Input**, stamped when it was collected with the time and with the **generation** of the frame then on the screen.
- **Hit areas**, with the generation of the frame they belong to, sent before that frame is shown and only when they changed.
- **Frame reports**: generation, time, period. Only the latest is kept.
- **Size, focus, display, link status, failures**, as `BackendEvent`s. The application keeps the last values and answers `rows()`, `display()`, `linkStatus()` and `fullscreen()` from them.

**Hit-testing goes by generation.** With three threads there is no order between an event from one and hit areas from another. The worker publishes the generation it has shown (an atomic
number), the input thread stamps each pointer event with it, and the dispatcher tests the event against that generation's areas. The areas are sent first, so they are there. Those older than the
last event's are dropped; should very many pile up while the application is busy, the ones that no waiting event names go first. An area names its widget by an owner tag, which finds nothing once
the widget is gone, and an open dialog refuses what is not its own, as now. Presented is not quite seen: FIFO can hold a frame for a refresh or two, and only presentation feedback would tell.

What is a call into the backend today (`setClipboardText()`, `setFullscreen()`, `releaseCapsLock()`, the pins, `setPointerDetail()`) becomes a message the other way. `setFullscreen()` answers at once from
a capability, and the size follows as an event.

## Input that must not wait for the application

Some input is worth more than the picture: a key that plays a note has to be scheduled within milliseconds. A render worker takes composing, encoding and showing out of its way, but not the
application's own work: a widget redraw, a long handler. So it is **necessary and not enough**.

- **Input from other devices** is not cellui's. An application that must not wait reads it on a thread of its own and hands it on without passing the application's loop. A device whose descriptor
  is a source of that loop waits for whatever the loop is doing, before and after this change.
- **Keys of the display** are collected by cellui. An application can set an **input tap**: a function called on the input thread for each key press and release, before it is queued. It must not block,
  allocate much or touch a widget or a plane; it reads what the application published for it and pushes to a queue without locks. The key still arrives in the ordinary way, marked as tapped, so the
  application can record and show it without playing it twice.
- Whether a key is a note depends on the focus: in a text field it is text. So the application thread publishes, at the end of each turn, whether tapping is on. A focus that has just changed can be one turn old.
- With GTK and Win32 the tap can still wait for a draw of the window, never for the application. In the two-thread alternative for Vulkan it waits for the application, and gains nothing.

**Measured apart.** Every event has the time it was collected. *Input latency* is from there to the application's own mark that it acted (`InputLatency::mark(event)`, for a note when it is scheduled), and *render
latency* is from a commit to the frame that shows it. They are counted separately, with the worst case and not only the mean, since one hides the other in a sum.

## What has to change

| Today | Then |
|---|---|
| `SurfaceScene` holds the `Owner` and calls `drain()` after each commit | The render worker holds it, and nobody else applies anything |
| Attaching a slot returns with its node applied, so a writer may publish at once | The node becomes ready later. A publish before that is refused, as one to a hidden node is, and readiness raises the generation, which makes the writer draw again |
| `ImageSlot` and `CellSlot` read `allowed()` and `alive()` straight after changing them | They read what they last asked for |
| `PresentationHost` belongs to the root plane; `SurfacePlane::take*()` hand out its frame | It belongs to the render worker. The root plane has no frame |
| `FrameInfo::planes` and `focus` (diagnostics, for the backends that want them) | Sent with the commit |
| `Backend::textWidth()` uses the renderer's shaper (Vulkan) or the window's Pango context (GTK) | A `TextMeasure` made by the backend and used by the application thread, with font objects of its own and the same font and cell size (with Pango each thread has a font map of its own [4]). A `DISPLAY` event that says the cell changed brings a new one |
| `recordFramePreparation()` adds the UI's time to the renderer's | Reported apart |
| `FrameStarted` is sent by the frame being made | Sent by the application's clock |
| The backend owns the event loop that the application adds its sources to | The application has a loop of its own. The platform's is the backend's affair |
| `StageStats` measures one thread | Its stages are counted for each thread |

What does not change: how a widget is written, `Plane`'s drawing calls, `ImageSlotWriter`, `UiPoster`, `showModal()`, and that widgets, planes and cells belong to the application's thread.

## Starting the application

```cpp
int main(int argc, char ** argv) {
  return cellui::runApplication(argc, argv, [](cellui::Application & app) {
    // what main() did before
    return app.run();
  });
}
```

`runApplication()` picks the backend, starts the threads it needs, calls the function on the application's thread and returns its result. It is the same on every backend, the ones without a screen
included. The rules for the function are those of the strictest platform: it does not assume that it is on `main()`'s thread, and does before the call what has to be done there (signal masks, a
toolkit of its own). An exception it throws is rethrown from `runApplication()`.

The function is needed because a widget tree cannot change threads: widgets are found through a table of the thread that made them (`owners` in `Widget.cpp`). An `Application` made directly works as now, on
one thread, while programs move, and after that only with a test backend.

## Resizing

The input thread reads the size and sends it by value to the application and to the worker. It waits for neither.

- The worker makes a new swapchain for the new size, and shows the last scene in it until a commit for that size comes. At the edges this can be seen for a frame.
- The application lays out and commits. The size is part of the commit (`scene::Display`), so a frame never mixes two.
- While a window is dragged, Windows and macOS keep the pump inside the platform's own loop. An event watch (`SDL_AddEventWatch()`) forwards sizes from there. Only the latest size counts.

## Lifetime and shutting down

**The native surface.** The main thread makes window and surface before the worker starts. The worker owns device and swapchain. A lost surface is made again by request: the worker destroys its swapchain, asks the
main thread for a surface and goes on when it comes, while the main thread handles the request like any other event. The window outlives the surface, and the surface the swapchain.

**The order at the end:**

1. The function returns or throws. The widget tree goes, on its thread, and slot writers find their nodes gone.
2. The application's thread closes both queues: later commits do nothing, later events are dropped.
3. The worker is told to stop. It finishes the frame it is in, waits for the device to be idle, and destroys swapchain and device. The terminal's worker writes what restores the screen and the modes.
4. The input thread destroys the surface and then the window, or stops reading. All are joined and `runApplication()` returns.

**A worker that does not stop** is waited for two seconds. After that nothing it could be using is destroyed: no window, surface or device. The terminal's modes are restored directly, as the signal
handler does now, and the process ends without joining it, with the function's result as its exit status. As the function has returned by then, what the application had to save is saved.

**A display that fails** while running sends a fatal failure, as now, and the application decides. **A window closed by the person** is an event like any other.

## What it costs

- **A frame of latency at worst**: a change committed just after the gate opened is shown at the next opportunity.
- **Memory**: a second set of font objects, and for a moment two versions of what changed.
- **Complexity**: errors of order and lifetime that one thread cannot have. The thread sanitizer and "commits one way, events the other" are the defence.

## Steps

Each leaves everything working. A backend whose step has not come yet runs on one thread, as after step 4. The work is finished when **every** interactive backend has its step, and the
mixed state in between is not a goal.

| # | Step | Mostly in |
|---|---|---|
| 1 | **Instruments**: input latency and render latency, apart, and the stages between. For comparison, and not to decide whether to go on | `StageStats.h`, `Application.cpp` |
| 2 | **One commit for each turn**; slots no longer count on being applied at once | `SurfacePlane.*`, `SurfaceScene.*`, `ImageSlot.*`, `CellSlot.*` |
| 3 | **The application asks the backend nothing**: values from events, commands as messages, `TextMeasure` | `Backend.h`, `Application.*`, the backends |
| 4 | **Cut `presentFrame()` in two**, still on one thread, exchanging only commits and events. Two loops, animations on the application's clock, hit areas by generation | `Application.*`, `PresentationHost.*`, `EventLoop.h`, `InputDispatcher.*` |
| 5 | **The threads, on a test backend that can stall**: `runApplication()`, folding, shutting down | `scene/`, `Application.*`, tests |
| 6 | **Vulkan** | `vulkan/` |
| 7 | **Terminal** | `term/` |
| 8 | **GTK**, then **Win32** | `gtk/`, `win32/` |
| 9 | **The input tap** | `Application.h`, the backends |
| 10 | **Scrolling and fading on the render worker** | `scene/`, `ScrollView` and what else eases |

## Tests

In CI, without a display and under the thread sanitizer, unless it says otherwise.

**Stalls**
- The renderer is held inside a frame. Keys and mouse buttons go on reaching the application, in order, press before release, each within a bound that does not depend on the hold. On the test backend, and with SDL under Xvfb with the
  worker held in `show()`.
- Held for a hundred thousand commits: the pending state stays bounded, and the first frame afterwards equals that of a run that was never held.
- A terminal whose other end does not read: the application's loop goes on turning, and the newest state is shown when reading goes on.
- The application is held: presses, releases and text come through complete and in order, and motion as its last position.
- The tap is called while the application's thread is held.

**Frames**
- Many commits before the gate opens give one frame, with the last state. None pending: no frame, and the ticks stop. A commit while a frame is composed is in the next one.
- A turn that moves a plane and writes its cells is never seen half done, with a frame forced between any two calls.
- Folding equals applying in order, for random sequences of operations, invalid ones included.
- Under rising load the cadence goes down before the quality.
- The final frame equals the driver's, which has no threads, for the gallery's pages.

**Order and lifetime**
- A click while a new layout waits to be shown goes to what was on the screen, also when the hit areas and the click come from different threads.
- A slot attached and published to at once shows its picture without a second request.
- Font metrics of the application's thread equal those the renderer draws with.
- Resizing at every point of a frame; a surface lost while the application is busy.
- Ending in each state: idle, drawing, stalled, hidden, a dialog open, the function throwing. A terminal has its modes back in all of them.

## Relation to the views proposal

- Panes and views (its steps 1 to 5) neither need this nor are needed by it. Its step 6, "the loop is the application's", is part of step 4 here.
- Its step 7 (`Presentation`, several outputs) is easier afterwards: an output is then a render worker with a scene, pending commits and a gate. Until then there is one.
- The VR host and remote sessions use the same cut: commits one way and events the other.

## Decided in review

- Every interactive backend renders asynchronously, the terminal too, without a measurement as a condition.
- Three threads for SDL and Vulkan, with the main thread for the window and events. Two, with the application on the main thread too, stay a fallback if there is a reason; not both.
- What may not be given up in either: rendering and GPU waits hold up neither the application nor SDL's input.
- `runApplication()` for all backends, with the threads hidden inside cellui.
- Widgets do not wait for a frame to be taken before they draw.

## Open

1. **The input tap** is the only new thing here that an application sees apart from `runApplication()`. Without it a key that plays a note still waits for a widget redraw. *Proposed: as described.*
2. **Two seconds** for a worker that does not stop. *Proposed as a start.*

## Sources

1. GTK 4, [questions about GTK](https://docs.gtk.org/gtk4/question_index.html)
2. Win32, [messages and message queues](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues)
3. SDL 3, [`SDL_CreateWindow()`](https://wiki.libsdl.org/SDL3/SDL_CreateWindow), [`SDL_WaitEvent()`](https://wiki.libsdl.org/SDL3/SDL_WaitEvent), [`SDL_PushEvent()`](https://wiki.libsdl.org/SDL3/SDL_PushEvent) and
   [`SDL_AddEventWatch()`](https://wiki.libsdl.org/SDL3/SDL_AddEventWatch)
4. PangoCairo, [the default font map](https://docs.gtk.org/PangoCairo/type_func.FontMap.get_default.html)

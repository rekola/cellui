# A render thread

**Design proposal, for review. Nothing here is built.** Split out of
[views-outputs-seats-proposal.md](views-outputs-seats-proposal.md), so that it can be decided and built alone: it needs one
output, one seat and no panes. It replaces that document's section "Threads" and its step 8. It is based on reading the sources
at cellui `9066998`; nothing was measured for it except where it says so.

## Summary

| Question | Answer |
|---|---|
| What is separated? | The **UI thread** runs events, application code and widgets, and writes to the scene. The **render thread** owns the scene, composes it and shows it |
| What passes between them? | Commits one way, events the other. Neither waits for the other |
| When is a frame drawn? | At each vsync the render thread looks whether anything was committed since the last frame. If so it applies all of it and draws **one** frame. If not it draws nothing |
| Can commits outrun the display? | Yes, and it does no harm: a commit never draws, it only leaves something for the next vsync |
| Which thread is `main()`'s? | The platform's: window, native events and, for GTK and Win32, drawing. The application's code runs on a second thread |
| What does it buy? | Input and everything else on the UI loop stop waiting for composing, the GPU and the display |
| What does it not buy? | A long handler or a long widget redraw on the UI thread still delays what comes after it |

## Today

One thread does all of it. `Application::presentFrame()` ticks the animations, lets widgets draw, refreshes the planes (freeze,
commit, apply, compose) and calls `Backend::presentTaking()`, which draws and may wait for the GPU and the swapchain. An event
that arrives meanwhile waits for the whole of it.

The scene already has most of what is needed:

- any thread commits, each commit is applied whole and in order, and content is immutable;
- `SurfaceScene` (writes) and `PresentationHost` (composes) are separate, and the writing side does not link the compositor;
- a frame is composed from the nodes alone, with no pointer into a widget.

## The threads

```
UI thread                                   render thread
  events -> handlers -> widgets draw
  end of turn: one commit          ---->    queue
                                            vsync: anything committed?
                                              no:  nothing
                                              yes: apply all, compose, show
  hit areas, frame taken, tick     <----    after composing
  input, size, display, link       <----    as the platform gives them
```

Other threads (slot writers) commit to the same queue, as today.

### Who owns what

| | UI thread | Render thread |
|---|---|---|
| Widgets, planes, focus, dialogs, commands, `UiClock` | all | |
| Event loop | the application's: posts, timers, the application's own sources | the platform's |
| Scene | `Node` handles, transactions | `scene::Owner`: `drain()`, `consume()`, compose |
| Frame pacing, cadence, quality, link measurements | the last values received | `FrameGate`, `NativeFrameGate`, `LinkMonitor`, `QualityClassifier` |
| `DisplayInfo`, size, full screen | the last values received | the live ones |
| Text measuring | its own fonts | its own fonts and atlases |

### Which thread that is, for each backend

| Backend | Platform's rule | Arrangement |
|---|---|---|
| GTK | All calls "from the same thread" that initialised it [1] | `main()`'s thread gets the input, composes and draws |
| Win32 | A window's messages go to the thread that created it [2] | The same |
| Vulkan on SDL | Windows and events belong to the main thread [3]. Vulkan itself has no such rule, but a swapchain must not be used by two threads at once | Three threads, see below |
| Terminal | None | The render thread writes. Reading stays apart from writing, as a slow link blocks writes |
| Line prompt, headless | No scene to show | No render thread |
| `TestBackend`, driver | | Composes on the calling thread, as today: tests stay deterministic |

**Vulkan needs a thread between the two.** `SdlHost::show()` waits without a limit for a fence and for the next swapchain image, and
with FIFO presentation that wait is up to a whole refresh, or longer with a slow GPU. On the main thread it would hold up
`SDL_PollEvent()`, so keys would wait for the display just as now. So the main thread only waits for events and forwards them, and a
render thread owns the device and swapchain. `SDL_WaitEvent()` can then replace the 8 ms polling thread that `SdlHost` starts where it
has no descriptor to wait on. What `show()` asks SDL about the window (size, density, HDR state) becomes values sent by the main thread.

**GTK keeps the wait it has**: a key arriving while GTK draws is delivered after that draw. Composing could move to a thread between, but
GSK nodes and the draw itself could not. Not planned; worth it only if composing is measured to be a large part of a frame.

**Input that does not come from the window** (another device's descriptor, a post) is a source of the UI loop and passes neither thread,
so it is not delayed by drawing on any backend.

## When a frame is drawn

The render thread keeps one flag: *something was committed since the last frame*. At each vsync:

1. The flag is clear: nothing is applied, composed or shown.
2. It is set: clear it, apply every waiting commit in order, compose once, show once.

Ten commits between two vsyncs are one frame with the state of the last. A commit during step 2 sets the flag again and is shown at the
next vsync. The frame rate is bounded by the display and never by the number of commits.

**Idle.** Checking a flag costs little, but a tick that runs for ever keeps the CPU from sleeping. So after a few empty vsyncs the thread
stops asking for ticks, and the next commit starts them again, as the GTK backend's tick callback does now (`kLingerTicks`). It changes
nothing in what is shown or when: a commit that ends an idle period is drawn at the next vsync too.

**Where the vsync comes from:**

| Backend | Source |
|---|---|
| GTK | The frame clock's tick |
| Vulkan | Presentation is FIFO, so waiting for the next image follows the display. Take the commits **after** that wait, not before: otherwise a frame shows what was current one refresh earlier. The estimated clock of `FrameGate` stays for idle periods and as an upper bound |
| Win32 | The estimated clock of `FrameGate`, as now |
| Terminal | There is no vsync. The pacer says when the link can take a frame, and that is the opportunity |

**Cadence** stays as it is and moves with the gate: autonomous work may use only every second or third opportunity, and what follows from
input uses the next one. For this a commit says which it is; `commit(bool ask_frame)` becomes *none, autonomous, urgent*, and the most
urgent one waiting counts.

**No vsync** (a hidden or minimised window, a stopped display). Commits must not pile up: without a frame clock the thread applies them when
they arrive and shows nothing. The queue by itself merges only repeated publishes to one node, so it does not bound the rest.

## The UI thread's side

### One commit for each turn

Today a setter such as `Plane::setPosition()` commits and applies at once, and cells are frozen at `refresh()`. With a render thread, a vsync
could fall between the two and show a plane at its new place with its old cells. So all that a turn of the UI loop writes goes into **one
transaction**, committed at the end of the turn: first the properties, in the order they were set, then the frozen cells of planes that were
written to. A turn of a nested loop (a dialog) ends in a commit too, so what its opener had drawn is shown, as today.

This is right without threads as well, and can be done first.

### When widgets draw

Commits are free of the frame rate, but drawing widgets is not free of cost, and drawing five times for one frame is waste that delays the next
event. So the UI thread draws when something is invalid **and the render thread has taken the last commit**. Otherwise it stays invalid, and
draws when told that the commit was taken. That is the rule slot writers follow already (`wanted()`): a check, never a wait.

- All waiting events are handled before widgets draw, so a burst is drawn once.
- If the display is slow or hangs, the UI thread goes on handling events and draws less.
- It is a rule for drawing, not for committing. Any thread may commit at any time.

### Animations

`FrameStarted` is sent while a frame is made. Instead the UI thread asks for a tick, and the render thread sends one, with the predicted time of
the coming frame, at the next opportunity its cadence allows. The widgets step, draw and commit, and the next vsync shows it. An animation is
then one frame behind, but as evenly spaced as the vsync.

Scrolling and fading are properties of a node (`Scroll`, `Effects`). A later step can let the render thread ease them by itself: the UI commits a
target, and it stays smooth while the UI thread is busy.

### What comes back

One queue, in order, from the platform to the UI thread:

- **Hit areas**, with each frame that changed them. Since the queue is ordered, a click that came after a frame is handled after that frame's
  areas were installed, so it is judged by what was on the screen, with no numbers to compare. An area names its widget by an owner tag, which
  finds nothing once the widget is gone, as now.
- **Taken**: the highest commit in the frame, for the rule above.
- **Tick**, when asked for.
- **Input, size, focus, display, link status, failures**, as `BackendEvent`s. The UI thread keeps the last values and answers `rows()`, `display()`,
  `linkStatus()` and `fullscreen()` from them.

What today is a call into the backend (`setClipboardText()`, `setFullscreen()`, `releaseCapsLock()`, the pins, `setPointerDetail()`) becomes a message the
other way. `setFullscreen()` answers at once from a capability, and the size follows as an event.

## What has to change

| Today | Then |
|---|---|
| `SurfaceScene` holds the `Owner` and calls `drain()` after each commit | The render thread holds it, and nobody else applies anything |
| Attaching a slot returns with its node applied, so a writer may publish at once | The node becomes ready later. A publish before that is refused, as one to a hidden node is, and readiness raises the generation, which makes the writer draw again |
| `ImageSlot` and `CellSlot` read `allowed()` and `alive()` straight after changing them | They read what they last asked for |
| `PresentationHost` belongs to the root plane; `SurfacePlane::take*()` hand out its frame | It belongs to the render thread. The root plane has no frame |
| `scene::Effects::label` and `FrameInfo::planes`, `focus` (diagnostics, for the backends that want them) | Sent with the commit |
| `Backend::textWidth()` uses the renderer's shaper (Vulkan) or the window's Pango context (GTK) | A `TextMeasure` made by the backend and used by the UI thread, with its own font objects and the same font and cell size (with Pango each thread has a font map of its own [4]). It is replaced when a `DISPLAY` event says the cell changed |
| `recordFramePreparation()` adds the UI's time to the renderer's | The two overlap, so the longer one limits the rate, not the sum. Quality is judged by the render thread's cost, and the UI's time is only reported |
| The backend owns the event loop that the application adds its sources to | Two loops. The application's is a plain one that waits on descriptors or handles. The platform's is the backend's own affair |
| `StageStats` measures one thread | Its stages are counted for each thread |

What does not change: how a widget is written, `Plane`'s drawing calls, `ImageSlotWriter`, `UiPoster`, `showModal()`, and that widgets, planes and cells are
UI-thread-only.

### Starting the application

SDL wants the main thread, and so does AppKit if there is a macOS window later. An `Application` is made in `main()` today, and widgets are found through a table of
the thread that made them (`owners` in `Widget.cpp`), so a tree cannot be built on one thread and run on another. The application's code therefore has to
*start* on the UI thread:

```cpp
int main(int argc, char ** argv) {
  return cellui::runApplication(argc, argv, [](cellui::Application & app) {
    // what main() does today; this is the UI thread
    return app.run();
  });
}
```

`runApplication()` keeps the calling thread for the platform and runs the function on a new one. On a platform without a window it may run it on the
calling thread. Making an `Application` directly goes on working, on one thread, so programs move when they want to.

**Shutting down**: the function returns, the UI thread sends its last message and ends, and then the platform thread closes the window. A window that fails sends a
fatal failure, as now, and the application decides. If the render thread hangs in a driver, the UI thread still runs, so the application can save; the process then
ends without joining it.

## What it costs

- **Latency of a frame**: the change is committed, then drawn at the next vsync. Now a frame starts at the opportunity and draws the current state. A key that arrives shortly before a
  vsync can miss it, where the present design would draw it late instead.
- **Resizing**: until the UI has laid out for the new size, the last scene is shown in the new window, as Vulkan does now for a repaint. At the edges it can be seen for a frame.
- **Memory**: a second set of font objects, and for a moment two versions of what changed.
- **Complexity**: errors of order and lifetime that one thread cannot have. The thread sanitizer and the rule "commits one way, events the other" are the defence.

## Steps

Each leaves everything working, and the first three are worth having with one thread.

| # | Step | Mostly in |
|---|---|---|
| 1 | **Measure**: how long an event waits, and for what: handlers, widget drawing, freezing, composing, drawing, waiting for the display. On a real GPU | `StageStats.h`, `Application.cpp` |
| 2 | **One commit for each turn**; slots no longer count on being applied at once | `SurfacePlane.*`, `SurfaceScene.*`, `ImageSlot.*`, `CellSlot.*` |
| 3 | **The UI asks the backend nothing**: values from events, commands as messages, `TextMeasure` | `Backend.h`, `Application.*`, the backends |
| 4 | **Cut `presentFrame()` in two**: UI half (draw, commit) and render half (apply, compose, show), still on one thread, exchanging only commits and events. Two loops | `Application.*`, `PresentationHost.*`, `EventLoop.h`, `InputDispatcher.*` |
| 5 | **The threaded arrangement on a test backend**, under the thread sanitizer; `runApplication()` | tests, `Application.*` |
| 6 | **Vulkan**: main, render and UI thread | `vulkan/` |
| 7 | **GTK**, then the terminal, then Win32 | `gtk/`, `term/`, `win32/` |
| 8 | **Scrolling and fading on the render thread** | `scene/`, `ScrollView` and what else eases |

Vulkan comes first: it has the longest waits, and `auto` picks it only where a program allows it, so a fault there costs least. Until its step is done a backend runs both halves on one
thread, which is step 4's state.

Step 1 can change the rest. If most of the wait is widget drawing, a render thread will not help much, and drawing less is the better work.

## Tests

In CI, without a display, unless it says otherwise.

- Many commits between two vsyncs give one frame, with the last state.
- Nothing committed: vsyncs draw nothing, and after a few the ticks stop. A commit starts them again.
- A commit while a frame is composed is in the next frame, and none is lost.
- A turn that moves a plane and writes its cells is never seen half done, with a vsync forced between any two calls.
- The render thread hangs: the UI loop goes on handling events, and does not draw or queue without end.
- No vsync at all: the queue stays bounded, and the first frame afterwards has the newest state.
- A click while a new layout waits to be shown goes to what was on the screen.
- A slot attached and published to at once shows its picture without a second request.
- Font metrics of the UI thread equal those the renderer draws with.
- The final frame equals the driver's, which has no threads, for the gallery's pages.
- Quitting in each state: idle, drawing, hidden, a dialog open.
- With SDL under Xvfb: a key is delivered while the renderer is held in `show()`.

## Relation to the views proposal

- Panes and views (its steps 1 to 5) neither need this nor are needed by it.
- Its step 6, "the loop is the application's", is part of step 4 here.
- Its step 7 (`Presentation`, several outputs) is easier afterwards: an output is then a render half with a scene, a queue and a gate. Until then there is one.
- The VR host and remote sessions use the same cut: commits one way and events the other.

## Questions for the review

1. **`runApplication()`**, or an `Application` that starts the platform's thread itself? The second keeps every `main()` as it is and is enough for GTK on Linux, Win32 and the
   terminal, but SDL says that its window belongs on the main thread. *Proposed: the first, for all.*
2. **Three threads for Vulkan**, or drawing on the main thread with waits that have no more than a short limit? *Proposed: three; a limit on the waits does not help when the drawing itself is slow.*
3. **Should widgets wait to draw until the last commit was taken?** The alternative is to draw at the end of every turn, which is simpler and can be up to a refresh fresher, and
   costs a drawing for each event in a burst. *Proposed: wait.*
4. **Does the terminal need it?** Its frames are cheap to compose, and writes to a slow link are paced already. *Proposed: last, and only if step 1 shows a reason.*

## Sources

1. GTK 4, [questions about GTK](https://docs.gtk.org/gtk4/question_index.html)
2. Win32, [messages and message queues](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues)
3. SDL 3, [`SDL_CreateWindow()`](https://wiki.libsdl.org/SDL3/SDL_CreateWindow) and [`SDL_PumpEvents()`](https://wiki.libsdl.org/SDL3/SDL_PumpEvents)
4. PangoCairo, [the default font map](https://docs.gtk.org/PangoCairo/type_func.FontMap.get_default.html)

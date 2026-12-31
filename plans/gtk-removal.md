# Removing the GTK backend

**A report and a plan. Decided: the backend goes. B1 trials in progress. How the 2D renderer that replaces it shows its frames is a design that has not been tried** ([the trials](#the-trials) come first). On Linux cellui then has the line prompt, the terminal, and one window: SDL3 with Vulkan. The reasons: GTK gives input and drawing to one thread, the one case where the rules of
[render-thread.md](render-thread.md) cannot hold, and cellui uses none of its widgets. It cannot be deleted yet, as it is what opens when Vulkan does not.

Read at cellui `61aeaec` with SDL 3.4.2; tried on Ubuntu 24.04 with Mesa 25.2.8, GNOME 46 and libdecor 0.2.2, on software rendering only.

## Summary

| Question | Answer |
|---|---|
| What opens when no GPU has Vulkan 1.3? | **The same SDL window, with a 2D renderer that draws on the processor**, on the render worker, which also shows the frames. After that the terminal |
| What has to be added to the SDL window first? | Selecting text in dialogs, releasing Caps Lock. Text input is in place: the caret, so input methods and dead keys, text being composed, and capitals typed with Shift |
| What gets better at once? | Input methods, which the GTK window never had. And the Vulkan window opens on GNOME: where a program is linked with GTK 4 too, **it hangs there today** |
| What is lost? | The lighting planned for Vulkan on machines without Vulkan 1.3. Ubuntu 24.04 keeps its window, but has to be given SDL3, which it does not package |
| When? | Fallback and additions while the proposal's steps 4 and 5 go on, the deletion once the 2D window runs on its render worker and has passed the acceptance tests (step 9). The render worker for Vulkan does not wait for it |

## 1. The fallback

**Decided: a 2D renderer.** The Vulkan renderer is to have lighting that a processor cannot draw at a useful rate, such as ambient occlusion and subsurface scattering. If it were the fallback too, on Mesa's software Vulkan, it would always have to keep a whole path without that lighting, and could ask for no
feature a software driver lacks. With a renderer of its own for the fallback it is free of both. Software Vulkan stays what the tests run on (`CELLUI_VULKAN_ALLOW_CPU`).

### Where it draws, and who shows it

SDL's own 2D renderer (`SDL_Renderer`) may be called on the main thread only, by its documentation. Drawing with it would put input and drawing on one thread again, which is why GTK goes. So the render worker does both, as it does with a Vulkan driver, with memory in place of GPU images:

- **It draws into memory**, with cellui's own code.
- **It shows the result itself.** The main thread has no part in a frame.

**This is the intended design and is not verified.** It rests on reading the sources of SDL 3.4.2 and on [the trials](#the-trials) below, which still need hardware runs. They are made on real hardware before anything else of step B is built, and the presentation is not settled until they are.

| | How the worker shows a frame |
|---|---|
| **Wayland** | It draws into `wl_shm` buffers and attaches them to SDL's surface, with the damage and a frame callback, on an event queue of its own. No texture, no SDL renderer, no copy to the main thread |
| **X11** | It puts shared-memory images to SDL's window, on a connection of its own, as the Vulkan surface already has. Without the shared-memory extension the same images go through the connection |

**What remains for SDL**, all on the main thread: creating and destroying the window, its title and decorations, showing and hiding it, input, the clipboard, the pointer's shape, input methods, size, scale and full screen. On Wayland that includes acknowledging the compositor's configuration and setting the size the surface is shown at.
The window is made without the OpenGL and Vulkan flags, and nothing asks SDL for a renderer or for the window's memory. SDL then attaches no picture of its own, only none at all when it hides the window.

**On Wayland the worker** wraps SDL's surface for its own queue (`wl_proxy_create_wrapper()`), so that callbacks and releases of buffers come to it, and binds `wl_shm` through a registry on that queue. It draws only into a buffer that the compositor has released, and brings it up to date with the damage of all
frames since that buffer was last shown. It waits on the connection and on a descriptor of its own, never on the connection alone, so that a commit, a new size or the end of the program wakes it.

**Never more than three buffers, of whatever sizes**, the ones the compositor still holds included:

- A new size replaces the one asked for before it. There is one such value and no queue.
- A released buffer of an old size is destroyed at once, and its place is free for one of the newest size. One that is not released keeps its place, as the protocol does not allow it to be destroyed under the compositor.
- **With no place free no frame is made.** The picture stays *due*, and the worker sleeps until a release, a commit or a message. A commit then changes the scene and nothing else.
- When the compositor goes on, the first frame has the newest size and the newest scene. The sizes and scenes between are never drawn.

So the memory is bounded by three times the largest window, however long a stall lasts. The same holds on X11, where an image is busy until the server has answered for it, also without shared memory: no new image is sent before the last one was taken, so nothing piles up in the connection either.

**Two threads change one surface**, and `wl_surface.commit` applies what both have set. So there is a *surface lock*. The main thread holds it while it pumps SDL or calls into SDL's window. The worker holds it for the four requests that make a frame visible: attach, damage, frame callback, commit. These only write to memory, so the main thread
never waits for drawing, for the compositor or for the display. What can lengthen the wait is the system taking the processor from the worker just then, so trial 6 measures the longest one. Two rules keep it from locking up:

- The worker never wants the lock between announcing a read of the connection (`wl_display_prepare_read_queue()`) and ending it, as SDL's pump, which holds the lock, waits for every reader that has announced one.
- The main thread never waits for the compositor with the lock held (`SDL_SyncWindow()`), as the answer may need a frame of the worker's.

**On X11** nothing is shared but the window's number: no lock, and each side reads its own connection. The worker waits for the server to say that it has read an image before it draws into it again. An exposed area comes to SDL and is passed on as "a picture is due".

#### What was measured

| 4 cores at 2.3 GHz, one of them used, medians | 900 × 576 | 1917 × 1008 |
|---|---|---|
| Worker: every cell drawn anew | 0.5 ms | 1.9 ms |
| Worker: a frosted dialog over a quarter of the window | + 1.5 ms | + 5.6 ms |
| Worker: that dialog's soft shadow | + 0.1 ms | + 0.2 ms |
| Showing by SDL on the main thread, X11 with shared memory: the whole window, a quarter | 0.8, 0.2 ms | 1.3, 0.4 ms |
| Showing by SDL on the main thread through a texture, **with no GPU** (X11 and Wayland): the whole window, a quarter | 2 to 3, 1 to 2 ms | 8 to 10, 6 to 8 ms |
| *For comparison*, software Vulkan, all cores: without effects, with a frosted dialog | 9, 11 ms | 30, 37 ms |
| *For comparison*, the GTK window without a GPU: the same two | 7 to 10, 14 to 18 ms | 25 to 29, 44 to 65 ms |

A sketch with a small atlas of glyphs, no pictures, and none of cellui's own bookkeeping, so the real one will be slower. The software Vulkan and GTK figures are from the real backends. The two rows of showing by SDL are what the design above avoids. They are for comparison and are not a fallback.

**The texture was measured without a GPU only.** Most machines expected to use the 2D renderer do have a GPU, with OpenGL but without Vulkan 1.3. What a texture costs there **was not measured**, so 8 to 10 ms says nothing about them. Showing by the worker was not measured at all.

#### The trials

**The first part of step B (B1), done by whoever builds it, before anything else of B.** Each is a small program with a plain SDL window and one worker that fills it with a test picture: the number of the frame, a one-pixel border at all four edges, and the size it was drawn for. The border shows a frame of the wrong size, stretched or cut,
in a capture of the screen. The programs that need no person are kept under `tools/`, to be run again when SDL or a compositor changes. On Wayland they run on GNOME, KDE, a wlroots compositor and Weston, with `WAYLAND_DEBUG=1` kept for each failure. Results go into this document. **Only a run on real hardware counts as passed**: a real screen, with a GPU for the rows that ask for one. Xvfb, Weston without a screen and software drivers find faults early and settle nothing.

| # | The program | It must show | Failure |
|---|---|---|---|
| **1** | **Wayland, the principle.** The worker attaches `wl_shm` buffers to the surface of SDL's window on its own queue, 60 a second for a minute. The main thread only pumps SDL. 1000 keys, clicks and movements are sent meanwhile. The window is opened and closed 100 times | The window appears with the worker's first frame, and its frames come in order. Every event arrives, in order, as soon as in a window that shows nothing. SDL's own frame callback goes on working | No window; an event lost, or later by more than 2 ms at the 99th percentile; a protocol error; a crash or a hang when closing |
| **2** | **Wayland, what SDL does to the surface.** As 1, while a person drags an edge and a corner for a minute, and a script repeats 200 times each: maximise and back, full screen and back, hide and show. Then a change of fractional scale (1, 1.25, 1.5, 2), and moving between outputs of different scale. Also under the thread sanitizer, and with the worker slowed to 100 ms a frame | Each time the last frame on the screen has the window's size, with all four edges in place. Everything goes on afterwards | A protocol error; a frame of the wrong size that stays, or is seen for more than one refresh; a deadlock, seen as either thread standing still for a second |
| **3** | **Wayland, decorations.** 1 and 2 with libdecor's on GNOME, and on a compositor that decorates windows itself (KDE). In a program without GTK 4, which hangs there for another reason | Title bar and borders follow the size during a drag and appear with the first frame. Their buttons work. A new title is seen without a new frame of the application's | As in 2; decorations of another size than the content that stay; decorations that appear only when something else changes |
| **4** | **Wayland, the order of a resize**, below. The worker is held at each point of its frame while the size changes, and the main thread between SDL's pump and the message with the new size. Once with `wp_viewporter`, once with it hidden from SDL, and once each with the lock and without | With the lock no buffer is attached whose size is not the one SDL set last. Without it the trial shows what goes wrong, or the lock is not needed | A buffer of an old size attached with the lock held; a protocol error; a drag that stops because each side waits for the other |
| **5** | **X11.** The worker puts images to SDL's window from its own connection: with shared memory, without it (extension switched off, and a remote display over ssh), and with depths 24 and 30. Keys, resizing, covering and uncovering as in 1 and 2. With a compositing window manager, with a plain one, and with none | The picture is whole after each change. Every key arrives. Without shared memory it is right too, only slower, and only for the worker | A key lost or late; an X error; an area that stays unpainted; the main thread held up while the worker writes to a slow connection |
| **6** | **Timing**, X11 and Wayland, each with a GPU and without: 900 × 576 and 1917 × 1008, the whole window and a quarter of it, 1000 frames each. The worker's time from a finished picture to the commit, or to the server's answer on X11; the main thread's processor time for each frame. The longest wait of the main thread for the surface lock, with every core busy. SDL's texture on the same machine beside it, for comparison. **At least one GPU with OpenGL and without Vulkan 1.3** | **The main thread does nothing of ours for a frame.** What SDL's own frame callback costs there is reported apart. The worker's time at the median and the 99th percentile | Any work of ours on the main thread; SDL's own above 0.1 ms a frame; a wait for the lock above 0.5 ms; the worker's time above a quarter of the refresh interval |
| **7** | **Idle and hidden.** Nothing changes for a minute; the window is minimised, fully covered, and on another workspace, for a minute each, with the program going on making frames. Then it is shown, resized while hidden, and closed while hidden | Idle: no buffer attached, no callback asked for by the worker, both threads asleep. Hidden: the worker goes on taking commits and messages, and makes no frame while a callback is outstanding. Shown again: the newest state within two refreshes. Closing ends at once | A frame or a wake while idle; a worker that waits where nothing can wake it; an old picture after showing; closing that takes the two seconds of a stuck worker |
| **8** | **A stalled compositor while the size changes.** A test compositor that releases no buffer and sends no frame callback for 10 s, and a real one stopped with `SIGSTOP`, while the window gets 1000 new sizes and the program commits at every one. Then it goes on. The X11 half: a stopped X server, with shared memory and without | Three buffers at most, counted and by the size of the process. The application's handlers run as without the stall. Afterwards one frame with the newest size and scene, within two refreshes | A fourth buffer; memory or a queue that grows with the number of sizes or commits; an old size shown after the stall; no recovery |

#### B1 results, 2026-12-30

**Trials 1–3 have partial hardware observations. No hardware pass yet. B2 remains blocked.** [Commands and checks](../tools/present/README.md).
The non-hardware measurements are diagnostic, on Weston 14.0.2 headless (kiosk, Pixman),
SDL 3.4.2 without libdecor, in a shared Linux sandbox. No physical input or screen.
Normal Weston and Xvfb could not open listening sockets. Weston used an inherited socket pair.

| Trial | Non-hardware observation | Real hardware |
|---|---|---|
| 1 | 2,006 submissions for 3,569 ticks in one minute, then 99 more windows submitted once and closed. SDL callbacks seen in a 133-frame trace. Separate 48 s runs with a Weston virtual seat delivered all 1000 events in order in each case. Input p99 18.59 ms static and 14.80 ms active, maximum 57.08 and 106.46 ms. Active lock max 3.675 ms under concurrent compilation. The four extended timing runs were interrupted by a workspace restart before any sample set completed. Rate below target and max lock wait 1.040 ms in the minute run, investigate on screen. | Partial, mixed visibility. See the hardware log below. |
| 2 | Short runs with 19 actions each gave 96 frames, then 23 with the 100 ms delay. TSan short run (13 actions, 17 frames) reported no race. No drag or scale coverage. | Partial. Manual resize works after libdecor follow-up. |
| 3 | No decorations in kiosk. | Partial GNOME title bar observation. Buttons, title, alignment and server decorations pending. |
| 4 | Four short lock/viewport combinations completed. Original artificial hold inside lock measured 50.73 ms, moved before lock. Kiosk overrides requested sizes, so order still needs a drag and trace review. | Pending |
| 5 | Xvfb startup blocked before first window. | Pending |
| 6 | 30-frame smoke samples at kiosk size 2048 × 1200, worker median/p99 ms 0.038/0.097 whole with tracing and 0.006/0.032 quarter without. Quarter SDL pump total 0.114 ms/frame including non-callback work. Software SDL texture submission only, 1000 each, whole and quarter median/p99 ms at 900 × 576 2.048/4.405 and 2.029/9.372, at 1917 × 1008 2.768/5.135 and 2.273/3.460. No swap in control. | Pending |
| 7 | 60.90 s between submissions 23 and 24 in 65 s run. No evidence yet about scheduler wakes, cover, workspace or hidden close. | Pending |
| 8 | Initial driver skipped intermediate commits and restored a second size. Corrected driver sent all 1000, three slots peak, 95 stale draws discarded, one submission after the 10 s reply hold (scene 1180, 2048 × 1200). RSS, screen latency and stopped servers outstanding. | Pending |

#### B1 follow-up — headless only, no acceptance credit

Weston 14 kiosk, Pixman, SDL 3.2.10, shared Linux host. Runs overlapped, so the
timings are diagnostic. The compositor fixed the window to its output and
provided no decorations. Real input, visible recovery, output changes, scheduler
sleep and driver behavior still need hardware. Keep normal system decorations.

- **1.** With tracing, 2,194 submissions in 3,600 ticks followed by 99 single-frame
  windows. A separate 10 s trace counted 728 completed frame callbacks on the
  main surface for 364 worker submissions. The untraced 3 s smoke had 110 frames.
  No /dev/uinput here. Mock injection checked 1,000 ordered events, missing and
  lost focus, duplicates, omissions, order and p99. The paired hardware run is suspended.
- **2.** Full 320 s runs, each requesting 200 cycles. The TSan smoke also
  completed 13 actions and 40 frames. Counts below describe requests, not
  observed compositor state changes.
  - Normal — 1200 actions, 10500 frames, 46 discarded draws, max lock wait 2.2813 ms, close 2.64 ms.
  - 100 ms delay — 1200 actions, 2253 frames, 200 discarded draws, max lock wait 0.1047 ms, close 65.89 ms.
  - ThreadSanitizer — 1200 actions, 3596 frames, 142 discarded draws, max lock wait 0.9179 ms, close 3.84 ms.
  - No TSan report. No physical dragging or fractional scale changes.
  - Recheck the normal and TSan lock spikes on hardware. They exceed the
    0.5 ms limit specified for the separate trial 6 load test.
- **3.** A 67 s traced run sent the title request during a 5.038 s gap between
  submissions, then executed seven actions and 99 additional opens. No visible
  title or button check was possible.
- **4.** Four 60 s traces. With viewporter, locked / unlocked submitted
  824 / 826 frames. Without it, 823 / 822. Registry traces confirmed the
  difference. All submitted sizes stayed at 2048 × 1200, so no ordering verdict.
- **5.** Xvfb could not open a listening socket. No X11 result.
- **6.** Each row below is two 1,000-frame samples. Each kiosk output forced
  both requested windows to the indicated pixel size. Static pump samples
  are 10 s per window, per tick. The pump includes other SDL work and does
  not isolate callback CPU. No controlled all-core load or GPU measurements.

| Pixels and damage | Worker median ms | Worker p99 ms | Main CPU ms | Pump CPU ms | Max lock ms |
|---|---:|---:|---:|---:|---:|
| 900x576 whole | 0.0048 / 0.0049 | 0.0299 / 0.0474 | 0.1621 / 0.1530 | 0.06118 / 0.05573 | 0.3518 / 0.0315 |
| 900x576 quarter | 0.0039 / 0.0039 | 0.0738 / 0.0251 | 0.1699 / 0.1208 | 0.06189 / 0.04056 | 0.0708 / 0.0026 |
| 1917x1008 whole | 0.0079 / 0.0068 | 0.0532 / 0.0504 | 0.1730 / 0.1640 | 0.06688 / 0.06347 | 0.1044 / 0.0885 |
| 1917x1008 quarter | 0.0046 / 0.0047 | 0.0199 / 0.0777 | 0.1484 / 0.1691 | 0.05000 / 0.06563 | 0.2274 / 0.0215 |

Static pump CPU ms per tick at 900x576 was 0.01543 / 0.01898, at 1917x1008 was 0.02430 / 0.02516. Software texture control on SDL dummy, 1,000 submissions
each without present, median / p99 ms at 900 × 576 whole 0.277 / 0.801,
quarter 0.222 / 0.384, at 1917 × 1008 whole 1.149 / 2.752, quarter 0.650 / 1.567.

- **7.** Full 253 s run. A 61.056 s submission gap during idle and 2.040 s
  during hide/show. Closed hidden in 0.87 ms. Kiosk continued presenting
  through the minimise request. No cover or workspace switch was possible.
- **8.** Ten-second reply hold. All 1,000 changes, three slots peak, 57 stale
  draws. Sampled resident memory plateaued at 25,992 KiB during the hold.
  The sole submission after replies resumed was scene 1180 at 2048 × 1200.
  This does not measure scanout or replace the stopped-server tests.

#### Trial 1 incident — real hardware, 2026-12-31, GNOME Wayland

**Stop. Do not rerun the Wayland input driver. B1 and B2 remain blocked.**
The window appeared, the desktop froze and the operator returned to GDM.
At 01:44:06 local time GNOME Shell logged a missing GObject signal handler
and crashed with signal 11 (SIGSEGV). Wayland clients reported broken pipes
at 01:44:07. The replacement shell reported Mutter 46.2 at 01:44:08.
Login followed at 01:44:14 on the same boot. The available GNOME Shell Apport
file was dated December 30 at 13:39, matching an earlier session loss. It
cannot establish the cause of the December 31 crash.

No matching coredump was available. The baseline log contained no focus
records and no input records. Virtual devices were created before the window
opened. The driver starts with focus false and requires a positive report
before writing any event. If it reached the five-second check with this log,
it would have failed before injection and forcibly killed the child if still
running. The log cannot establish whether the session had already failed.
The Mutter 46.2 issue in render-thread.md remains a possible explanation,
not a confirmed diagnosis.

**Shutdown change, isolated checks only.** The input driver now closes a
control pipe on failure. The child stops the worker, hides the Wayland window
and exits through SDL teardown. A mock missing-focus check sent no events
and the child observed EOF. On private headless Weston with SDL 3.2.10,
closing the pipe without input gave normal exit in both static and active
runs. Traces showed buffer detachment and destruction of the toplevel and
xdg surface. This does not verify Mutter's handling of an exported window
or a client that cannot service the pipe. Keep Wayland injection disabled
and do not reproduce the crash on a live desktop.

Mock regression tests in `tools/present/test_input.py` verified that a
Wayland session, Wayland display variables or an unconfirmed session type
block the driver before device creation, including with SDL set to X11.
Missing and lost focus closed the control pipe without killing the child.
The environment checks are safeguards only. They cannot isolate seat-wide
input. No live desktop or input devices were used.

**Isolated lifecycle follow-up, headless only.** The [private Mutter
check](../tools/present/README.md#private-mutter-shutdown-check-only) uses
a separate headless compositor instead of nesting a window on the desktop.
It requires a private device tree and session bus and checks the compositor
PID before virtual input. No uinput or desktop fallback. This is a cancellation
and focus-loss diagnostic, not the 1,000-event latency test.

Seven mock and parser tests passed. Two rounds of cancellation after the first
frame on private Weston 14 with SDL 3.2.10 exited normally in both static and
active modes. The second round verified surface detachment and teardown in
the trace. Weston exported no window, so the suspected Mutter path remains
unverified. Bubblewrap could not open a network namespace routing socket in
the build environment and stopped before launching Mutter. The full isolated
Mutter check is pending. Live Wayland input, B1 and B2 remain blocked.

#### Trial 1 on real hardware, 2026-12-30

Wayland, SDL 3.5.3 (3005003), Intel Iris Xe (RPL-P), Mesa 25.2.8-0ubuntu0.24.04.5.
The separate Vulkan diagnostic reported 1.4.318 on Intel, with NVIDIA RTX A500 and llvmpipe unused.
The trial uses shared memory. Ubuntu 24.04 with SDL built from source, Ubuntu GNOME Wayland session (ubuntu:GNOME).
The same display previously reported 60.001 Hz under X.org and now reports 59.963 Hz in a Wayland application.
The trial window was not fully visible throughout the minute. The operator saw all four borders and the changing
counters while watching. The trial draws no other animation.

- All 100 windows completed. The first submitted 2,779 frames in 60 seconds (46.3/s) for 3,599 ticks.
  The remaining 99 submitted one each. The longest close took 12.78 ms.
- First window: one buffer slot, zero discarded draws, 0.0375 ms maximum measured lock wait,
  0.2510 ms main-thread CPU per submission including the event pump. This does not isolate SDL callback cost.
- 65 events (59 motions, three key presses and three releases). No scripted baseline, clicks or p99 comparison.
  Visible first frame, ordering and SDL callback continuity still need verification.

**Real hardware, 10-second follow-up** (`SMOKE=1 SECONDS_LIMIT=10`, SDL 3.5.3 Wayland).
The requested visible-window check submitted 597 frames for 600 ticks (59.7/s), one motion event,
one slot, zero discarded draws, main CPU 0.2271 ms/submission, maximum lock wait 0.0009 ms,
close 12.93 ms. This is close to the reported output rate. It does not isolate callback CPU or
verify screen presentation. The full minute with ordered input and the baseline comparison remain open.

**Open.** The mixed-visibility average cannot establish the visible frame rate. The worker normally
waits for the compositor's frame callback, which may be withheld when covered. The short run shows no sustained deficit of the earlier magnitude. The two reported refresh rates differ by only about two frames per minute.

#### Trial 2 on real hardware, Wayland, SDL 3.5.3

With `SMOKE=1 SECONDS_LIMIT=30`, 186 window actions requested (31 six-action cycles),
1,065 submissions, 1,799 ticks, 241 events, two buffer slots, 22 discarded draws.
Main CPU 0.2601 ms/submission, maximum lock wait 0.0402 ms, close 5.77 ms.
The automatic changes prevented dragging. Manual resizing, visual correctness and the full
200 cycles remain unverified. For a minute of manual dragging run `SECONDS_LIMIT=60 ./b1/present-trial 2`
with SMOKE unset. The standard action sequence begins after 66 seconds.

**Real hardware, manual follow-up, initial trial 2 blocker, since resolved.** With automatic changes out of the way,
the operator could neither move nor resize the window. No resize cursor appeared at an edge,
and dragging did nothing. The trial requests SDL_WINDOW_RESIZABLE and already redraws on expose.
The one-pixel test border is part of the picture. No title bar. The operator confirmed ubuntu:GNOME with libdecor-0-0 and libdecor-0-plugin-1-cairo 0.2.2-1build2 installed. The package list lacks libdecor-0-dev. Check the actual SDL build for libdecor support before
attributing the failure to worker presentation or proceeding to further trials.

**Real hardware, trial 2 retest.** Following the SDL libdecor build advice, moving and resizing
worked on Ubuntu GNOME Wayland. The operator reported a nonstandard title bar. The previously
reported package list showed the Cairo plugin only. In 30 seconds with no automatic actions:
1,815 submissions, 1,798 ticks, 222 events, two slots, 91 discarded draws, 1.0179 ms main CPU
per submission, maximum lock wait 0.0465 ms, close 17.30 ms. Full trial 2 and decoration checks remain open.

**Real hardware, trial 3 observation.** With the GTK decoration plugin installed, the title bar
now has the expected Ubuntu appearance but uses the light variant. Other title bars were dark. With GTK_THEME=Yaru-dark set for the trial alone, the title bar also turned dark. Automatic theme selection remains unresolved. This concerns the decoration, not the worker's test picture.

**Real hardware, trial 2 with 100 ms worker delay**, GTK_THEME=Yaru-dark, 30 seconds.
85 submissions, 1,796 ticks, 43 events, no automated actions, two slots and 203 discarded draws.
Main CPU 69.4191 ms per submission (5.90 CPU seconds in 30 seconds), maximum measured lock
wait 0.0096 ms, close 17.27 ms. The operator reported slow resizing with simultaneous content freezes. Content caught up correctly
after the drag. Freeze duration was not measured, so the one-second threshold is unresolved.

**Real hardware, 10 s slow follow-up.** 35 submissions, 598 ticks, 84 events, zero scripted actions,
two slots, 61 discarded draws, main CPU 55.0536 ms/submission (19.3% of one core), maximum measured
lock wait 0.0217 ms, close 19.68 ms. The operator confirmed rapid manual resizing in both runs. Neither is a stationary control.
Trial 2 already checks the size generation and forces redraws on expose. Only a pixel size change,
hide/show or shutdown can invalidate a draw here. Rapid resizing is consistent with the discarded draws. See the stationary comparison below. Trial 2 remains blocked.

**Real hardware, stationary slow control.** Same 100 ms delay and Yaru-dark override, 10 s:
95 submissions, 598 ticks, one event, no scripted actions, two slots, one discarded draw,
1.6660 ms main CPU/submission, 0.0011 ms maximum measured lock wait, 86.78 ms close.
Main CPU was 1.58% of one core versus 19.27% and 19.67% during the two rapid resizes.
The stationary result is consistent with the deliberate delay. The resize-specific stalls
remain unresolved. The maximum measured lock wait alone cannot distinguish stale draws from blocked input.

#### Trial 2 follow-up: distinguish input stalls from presentation starvation

Keep the two-thread trial. Compare stationary and continuously resized windows at normal speed and
with 16, 33 and 100 ms of added worker delay. Use a monotonic wall clock for all latency measurements.

- Measure input delivery from an independently timestamped descriptor alongside keyboard and pointer input.
- Time each explicit `wl_display_read_events()` call on the application thread and worker separately.
  Both share one connection. A read can wait for another reader even when surface lock acquisition is fast.
  Keep poll sleep, surface lock acquisition and SDL event pumping separate. If tracing reads inside SDL,
  identify them as part of pump time and avoid counting them twice. Report p50, p99 and maximum by thread.
- Correlate these times with size generations, consecutive stale draws, intervals between successful commits
  and time from the final size change to the first matching commit. Check visible recovery separately.

Only if commits are starved by repeated invalidation, investigate whether the worker can reuse the last
completed image to advance the resize before expensive composition finishes. It would need a free buffer of
the **current pixel size**, valid content across the entire buffer, and a fresh generation check under the
surface lock immediately before attachment. Never attach an old-sized buffer or stretch stale content.
Preserve the three-buffer limit including compositor-held buffers, retain only the latest requested size
and scene, and keep the newest scene due. The worker alone presents. If these conditions cannot be met,
report that limitation. This investigation changes no acceptance criteria and does not authorize B2.

**Trial 2 diagnostics — headless only, no acceptance credit.** Private kiosk Weston,
pixman, SDL 3.2.10. The initial 3 s instrumentation check at 100 ms recorded 300 timer
expirations, 19 stale draws and 7 commits. The paired run below recorded 300 expirations
per case. Each pair compares stationary with synthetic generation invalidation at fixed
dimensions for 2 s followed by 1 s recovery. Times in ms, stationary / invalidated.

| Added delay | fd p99 | fd max | First commit | Commits | Longest stale streak | Final generation to commit |
|---:|---:|---:|---:|---:|---:|---:|
| 0 | 0.547 / 1.146 | 3.055 / 1.894 | 36 / 78 | 106 / 138 | 0 / 4 | 36 / 10 |
| 16 | 0.841 / 0.665 | 1.606 / 1.060 | 29 / 2030 | 82 / 28 | 0 / 78 | 29 / 46 |
| 33 | 0.208 / 1.862 | 3.269 / 3.915 | 54 / 2052 | 53 / 18 | 0 / 47 | 54 / 68 |
| 100 | 0.186 / 0.707 | 1.315 / 2.735 | 112 / 2093 | 24 / 8 | 0 / 18 | 112 / 109 |

Repeated invalidation alone can prevent commits for seconds while timer service continues.
The largest timer delays mostly overlapped application poll. No physical input, interactive
resize or visible recovery was measured.

**Trial 2 diagnostics — real hardware, unresolved.** Ubuntu 24.04, GNOME Wayland,
Intel Iris Xe RPL-P, Mesa 25.2.8, source-built SDL 3.5.3 (reported setup).
Each 12 s run delivered 1,200 timer expirations. Paired values are stationary / resize.
Times in ms. Final measures the last generation change to the first matching commit,
not when the compositor showed it.

| Worker delay | fd p99 | Pump p99 | Max commit gap | Commits | Longest stale streak | Final |
|---:|---:|---:|---:|---:|---:|---:|
| 0 | 0.184 / 6.775 | 0.088 / 7.601 | 59.6 / 47.3 | 714 / 717 | 0 / 1 | 7.1 / 1.8 |
| 16 | 0.195 / 5.950 | 0.102 / 7.351 | 76.1 / 1938.5 | 364 / 166 | 0 / 106 | 22.2 / 19.5 |
| 33 | 0.181 / 6.931 | 0.115 / 7.633 | 87.6 / 844.0 | 240 / 184 | 0 / 23 | 40.4 / 44.3 |
| 100 | 0.170 / 6.747 | 0.113 / 7.673 | 137.3 / 1949.7 | 103 / 41 | 0 / 18 | 107.0 / 122.8 |

Normal resize looked good. All delayed runs were sluggish with intact borders. Shift was
briefly held in the 33 ms resize. Resize generation counts varied (518, 461, 236, 381),
so these runs cannot rank delays reliably. Visible recovery time was not established.

- **Application delivery deteriorates even at zero added delay.** Every worst timer
  delay overlapped the event pump almost entirely at generation 2, including stationary
  cases. Isolate startup before attributing maxima to dragging. Application lock waits
  stayed below 0.04 ms during resize and explicit reads on either thread below 0.53 ms.
  The worker sometimes waited for the application lock while the pump ran. Compare
  post-startup timer deadlines with individual SDL poll calls and resize events before
  changing synchronization. SDL-internal waits remain inside pump time. No resize key
  samples and only 15–82 pointer samples per resize preclude a physical input verdict.
- **Presentation starves independently of multi-second application stalls.** The worst
  resize timer delay was under 40 ms. Repeated generation rejection explains how a worker
  can go nearly two seconds without a commit. In the trial, Worker::available clears
  free old-size slots and skips busy ones. Even an accessible prior image has the wrong
  borders after a shrink and lacks newly exposed pixels after growth. Copying it alone
  cannot produce a correct frame. The worker also cannot service a resize during its
  artificial sleep. Investigate interruptible work and a cheap current-size redraw of
  size-dependent regions from retained content only where validity can be established.
  Cancellation alone can starve too. Require the generation recheck, full pixel coverage,
  three-buffer bound and newest scene due as above. No workaround or architecture
  change adopted. B2 stays blocked.

**Hardware trace replay, same eight GNOME runs, SDL 3.5.3.** All eight full-run
timer maxima occurred within the first 431 ms. The supplemental 1–10 s window
excludes startup and the planned release period. Each row compares 900 deadlines
per condition. The last three columns refer to the longest resize interval without
a commit inside that window. Full-run results and acceptance requirements stand.

| Delay ms | Timer p99 still / resize ms | Resize max ms | Gap ms | Stale draws | Timer deliveries |
|---:|---:|---:|---:|---:|---:|
| 0 | 0.152 / 6.696 | 7.474 | 39.02 | 1 | 4 |
| 16 | 0.142 / 5.459 | 12.220 | 1938.48 | 106 | 194 |
| 33 | 0.149 / 6.512 | 20.230 | 622.91 | 17 | 62 |
| 100 | 0.137 / 6.136 | 10.117 | 1949.65 | 18 | 195 |

In each resize run the ten most delayed timers all came due inside
the SDL event drain. Each corresponding drain was followed by a generation change.
The timer was served within 34 microseconds of drain exit in all 40 cases. None of
the 40 stationary tail deadlines fell inside the drain. Of 1,399 resize drains over
2 ms ending in the window, 1,391 were followed by a generation change.

Investigate the SDL drain first for timer latency. Time each SDL_PollEvent call
including the final empty call, retaining the event type. Compare the same session
with and without client decorations as a diagnostic control. A single slow call
cannot be fixed by servicing descriptors between events. If many short calls add up,
test bounded draining with prompt descriptor service. The current trace cannot
separate SDL internals, decoration work and waits inside those calls. Moving the
worker to a subsurface would not by itself shorten the application's event drain.

For visual progress, the 16 ms gap had 114 changes and 106 rejected draws. The
100 ms gap had 100 changes and 18 rejected draws. A worker that always restarts
the entire draw on resize can repeat this indefinitely. Test a current-size redraw
of valid retained content separately from the input investigation, subject to the
constraints above. No real-hardware pass claimed. B2 remains blocked.

**Scope shared with Vulkan.** Step 6 in [the render plan](render-thread.md)
and [driver_wait](../tools/driver_wait/README.md) already cover Vulkan acquire,
present, server replies, descriptor delays and scripted resize with a 100 ms worker.
Keep those checks there. The B1 probe measures individual SDL calls during manual
resize and tests stale rejection on wl_shm. Use the same SDL evidence for both
investigations, bearing in mind that SdlHost also pumps explicitly. No change to
SdlHost, RenderWorker or the driver trial. Existing Vulkan fallback choices do
not apply to B1. Only the worker may present.

**Trial 2 call and redraw probes — headless only.** Two runs of
`resize.py --probe --headless` on private Weston 14, pixman, SDL 3.2.10. Three
seconds per case with synthetic generation changes in the first two. Each cell
shows first commit in ms and total commits. No client decorations were available
so the first pair checks recording only. The 2 s grip setup smoke run completed
38 commits. The initial 100 ms redraw smoke run completed 17.

| Delay ms and arm | Run 1 | Run 2 |
|---|---:|---:|
| 0 control | 247 / 34 | 183 / 89 |
| 0 libdecor disabled | 165 / 44 | 113 / 82 |
| 16 control | 2077 / 19 | 2048 / 16 |
| 16 redraw | 229 / 31 | 266 / 27 |
| 100 control | 2109 / 7 | 2126 / 6 |
| 100 redraw | 831 / 12 | 313 / 9 |

All twelve traces ended each drain with an empty SDL call, used at most three
buffers and committed only the current generation. The redraw arm reused the
completed counter value after rejection, repainting all pixels at the latest size.
It assumes all artificial delay represents reusable work. No old buffer is copied
or stretched. First commits advanced, but a 1315 ms gap remained in the second
100 ms redraw run. This gives no guarantee of progress or lower input latency.
Real dragging, decoration costs and pixel-size changes remain to be tested on
GNOME with [the paired probe](../tools/present/README.md). B2 remains blocked.

**Real hardware, GNOME Wayland, SDL 3.5.3, individual calls.** The 12 s
manual probes below include all six attempts. Timer p99 and drain counts cover
seconds 1–10. Gaps and generation counts cover the full run. Each trace had
1,200 timer deliveries, at most two buffers and no stale generation committed.

| Delay ms and arm | Generations | Timer p99 ms | Drains ≥2 ms | Max commit gap ms | Redraw commits |
|---|---:|---:|---:|---:|---:|
| 0 control | 528 | 7.027 | 495 | 41.49 | 0 |
| 0 bare, no resize | 1 | 0.195 | 0 | 52.74 | 0 |
| 16 control, no resize | 1 | 0.214 | 0 | 63.24 | 0 |
| 16 redraw | 587 | 7.353 | 472 | 64.10 | 297 |
| 100 control | 480 | 7.088 | 466 | 6645.98 | 0 |
| 100 redraw | 498 | 7.393 | 481 | 127.26 | 74 |

One SDL_PollEvent took at least 90% of each of the 1,914 slow drains. It
returned SDL_EVENT_WINDOW_RESIZED 1,911 times and SDL_EVENT_WINDOW_EXPOSED
three times. The returned event does not identify SDL's internal cost. Servicing
descriptors between calls cannot interrupt the long call. The bare window and
16 ms control never resized. Neither pair supports a comparison. The operator
missed the release cue at 16 ms redraw. At 100 ms both recovered visibly and
the longest stale streak fell from 63 to 2. Reusing the completed counter
substantially improved visual progress while timer delays remained. This does
not establish reusable work for arbitrary scenes or pass B1.

**Follow-up, headless only.** A 3 s scripted smoke test on kiosk Weston recorded
179 size requests and 58 commits at 16 ms with redraw enabled. The kiosk fixed
the size. Replaying the two invalid pairs through the report suppressed both
comparisons. Repeat just those pairs with the scripted option, separating
request time from SDL poll time. A scripted resize cannot replace the manual
acceptance test. B2 remains blocked.

**Real hardware, scripted follow-up, GNOME Wayland, SDL 3.5.3.** All four
windows changed size repeatedly. Each 12 s run delivered 1,200 timer expirations,
used at most two buffers and committed only current generations. Timer p99 covers
seconds 1–10. Request median covers all SDL_SetWindowSize calls. First commit is
measured from the first generation, independently of gaps between later commits.

| Delay ms and arm | Generations | Request median ms | Timer p99 ms | First commit ms | Commits in first 10 s | Total commits |
|---|---:|---:|---:|---:|---:|---:|
| 0 libdecor allowed | 597 | 6.830 | 6.887 | 0.69 | 594 | 714 |
| 0 libdecor disabled | 601 | 0.023 | 0.234 | 9.42 | 601 | 721 |
| 16 control | 600 | 6.500 | 5.125 | 10008.84 | 0 | 89 |
| 16 redraw | 600 | 6.353 | 5.896 | 21.71 | 375 | 437 |

With libdecor allowed, 29 of the 30 most delayed timer deadlines (ten per run)
fell inside SDL_SetWindowSize. The other fell inside the event drain. With libdecor
disabled all ten fell in poll. During manual drag the delay appeared in the SDL
drain instead. This implicates client decoration work on this setup. It does not
identify a particular plugin function or establish bare-window drag performance.
**Decision. Keep the system's normal decoration policy.** Treat the measured
delay as a platform limitation on this setup. A GTK versus Cairo plugin
comparison is optional upstream work, outside the B1 gate. Do not force a
plugin, suppress decorations or change threading to avoid this cost. Continue
measuring event latency with normal decorations, including the GNOME and KDE
checks in trial 3. Keep the same acceptance limits. Share the observations
with the Vulkan effort.

The 16 ms control rejected 531 consecutive draws. All 89 commits came after the
resize phase, so the 69.75 ms maximum between commits hides initial starvation.
Redraw reduced the longest stale streak to two and restored visual progress while
timer delays persisted. The counter is reusable, but arbitrary size-dependent
content may not be. No production workaround selected. B1 remains unresolved
and B2 stays blocked. No architecture or acceptance changes.

**Trial 2, interruptible redraw — headless only.** Follow-up to #345. The
worker can pause simulated size-independent work to repaint the last completed
counter at the newest dimensions, then finish the pending scene. The full
current-size paint and attachment checks remain mandatory. No fourth buffer
or application-thread presentation. The trial stops producing new scenes at
the end of the drag and checks the final scene **and** generation together.

Private kiosk Weston 14, SDL 3.2.10, two seconds of synthetic generation changes
and one to settle. The first 100 ms smoke run made 36 commits including recovery.
Each entry below is commits / distinct scene advances during changes. The first
prototype used different sleep placement. Subsequent pairs both do 2 ms pieces
before paint, with the same total simulated work. Times are noisy on this host.

| Experiment | 16 ms control | 16 ms paused | 100 ms control | 100 ms paused |
|---|---:|---:|---:|---:|
| Prototype | 19 / 19 | 19 / 17 | 6 / 6 | 16 / 3 |
| Repeated pauses | 7 / 7 | 16 / 15 | 7 / 7 | 11 / 2 |
| One pause, interim retries | 13 / 13 | 10 / 10 | 5 / 5 | 11 / 6 |
| One pause, one interim attempt | 12 / 12 | 11 / 10 | 7 / 7 | 2 / 2 |

Repeated pauses could hold back the scene for 1451 ms even as the window
received commits. The final experiment allows one interim attempt after at least
half the work, resuming even if the attempt goes stale. A completed scene
still needs a valid generation to commit. At 100 ms the final paused run
had a 1468 ms commit gap against 432 ms uninterrupted. Both interim attempts
went stale. All four final runs caught up to the final size and scene within
281 ms of the last request. The ordinary one-second smoke runs completed 30,
23 and 24 frames. A run with zero pauses says nothing
about the effect of interrupting work. No claim of bounded progress. This tests
a scheduling hypothesis in the standalone trial only.

**Real hardware, interruptible redraw, GNOME Wayland, SDL 3.5.3.** Scripted
sizes on the same Intel machine. Both arms use 2 ms pieces of simulated work.
The paused arm may interrupt once after halfway. Counts and longest gaps cover
the changing scene interval, including startup. Timer p99 covers seconds 1–10.
The last two columns measure submission after the last requested size and
scene, first matching size alone and then matching both. All times in ms.

| Delay and arm | Commits | Scene advances | Max commit gap | Max scene gap | Timer p99 | Size | Both |
|---|---:|---:|---:|---:|---:|---:|---:|
| 16 uninterrupted | 296 | 296 | 103.07 | 103.07 | 6.840 | 4.09 | 34.97 |
| 16 paused | 474 | 297 | 54.91 | 54.91 | 6.987 | 2.94 | 42.34 |
| 100 uninterrupted | 76 | 76 | 135.71 | 135.71 | 6.649 | 108.84 | 108.84 |
| 100 paused | 143 | 74 | 123.02 | 150.47 | 6.950 | 41.08 | 207.23 |

Each run delivered 1,200 timer expirations, used at most two buffers, committed
only current generations and eventually submitted the final scene. At 100 ms the paused worker submitted the previous scene at the new size
at 41 ms, finished the in-flight scene at 99 ms and submitted the newest at
207 ms. Display timing was not measured.

Keep uninterrupted redraw as the simpler reference for further B1 comparisons.
Pausing gave faster size feedback but little change in scene throughput, no
observed timer improvement and slower final scene delivery in both pairs.
One run per arm cannot establish a general latency bound. Neither arm proves
that arbitrary scene content is reusable. Keep the pause option diagnostic.
This does not pass trial 2 or unblock B2.

**4 in full: who does what in a resize.** From SDL 3.4.2's sources:

1. *Main thread, in SDL's pump, with the lock held.* The compositor's `configure` arrives. SDL sets the size at which the surface is shown (`wp_viewport.set_destination`) and acknowledges. **Both take effect with the next commit of the surface, and that is the worker's.** During a drag SDL puts both off until its own frame callback, which again only
   a commit of the worker's brings about. It then reports the window as exposed, to get one.
2. *Main thread, still with the lock.* It reads the new size in pixels and stores it, with the scale and a number that goes up by one, where the worker sees it. After releasing the lock it wakes the worker, and the application learns the size as an event. It does so after SDL's pump and not from an event watch, as SDL reports the size before it
   acknowledges.
3. *Worker.* A new size or an exposed window makes a picture *due*, also when nothing changed in the scene and while a frame callback is outstanding. Otherwise SDL and the worker wait for each other. It takes the newest size, makes a buffer for it if one of the three places is free (else it waits for a release, as above), and draws the last scene in it, until the application's commit for that size comes.
4. *Worker, with the lock held.* It compares the number of its buffer's size with the stored one. If they are equal it attaches, damages, asks for the callback and commits: this shows the buffer and applies SDL's size and acknowledgement together. If not, it attaches nothing and starts again at 3.
5. Buffers of the old size are destroyed when the compositor has released them, and take up places until then.

So SDL alone answers the compositor, the main thread alone tells the size, and the worker alone commits, with one exception: SDL commits by itself when it asks for full screen, and when it shows or hides the window. The lock keeps that out of the middle of a frame. **Before hiding** the main thread tells the worker, under the lock, to attach nothing until
the window has been configured again, since a buffer on a surface without a configuration is a protocol error. The first buffer has to wait for the first configuration too, so the worker starts when SDL has shown the window.

A Vulkan driver commits in the same way inside `vkQueuePresentKHR()`, on a worker too, so what trials 2 and 4 find is of use to step 6 of the proposal.

**If a trial fails.** First what can be worked around, with the design as it is:

| Trial | How |
|---|---|
| 2, 4: a frame of the wrong size, no `wp_viewporter` | The check in 4 already withholds buffers. If that is not enough without a viewport, the 2D renderer asks for `wp_viewporter`, which the common compositors have |
| 3: decorations late | Every report of an exposed window makes a frame, which commits them too |
| 5: no shared memory, or a slow connection | Smaller damage and a longer cadence. The worker alone waits |
| 6: the worker is slow | Less damage, one buffer fewer to bring up to date, a longer cadence |
| 7 | Our own waiting is at fault: another descriptor, or a limit to the wait |
| 8 | Fewer buffers, or a smaller limit |

**Else another way for the worker to show its frames.** Showing them on the application's thread is **not** a fallback, not even with a lower frame rate. That lowers the load on average and not the longest wait: a call that takes 8 ms holds up a MIDI event by 8 ms, however seldom it is made. The candidates, in the order to try them, each with the same trials:

| | On the worker | What it avoids | What is against it |
|---|---|---|---|
| Wayland 1 | **A subsurface of its own**, a desynchronised child of SDL's surface that covers it. SDL's surface gets one transparent or plain buffer | Two threads changing one surface, and the lock | A resize is no longer one step: parent and child can differ for a frame. Pointer input has to pass through it. SDL's surface needs a buffer of each new size, from whoever has the lock |
| Wayland 2 | **OpenGL**: an EGL context on SDL's surface, made and used by the worker, with the picture as a texture | Our own handling of buffers. The driver attaches and commits, as Vulkan's does | Needs a working OpenGL driver. The same shared surface, so it helps only where our buffers are at fault and not the lock |
| X11 | **OpenGL** in the same way, or **the Present extension** with shared-memory pixmaps, on the worker's connection | `PutImage` | As above |
| Both | **The window's thread apart from the application's**: SDL on `main()`'s thread, the application on another, by the optional start function of the proposal | Any effect of SDL's calls on the application | Changes `main()`, so it is the last resort |

If none of them passes for a window system, the work on it stops there, and the results go back for a decision, with GTK still in place. No exception to a rule is taken by default.

### What it draws

**No effect is ruled out.** What decides is what each costs, measured. What is too dear on a machine is met as everywhere: **time first**, by a longer cadence and by blurring a backdrop anew less often, while each frame that is shown looks as it should.

**It is as thin as it can be. Reuse is a requirement and not a hope.** What cellui draws on the processor already is used and not written a second time:

| | Where it comes from |
|---|---|
| Cells, wide and zoomed glyphs | `CellRasterizer`, and the sheets of glyphs that fill Vulkan's atlases too |
| Text in its proportional face | The same shaping, measuring and packing as Vulkan's |
| Pictures | `cellui::Image` and its scaling, as for the terminal's pictures |
| Scrolled and shifted planes, borders, bands | To be written: copying and blending rectangles |
| Blurred and tinted backdrops | `BackdropEmulation.cpp`: the blur and tint of the terminal's pictures, to be taken out of `term/` |
| Bloom, and tone mapping of pictures brighter than white | `HdrBloom` (`flattenHdr()`) |
| Shadows, rounded corners, blend modes | To be written; a shadow is a table of distances, as in the sketch |
| Light from the scene: ambient occlusion, subsurface scattering | Vulkan's. A plane that asks for it is drawn without |

A piece that cannot be reused as it is gets changed where it is, so that both users have it. A second version beside it needs a reason in the review.

**Two parts that do not know each other.** The *renderer* turns a composed frame into pixels in memory, and knows of no window. The two classes that *show* get a buffer of pixels, its size and the rectangles that changed, and know nothing of cells, planes or scenes. The renderer is tested without a window, and showing with a test picture: the programs of the trials
are its first tests.

Widgets need no change: what a display can do is in `DisplayInfo`, and they draw one thing and do with less where something is missing, as in a terminal.

**To build**: an estimate of 1000 to 1500 lines and their tests; if it grows well past that, something is being written twice. Reuse the device-independent text provider and sheets from [canvas replacement C2/C3](canvas-replacement.md#steps-and-trials); those steps own the shaping/coverage and atlas split, including Linux provider selection. B2 must not create another glyph implementation. For the host: `SdlHost` makes window and input without a Vulkan surface, and two small classes show a picture on Wayland and on X11, which are not in the estimate. Then the renderer, with cells, text
and pictures before effects. **To maintain**: a second renderer for the look that is not lit. New lighting is not brought to it. The gallery's pages are drawn by both in the tests, without lighting, and compared within a tolerance.

### The choice at start-up

1. A GPU with Vulkan 1.3 that can show in the window. As now, with one look at the devices (5 to 10 ms).
2. The same window with the 2D renderer. It is chosen before the window is made, as an SDL window is made for Vulkan or not.
3. No display, or none that SDL can use: `auto` takes the terminal, or the line prompt.

**A weak GPU with Vulkan 1.3 stays with Vulkan, lighting included.** The policy does not change: time is given up before looks, and a window keeps its full look at every quality level, so that a picture of the screen shows what the toolkit can do on any machine. A slow GPU makes fewer frames, and what is dear is worked out anew less often. That the 2D
renderer has no lighting is a different thing, a capability it lacks, like colours in a terminal that has none. `--ui` keeps its names. `window` is the window of the platform, by whichever of the first two works. `vulkan` insists on a GPU and fails without one, so it stays the way to find out why there is none. `auto` on Linux is then window, terminal, line.

**What the person is told.** One line on stderr, and the same in the description that a program can show (`Backend::description()`):

- *2D:* "The window is drawn by the processor, without lighting: Intel HD Graphics 4400 has Vulkan 1.2, and 1.3 is needed." Or "no GPU with a Vulkan driver was found (package `mesa-vulkan-drivers`)". The names of packages are for the distributions we know.
- *No window:* why SDL could not open one.
- *`--ui vulkan`:* the reason, and that `--ui window` does not need Vulkan, which stays true.

## 2. What the GTK window does that the SDL window does not

Composing was tried with real engines in a text field: Pinyin and Hangul in IBus on X11 (Xvfb) and on a real GNOME Shell without a screen, and before the fields set a caret, Pinyin in Fcitx 5 on X11 with a caret set by the trial program. Keys were sent by the X server and by the shell.

| | GTK today | SDL today | Then |
|---|---|---|---|
| **Input methods** (X11 and Wayland) | **None.** It uses `GtkIMContextSimple`, which knows dead keys and Compose only: Pinyin gave "nihao" on X11 and on GNOME | Every widget that takes text says where its cursor is: 你好, with the list of choices beside the field. On X11, through XIM, the locale must be a UTF-8 one | There already |
| Dead keys | Yes: "aéü" | Yes | There already |
| Text being composed, drawn in the field | No | Yes, underlined at the cursor. Keys the input method uses while composing do not reach the field | There already |
| Capitals | Yes | Yes | There already |
| **Decorations on GNOME** | Its own | Through libdecor, which looks right and like the desktop's. Without libdecor's plugin the window has **no title bar** | There already. The plugin's package becomes a recommended dependency |
| The same, in a program linked with GTK 4 | | **The window never opens.** libdecor's plugin loads GTK 3, which cannot live beside GTK 4, and waits for ever in `gtk_buildable_get_type()`. From SDL's source, a compositor that decorates windows itself does not come to this. Seen with libdecor 0.2.2; newer versions were not tried | Gone with GTK |
| **Clipboard** | Both ways, with characters beyond Latin | The same (tried on X11 with `xclip`) | There already |
| Paste of the primary selection (middle button) | No | No | Not planned. It may be added alone |
| **Files dropped from outside** | No | No. SDL reports them; cellui has no event for them | Not a loss. To be added when a program wants it |
| **HDR** | 8 bits, with bloom drawn in | HDR10 on Wayland (preview), and the same bloom | There already, better. `HdrSplit` goes, `HdrBloom` stays |
| **Pointer shapes** | All, with a closed hand for dragging | All, with the four arrows for dragging, as SDL has no closed hand | Given up, or a cursor of our own |
| Light or dark after the system's theme | Yes | Always dark, as the light look is not finished there | To be added when the light look is done |
| Size of cells at a fractional scale | Whole steps | Exact | There already |
| Frame clock, predicted time of showing | Yes | An estimate from the refresh rate | Given up. Presentation feedback of Vulkan can give it later |
| Statistics of painting (`CELLUI_WINDOW_STATS`) | Yes | The instruments of `LatencyStats` and `StageStats` | Given up |
| Native file dialogs, menus, accessibility | None used | None | |

Not tried, for want of the systems: KDE, Fcitx on Wayland, NVIDIA's driver, dragging a window between screens of different scale, anything on a real screen or GPU, and showing a frame from a worker without Vulkan.

## 3. What leaves with it

- **Code**: `src/gtk/` (about 2900 lines), `include/cellui/gtk/`, `NativeFrameGate`, `HdrSplit`, the GTK branches of `Application.cpp`, `BackendChoice.*` and the gallery (`--gtk`). `BackendKind::WINDOW` stays and means the SDL window on Linux.
- **Build**: `CELLUI_ENABLE_GTK`, `CELLUI_HAS_GTK`, the search for `gtk4`; X11 is looked for by the SDL window. A program that still sets the option builds as before, as CMake ignores a variable nobody reads.
- **Dependencies**: remove `libgtk-4-dev`, GSK and GTK-specific GLib integration. Linux text uses the single provider chosen in [C2](canvas-replacement.md#platform-providers-and-dependencies); if Pango is selected, Pango and GLib remain explicit text dependencies, otherwise they leave with GTK.
- **Tests**: `GtkWindowTests.cpp` (42), `HdrSplitTests.cpp`, a part of `FrameGateTests.cpp`, `tools/tsan_gtk.supp`. Five of the 42 are of GLib's loop. Most of the others have a counterpart for Vulkan; each is looked up before it goes, and those of the selection, Caps Lock and a form in a window move over.
- **CI**: `libgtk-4-dev` in both Linux jobs. `xvfb` and `xdotool` stay for the SDL window. **The arm64 job** tests its window with GTK alone today, on Ubuntu 24.04. It goes on testing a window: it builds a pinned release of SDL3 into a directory of its own, kept in its cache, and so tests the way described below as well.
- **Documentation**: `.claude/rules/gtk.md` and passages in five other rule files, `README.md`, `CLAUDE.md`, `docs/backends.md`, `docs/adaptation.md`, and remarks in several plans.
- **Stays**: `tools/pacing/vte_host.py`, a terminal for tests, which uses GTK 3 by itself.

**A window on Ubuntu 24.04 stays supported.** SDL3 is packaged from 25.04 on, but that a distribution lacks a package is no limit of the platform. The person installs a release of SDL3 anywhere, and cellui finds it there (`-DSDL3_DIR=` or `CMAKE_PREFIX_PATH`). `docs/` says how, with the version that is tested and SDL's own list of packages it needs. cellui
still does not build SDL3 itself. This works now: all trials in this document and the window's tests were run on Ubuntu 24.04 with SDL 3.4.2 built so.

**The 2D window builds without Vulkan.** `CMakeLists.txt` looks for SDL3 only inside the part for Vulkan, and `SdlHost` lies in `src/vulkan/` and is compiled into `cellui_vulkan`. Both come out: SDL is looked for by itself, the host moves to a directory of its own (`src/sdl/`), and Vulkan is an addition to it. Without Vulkan's headers and `glslang` there is then a window with the 2D
renderer, and without SDL3 no window. One CI job builds and tests just that.

## 4. The order

Each step leaves cellui and the programs that use it building and passing.

| # | Step | Needs |
|---|---|---|
| B1 | **The trials of showing a frame from a worker**, before anything else of B. Small programs that need nothing of cellui, so they can be made at any time | |
| B2 | **The 2D renderer**: reuse the C2/C3 text provider and sheets; SDL apart from Vulkan in the build and in the sources; the window without a Vulkan surface; cells, text, pictures; then blur, bloom, shadows and corners, each measured. `--ui window` and `auto` as above, the messages. While GTK is still built, it stays the second choice until the 2D renderer draws cells, text and pictures, and then opens only if that does not | B1; C2/C3 for glyph work only |
| D | **Programs stop asking for GTK**: each sets `CELLUI_ENABLE_GTK=OFF`, drops its own GTK code and packages, and says what its window needs | B2 |
| E | **cellui deletes it**: code, option, tests, CI, documentation. The arm64 job has SDL3 since B2 | D, and **step 9 of the proposal done**: the 2D backend on its render worker, with that step's acceptance tests passed on real hardware. That the trials of B1 passed is not enough |

**Among the proposal's steps.** B1 and B2's host/presentation work can proceed beside the render-thread steps. B2's glyph work waits for C2/C3 in the canvas-replacement plan; reuse the existing TextMeasure contract and the new provider/sheets. This does not change B1 or E's hardware acceptance gates. Until step 6 it draws and shows on the application's thread like the others, with the same code: what shows a frame belongs to whichever thread draws. Its worker is the one of step 6, with memory in place of a swapchain, and comes after it. **E waits for that**, step 9 of the proposal with its acceptance tests: until the 2D window is known to hold up nobody, as the small programs alone do not show, the GTK window stays as what opens without Vulkan. Except final canvas deletion, the other rendering work need not wait for E: the GTK backend is a backend without a worker, runs on one thread, and gets no work beyond compiling. Step 6 needs none of A to E.

## What becomes simpler in the render thread's design

- **Rule 2 has no exception.** Win32 was the other backend planned with input and drawing on one thread. Alone, it is not worth an exception: its window gets a thread for messages, and drawing goes to a worker as everywhere.
- **`TextMeasure`** is a font, a cell size and application-owned measuring resources. The worker owns its own font resources and sheets. Both use the same platform text provider and immutable configuration/generation; no second Linux text system or device dependency. See [canvas replacement](canvas-replacement.md#text-one-contract-one-provider-per-platform). B2 consumes this work rather than duplicating it.
- **One event loop on Linux**, on descriptors. Integrating GLib's main context goes, and so does the rule for programs that use GLib themselves.
- **One frame gate for windows**, `FrameGate`. A native clock with its ticks that run on for a while goes, so an idle worker simply sleeps.
- **The step for the last windows** is Win32's alone.

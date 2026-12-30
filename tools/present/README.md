# Worker presentation trials (B1)

Use SDL 3.4.2, Wayland client, Xlib and Xext development packages. No GTK linkage.
From the repository root, build only the trials (or enable CELLUI_PRESENT_TRIALS in a regular build).

```sh
cmake -S tools/present -B b1 -DCMAKE_BUILD_TYPE=Release && cmake --build b1
p=./b1/present-trial
export SDL_VIDEO_DRIVER=wayland   # x11 for 5 and the X half of 6–8
```

Record SDL, compositor, GPU/driver, refresh, scale, stdout and a high-speed screen capture.
Keep WAYLAND_DEBUG=1 stderr for any failure. Repeat timings without tracing. Use a disposable
session for the unlocked control and stalls. Stop at a failure and consult the table in
[the plan](../../plans/gtk-removal.md). No automated result constitutes acceptance.

### Next hardware run — trial 1

Use the Intel Iris Xe GNOME Wayland session first. Keep the system's normal
decorations. No plugin comparison is required. Repeat Wayland coverage on
KDE, a wlroots compositor and Weston. Use a dedicated test seat with Python
evdev and access to /dev/uinput. Virtual keyboard, click and motion events go
to the seat. The focus check can detect a change only after SDL reports it.
Keep other applications closed, and do not run the desktop trial as root.

```sh
python3 tools/present/input.py --pair ./b1/present-trial
```

Start high-speed capture before the first prompt. For each of the two one-minute
runs, focus the window and centre the pointer within five seconds, then leave
the window fully visible and the input devices alone. The driver sends 1,000
events over about 40 seconds. The baseline maps one static picture. The active
run also opens 99 more windows. Keep the final ten-second window visible for
a separate callback trace. The script compares event order and p99 (increase
at most 2 ms), counts completed opens and reports main-surface callback replies.
The worker requests one per frame. Extra replies indicate another stream.
Review continuity in the trace and check first appearance, frame order and
all four edges in the capture. Send comparison.txt from the printed directory
and observations, with refresh, scale, compositor, GPU and driver. Keep the
raw logs locally for diagnosis. The script cannot verify visible presentation.

### Remaining hardware checks

- 5 (X11). Use the same input setup. Keep the two p99 reports for comparison
  and follow the resize procedure below in the same runs.

```sh
export SDL_VIDEO_DRIVER=x11
BASELINE=1 python3 tools/present/input.py baseline.log "$p" 5
python3 tools/present/input.py active.log "$p" 5
```

- 2, 3 and 5. Use SDL_VIDEO_DRIVER=wayland for 2 and 3. Drag edges and corners for the first minute (for 5, after the input
  sequence), then watch 200 cycles of maximize, fullscreen and hide, each with its inverse.
  Check actions=1200. Change output scale through 1, 1.25, 1.5, 2 and cross outputs.
  No missing edge or stretch for over one refresh, no one-second freeze. For 3 check
  the new title at 63 seconds with no content change, buttons, and decoration alignment.
  Repeat 1 and 2 on GNOME with libdecor and KDE with server decorations.
  For 5 cover and expose, test depth 24/30 with compositing, plain and no WM, an X server
  started with -extension MIT-SHM, and SSH X forwarding (PLAIN=1). Check depth and shm in stdout.

```sh
export SDL_VIDEO_DRIVER=wayland
"$p" 2
SLOW=1 "$p" 2
cmake -S tools/present -B b1-ts -DCMAKE_CXX_FLAGS="-g -O1 -fsanitize=thread" && cmake --build b1-ts
./b1-ts/present-trial 2
"$p" 3
```

- 4. Drag throughout. Compare the size at attach with the last acknowledged size in the
  trace. The unlocked run deliberately widens the check-to-attach race. For hardware
  without viewporter use a compositor with that global disabled or a private SDL build
  omitting the wp_viewporter registry binding. The private Weston relay hides it for smoke tests.

```sh
WAYLAND_DEBUG=1 "$p" 4 2>locked.log
UNLOCKED=1 WAYLAND_DEBUG=1 "$p" 4 2>unlocked.log
NO_VIEWPORT=1 python3 tools/present/weston.py "$p" 4
```

- 6. Confirm actual pixel dimensions on an output large enough, scale 1. Run each
  with GPU acceleration and software only, also with every core busy. Compare median
  and p99 with a quarter refresh interval. Check max lock wait ≤0.5 ms. pump_ms includes
  all SDL event processing, so compare to BASELINE=1 and profile SDL callbacks separately
  if over 0.1 ms. The texture control submits draws without swapping and excludes presentation.

```sh
"$p" 6
QUARTER=1 "$p" 6
BASELINE=1 "$p" 6
./b1/texture-control
```

- 7. Leave idle, let it minimise at 62 s. Cover completely at 122 s, switch workspaces at
  182 s, return at 242 s. It hides, resizes, shows and closes hidden. Check sleep in a
  scheduler trace, no idle frames, newest scene within two refreshes, prompt close.
- 8. The private Weston relay holds replies for ten seconds. Repeat on a separate test
  desktop with a second session ready to resume the server. Stop only that dedicated
  compositor or X server about 2.95 s after startup for 10 s, then resume it. Repeat X
  with PLAIN=1. Check 1,000 application-side sizes, peak slots ≤3, bounded RSS and
  only the final scene on recovery. The last synthetic size equals the real window.

```sh
"$p" 7
python3 tools/present/weston.py "$p" 8
/usr/bin/time -v "$p" 8
```

For smoke runs only, SMOKE=1 shortens a case and starts its actions immediately.

### Trial 2 latency diagnostics (Wayland)

After building, run `GTK_THEME=Yaru-dark python3 tools/present/resize.py ./b1/present-trial`
on the affected GNOME session. Keep the window visible. Each pair lasts 12 seconds per run.
In the second run repeatedly drag a corner, then release at 10 seconds and watch the borders
and counters recover. If the terminal bell is muted, use a clock. Send `comparison.txt`
from the printed directory and keep the eight logs. No keyboard codes are recorded.
For a private kiosk Weston instrumentation check add `--headless`. That mode invalidates
generations for two seconds without changing pixel dimensions, then allows a second for recovery.

Each trace row records thread, operation, monotonic end ns, elapsed ns and generation
(worker snapshot or latest application generation). The report pairs each delay with its own
stationary control. Positive deltas mean longer waits. A timerfd measures service lateness
against every absolute 10 ms deadline, including missed periods. Its extra wakeups are present
in both conditions. Check the worst deadline against overlapping spans on each thread.
Overlap alone cannot establish cause. Poll includes intentional sleep. Pump includes the SDL
event drain and any internal Wayland reads. Only explicit reads appear separately.
Key and pointer age starts at SDL's timestamp, which can miss upstream delays. A compositor
grab may leave no samples. Missing input is inconclusive. Commit times measure submission,
not display. A long first commit or gap with a stale streak indicates lost presentation
opportunities. Check fd and input tails independently before attributing a freeze to rendering.

To reanalyse existing hardware logs without another run, use
`python3 tools/present/resize.py --analyze resize-XXXXXXXX` with the printed directory.
This compares seconds 1–10, excluding startup and the planned release period.
It counts deadlines at or above each run's p99 by the application operation active
at expiry. Unclassified deadlines can occur outside measured spans. The longest
commit-free interval is clipped to the same window. These supplemental statistics
leave the full-run report and acceptance checks unchanged.

### Isolating slow SDL calls and testing redraw after a stale frame

On GNOME Wayland, build as above and run
`GTK_THEME=Yaru-dark python3 tools/present/resize.py --probe ./b1/present-trial`.
Use the same motion each time. Start about 20 pixels **inside** the lower right
corner, drag back and forth for ten seconds and release for two. The inner 64×64
logical pixels form a resize grip in every hardware probe, including the window
without a title bar. Report if the bare window still has decorations or the
control lacks them. Return the printed archive. It contains timings, event types,
the comparison and your observations, without key codes or pointer coordinates.

- The first pair allows then disables libdecor with no added delay. Record every
  SDL_PollEvent including the terminal false return. A call row gives monotonic
  end ns, duration ns, generation and returned SDL event type (0 for empty).
  A type identifies what came out, not what SDL spent the time doing. Call times
  are inside pump time. The report counts drains lasting at least 2 ms and how
  often one call consumed at least 90% of a slow drain in seconds 1–10. These are
  diagnostic filters only.
- Each remaining pair keeps decorations enabled. Compare normal stale rejection
  with a redraw at 16 and 100 ms. The latter models the delay as reusable work.
  After rejection it retains only the completed scene counter and paints the
  whole current-size buffer again, including borders and dimensions. Repeated
  invalidation can still starve paint. It does not shorten a sleep in progress.
  This is a feasibility experiment for separable work, not an acceptance run.
- Add `--headless` for the private Weston smoke test. Both arms use synthetic
  invalidation. The kiosk cannot validate dragging, decoration cost or growth.

If an undecorated window cannot be dragged, run
`GTK_THEME=Yaru-dark python3 tools/present/resize.py --scripted ./b1/present-trial`.
Leave all four windows alone. Each requests a changing size for ten seconds
and then holds still for two. Return the printed archive. The 0 ms pair varies
libdecor and the 16 ms pair varies redraw. The report times SDL_SetWindowSize
separately as app.request. Programmatic requests can exercise a different SDL
path from a compositor drag. Compare only within these pairs.

### Trial 2 — can resize progress coexist with scene progress?

From the repository root, after building the trials, run
`GTK_THEME=Yaru-dark python3 tools/present/resize.py --progress ./b1/present-trial`.
Use the same GNOME Wayland session. Keep the four windows visible in turn and
leave them alone. Return the printed archive. Watch whether the frame count
on the left keeps changing while the scene count on the right freezes.
Both counters should settle after the ten seconds of resizing. The two seconds
at the end check that the latest scene and size actually arrive together.

At each of 16 and 100 ms, both runs model the same size-independent work in
2 ms sleeps before painting. The first finishes the work uninterrupted. The
second checks for a newer size between sleeps after at least half the work
is done. Once a completed scene exists, the worker may pause once per new
scene to repaint the completed one at the new size and then resume. A rejected interim repaint
also resumes that work. A completed scene can still need repeated repaints.
Neither arm skips the full current-size paint or the locked generation check.
This assumes resumable work and tests no production layout or rendering code.

The report counts commits and distinct scene advances separately. Longest gaps
include the interval before the first commit and the tail to the last scene
request. Catch-up ends at the first commit matching both final values.
`--progress --headless` uses synthetic changes of generation for two seconds
on kiosk Weston followed by one second to settle. It cannot establish a pass.

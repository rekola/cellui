# Adaptive displays and slow links

An interface on a local GPU window and one over a slow terminal session
have different limits. cellui reports presentation cadence and visual
quality independently through `Backend::linkStatus()` and
`app->renderingBudget()`.

## Graphical cadence

A graphical display's refresh rate is a fractional number, if known.
The reference is the reported rate for modes at or above 45 Hz; lower
rates are doubled until the reference reaches that range. The autonomous
target is the physical refresh divided by a whole number of refresh
periods. The requested reference divisor rounds **up** to the next
multiple of the harmonic normalization factor. For example, on a
30 Hz display with a 60 Hz reference, requesting divisor 3 gives
effective divisor 4, not a 1.5-refresh interval. This avoids alternating
short and long animation intervals. There are no named cadence tiers.

| Refresh (Hz) | Reference (Hz) | Requested divisor | Effective divisor | Physical swap interval | Target (updates/s) |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 59.997 | 59.997 | 1 | 1 | 1 | 59.997 |
| 30 | 60 | 1 | 2 | 1 | 30 |
| 30 | 60 | 3 | 4 | 2 | 15 |
| 25 | 50 | 4 | 4 | 2 | 12.5 |
| 120 | 120 | 2 | 2 | 2 | 60 |
| 240 | 240 | 4 | 4 | 4 | 60 |
| 144 | 144 | 3 | 3 | 3 | 48 |

A divisor does not reduce visual features. Use
`app.setCadencePin(4)` for a quarter-reference target or
`app.setCadencePin(std::nullopt)` for automatic policy.
`parseCadenceDivisor()` accepts `auto`, `1/N` or a positive integer N;
old absolute-rate menu options should be explicitly migrated, not passed
as divisor strings. Divisors are limited to the largest representable
power of two to ensure rounding cannot overflow. The budget reports the
physical swap interval separately from the preserved requested divisor.

The native backends schedule autonomous frames using the physical swap
interval, independently of explicit requests:

| Backend | Refresh information | Scheduling |
| --- | --- | --- |
| GTK | Monitor millihertz, or frame-clock estimate | Selects whole GDK frame-clock opportunities; skips unused ticks without drawing |
| Win32 | Active DisplayConfig rational mode rate | Fractional monotonic deadlines; Direct2D retains synchronized presentation |
| Vulkan/SDL | Current display mode, rational rate where available | FIFO presentation; optional `VK_GOOGLE_display_timing` feedback and earliest-presentation bounds; fractional monotonic deadlines otherwise |

The scheduler coalesces pending requests. Keyboard, mouse and other
explicit requests bypass the cadence skips, but never bypass physical
presentation backpressure. Spacing resumes from the urgent frame. Missed
opportunities do not trigger catch-up bursts. Entering a new mode resets
the scheduling phase. When no frame is requested no autonomous drawing
takes place.

GDK's clock describes opportunities supplied by the window compositor,
not necessarily direct scanout. The Direct2D and Vulkan timer-only paths
are estimated schedules, not guarantees about which physical vblank
actually displays a frame. Even native timing cannot guarantee an on-time
presentation under load or on a variable-refresh display. When a
graphical mode is unknown, the fallback autonomous interval is about
16.667 ms, with no claimed refresh, reference or effective divisor.
Automatic cadence uses independently measured frame cost, described below.
Physical-display timing validation remains necessary for all native hosts.

## Transport pacing

A terminal has no graphical refresh, reference or cadence divisor.
`FramePacer` remains responsible for bandwidth, acknowledgements,
round-trip delay, outstanding bytes and delivery deadlines. There is no
fixed display-derived producer interval. A producer may request updates
more slowly according to its own useful update interval.

## Quality budget

Quality profiles are independent of cadence. Terminal bandwidth thresholds
and the conservative no-fence fallback continue to select a profile.
Graphical hosts start at full visual quality and adapt only with independent
resource evidence. An unavailable measurement is not a slow display.

Graphical quality preserves picture resolution, HDR, colour, text,
antialiasing, shadows, bloom and backdrop blur. The budget limits when
optional work is recomputed, not its spatial appearance. The default
temporal recommendations are:

| Quality | Backdrop | Decorative updates | Chart updates | Scroll easing | Optional live previews |
| --- | --- | --- | --- | --- | --- |
| `FULL` | Live | Normal | Normal | Enabled | Continuous |
| `ECONOMY` | Cached full blur | At least 33 ms apart | Normal | Enabled | Continuous |
| `REDUCED` | Cached full blur | At least 50 ms apart | At least 40 ms apart | Enabled | Continuous |
| `LOW` | Cached full blur | At least 100 ms apart | At least 80 ms apart | Snap | Hover only |
| `MINIMAL` | Cached full blur | At least 100 ms apart | At least 80 ms apart | Snap | Paused |

These are optional producer intervals, not a monitor-derived update rate
or a requirement to redraw unchanged content. Essential updates are exempt.
Backdrop caching must invalidate on geometry, scale, style or output
configuration changes; the native cache implementation is separate.
Applications should explicitly identify paused or stale monitoring content.

Constrained terminal encoders retain their existing bandwidth-driven
picture-colour and backdrop fallbacks internally. Their interactive
recommendations still request reduced motion from REDUCED, disable
optional pointer previews from REDUCED and simplify pointer shapes from
LOW. Graphical hosts never degrade picture quality or the spatial
backdrop mode. Basic hover detection and tooltips are capabilities, not
optional previews; do not disable them because of quality or cadence.
Essential information, keyboard access and explicit interaction remain
available.

`app.setQualityPin(QualityLevel::REDUCED)` selects a profile;
`std::nullopt` returns to automatic. `parseQualityLevel()` accepts
`auto`, `full`, `economy`, `reduced`, `low` and `minimal`.

## Automatic resource adaptation

Only actual prepared frames supply evidence. The UI preparation measurement
covers the frame hook, widget rendering and composition. It stops before
backend submission, so skips, idle time, vblank and present waits are not
charged to rendering. It is elapsed service time, not pure CPU time.
GTK adds the matching snapshot-building time; neither its frame-clock rate
nor the entire GSK paint phase is used as resource evidence. Vulkan also
reads scene GPU execution timestamps where supported, from its existing
completed offscreen submission, without another wait. Swapchain acquisition,
output conversion and display presentation are outside the query. Win32
currently measures application preparation and frame handoff only, not the
Direct2D paint or EndDraw wait. GPU and UI measurements are separate; the
controller uses the larger tail cost rather than summing overlapping work.

The initial service objective is 20 ms per prepared frame, with a 70% work
utilization ceiling. A bounded rolling p90 estimate determines a sustainable
minimum autonomous interval, rounded **up** to whole physical refresh
periods. The default hysteresis is two seconds of sustained pressure and
15 seconds of recovery evidence with a 1.5x margin. Excess cadence is
reduced before evaluating quality on fresh samples. Quality uses separate,
progressively stronger service-cost boundaries: defaults of 20, 30, 50 and 80 ms to enter
ECONOMY, REDUCED, LOW and MINIMAL. They are the configured service
objective multiplied by 1, 1.5, 2.5 and 4 respectively, not FPS thresholds.
A sustained cost of 25 ms can enter ECONOMY and 33 ms can enter REDUCED,
but neither can progress to hover-only or paused previews. Evaluate
fresh evidence after every change, advance only one tier at a time, and
apply the recovery margin to the relevant boundary. Remember measured
optional stage costs separately at each tier, for five minutes by default.
Before restoring a tier, add the remembered costs of the producers that
would become more active to the current p90 service time, separately for
UI and GPU. A full update cost is charged conservatively, even if a
producer is still occasionally active at the lower tier. Recover only
when each predicted resource fits below the relevant boundary divided
by the recovery margin. An unmeasured or stale stage permits a trial,
provided known costs already fit; verify the result on actual work.
Failed restorations back off per boundary for 30, 60, 120, 240, 480,
then 600 seconds (plus the normal 15-second recovery evidence window),
until successful recovery or a context change. Resize, display change,
and view replacement discard this history; cadence changes do not.
Long gaps reset continuous evidence, and no dummy frames are produced
to recover. User pins override their respective policy
independently. The status shows a cost-limited cadence and separately
reports observed preparation and scene GPU p90 times when available.

Optional stage timers capture exclusive active elapsed time during
demanded-frame preparation, independently of CPU diagnostic logging.
GTK also captures live backdrop rebuilds and the upload and bloom
rebuilds of explicitly tagged optional images in the matching snapshot.
The application can tag optional chart/preview slots and time optional
UI-only producer work; essential meters are not optional. Applications
with persistent widget roots call `Application::invalidateRenderingCostHistory()`
when switching views. Missing timings are not zero. Resource evidence
remains partial: no per-feature Vulkan GPU query, asynchronous GSK scene
execution, Direct2D paint, worker cost, or input processing outside
frame preparation is inferred from elapsed frame periods. Terminal
transport pacing and quality are unchanged.

## Reduced motion

Standard scrolling controls, selectors and spinners move directly to
their target state when the quality budget calls for reduced motion
(LOW and MINIMAL graphically; REDUCED and below on constrained terminals).
Selection, scroll targets and commands are unchanged.

Applications can also request reduced motion independently of quality
and cadence:

```cpp
app->styles().reduced_motion = true;
app->stylesChanged();
```

Custom widgets can read `styles.reducedMotion()` to honor either the
user preference or the quality budget.

## Application producers

Ask for frames according to the purpose of the update:

```cpp
app->requestAutonomousFrame();  // Animation, meters, scopes, previews.
app->requestFrame();            // Essential state change or explicit interaction.
```

A frame is shown only if what is drawn for it changes something. The backend selects the next suitable opportunity. Input already requests
an explicit frame; widgets invalidating themselves during a frame and
the application palette animation request autonomous continuations.
`app->frameRequester()` is the coalesced, thread-safe autonomous
requester (useful for image slots and other optional worker-produced
content). Use the UI poster for essential changes from a worker.

A producer with its own update cost or useful rate may also throttle its
work independently of the backend, without quantizing the display clock:

```cpp
const auto budget = app->renderingBudget();
const auto chart_interval = std::max<CadenceBudget::Duration>(preferred_interval, budget.quality.chart_update_interval);
const auto mode = budget.quality.optional_previews;
if (requested || (mode != PreviewMode::PAUSED &&
                  (mode != PreviewMode::HOVER_ONLY || hovered) &&
                  budget.cadence.autonomousFrameDue(elapsed, chart_interval))) {
    // Update from current state at full spatial quality.
}
```

Here `requested` is an essential update; `elapsed` is time since the last
update, `hovered` indicates an optional preview under the pointer, and
`preferred_interval` is the application's own useful minimum interval.
Use `decorative_update_interval` similarly for nonessential animation
sampling. Do not pause essential meters or musical/control processing.
Keep aggregation of readings independent of their display rate. These
recommendations do not replace backend pacing. No-screen backends have
no autonomous presentation budget.

Use the link-status callback for changes to either policy. Applications
previously using the combined `LinkClass` API must migrate their quality
and cadence settings independently. See [terminals.md](terminals.md)
for terminal configuration and image-protocol support.

## Measuring latency

Set `CELLUI_LATENCY_STATS=<file>`, and a program built on `Application` appends these to the file when it ends, each with its
count, median, 99th percentile and maximum in microseconds:

| Line | From | To |
| --- | --- | --- |
| `input` | an input event is read | its handling begins |
| `action` | the same | the program calls `InputLatency::mark()`, where the event took effect |
| `frame_wait` | a frame is asked for at once | it begins |
| `frame_step` | it begins | the application has drawn |
| `render` | the application has drawn | the backend has taken the frame |

An event's wait in the system's queue, before it was read, is not included. A terminal's bytes may still be queued when `render`
ends. `LatencyStats` gives the same figures to the program itself.

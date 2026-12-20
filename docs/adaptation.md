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
`backend.setCadencePin(4)` for a quarter-reference target or
`backend.setCadencePin(std::nullopt)` for automatic policy.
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

| Quality | Reduced motion | Optional hover previews | Pointer shapes | Picture quality | Backdrop with pictures |
| --- | --- | --- | --- | --- | --- |
| `FULL` | No | Yes | Yes | Full | Live |
| `ECONOMY` | No | Yes | Yes | Full | Static |
| `REDUCED` | Yes | No | Yes | Reduced | Static |
| `LOW` | Yes | No | No | Low | Cell blur |
| `MINIMAL` | Yes | No | No | Low | Dim only |

Without pictures, economy uses live cell blur and low uses static cell
blur. The terminal backend applies picture and backdrop choices.
Basic hover detection and tooltips are capabilities, not optional
previews; do not disable them because of quality or cadence.
Essential information, keyboard access and explicit interaction remain
available.

`backend.setQualityPin(QualityLevel::REDUCED)` selects a profile;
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
reduced before evaluating quality on fresh samples. Sustained slow work
relative to the independent service objective can reduce quality one level
at a time; spare headroom trials the next higher level, rolling back and
backing off after a failed trial. Long gaps reset evidence, and no dummy
frames are produced to recover. User pins override their respective policy
independently. The status shows a cost-limited cadence and separately
reports observed preparation and scene GPU p90 times when available.

This first policy has partial resource evidence: it does not yet measure
input processing outside frame preparation, GPU work outside the Vulkan
scene, or application-declared useful autonomous demand. Native backdrop
and picture reductions beyond the shared widget/application policies are
also follow-up work. Terminal transport pacing and quality are unchanged.

## Reduced motion

Standard scrolling controls, selectors and spinners move directly to
their target state when the quality budget calls for reduced motion.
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

The backend selects the next suitable opportunity. Input already requests
an explicit frame; widgets invalidating themselves during a frame and
the application palette animation request autonomous continuations.
`app->frameRequester()` is the coalesced, thread-safe autonomous
requester (useful for image slots and other optional worker-produced
content). Use the UI poster for essential changes from a worker.

A producer with its own update cost or useful rate may also throttle its
work independently of the backend, without quantizing the display clock:

```cpp
const auto budget = app->renderingBudget();
if (requested || budget.cadence.autonomousFrameDue(elapsed, preferred_interval)) {
    // Update from current state.
}
const auto picture_quality = budget.quality.picture_quality;
```

Here `requested` is an explicit update; `elapsed` is time since the last
update and `preferred_interval` is the application's own useful minimum
interval (e.g. 1/60 s for meters even on a 240 Hz display). The quality
recommendations are separate, and the budget does not replace backend
pacing. No-screen backends have no autonomous presentation budget.

Use the link-status callback for changes to either policy. Applications
previously using the combined `LinkClass` API must migrate their quality
and cadence settings independently. See [terminals.md](terminals.md)
for terminal configuration and image-protocol support.

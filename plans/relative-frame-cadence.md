# Relative frame cadence and independent rendering quality

## Goal

Separate three things: the display's presentation opportunities, the
cadence selected for autonomous updates, and the rendering quality
affordable on the display path. Cadence is relative to the monitor;
quality is relative to the resources and responsiveness needed to serve
the application. Neither an unneeded vblank nor a slow monitor is
evidence that visual features must be disabled.

## Original implementation (before this plan)

- `LinkClass` in `include/cellui/LinkStatus.h` has FULL, HZ_30, HZ_15,
  HZ_5 and HZ_1. `src/LinkStatus.cpp` uses absolute FPS thresholds of
  50, 25, 12 and 4. The window classifier divides by
  `min(refresh_hz, 60)` and scales back to 60. Consequently 30 fps on a
  30 Hz monitor and 60 fps on a 144 Hz monitor are both FULL.
  `tests/LinkStatusTests.cpp` explicitly tests these behaviours.
- `include/cellui/RenderingBudget.h` maps each class to an integer
  autonomous FPS and to visual recommendations. `Backend::renderingBudget()`
  receives only the class and picture capability. A change to the class
  therefore changes both motion cadence and features.
- GTK obtains fractional monitor Hz in `Window::Impl::monitorHz()` from
  GDK's millihertz value, with a frame-clock period fallback in
  `noteTick()`. `FrameRateMeter` measures intervals following drawn
  frames, which include vblank waiting; it cannot tell whether a 30 Hz
  display takes 2 ms or 30 ms to render a frame. GTK also has paint-phase
  timing in `watchPaint()` and `FrameStats`.
- Win32 uses a fixed 16 ms `FrameGate`. Vulkan has a zero-interval gate
  and an SDL FIFO swapchain; its link monitor accepts pins but does not
  measure native refresh. Its 16 ms retry delay is not a vblank clock.
  Vulkan already has timing-query infrastructure in `Device.cpp`.
- The terminal `FramePacer` measures bandwidth, RTT and outstanding
  output. Its minimum interval and no-fence fallback are transport
  constraints, not remote monitor measurements.

## Relative cadence

Represent graphical cadence as a positive integer divisor, not an enum.
The divisor is relative to the reference cadence B; 1 means every reference
opportunity, 2 means 1/2, 3 means 1/3, and so on. There is no fixed list
of allowed divisors or named cadence tiers. Use a single unsigned integral
type; reject zero and values above its largest representable power of
two, so upward harmonic rounding cannot overflow. The user-facing syntax is
`auto` or `1/N` (including `1/1`); the CLI can accept a plain positive
integer meaning a divisor. Do not silently interpret legacy absolute-Hz
pins as divisors. Migrate the old combined setting explicitly, separating
quality from cadence. A pin limits autonomous cadence, not quality or
input-driven updates, and is not a promise of delivered frames.

For a graphical display, keep the following quantities separate:

1. Reported refresh R, preserving fractional precision, or unknown.
2. Reference cadence B.
3. Requested reference divisor D and effective reference divisor E.
4. Physical swap interval N: a positive integer number of actual refresh
   periods between autonomous presentations.
5. Autonomous target R/N = B/E, subject to resource and demand limits.

Ordinary and high-refresh modes use their reported rate as B. Lower
refresh modes use an exact harmonic: double the rate until it enters
the ordinary refresh range (approved lower boundary 45 Hz). This is
reference-selection policy, not a quality threshold. For the reported
30 Hz case B is 60 and divisor 2 is the smallest possible divisor.

| Refresh R | Reference B | Minimum divisor | Fastest target | Next slower target |
| ---: | ---: | --- | ---: | ---: |
| 59.997 | 59.997 | 1 | 59.997 | 29.9985 |
| 50 | 50 | 1 | 50 | 25 |
| 119.88 | 119.88 | 1 | 119.88 | 59.94 |
| 144 | 144 | 1 | 144 | 72 |
| 240 | 240 | 1 | 240 | 120 |
| 30 | 60 | 2 | 30 | 15 |
| 25 | 50 | 2 | 25 | 12.5 |
| 29.97 | 59.94 | 2 | 29.97 | 14.985 |

A 120 Hz display at divisor 2 and a 240 Hz display at divisor 4 can both
present at 60 fps and retain full quality. A 25 Hz display with a fast
renderer can also retain full quality at its physical ceiling. No
cadence determines whether hover, scopes, effects or antialiasing are
allowed.

**Always select a whole physical swap interval.** Define the harmonic
normalization factor H = B/R (an integer power of two), then:

- N = ceil(D/H), with a minimum of 1.
- E = H × N.
- Autonomous target = R/N = B/E.

A request is an upper bound on update frequency, so round the divisor
up, never down. Keep the requested divisor for future mode changes;
report the effective divisor and physical swap interval separately.
For example:

| Physical refresh | Reference | Requested divisor | Effective divisor | Physical interval | Target |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 30 | 60 | 1 | 2 | 1 | 30 |
| 30 | 60 | 3 | 4 | 2 | 15 |
| 25 | 50 | 5 | 6 | 3 | 8.333… |
| 12.5 | 50 | 5 | 8 | 2 | 6.25 |
| 144 | 144 | 3 | 3 | 3 | 48 |
| 240 | 240 | 4 | 4 | 4 | 60 |

Never alternate between different numbers of physical vblanks to
approximate an incompatible requested rate; the idle animation must
have a uniform presentation rhythm. For unusual low modes continue
doubling while the normalization factor remains representable;
invalid/nonfinite rates and an unrepresentable factor are unknown.
For graphical displays with no refresh information use a configurable
scheduling interval (default 1/60 s), without claiming a known refresh,
target rate, effective divisor or physical swap interval. Preserve a
requested pin until the mode becomes known.

**Terminal pacing is not display cadence.** The terminal's remote or
local monitor refresh is irrelevant to the byte stream. Do not query or
guess it, assign a nominal reference, normalize it, or select a vblank
divisor. Pace autonomous output directly from safe sustainable bandwidth,
encoded update cost, outstanding bytes, acknowledgement/RTT credit and
the pacer's configured minimum/fallback interval. A user/application can
request a slower update interval independently. A throughput estimate can
be exposed when useful, but it is not a refresh rate. Cadence pins apply
only to graphical displays; keep legacy terminal quality selection and
transport throttling separately configurable. No-screen platforms have
no autonomous presentation work.

**Approved reference convention:** 45 Hz lower boundary, time-based
unknown-refresh fallback at 1/60 s. A rate alone cannot identify a unique
harmonic reference; reliable platform mode-family information can replace
the heuristic if available.

## Source of refresh and presentation timing

Query the current display for the window, not the primary monitor, EDID
maximum, or a measurement of how fast the application draws. Keep the
reported configuration, actual presentation observations and render
service cost separate.

- GTK: use `gdk_monitor_get_refresh_rate()` in millihertz; the GDK
  frame-clock refresh period is a fallback estimate. Refresh the value
  when entering another monitor or on a mode change.
- SDL3/Vulkan: get the window's display and its current mode through
  `SDL_GetCurrentDisplayMode()`. Prefer a valid
  `refresh_rate_numerator / refresh_rate_denominator`; use the supplied
  floating-point rate only when the rational value is unavailable.
- Win32: query the active paths with `QueryDisplayConfig()`, matching
  the window's monitor, and use the rational refresh from the relevant
  path/mode. Distinguish target signal timing from the desktop/compositor
  pacing where they differ. Do not lose fractional precision by using
  an integer-only mode label.
- macOS: use the same contract through the available host; any future
  native host supplies its mode and native timing.
- Terminal: no mode or reference at all. The monitor refresh is irrelevant;
  use the transport pacer.

A reported rate is a configured mode, not an exact measurement of every
vblank. Variable-refresh-rate displays can have changing intervals.
Use native clock or presentation feedback to pace when available; do
not chase each observed interval by changing the nominal reference or
quality. If reliable native timings are unavailable, label deadline
scheduling as estimated. `FrameRateMeter` remains useful for delivery
diagnostics and cadence misses, not for estimating spare GPU/CPU capacity.
Keep an explicit unknown/estimated state, not a fabricated precise value.

Platform API references for implementation:
[GDK refresh rate](https://docs.gtk.org/gdk4/property.Monitor.refresh-rate.html),
[SDL3 display mode](https://wiki.libsdl.org/SDL3/SDL_DisplayMode),
[SDL3 current mode](https://wiki.libsdl.org/SDL3/SDL_GetCurrentDisplayMode),
[Win32 display paths](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-querydisplayconfig),
[Win32 target timing](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-displayconfig_path_target_info).

## Independent quality budget

### Design principle: preserve spatial fidelity, adapt temporal fidelity

A graphical backend must preserve the application's intended spatial
appearance at every automatic quality level: layout, typography, colour
and HDR range, picture resolution, antialiasing, shadows, bloom and
backdrop blur. A lower budget changes **when** expensive optional content
is recomputed, not **how** it looks when drawn. This keeps applications
recognizable on slower machines and screenshots representative of the
intended visual quality. It is not a license to render essential state
late or conceal that a monitoring instrument has stopped updating.

Use the least perceptible temporal reduction that meaningfully relieves
the measured bottleneck, in this default order:

1. **Backdrop refresh first.** Cache the full-quality blurred backdrop;
   then reduce its refresh frequency or freeze it beneath a dialog or
   menu. Preserve the blur, tint and geometry. Changes of backdrop
   geometry, scale, style or output configuration invalidate the cache;
   current controls, focus, and newly exposed content must remain correct.
2. Reduce the sampling frequency of decorative animations and effects.
3. Reduce the painting frequency of scopes and charts, coalescing the
   latest data, without reducing their spatial resolution or bloom.
4. Reduce or disable scroll easing and transitions. Essential navigation
   must still apply immediately; the final position and look are unchanged.
5. Under severe sustained resource pressure, run optional live scopes
   only while hovered, then pause them. Identify paused/stale monitoring
   content clearly; never present it as live. Basic pointer interaction
   and tooltips still work.

Keep static, fully rendered content until a new full-quality update is
needed. Reuse cached effects rather than repeatedly calculating the same
pixels. Throttle expensive producers independently of presentation and
avoid submitting unchanged frames merely to satisfy a cadence. In GTK,
cache the bloom with its picture and geometry. In Vulkan, a frame-wide
bloom can still run when only unrelated content changes; measure and
avoid redundant work where composition permits correct reuse. Do not
assume that skipping a scope repaint also skips the global bloom pass.

Use separate named quality tiers (`QualityLevel`): FULL, ECONOMY,
REDUCED, LOW, MINIMAL. These are temporal profiles, independent of the
native display rate, selected divisor, or observed presentation FPS.
The following table defines the intended cumulative graphical policy;
producer frequencies and cache refresh intervals are tunable, not
monitor-derived. Applications choose their own useful update frequencies.

| Quality | Graphical temporal recommendations |
| --- | --- |
| FULL | Live backdrop; normal animation and continuous monitoring |
| ECONOMY | Throttle or freeze full-quality backdrops first; reduce decorative animation updates as needed; all scopes stay live |
| REDUCED | Retain cached backdrops; slow decorative work and scope/chart paints (e.g. synth's 40 ms interval); all scopes stay live |
| LOW | Snap scrolling/transitions when needed; optional scopes hover-only under severe pressure |
| MINIMAL | Essential updates; pause nonessential live previews; retain spatial fidelity and explicit paused status |

Scrolling, editing, command execution, keyboard access, activation,
essential state, accessibility actions and basic hover hit testing must
remain available at every tier. Meters must continue to represent current
levels and retain peaks and clipping information between updates. Audio
analysis, control and musical timing must not depend on presentation.
Respect an explicit reduced-motion preference separately from quality.

Physical backend and display capabilities remain independent: an SDR
monitor cannot display HDR; a terminal without pictures cannot draw
pixel images. For constrained terminal transport, prefer lowering update
frequency and caching first, but the terminal backend may reduce image
colour count, choose cell-based representations or simplify effects as
necessary for the actual byte/credit/latency constraints. Terminal-only
fallbacks stay inside the terminal backend; they are not graphical
quality levels or application choices. No-screen command behavior is
unchanged.

### What to measure

Measure the service needed to prepare and deliver actual work, excluding
deliberate pacing, idle time and normal presentation wait. Distinguish
CPU, GPU and transport bottlenecks where the backend can observe them.

- CPU: elapsed/active time in application frame preparation, composition,
  encoding, recording and drawing; UI work/queue delay and time until
  an input produces an essential frame ready to present. Include costly
  UI work outside the frame callback where instrumented. Do not treat
  sleeping until the next eligible vblank as CPU work.
- GPU: asynchronous timestamp queries around rendering, plus genuine
  GPU-completion/backlog pressure. Distinguish GPU execution from waiting
  for a swapchain image, FIFO presentation or the next monitor refresh.
  Do not sum overlapping CPU and GPU stages as if they were serial.
- GTK: start with frame-handler/composition/snapshot timings and the
  existing paint instrumentation. A paint-phase wall time is only a
  proxy if it contains blocking or driver waits; label it accordingly.
  Do not invent GPU timings the toolkit cannot expose.
- Terminal: safely sustainable delivered bytes/sec, encoded byte cost,
  outstanding output, queue age, RTT and measured acknowledgement
  behaviour. Reserve capacity for keys and essential replies. Lack of
  cursor reports limits confidence and pacing; it is not proof of a
  particular monitor rate. Absolute RTT alone is not rendering cost;
  excess queue delay or credit starvation is evidence of pressure.

Collect bounded rolling samples of active work, including tail cost
and sustained utilization rather than only an average frame time.
A missing metric is unknown, not overloaded or infinitely fast. Start
graphical hosts at full quality when supported; maintain a conservative
terminal fallback for unknown transport if needed. Let actual evidence
change the recommendation. Quiet windows and intentionally skipped
frames produce no adverse quality samples.

### Estimating headroom without refresh

Use a configurable independent service objective, not a percentage of
one vblank. The objective describes a responsive UI and sustainable
optional work. For a first implementation, propose:

- An input-to-frame-ready processing/queue budget (initial target 20 ms,
  excluding unavoidable display wait and remote propagation).
- A sustainable UI-work utilization ceiling (initial target 70% of the
  relevant execution resource; keep headroom for input and other work).
- Application's normal useful autonomous demand, when known, expressed
  as a preferred update interval/workload rather than its monitor rate.
  It is a preference, not a guaranteed frame rate. With no declared
  demand, use measured pressure and processing delay, and regulate
  optional cadence before reducing quality.

These are tunable latency/load policy starting points to validate with
real workloads; they are not display rates or new FPS classes. The 20 ms
input-service objective and utilization reserve are not universal
thresholds for every quality reduction. Moderate load capable of useful
30–50 updates/sec must not by itself cause hover-only or paused scopes.
Treat 30–50 as a workload example, not measured-FPS classification.
Use progressively stronger, sustained resource/latency evidence for
more disruptive temporal reductions. Do not repeatedly step through
every quality level merely because the same mild service overrun persists.
A backend need not implement every metric before using the independent
ones it has.

For a representative active profile with cost C_cpu and C_gpu seconds
per update and encoded cost S bytes per update, a normal demanded
workload of D updates/sec consumes approximately C_cpu * D and
C_gpu * D of the respective resources, and S * D bytes/sec of transport.
Account for other measured UI work, resource overlap and burst costs
separately. Compare to the utilization/transport allowances and
processing-latency target. For example, synth may prefer up to 60 updates/s for scopes and meters,
30–60 for playback position, and 4 for background statistics. These are
independent producer preferences, not quality profiles. Direct interaction
can use native presentation opportunities. Static content updates on demand.
D, if supplied, is independent of the monitor;
do not substitute R or B for it. Never generate dummy frames to test D.
When only actual busy/queue data is available, mark capacity estimates
as partial and use sustained pressure rather than speculative costs.

For example, a representative full-quality frame taking 5 ms of UI
work and 4 ms of GPU execution has ample headroom for an application
that wants 60 useful updates/sec (30% CPU work, 24% GPU work, before
other load). The quality decision is the same at 25, 60, 120 and 240 Hz.
At 240 Hz the same CPU cost would consume 120% of a UI thread if every
vblank were used: reduce cadence first, not fidelity. At 25 Hz some
requested updates cannot be presented; the monitor ceiling is not
resource pressure. Conversely, expensive individual frames delaying
input can warrant quality reduction even on a 25 Hz display.

Initially retain terminal bandwidth thresholds as calibrated
**quality-profile** thresholds (rename to quality tier names, not
cadence names). They are empirical costs of the representative terminal
workload with a transport reserve, not vblank rates. Do not rescale them
to a nominal display rate. As measurement improves, compare
observed encoded bytes, optional-work demand and queue/credit
behaviour to safe sustained capacity. Retain the pacer's hard limits;
do not infer quality from its selected cadence or lack of vblank.

### Two cooperating controllers

- Graphical cadence: choose the fastest useful divisor supported by the
  mode and estimated sustainable work at the current quality. Clamp to
  hardware limits, respect application/user cadence preferences,
  and preserve input priority. Use measured active costs where possible,
  and missed presentation opportunities only when there was demand.
  Preserve hysteresis; for recovery, do not require evidence of a rate
  above the fastest physically possible cadence. Terminal pacing uses
  byte/credit/queue deadlines directly, not this divisor controller.
- Quality: stay at FULL whenever the service objective is met. If
  expensive autonomous rendering fills a resource at high cadence,
  reduce excessive autonomous demand first (down to a useful cadence
  where feasible). Under sustained measured pressure, apply the temporal
  reductions in the order above: start with full-quality cached backdrops
  and move to more disruptive producer limits only when the less disruptive
  measures do not adequately relieve pressure. Use per-tier thresholds and
  hysteresis; evaluate fresh evidence after each change. Recover gradually
  when headroom returns. Severe tiers require correspondingly severe
  resource or essential-service pressure, not repeated crossing of the
  same mild threshold. Do not classify a physical rate cap, a deliberate
  cadence pin, or missing vblanks alone as low quality. A user can
  independently request lower quality.
- Avoid feedback loops. Track the reason for a cadence limitation (hardware, application/user
preference, resource pressure) independently of the divisor; a deliberate
limit is not evidence that higher fidelity would fit a heavier workload.
First let cadence settle after a change, then
  evaluate quality with fresh evidence; a change in quality changes the
  estimated cost of frames and can justify cadence recovery. Retain
  per-profile estimates where available. Cheap reduced-quality frames do
  not prove full quality is affordable: after sustained spare headroom,
  trial one higher quality level using demanded frames, roll it back if
  pressure returns, and back off the next trial. Do not force idle
  frames to recover. Reuse configurable hysteresis (currently 2 s down,
  15 s up, 1.5x recovery margin) as a starting point, not a requirement
  to reproduce old FPS classifications.

If an application has no autonomous-demand preference or a backend
has insufficient timing evidence, prefer the simpler initial policy:
cadence adapts to supported timing, quality adapts only to measured
resource/latency/transport evidence. No inference from cadence to
quality, even during migration.

## API boundary

Keep cadence and quality separately typed even if they are returned in
one budget snapshot. The following illustrates a minimal shape, not
required final spelling:

```cpp
using CadenceDivisor = unsigned; // positive; 1 = fastest reference cadence

enum class QualityLevel { FULL, ECONOMY, REDUCED, LOW, MINIMAL };

struct CadenceBudget {
    std::optional<CadenceDivisor> effective_divisor; // only for a known graphical reference
    std::optional<CadenceDivisor> physical_swap_interval; // number of actual refresh periods
    std::optional<double> autonomous_hz; // known target; absent for unknown/transport/no-screen
    using Duration = std::chrono::steady_clock::duration;
    // unknown graphical uses a fallback; transport/no-screen have no fixed interval
    std::optional<Duration> autonomousInterval() const;
};

struct QualityBudget {
    QualityLevel level;
    bool reduced_motion;
    // Optional previews only; basic hover is a display capability.
    bool hover_previews;
    bool pointer_shapes;
    PictureQuality picture_quality;
    BackdropMode backdrop_mode;
};

struct RenderingBudget {
    CadenceBudget cadence;
    QualityBudget quality;
};
```

LinkStatus (or a small associated timing/status type) reports typed
refresh/cadence provenance, reference, effective/requested cadence and
quality availability/pin separately; reference and cadence are absent
for terminals, and terminal target estimates are optional. The backend's
status is the source of truth, not a string or independently maintained
copy of refresh.
Optional measured headroom can be in diagnostics rather than public
application API. Keep application access through `renderingBudget()`;
do not require applications to implement the controllers or parse
backend descriptions. Quality-only helpers take QualityLevel and
capabilities, never Cadence. A single status notification can carry
changes to either policy. Report fractional rates separately from
labels; do not make measurement noise generate a callback on each frame.

A mode change updates cadence immediately, even when its divisor is
unchanged. Reset timing samples/phase from the old presentation clock.
Preserve quality unless there is new resource evidence (e.g. a
resolution change changes render cost). Cadence and quality pins are
independent; pinning divisor 1 at 30 Hz rounds to divisor 2, and divisor 3 rounds to divisor 4. A
quality pin cannot override unsupported capabilities or hard
transport limits. User-facing menus should distinguish cadence from
quality; omit graphical cadence controls on terminals and expose transport
settings where useful. Migrate existing combined link settings explicitly.

## Scheduling

- For autonomous work on a known graphical display, select every Nth
  physical presentation opportunity. Use native frame-clock/presentation
  feedback rather than a free-running millisecond timer wherever
  available. GTK can select ticks without requesting a repaint on the
  intervening ticks. Animate from the predicted presentation timestamp
  and render in time for the selected opportunity; do not generate or
  submit autonomous frames solely to discard them.
- Prefer backend-native interval or target presentation functionality
  where supported (EGL swap interval on an EGL host, DXGI Present interval
  1–4 if a swap-chain-based Win32 host is introduced, Vulkan
  VK_EXT_present_timing or VK_GOOGLE_display_timing when supported).
  Use the **physical** interval N, not the reference divisor E.
  Validate support and retain a software tick/deadline fallback.
  Direct2D's current HWND target has no arbitrary swap interval; SDL's
  OpenGL/renderer swap interval APIs do not control the Vulkan swapchain.
- Input and explicit essential state changes can force an extra frame
  at the next available physical presentation opportunity, irrespective
  of the autonomous skip phase. They do not disable vblank synchronization
  or bypass hard GPU/transport backpressure. Do not queue autonomous
  presents so far ahead, or select a global blocking swap interval, that
  a newly arrived input frame has to wait N refreshes. Coalesce pending
  autonomous work into an urgent frame; restart the autonomous spacing
  from that frame's presentation opportunity. A single input event
  should not trigger catch-up frames. Once input stops, autonomous
  presents are again exactly N refresh periods apart when work is ready.
- With native timing, skip whole physical opportunities; if a deadline is
  missed, present at the next eligible opportunity, then resume spacing
  from it. Avoid cumulative timer-rounding drift, double presents and
  catch-up bursts. Reset phase on mode changes, resume and idle; no dummy
  animation ticks when there is no demand. On variable-refresh displays,
  use reported mode as reference, follow available native timing rather
  than assuming fixed absolute vblank times, and label estimated timing.
- Without native timing, use a fractional monotonic deadline anchored
  to observed presentation timing where possible, rather than rounding
  each interval to milliseconds. Win32 can initially use the reported
  physical period times N in its gate. Vulkan must not treat queue
  submission as proof of presentation; retain FIFO backpressure and
  separate retry policy from timing.
- Retain the terminal pacer's actual byte, RTT, credit and queue
  deadlines. Report an update-rate estimate only where useful and
  supported by transport measurements. Do not impose a display-derived
  cadence cap or fake vblank. Optional producer interval limits throttle
  autonomous work, not key presses or delivery of pending terminal output.
- Provide a shared autonomous request path (e.g.
  `Application::requestAutonomousFrame()`) for optional updates,
  including worker-produced images. `requestFrame()` remains explicit/
  input-driven; coalesce both into actual presentation without bypassing
  physical backpressure. Do not tick continuously for a static UI.
  A duration-based helper is useful for independent non-vblank
  producers; it is not the native presentation scheduler.

## Implementation steps

The shared divisor/quality API and the native scheduling pass are implemented
in the current PR. This includes the shared autonomous request path, GTK
clock-opportunity selection, Win32 rational mode reporting and fractional
deadlines, and SDL/Vulkan rational mode reporting plus optional
`VK_GOOGLE_display_timing` presentation feedback. The latter is conditional
on device support; Win32's existing Direct2D target and Vulkan without
feedback have estimated scheduling, not hardware-phase guarantees. Keep
the physical synchronization and transport backpressure in place.

The native scheduling pass includes deterministic clock tests; native
backend CI and real fractional/high-refresh/multiple-display hardware
must validate the integration. The first resource-aware policy uses bounded
per-frame preparation and optional Vulkan scene GPU timings, independent
service and utilization objectives, whole physical cadence limits, and
hysteretic quality transitions with recovery trials. GTK matches actual
snapshot work to submitted frames; Win32 preparation excludes Direct2D
EndDraw. Neither a low cadence pin nor a slow physical refresh selects a
reduced visual profile. Consumers synth and stocks migrated to the separate
cadence and quality API. Remaining work includes fuller native renderer,
input-service and worker cost evidence, useful autonomous demand,
temporal-first backend and producer adaptation, and hardware validation.

The shared temporal-first policy now separates graphical recommendations
from terminal encoding/backdrop fallbacks. Its tunable entry boundaries
are 1, 1.5, 2.5 and 4 times the service objective (20, 30, 50 and 80 ms
by default); recovery uses the boundary being restored with the existing
margin, fresh evidence, and remembered optional-stage update cost. Moderate load remains at ECONOMY or REDUCED.
The budget recommends full-quality cached backdrops from ECONOMY,
decorative and chart update intervals independent of cadence, scroll
snapping from LOW, and optional preview activity continuous, hover-only
or paused. These are policy recommendations, not an implementation of
the native backdrop cache or the application's producer scheduling.

Coordination: native renderer work consumes `backdrop_mode` (LIVE or
STATIC only for graphical budgets) and must measure cache reuse and
invalidate full-quality cached effects correctly. Producers consume
`decorative_update_interval`, `chart_update_interval` and
`optional_previews` from the budget, combining them only with useful
demand and independent presentation timing. Keep essential meters live
and the user motion preference separate. Tests that expect graphical
scroll snapping must select LOW instead of REDUCED. Native spatial
conformance and real-hardware timing remain follow-ups.

### Follow-up proposal: continuous producer recommendations (not implemented)

Instead of fixed decorative/chart intervals, and the live/static backdrop
choice in ordinary pressure, allocate each optional producer a fraction
of an independent active-service budget. For producer i, let c_i be its
measured p90 cost in milliseconds per update and let b_i be its share in
milliseconds per second. Recommend an interval of at least
1000 * c_i / b_i milliseconds, also respecting the producer's useful
minimum interval and a stable, smoothed allocation. Estimate UI and GPU
separately and take the longer required interval, without adding
overlapping resource costs. Missing or stale measurements retain the
existing recommendation until sampled on real demand. Avoid changing
all allocations at once; reserve essential work and distribute remaining
budget in the temporal priority order. Backdrop refresh, decoration,
scopes/charts and scroll-easing samples can all vary continuously; optional
live preview sampling can too before a discrete hover-only or pause
decision. Snap scrolling and pause remain last-resort discontinuities.
This is a producer recommendation, not a physical present interval:
the native cadence gate still uses integer refresh opportunities, urgent
input bypasses optional throttles, and spatial fidelity never changes.
Never throttle musical control, audio processing or essential meter
peak/clipping retention. Validate savings and XRUNs on hardware before
replacing the tiers.

Each step should build, preserve line-mode commands, and have tests.

1. **Split the policy/API.** `include/cellui/LinkStatus.h`,
   `src/LinkStatus.cpp`, `include/cellui/RenderingBudget.h`,
   `include/cellui/Backend.h`, terminal image/backdrop helpers,
   `tests/LinkStatusTests.cpp`, `tests/ApplicationTests.cpp` and
   `tools/pacing_probe.cpp`. Introduce relative cadence and independent
   quality profiles, fractional target and unknown graphical fallback;
   make graphical reference/cadence inapplicable to terminals. Provide independent
   quality and graphical divisor pins, no legacy enum; initially report graphical
   mode/fallback without automatic cadence/quality classification until
   resource-aware scheduling is implemented. Migrate
   all visual policy call sites to quality; retain terminal calibrated
   thresholds as independent quality evidence. Never introduce a
   cadence-to-quality adapter. For uninstrumented graphical backends
   use supported full quality and mark measurements unavailable.
   Document cadence/quality controls in `docs/adaptation.md` and
   relevant internal notes in `CLAUDE.md`.
2. **Native cadence and GTK.** Query actual mode at creation/change,
   add typed cadence and notifications, normalize low modes and resolve
   requested/automatic cadence to whole physical intervals. Modify `src/gtk/Window.cpp`,
   `include/cellui/gtk/Window.h`, status/budget files and GTK/link
   tests. Keep frame-clock meter for cadence; add independent
   application/paint/snapshot cost instrumentation. Test service
   objectives against injected observations before auto quality
   changes; verify uncertain timing signals do not cause degradation.
3. **Shared pacing and quality controller.** Add autonomous request
   path and phase-aware tests (`FrameGate.h`, `Application.h/.cpp`,
   `Backend.h`, requester/image-slot paths and GTK frame clock).
   Add a small shared hysteretic policy accepting resource evidence,
   with separately tested cadence and quality transitions, recovery
   trials and fake clocks. Adapt `term/TerminalSession.cpp`/
   `FramePacer` without replacing transport credit/backpressure.
   Prefer existing measured bandwidth/queue data over speculative
   estimates; no terminal cadence thresholds, only transport pacing and
   independent profile thresholds. No-screen
   commands remain independent of adaptive drawing.
4. **Other graphical hosts.** `src/win32/Window.cpp`,
   `src/vulkan/Host.h`, `src/vulkan/SdlHost.cpp`,
   `src/vulkan/Backend.h/.cpp` and tests: source mode rates and handle
   monitor/mode changes; instrument active work (reuse Vulkan timing
   infrastructure) independently of vblank and present waits. If a
   metric is unavailable do not synthesize pressure from display FPS.
   Hardware validation of actual presentation; macOS uses the same
   contract through available hosts.
5. **Application migration.** Update synth's `src/ui/PerformanceProfile.h`,
   `InteractiveUI.cpp`, `src/main.cpp`, menu/help, tests and cellui
   dependency. Use cadence only for when optional work is scheduled.
   Scope continuous/slower/hover-only/paused, meter ballistics and
   page-scroll fallback depend on the independent quality budget and user
   motion preferences, not the cadence divisor. Preserve graphical meter
   representation; terminal representation belongs to the backend alone.
   Keep meters readable and retain peaks between updates. Feature-specific
   useful update needs may guide cadence preferences or independent cost policy. Use shared
   autonomous scheduling for audio/scene redraws; never block the
   audio thread. Verify screen and line-mode operation. Search stocks
   for the renamed API and rebuild it on the new dependency.

6. **Temporal-first adaptation.** Revise the graphical recommendations in
   `include/cellui/RenderingBudget.h` and the independent thresholds in
   `LinkStatus.cpp`. Keep terminal encoding and backdrop policy separate.
   Prioritize full-quality backdrop cache reuse and refresh limits in the
   graphical backends; instrument cache hits/misses, blur and bloom work
   rather than infer their cost from presented FPS. Apply the producer
   priority order to application animations, charts and scopes. Coordinate
   with the cadence and application agents; preserve the physical swap cap
   and independent motion preference.

## Acceptance tests

- Exact/fractional rates in the table; arbitrary divisors including 3, 5, 7, 8 and 13; zero and overflow rejected; also 120 and 240 Hz, invalid,
  unknown and unusual low modes. 30 Hz is physically capped at divisor 2.
  240 / 4 and 120 / 2 both target 60. No pin can exceed hardware or
  its requested rate. Non-harmonic requests round up: 30 Hz / reference
  60 / requested divisor 3 uses divisor 4, every second physical
  vblank, 15 updates/s; never alternate one/two vblanks. Test requested
  pin preservation across mode changes, and overflow boundaries.
- Independent policy matrix: hold CPU/GPU/transport evidence and normal
  workload objective constant across 25, 30, 50, 59.997, 120 and 240 Hz
  and every cadence pin; quality is unchanged. With ample resources
  all have full features, including 240 / 4 and 30 / 2.
  Hold cadence fixed and inject slow costly frames or transport
  congestion; quality can reduce without a divisor change.
- Rendering takes 2 ms vs 30 ms, both on a 30 Hz clock: resource
  observations distinguish them; vblank waiting, skipped ticks,
  deliberately pinned low cadence, idle and unknown GPU data cannot
  alone depress quality. High-refresh excess autonomous demand lowers
  cadence before fidelity; expensive input processing or slow transport
  can reduce quality regardless of monitor rate. Verify quality
  recovery trials, rollback, hysteresis and no forced idle work.
- Preserve equal spatial fidelity for the same graphical content and
  output configuration across quality levels (images, text, bloom,
  shadows, blur, colour). Test that a frozen full-quality backdrop reuses
  its blur, refreshes on geometry/style/output changes, and does not
  obstruct interaction. Verify that moderate sustained active work uses
  backdrop/producer throttling without deactivating visible scopes; only
  severe measured overload permits hover-only or paused monitoring.
  Test that repeated mild overruns do not cascade through the tiers.
  Confirm peak/clipping retention, explicit paused status, and recovery
  without dummy frames. Measure actual saved blur/bloom work as well as
  paint frequency; terminal fallbacks must not leak into graphical paths.
- Simulated time over thousands of native ticks at 59.997, 50, 119.88,
  240, 30 and 25 Hz; autonomous presents select exactly every Nth
  physical refresh when work is ready, including fractional rates.
  Verify no alternating skip pattern, no drift, missed ticks, variable
  intervals, resume and no catch-up bursts. Inject mouse clicks and
  keyboard input on normally skipped ticks: force the next available
  presentation without tearing or waiting on a cadence skip, coalesce
  work and resume spacing N ticks from the urgent frame. Verify cadence
  recovery on 30 Hz; test native API unsupported fallback.
- Live monitor/mode changes including 59.997 to 120 with unchanged
  divisor 1, 240 / 4 to 60 / 1, and 60 to 30 while divisor 1 is pinned.
  Cadence updates promptly; no spurious quality drop or stale samples.
  Changing resolution may generate new cost evidence.
- Backend conformance using injected mode/clock/resource data; hardware
  validation where CI lacks multiple displays. Terminal tests preserve
  bandwidth/RTT measurement and fallback/input pacing without a display
  reference, cadence divisor or artificial nominal refresh. Vary transport
  credit and byte cost and verify output deadlines directly. No-screen
  tests still run.
- Synth tests verify identical feature policy for equivalent quality
  at 25/30 Hz or high-refresh fractional cadences, independent quality
  pins at fixed cadence, continuous/hover-only/paused scopes, and
  interval peak retention in meters.

## Hardware and audio validation follow-up

- Use a native window and repeat the same animated workload at 25/30,
  fractional 59.997/119.88, 120 and 240 Hz where the hardware supports it.
  Record reported physical mode, requested/effective divisors, interval,
  preparation and scene GPU p90, quality transitions and actual presentation
  feedback (where available). Do not report the timer-only path as scanout.
- At a pinned full-quality setting, request several compatible and
  incompatible divisors. Confirm uniform whole-period spacing, no catch-up
  burst, an extra input-driven frame on a skipped opportunity, and resumed
  spacing. Move between monitors or change display modes while animating;
  ensure the user pin and quality survive the change.
- Compare auto, full and reduced quality at the *same* pinned cadence and
  fixed audio configuration in synth. Repeat the same song, playback duration,
  viewport and interactions after warm-up; include a no-screen control.
  Count playback/capture XRUNs and callback deadline misses separately, record
  UI/visualization thread CPU time and p90 preparation cost. The UI statistics
  file and audio XRUN diagnostics are useful starting points. Test enough
  runs to distinguish a reproducible change from incidental system load.
- When bumping synth to a newer cellui revision, migrate its SurfacePlane
  API, pin full quality and disable reduced motion in smooth-scroll tests.
  Custom widgets must read the effective StyleProvider reducedMotion()
  preference before deleting synth's manual quality combination. Keep
  interval meter peaks/clipping and musical control timing independent of
  presentation, including keyboard and Launchpad input.

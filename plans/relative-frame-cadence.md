# Frame cadence follow-ups

See [adaptation](../docs/adaptation.md) for the current policy. Measure renderer, input and worker costs separately. Check cache invalidation and spatial fidelity across native backends. Preserve meter peaks, clipping and musical timing at every tier.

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

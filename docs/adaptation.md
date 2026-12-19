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

GTK reports the current monitor rate or a frame-clock estimate. When a
graphical mode is unknown, the fallback producer interval is about
16.667 ms, with no claimed refresh, reference or effective divisor.
Win32 and Vulkan currently report unknown refresh. This is the first
stage of [the relative cadence plan](../plans/relative-frame-cadence.md):
the budget provides producer targets; native-clock enforcement and
resource-aware automatic adaptation are follow-up work. Explicit frame
requests continue through the existing backend frame gates. In the
native scheduler, autonomous frames will land every Nth physical
refresh; urgent input will force the next available presentation and
resume the autonomous spacing from that frame. Use native presentation
timing where supported, never a global blocking interval that delays
input; keep vblank synchronization and physical backpressure.

## Transport pacing

A terminal has no graphical refresh, reference or cadence divisor.
`FramePacer` remains responsible for bandwidth, acknowledgements,
round-trip delay, outstanding bytes and delivery deadlines. There is no
fixed display-derived producer interval. A producer may request updates
more slowly according to its own useful update interval.

## Quality budget

Quality profiles are independent of cadence. Terminal bandwidth thresholds
and the conservative no-fence fallback continue to select a profile.
Graphical hosts have full visual quality by default until independent
resource instrumentation is available.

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

## Application producers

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

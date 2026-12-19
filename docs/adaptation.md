# Adaptive displays and slow links

An interface on a local GPU window and one over a slow terminal session should not have to send the same amount of visual data. cellui measures **what the display path can sustain** and exposes a performance class to the application.

## Link capacity

The terminal backend includes a `FramePacer` with bandwidth and round-trip measurements. Window-side measurements can classify the rate of frames the display can sustain. `LinkMonitor` exposes `LinkStatus`, including a human-readable backend description, availability, and a class:

| Class | Intended capacity |
| --- | --- |
| `FULL` | High-rate rendering |
| `HZ_30` | Around 30 updates/sec |
| `HZ_15` | Around 15 updates/sec |
| `HZ_5` | Around 5 updates/sec |
| `HZ_1` | Around 1 update/sec |

The classifier moves down after sustained poorer readings and recovers more slowly to prevent oscillation. Users can pin a class for testing or preference. The terminal implementation also supports avoiding redundant cell transfers and reusing uploaded pictures.

These classes **report capacity**; they do not themselves disable application functionality.

## Rendering budget

`app->renderingBudget()` gives applications a common visual policy, derived from the current link class (including a user pin):

| Class | Autonomous updates/sec | Reduced motion | Hover | Pointer shapes | Picture quality | Backdrop with pictures |
| --- | ---: | --- | --- | --- | --- | --- |
| `FULL` | 60 | No | Yes | Yes | Full | Live |
| `HZ_30` | 30 | No | Yes | Yes | Full | Static |
| `HZ_15` | 15 | Yes | No | Yes | Reduced | Static |
| `HZ_5` | 5 | Yes | No | No | Low | Cell blur |
| `HZ_1` | 1 | Yes | No | No | Low | Dim only |

Without pictures, the backdrop remains live at 30 Hz and uses static cell blur at 5 Hz. The terminal backend applies the picture and backdrop choices automatically.

Applications can use the budget for custom visual producers such as meters and charts. In a frame handler:

```cpp
const auto budget = app->renderingBudget();
if (requested || budget.autonomousFrameDue(elapsed)) {
    // Update the display from the current state.
}
```

Here `requested` is an input-driven or otherwise explicit update, and `elapsed` is the time since the last update. A producer can pass a longer interval to `autonomousFrameDue` when idle. Combine the reduced-motion recommendation with the user's preference, and use `Backend::setPointerDetail` to apply the hover and pointer-shape recommendations. The budget does not replace backend frame pacing.

## Responding to link changes

Applications can respond to the `LinkStatus` callback by reducing update frequency and optional visual effects while preserving keyboard access and essential information.

For terminal configuration and image-protocol support, see [terminals.md](terminals.md).

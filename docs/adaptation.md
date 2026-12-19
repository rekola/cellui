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

## Responding to link changes

Applications can respond to the `LinkStatus` callback by reducing update frequency and optional visual effects while preserving keyboard access and essential information.

Applications can also disable easing independently of display capabilities:

```cpp
app->styles().reduced_motion = true;
app->stylesChanged();
```

Standard scrolling controls and spinners move directly to their target state. Selection, scroll targets and commands are unchanged. The application can combine a user's reduced-motion preference with the measured link class.

For terminal configuration and image-protocol support, see [terminals.md](terminals.md).

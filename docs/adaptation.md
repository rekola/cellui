# Adaptive displays and slow links

An interface on a local GPU window and one over a slow terminal session should not have to send the same amount of visual data. cellui measures **what the display path can sustain** and exposes a performance class to the application.

## Already implemented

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

## What is not yet automatic

The README previously mixed the implemented link status with a proposed quality policy. Automatic suspension of scopes, animations, hover effects, smooth scrolling or live backdrop blur; reducing image quality by class; and application-wide quality profiles require additional application/toolkit integration. Do not promise that cellui universally performs these actions today.

An application can already respond to the `LinkStatus` callback. When designing that response, preserve keyboard access and essential information first; reduce update frequency and cosmetic effects before removing interaction.

## Potential design: capabilities plus a quality budget

Instead of each application interpreting five classes independently, cellui could publish a small `PresentationBudget`: target frame rate, picture bytes/sec, animation permission, backdrop quality, latency estimate and user overrides. Components declare optional rendering costs and provide fallbacks. The backend and application can choose lower-cost versions without hiding the logical widget or its actions.

The resulting policy should be **measured**, deterministic in tests and resistant to rapid quality changes. It should distinguish a slow connection from expensive application-side computation, support accessibility preferences and never sacrifice usability to maintain animation.

For terminal configuration and image-protocol support, see [terminals.md](terminals.md).

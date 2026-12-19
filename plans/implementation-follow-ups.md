# Implementation follow-up plan

Prioritise scene correctness, then adaptive rendering, then backend improvements. Deliver independent changes with regression tests.

## Claims that need qualification

1. **One application on many displays: substantially true, not literally on all teleprinters.** Shared cell widgets and terminal/GTK/Win32/Vulkan backends exist. The terminal implementation expects xterm-style escape sequences; an actual historical teleprinter (with different control, input and update semantics) is not verified. Windows maturity varies.
2. **Inherently multithreaded scene: true for the `cellui::scene` API, not the entire widget toolkit.** Transactions, immutable content, handles and a sole compositor protect the scene's structure. Ordinary widget operations are still UI-thread-only. Invalid scene operations are rejected, but are not atomic commit rollbacks.
3. **Automatically turns off expensive features on slow links: not yet a general library guarantee.** Measurements, link classes, pinning and notifications exist. Feature reduction policy remains application-dependent/incomplete.
4. **Vulkan gives more than speed: yes, particularly independent GPU effects and high-precision composition.** A measured speed advantage over GTK is not established, and the current SDL output is SDR.

## Code issues and follow-ups to investigate

### Scene: strict transactions are not atomic rollback

`Core::apply()` applies each operation in order. `Core::fail()` reports invalid operations under `StrictScope` (the default handler aborts, but a custom test handler can return), and later operations can continue. Earlier successful operations remain. This is reasonable for a tolerant scene, but the wording “applies whole” is easy to read as transactional rollback. Decide whether to guarantee all-or-nothing semantics or consistently document ordered *batch* semantics. Add a test with a valid operation, invalid reparent, and another valid operation.

### Scene: possible stale `Publisher` state after shutdown race

`Publisher::publish()` increments `published` and sets `unconsumed`/`fresh` *before* `Core::append()` checks `gone`. If shutdown interleaves here, `publish()` returns false while those counters/flags remain set. The scene is closing so there may be no user-visible consequence; still, these counters contradict the stated “nothing happens” on refusal. Consider acquiring a queue acceptance reservation first, or explicitly resetting state when append returns 0 (taking account of concurrent publishers). Add a shutdown-race test.

### Scene: an extreme-size grid can allocate unexpectedly large memory

`CellGrid::make(int rows, int cols, ...)` clamps negative dimensions to zero but does not bound positive dimensions before computing `rows * cols` and resizing the cell vector. The compositor bounds node sizes, but this public factory can be called independently. Consider checked multiplication plus practical grid limits, and add stress tests with huge dimensions.

### Vulkan: internal HDR is not HDR swapchain output

The SDL window picks 8-bit SDR swapchain formats and runs `toSdr()` before copying to the swapchain. `Host::hdr()` defaults to an SDR-only description. Implement colour-space negotiation and true HDR output separately if that is a product goal. Preserve SDR fallback and test the colour pipeline carefully.

### Vulkan: synchronous GPU submission can limit throughput

The renderer finishes `render()` using `Device::submitAndWait()`. Together with an SDR conversion pass and per-frame vertex-buffer uploads, this may limit CPU/GPU overlap on complex screens. It is not a confirmed functional bug; profile it before treating Vulkan performance as a sales claim. Consider buffered uploads and pipelined submissions only if measurements justify the complexity.

## High-value future differentiators

1. **Interaction-preserving degradation:** a toolkit-wide rendering budget where widgets keep their logical structure and keyboard semantics while lowering update rates, image quality and optional effects.
2. **Deterministic concurrent UI replay:** record committed scene transactions, input events and display-capability changes; reproduce multi-threaded rendering bugs headlessly.
3. **Backend conformance tests:** render the same scenes and input scripts across terminal, GTK, Vulkan and Win32, compare structural outputs and defined fallbacks. This would turn cross-device portability into a demonstrated guarantee rather than a promise.
4. **Adaptive semantic output:** use one semantic interaction model to render pixel-rich controls, text controls and potentially screen-reader or line-oriented views without maintaining separate applications.
5. **Actual remote-display support:** expose an efficient, versioned scene/cell transport instead of treating SSH terminal escape sequences as the only remote link. Measure latency, bandwidth and interactions across both.

These are proposals, not shipped capabilities.

## Adaptive rendering design

Introduce a presentation budget for frame rate, picture bytes per second, animation permission, backdrop quality, latency and user overrides. Components declare optional rendering costs and fallbacks. Preserve logical widgets and keyboard semantics. Test hysteresis, recovery and accessibility overrides.

Coordinate HDR and Vulkan work with [cellui-hdr.md](cellui-hdr.md) and [cellui-vulkan-backend.md](cellui-vulkan-backend.md).

# Implementation follow-up plan

Prioritise scene correctness, then adaptive rendering, then backend improvements. Deliver independent changes with regression tests.

## Claims that need qualification

1. **One application on many displays.** The dumb-terminal command prompt provides line-oriented interaction (`TERM=dumb`); synth is a working example. Verify physical teleprinter compatibility separately if needed.
2. **Inherently multithreaded scene: true for the `cellui::scene` API, not the entire widget toolkit.** Transactions, immutable content, handles and a sole compositor protect the scene's structure. Ordinary widget operations are still UI-thread-only. Invalid scene operations are rejected, but are not atomic commit rollbacks.
3. **Automatically turns off expensive features on slow links: not yet a general library guarantee.** Measurements, link classes, pinning and notifications exist. Feature reduction policy remains application-dependent/incomplete.
4. **Vulkan gives more than speed: yes, particularly independent GPU effects and high-precision composition.** A measured speed advantage over GTK is not established, and the current SDL output is SDR.

## Code issues and follow-ups to investigate

### Vulkan: internal HDR is not HDR swapchain output

The SDL window picks 8-bit SDR swapchain formats and runs `toSdr()` before copying to the swapchain. `Host::hdr()` defaults to an SDR-only description. Implement colour-space negotiation and true HDR output separately if that is a product goal. Preserve SDR fallback and test the colour pipeline carefully.

### Vulkan: synchronous GPU submission can limit throughput

The renderer finishes `render()` using `Device::submitAndWait()`. Together with an SDR conversion pass and per-frame vertex-buffer uploads, this may limit CPU/GPU overlap on complex screens. It is not a confirmed functional bug; profile it before treating Vulkan performance as a sales claim. Consider buffered uploads and pipelined submissions only if measurements justify the complexity.

### Scene: who constructs the presentation host

`SurfacePlane(CellBuffer &, ...)` makes its own presentation host. Having callers construct the host, with the host owning the root surface, would change synth too (its writer threads' `CellCanvas`). A setter also commits on its own; batching them into one commit per turn would change no behaviour.

## High-value future differentiators

1. **Temporal-first, interaction-preserving adaptation:** a toolkit-wide rendering budget that preserves spatial fidelity and keyboard semantics on graphical displays, refreshing expensive cached backdrops and other optional content less frequently. Terminal transport can impose separate spatial constraints.
2. **Deterministic concurrent UI replay:** record committed scene transactions, input events and display-capability changes; reproduce multi-threaded rendering bugs headlessly.
3. **Backend conformance tests:** render the same scenes and input scripts across terminal, GTK, Vulkan and Win32, compare structural outputs and defined fallbacks. This would turn cross-device portability into a demonstrated guarantee rather than a promise.
4. **Adaptive semantic output:** use one semantic interaction model to render pixel-rich controls, text controls and potentially screen-reader views without maintaining separate applications.
5. **Actual remote-display support:** expose an efficient, versioned scene/cell transport instead of treating SSH terminal escape sequences as the only remote link. Measure latency, bandwidth and interactions across both.

These are proposals, not shipped capabilities.

## Adaptive rendering design

Follow the [relative cadence and independent rendering quality plan](relative-frame-cadence.md#design-principle-preserve-spatial-fidelity-adapt-temporal-fidelity). Preserve full spatial fidelity on graphical displays; reduce backdrop refresh, decorative animation and other optional update frequencies in that order before pausing nonessential previews. Keep input, logical widgets and keyboard semantics independent of presentation. Test hysteresis, recovery, cache invalidation and accessibility overrides.

Coordinate HDR and Vulkan work with [cellui-hdr.md](cellui-hdr.md) and [cellui-vulkan-backend.md](cellui-vulkan-backend.md).

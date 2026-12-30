# Toolkit follow-ups

## Rendering and replay

- Decide whether Publisher should explain refused publications instead of returning only a boolean.

- Profile Vulkan submission waits and per-frame uploads before considering buffered uploads or pipelining. Coordinate with [render threading](render-thread.md) and [frame timing](relative-frame-cadence.md).
- Evaluate moving presentation host construction out of SurfacePlane with synth's CellCanvas as a consumer.
- Extend deterministic replay to include input, display changes and publication consumption or pauses. Compare structural output and expected fallbacks across terminal, SDL and Win32 using the same scripts.
- For HDR, finish [real display validation](vulkan-hdr-output.md).

## Terminal and interaction

- Check foot, WezTerm, tmux and iTerm2 on real terminals. Investigate kitty font queries for pixel backdrops and scopes, with a configurable fallback. Consider Unicode image placeholders where supported.
- Evaluate a versioned remote scene transport against SSH for latency and bandwidth.
- Investigate string catalogues and platform accessibility adapters after [semantic validation](separation-semantics-testing-proposal.md).
- If needed, explore animated region borders, phosphor decay, shader hooks and particle effects under the temporal budget.

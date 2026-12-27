---
paths:
  - "include/cellui/vulkan/**"
  - "src/vulkan/**"
  - "tests/Vulkan*"
  - "tools/vulkan_probe.cpp"
---

# Vulkan window backend (`cellui/vulkan/`)

`plans/cellui-vulkan-backend.md` is the design and `plans/vulkan-hdr-output.md` what HDR output needs.

- `--ui vulkan` where built (`CELLUI_ENABLE_VULKAN`); `auto` does not pick it yet. `vulkan::openBackend()` is the way in, and
  needs a hardware device (`CELLUI_VULKAN_ALLOW_CPU` accepts a software one).
- `Backend` draws a presented frame with the `Renderer` into an FP16 linear Rec.2020 scene and hands it to a `Host`, which has the
  window, the input and the place a frame ends up. The renderer knows nothing of any of it. Window output is SDR.
- `SdlHost` is the window, on the system's SDL3 (`CELLUI_ENABLE_SDL`: AUTO, ON, OFF), Linux only and never built from source;
  `OffscreenHost` is for tests.
- A window whose frames stop reaching the screen says so through `Backend::setFailureHandler()`.

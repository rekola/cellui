# Vulkan HDR display acceptance

Use `CELLUI_VULKAN_HDR=preview` on Wayland. Leave it unset for the SDR control.

1. **Real display acceptance and automatic enablement.** On an HDR-capable
   Wayland compositor and GPU, inspect the actual negotiated pair, verify
   desktop-relative SDR white, visible highlight separation and wide gamut
   with the gallery and a reference ramp, and toggle OS HDR at runtime.
   Move the same window between SDR/HDR monitors, adjust brightness/SDR-white
   settings if supported, resize/minimize/restore; verify a seamless return
   to SDR and truthful capability changes. Repeat with an SDR Wayland display
   and X11. Record compositor/SDL/driver versions and probe data. Include a
   second driver/compositor if available; enable automatically only on paths
   with verified white conventions and capability reporting. A screenshot or
   packed readback alone cannot demonstrate physical HDR; use instrumental
   luminance/colour measurements if available.

2. **Later, scRGB if needed.** Implement and test signed linear output,
   calibrated white, matrix and FP16 transport for a verified host. Reuse
   selection, output profiles, reconfiguration and capability tests. The
   platform port, if required, is a separate task.

Completion means native HDR is demonstrated on a real supported display,
ordinary UI white agrees with the SDR desktop, and all SDR/CI behavior remains
working. Without that hardware result, offscreen PQ correctness and window
negotiation constitute implementation progress, not a native HDR claim.

## References for implementation

- Vulkan WSI format/color-space pairing:
  https://docs.vulkan.org/refpages/latest/refpages/source/VkSurfaceFormatKHR.html
  and https://docs.vulkan.org/refpages/latest/refpages/source/VkColorSpaceKHR.html
- Vulkan HDR metadata: https://docs.vulkan.org/refpages/latest/refpages/source/VkHdrMetadataEXT.html
- SDL window HDR state and changes: https://wiki.libsdl.org/SDL3/SDL_GetWindowProperties
- Wayland source/reference luminance and linear encoding conventions:
  https://wayland.app/protocols/color-management-v1
- Windows HDR/scRGB reference: https://learn.microsoft.com/en-us/windows/win32/direct3darticles/high-dynamic-range

# Native HDR output from the Vulkan backend

## Goal and scope

Present cellui's existing linear Rec.2020 scene in native HDR when the window
system and display can show it, and keep the SDR presentation on every other
display. Ordinary text and surfaces must retain their SDR-white-relative
brightness. Lights, bloom and wide-gamut colours must not be reduced to the
SDR range before presentation. Applications use the same `Color`, images and
commands on both kinds of display.

This plan covers the output stage of the HDR colour model and Vulkan backend
designs. The first target is the existing SDL3 Vulkan window on Linux/Wayland,
using HDR10. scRGB is a distinct, later output encoding, not a prerequisite.
No application migrations, new graphics backend, scene or widget changes,
new frame cadence, quality controller, or frame submission redesign are
required. HDR availability must not depend on the refresh rate or quality
budget. The cadence agent owns presentation timing and adaptive quality.

## Review of the implementation

| Area | What the code does | Required change |
| --- | --- | --- |
| `Color`, HDR pictures and `Renderer::render` | Linear Rec.2020, relative white = 1; FP16 scene attachment, linear compositing and bloom. HDR picture RGB is multiplied by its scale. | Keep these contracts. |
| `shaders/blend.frag` | Non-normal artistic blend modes work in bounded encoded sRGB. | Their local gamut/range limitation remains; do not claim that every blend preserves HDR. A separate colour/effects issue, not output negotiation. |
| `Renderer::toSdr`, `makeSdrTarget`, `shaders/output.frag` | A fixed RGBA8 UNORM pass maps into sRGB, compresses highlights, encodes the transfer curve and dithers. | Keep the SDR output and its tests; add a separate native HDR output pass. |
| `Device.cpp`, `tools/vulkan_probe.cpp` | Instance colour-space extension is requested when advertised for a surface. HDR metadata support is discovered, not enabled. The probe describes devices, not window surfaces. | Distinguish advertised from enabled extensions; inspect actual surface pairs and usage. Metadata is optional, not evidence of HDR. |
| `SdlHost::Impl::makeSwapchain` | Selects only 8-bit UNORM / sRGB nonlinear; remembers the format but not its colour space. | Select and install a complete output profile. |
| `SdlHost::show` | Encodes SDR before swapchain recreation/acquisition; clears the margin with CPU sRGB, blits scene pixels. | Encode for the installed profile, including margin, and re-encode on profile-changing retries. |
| `Host::hdr`, `Backend::refresh` | Default inactive HDR info; SDL has no HDR override. Display changes refresh the application's capabilities. | Report the committed output mode and trustworthy display information, not just device support. |
| CMake and tests | SDL Vulkan window is Linux-only; offscreen Vulkan output and SDL/Xvfb tests exist. | Test encoding independently of WSI; add policy and transition tests. Validate real HDR separately. |

The FP16 composition is not the blocker. The SDR-only presenter is. GTK, native
Win32, macOS and terminals do not gain native HDR from this work.

## Output contract

Keep the output types private to `src/vulkan/`:

```cpp
enum class OutputEncoding { SDR, HDR10_PQ, SCRGB_LINEAR };
struct OutputProfile {
  OutputEncoding encoding;
  VkSurfaceFormatKHR surface_format; // exact format + colorSpace
  float reference_white_nits;       // signal value of scene white, not a panel measurement
  float headroom;                   // usable relative peak; 1 for SDR
};
```

These declarations describe the contract, not a required new public API.
An offscreen conversion takes a profile (or just its encoding parameters)
without a window. The host chooses the profile. The renderer encodes the scene
according to it, never choosing a display mode. Only the presenter knows nits.
No absolute luminance or PQ enters the scene or widget layer.

| Encoding | Surface format and colour space | Value sent |
| --- | --- | --- |
| SDR | Existing B8G8R8A8_UNORM or R8G8B8A8_UNORM + SRGB_NONLINEAR_KHR | Existing encoded sRGB, 8 bits |
| HDR10 | A2B10G10R10_UNORM_PACK32 (also A2R10G10B10_UNORM_PACK32 if tested) + HDR10_ST2084_EXT | Rec.2020, ST 2084 PQ, full-range 10 bits |
| scRGB (later) | R16G16B16A16_SFLOAT + EXTENDED_SRGB_LINEAR_EXT | Signed linear Rec.709 RGB with the host's white scaling |

Never mix independently chosen format and colour-space values. A 10-bit
sRGB swapchain is not HDR10, an FP16 swapchain is not necessarily HDR, and a
device advertising the colour-space extension says nothing about an active
display. Do not select an SRGB attachment for already encoded SDR/PQ.
HLG and other encodings are outside this first implementation.

### White level and available headroom

Read the window's SDL HDR-enabled property, SDR-white scale and HDR-headroom
ratio together on the UI thread. Check availability, finite positive values
and headroom greater than 1. The SDR-white property is a scale in linear
sRGB units, **not nits**, and the headroom is a ratio to SDR white, not an
absolute peak. Do not divide it by white again.

For a Wayland Vulkan HDR10 surface, verify the compositor/WSI's source
reference-white convention. The color-management protocol defines a 203
cd/m² default reference for PQ; this is a source signal convention, not a
claim that the user's monitor emits 203 nits of white. Use that default only
on the path verified to interpret the surface accordingly. The compositor
can adapt reference white to its display. Do not apply a second OS SDR-white
scale to that PQ signal without evidence that it is required.

For Windows scRGB the nominal linear value 1 is 80 nits; multiply by the
OS SDR-white scale to match ordinary desktop white. Other platforms/drivers
need their own verified convention. Do not assume the Windows scale for every
Wayland linear surface. The current SDL window target does not build on
Windows, so scRGB support there needs its own host implementation work.

If SDL or the WSI cannot establish trustworthy active HDR state and the
encoding's reference-white convention, stay SDR. Probe this on real systems
before enabling automatic HDR; do not set a private Wayland image description
on a surface whose colour management is owned by Vulkan WSI. If the required
properties are not provided for an SDL Vulkan window, investigate the supported
platform API and report the gap rather than assuming values.

### HDR10 conversion

The source is the completed FP16 scene including bloom. Use a simple continuous
highlight shoulder: retain all SDR-range colours, retain RGB ratios when the
highlight peak needs compression, and bound the output signal according to
available headroom. Proposed initial curve:

```
p = max(R, G, B)
H = min(headroom, 10000 / reference_white_nits)
k = 1 + (H - 1) / 2
if p > k:
    s = H - k
    q = k + s * (p - k) / (s + p - k)
    rgb *= q / p
```

Require H > 1 for HDR selection. Handle non-finite inputs deterministically
before mapping (NaN/negative to zero, positive infinity to a finite FP16
bound). The curve is continuous with slope 1 at the knee, preserves white
exactly and approaches H without a hard highlight cutoff. It conservatively
limits the maximum RGB component, not measured display luminance; the
compositor remains responsible for mapping to the panel's colour volume.
Review the curve against the gallery LED and highlight ramp before accepting it.

Encode each resulting Rec.2020 component with the ST 2084 inverse EOTF:
```
x = clamp(component * reference_white_nits / 10000, 0, 1)
m = pow(x, 2610 / 16384)
PQ = pow((3424/4096 + (2413/128)*m) / (1 + (2392/128)*m), 2523/32)
```
Coefficients and exponents are real numbers, not integer divisions.
Dither and quantize to 1023 levels using the existing pixel-position-based
noise (less than half a code); keep alpha opaque. Do not use the SDR gamut
map, an 8-bit intermediate, the sRGB transfer function or a second transfer
conversion. A Rec.2020 primary must not be clipped to the Rec.709 gamut.

Render HDR into a target of the **same format and extent as the swapchain**,
one per currently used frame slot. Sample the scene unscaled at its original
pixel positions; outside its extent, encode the linear default background
with the same profile. Clip the scene if the window is smaller. Copy the
whole target into the acquired swapchain image with `vkCmdCopyImage`. This
avoids a format-converting blit, double encoding and mismatched margins.
Reallocate the target only when extent or format changes. Leave the existing
SDR blit/clear path and output bytes intact for the first implementation.

scRGB uses the same relative-light contract and highlight shoulder, then
the Rec.2020-to-Rec.709 matrix and calibrated linear scale. Allow negative
components and components above 1 in the FP16 output (needed for wide gamut);
do not apply PQ, sRGB encoding or 10-bit dithering. Implement only when a
host with a verified linear-output convention needs it.

## Negotiation and changes during operation

A pure selector takes the advertised surface pairs, surface usage, format
features, enabled extensions, and the window's validated HDR observations.
It returns the preferred eligible profile or a reason no existing output path
works. Prefer HDR10 only on a verified HDR path. Otherwise preserve current
SDR preference. Check surface enumeration results, retry VK_INCOMPLETE,
respect exact pairs, and handle any legacy undefined-format convention
explicitly without inferring support for new colour spaces. Check the image
format/usage combination (HDR attachment and transfer source, surface
transfer destination) and the existing SDR blit requirements.

`VK_EXT_swapchain_colorspace` must be enabled for extended colour spaces;
avoid duplicate instance extension names. If a target needs
`VK_EXT_hdr_metadata`, enable it for a surface device when supported, load
the entry point, and apply metadata before presenting the new swapchain,
updating it when its intended mastering/content parameters change. Metadata
does not enable the PQ encoding or prove HDR support. It describes content,
not measured panel primaries, and is optional unless hardware validation
shows it is necessary. Do not invent mastering or frame-average luminance
figures or add per-frame readbacks to compute them. If required information
is unavailable for a path that needs metadata, leave that path disabled.

Keep requested HDR observations separate from the installed profile. Requery
at initial attach, SDL HDR state change, monitor/display-mode changes, restore
and out-of-date swapchain. React to equivalent events only once per effective
change. Track the installed complete pair, extent and colour parameters;
window events and retries use one reconfiguration path.

- Recreate the swapchain if its pair or extent changes; for a changed white or
  headroom with the same pair/extent, re-encode and update metadata if needed.
  Publish an installed profile only after its resources are ready. A minimized
  window remains dirty until it can present again.
- Choose/revalidate the output before encoding and before acquire. On an
  out-of-date retry, encode again only if profile/extent changed. Never reuse
  SDR bytes with the HDR tag or PQ bytes with the SDR tag. Repaint the cached
  scene when the profile changes, even when no widget requests a redraw.
- If an eligible HDR pair is rejected at creation with a format/negotiation
  error, try the known viable SDR pair once (the old swapchain is retired;
  observe its resource lifetimes). Suppress repeated HDR attempts until the
  relevant capabilities change. Do not obscure resource-allocation,
  surface/device-loss, publish or submission failures as an SDR downgrade.
- Preserve the existing frame-slot fences, semaphore lifetime and recovery,
  bounded acquire retries, FIFO and presentation-target/feedback mechanism.
  Output format selection must not introduce a new device-idle wait per frame.

`SdlHost::hdr()` returns the installed HDR state, not the desired mode.
`HdrInfo::available` is true only with a usable installed native HDR profile;
`peak` is the available relative headroom, `sdr_white_nits` remains 0 if
actual display SDR white is unknown. A PQ signal white is not a measurement.
The Rec.2020 encoding does not tell us the panel's actual primaries: add an
`UNKNOWN` gamut value for an unreported display gamut (check consumers).
Keep `DisplayInfo::hdr_pictures` independent: SDR sinks can still consume
HDR pictures and tone-map them. On an effective installed-profile change,
queue the existing DISPLAY notification so Backend refreshes the state and
the application sees it including for same-size windows. Avoid reporting an
uninstalled preference or emitting DISPLAY for every identical SDL event.
Reuse Backend's retained-frame repaint path; do not change cadence semantics.

## Implementation and acceptance

Each numbered step is a separate reviewable change, with SDR working throughout.

1. **Probe and policy.** Extend the Vulkan probe with an optional actual
   SDL-window probe (driver, SDL version, surface pairs/usage, format
   features, enabled extensions, raw HDR properties, selected mode and
   fallback reason). Keep the no-window probe. Add private output-profile
   selection and table-driven tests covering SDR-only, HDR-advertised but
   inactive, valid HDR10, bad/missing values or features, wrong pair,
   unsupported scRGB, and capability changes. Do not enable HDR by default.
   Files: `Device.{h,cpp}`, private output policy, `SdlHost.{h,cpp}`,
   `tools/vulkan_probe.cpp`, relevant tests and CMake.

2. **Offscreen HDR10 pass.** Implement the output target/pass and shader,
   with an independent double-precision CPU reference in tests. Check packed
   10-bit channels (A2B10G10R10: R low, A high; verify A2R10G10B10 separately
   if supported); `pixelBytes()` already knows the first packed format.
   Compare GPU values with the reference to within one 10-bit code for
   representable FP16 inputs, accounting for dither. Test raw PQ landmarks
   before shoulder: 0, 80, 100, 203, 406, 1000, 10000 nits round to codes
   0, 497, 520, 594, 669, 769, 1023. Test SDR white, a monotonic highlight
   ramp, hue ratios, Rec.2020 primaries, HDR pictures and bloom, alpha, margins,
   non-finite handling and repeated deterministic output. Retain all SDR
   output goldens. Run under lavapipe with validation; test the GPU formats
   it offers and report unsupported formats explicitly.
   Files: `Renderer.{h,cpp}`, `shaders/`, `Device.cpp` (packed formats if
   needed), `VulkanRendererTests.cpp`, CMake shader list.

3. **Window integration.** Connect the selected profile to swapchain creation,
   output-target reuse, retry and display notifications. Add fake observation/
   selection tests for live changes, HDR fallback and profile generations;
   test host/backend notifications and retained scene repaint without a
   widget redraw. Extend the existing VulkanWindowTests with SDR and
   fault-injection regressions (minimize/restore, suboptimal/out-of-date,
   failure after create and submit recovery); validate all image usage/layouts
   and semaphore lifetimes. Xvfb cannot establish native HDR. An explicit
   diagnostic preview may exercise eligible HDR paths pending hardware
   validation; no force-HDR mode that bypasses support checks.
   Files: `SdlHost.{h,cpp}`, `Host.h`, `Backend.cpp` if needed,
   `DisplayInfo.h`, `VulkanWindowTests.cpp`, `VulkanBackendTests.cpp`,
   selector tests, CMake.

4. **Real display acceptance and automatic enablement.** On an HDR-capable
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
   luminance/colour measurements if available. Coordinate hardware sessions
   with the cadence agent, who owns timing metrics. Provide an SDR override
   for diagnosis (proposed Vulkan-only `CELLUI_VULKAN_HDR=off`), not a new
   application API. Add concise user-facing documentation only for behavior
   actually supported. No synth or stocks changes are needed.

5. **Later, scRGB if needed.** Implement and test signed linear output,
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

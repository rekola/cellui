# Backends and rendering

The UI stays cell-based across backends. A backend changes **how** cells, pictures, effects and input are realised, not the application's widgets or command model.

| Backend | Presentation | Notable capabilities and limits |
| --- | --- | --- |
| Terminal | Text and ANSI escapes; optional image protocols | Wide terminal compatibility, colour fallback, optional Kitty/iTerm2/Sixel pictures. Key release and pointer precision depend on the emulator. |
| GTK | Custom `GtkWidget`, GTK scene graph and Pango | Native window management, text shaping, image textures, blur and shadows; caches changed text/background bands. Not a tree of native GTK controls. |
| Win32 | Custom Windows window | Built and given synthetic input in CI; full desktop behaviour, IME and native controls are not yet established. |
| Vulkan | GPU renderer with Linux SDL3 host | GPU pipelines for text, pictures, blending, scrolling, shadows, blur and bloom; requires hardware Vulkan by default. Current window output is SDR. |
| Test | No window or terminal | Deterministic input/frame inspection in tests. |

## Why a cell grid?

A grid makes geometry, text, hit testing and fallback representations consistent. A text-only terminal can communicate the same application structure as a graphical renderer. Windows can add proportional text in a cell-sized box, sub-cell pointer coordinates, smooth fractional scrolling and pixel effects.

The trade-off is that layout remains cell-aligned. Graphical effects cannot always be approximated faithfully in text. cellui has not published an apples-to-apples benchmark against a conventional toolkit.

## What Vulkan adds

Vulkan is **not merely a faster terminal renderer**. It provides explicitly controlled GPU composition of the existing cell-based interface: glyph and text-run atlases; coloured cells and pictures; layered blending; smooth scrolling; shaped borders and shadows; backdrop blur; and a bloom stage. Rendering uses a linear Rec.2020, FP16-capable intermediate representation, preserving bright colours and high-precision compositing before output conversion.

This separation can make future display features possible—native HDR swapchains, more involved effects, and efficient reusable scene layers—but they should not be advertised as already delivered. GPU programming also costs implementation complexity and hardware/driver requirements. No validated claim says Vulkan is faster than GTK on the same application.

**Important current distinction:** the SDL window chooses 8-bit UNORM swapchain images with `VK_COLOR_SPACE_SRGB_NONLINEAR_KHR` and calls `toSdr()` before presentation. Thus its internal HDR-capable calculations are eventually mapped to SDR, and the window is not yet native HDR output.

The Vulkan window host currently uses SDL3 **on Linux**. An offscreen host allows tests without a live window; the default runtime rejects software-only Vulkan unless explicitly overridden for testing.

## Choosing a backend

Choose according to where users will interact: terminal for remote, low-bandwidth or text-first operation; GTK or Win32 for native window integration; Vulkan when you want independent GPU rendering and effects. Capability flags in `DisplayInfo` tell the application which features are actually present. Keep the same interactions available even when pictures or effects are absent.

See [terminals.md](terminals.md) for verified terminal behaviour and configuration.

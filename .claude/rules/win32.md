---
paths:
  - "include/cellui/win32/**"
  - "src/win32/**"
  - "tests/Win32*"
  - ".github/workflows/ci-windows-x86_64.yml"
---

# Win32 window backend (`cellui/win32/`)

Direct2D and DirectWrite, built on Windows only.

## Drawing

- Its target has no blend modes or effects. A blended band or plane is drawn again from the cells with every colour blended
  (`Window::blendRegion()`; only cells and scrolled planes below show it, not images or blurs), a blur by drawing the region
  small and large again offscreen, a shadow as fading rings.
- It draws cells itself, so `canvasRasterizer()` is null there. A face for another font weight is made on demand.
- It lets go of held keys and buttons on focus loss.
- `Win32EventLoop` waits on the message queue and up to 63 different handles; the newest beyond that are reported `INVALID`.
  Events are manual-reset: a ready handle is looked at again after the wait, which would reset an automatic one.

## What is tested

- CI builds natively on `windows-2022` with MSYS2 UCRT64 (MinGW-w64 GCC, not MSVC) and runs ctest. `Win32LoopTests` runs there.
- `cellui_win32_tests` opens a real `Window` and feeds it messages, but the hosted runner has no desktop, so it is reported
  skipped: no Win32 window has been opened in CI.
- Those tests, run by hand, assert on events and handles, never on pixels. Blending, blur, shadows, pictures, proportional
  text, DPI and the pointer are untested.
- The pacing, dumb-platform and pty tests are POSIX only.

---
paths:
  - "include/cellui/win32/**"
  - "src/win32/**"
  - "tests/Win32*"
  - ".github/workflows/ci-windows-x86_64.yml"
---

# Win32 window backend (`cellui/win32/`)

Direct2D and DirectWrite, built on Windows only.

## Threads

- `WindowThread` has the window and pumps its messages, and does nothing else: Windows moves, resizes and shows menus in a loop
  inside that pump, which then holds up nobody. It must never wait for another thread, as Direct2D and the others may send the
  window a message and wait for the answer.
- It hands out events (stamped there with the time and the frame shown) and the whole `WindowState`, by value. What others want
  of the window goes to it as a request, of each kind the last. Nobody else calls user32 about the window, tests aside.
- `Window` is the application's side (events, `DisplayInfo`, sizes as of the events it took) and the frames' side (`Painter`,
  the gate, costs), which the render worker has where there is one (`CELLUI_WIN32_WORKER=0` opts out) and the application's
  thread otherwise, by the same code.
- `Painter` draws and presents. What has to be drawn again without a new frame (exposed, resized, failed) goes through
  `repaint`, no oftener than other frames.
- The window procedure gets the thread's object only once the window is made. `DefWindowProcW` needs the `hwnd` of the call: with
  another one `WM_NCCREATE` fails, and no window opens.

## Drawing

- Its target has no blend modes or effects. A blended band or plane is drawn again from the cells with every colour blended
  (`Painter::blendRegion()`; only cells and scrolled planes below show it, not images or blurs), a blur by drawing the region
  small and large again offscreen, a shadow as fading rings.
- Text is set by `TextFormats`, for drawing and for `makeTextMeasure()`, each with one of its own. Text in a Graphics
  recording is set by the text provider (`src/text/DirectWriteProvider.cpp`).
- It draws cells itself, so `canvasRasterizer()` is null there. A face for another font weight is made on demand.
- It lets go of held keys and buttons on focus loss.
- `Win32EventLoop` waits on the message queue and up to 63 different handles; the newest beyond that are reported `INVALID`.
  Events are manual-reset: a ready handle is looked at again after the wait, which would reset an automatic one.

## What is tested

- CI builds natively on `windows-2022` with MSYS2 UCRT64 (MinGW-w64 GCC, not MSVC) and runs ctest. `Win32LoopTests` runs there.
- `cellui_win32_tests` opens real windows, with and without the worker, and feeds them messages; where no window can be made it
  is reported skipped, but in CI, whose runner can, that is a failure (`CELLUI_REQUIRE_DISPLAY`). They also run under Wine 9 with a MinGW cross-build, on Xvfb and without `LD_PRELOAD`.
- Those tests assert on events and handles, never on pixels. Blending, blur, shadows, pictures and proportional
  text are untested; `cellui_gallery --win32` shows them.
- The pacing, dumb-platform and pty tests are POSIX only.

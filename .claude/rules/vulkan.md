---
paths:
  - "include/cellui/vulkan/**"
  - "src/vulkan/**"
  - "tests/Vulkan*"
  - "tools/vulkan_probe.cpp"
---

# Vulkan window backend (`cellui/vulkan/`)

See `plans/vulkan-hdr-output.md` for the remaining display checks.

- `--ui vulkan` where built (`CELLUI_ENABLE_VULKAN`); `auto` tries it first. A start makes one `Instance` and looks for a device before
  the window exists: listing devices opens every GPU, which can take seconds. `vulkan::openBackend()` is the way in, and
  needs a hardware device (`CELLUI_VULKAN_ALLOW_CPU` accepts a software one).
- The device is the first usable one in the system's order, never chosen by type: Mesa's device-select layer puts the one that
  drives the display first, and `MESA_VK_DEVICE_SELECT` or `DRI_PRIME` override it.
  `CELLUI_VULKAN_DEVICE` (part of a name) picks another; it still loads every driver, which `VK_DRIVER_FILES` does not.
- `Backend` draws a presented frame with the `Renderer` into an FP16 linear Rec.2020 scene and hands it to a `Host`, which has the
  window, the input and the place a frame ends up. The renderer knows nothing of any of it. Window output is SDR.
- The two atlases are drawn and packed in memory (`GlyphSheet`, `TextRunSheet`, `AtlasSheet` in `src/`, which know no Vulkan);
  `AtlasImage` is their texture and takes the rows that changed. They are emptied when full, and then grow for a frame that
  needs more: how much text a frame has is no reason to fail it, since a run of failed frames ends the program. The run atlas
  is at least as wide as the frame.
- One submission a frame waits for the GPU, the scene's. A new upload goes in its `UploadBatch`, a new output stage in the slot's
  commands, never in a `submitAndWait()` of its own. A pass over the whole screen is cut to where it changes anything: bloom to
  the rectangles in `LitRegions.h`, so what can be past white must be added there, or it does not glow.
- The window's default colours are dark whatever the system's theme is, until the light look is finished.
- The loop waits for the display server's connection itself, since `SDL_WaitEvent()` can wait for nothing else (`DisplayWait`
  in `SdlHost.cpp`). Another thread must not read input out of the descriptor's sight: on X11 the Vulkan surface has a connection
  of its own (`XcbSurface`), on Wayland each wait is announced with `wl_display_prepare_read()` (`PreparedRead`).
- SDL's text input (dead keys, input methods) is on only while the frame says text is taken (`takes_text` or a visible
  cursor), so that a key with no field focused is a key. A key is followed by its text in the same pump: its id stays the
  unshifted key and its text is what came. `SDL_HINT_IME_IMPLEMENTED_UI` is "composition": `SDL_EVENT_TEXT_EDITING` is
  drawn in the field and the input method shows only its list of choices. The keys it uses while composing do not arrive
  through XIM or a Wayland compositor; an input method asked over D-Bus lets them through, so `SdlHost` drops the editing
  keys while there is composed text. `SDL_ClearComposition()` does nothing on X11 or Wayland: text input is turned off
  and on to reset the input method. On X11 SDL talks to an input method through XIM, which needs a UTF-8 locale in
  the environment.
- What has no descriptor gets a deadline, only while it matters: SDL's own key repeat on Wayland, an input method on D-Bus, a
  change of the focus on X11. Any other SDL video driver, or an X11 surface that had to share SDL's connection, is looked at
  every 8 ms.
- The Vulkan render worker (`Backend::Frames`) is on by default where eligible. `CELLUI_VULKAN_WORKER=0` opts out;
  `1` enables it, and `force` also tries NVIDIA's own driver. It scrolls lists by itself (`planes.md`); hardware acceptance remains open. Input carries the display server's time, which that needs. SDL and the window stay the
  application's thread's, everything of the device is the worker's from `beginFrames()` to `endFrames()`, and `Host` is written
  in those two parts. Between them go values, the last of each kind: `WindowState` one way, the output, the text cursor's place
  and the pointer shapes the other. The frames' part never calls SDL.
- On Wayland the worker presents with mailbox and keeps the pace by a frame callback of its own (`FrameCallback`): while one is
  outstanding no frame is made but for a repaint, so a hidden window never has the worker inside the driver, where nothing
  could end it. On X11 it is FIFO as without a worker.
- A worker that does not end is left behind with its window hidden (`leaveBehind()`): a window that vanishes with its process
  can crash mutter 46.2.
- `SdlHost` is the window, on the system's SDL3 (`CELLUI_ENABLE_SDL`: AUTO, ON, OFF), Linux only and never built from source;
  `OffscreenHost` is for tests.
- `SdlHost` centres the cells: what is left over of a whole number of them is shared between opposite sides, in the default
  background. A window that does not fill the screen also keeps at least 2 logical pixels round them, as the GTK window does.
  The grid, pointer positions, the input method's place and both output paths allow for the origin; the renderer's scene is
  the cells alone.
- A window whose frames stop reaching the screen reports a `FAILURE` event (`Backend::report()`).

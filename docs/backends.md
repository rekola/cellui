# Backends and rendering

The UI stays cell-based across backends. A backend changes **how** cells, pictures, effects and input are realised, not the application's widgets or command model.

| Backend | Presentation | Notable capabilities and limits |
| --- | --- | --- |
| Dumb terminal / teleprinter | Line-oriented command prompt | Named commands without cursor-addressed screen rendering. |
| Terminal | Text and ANSI escapes; optional image protocols | Wide terminal compatibility, colour fallback, optional Kitty/iTerm2/Sixel pictures. Key release and pointer precision depend on the emulator. |
| GTK | Custom `GtkWidget`, GTK scene graph and Pango | Native window management, text shaping, image textures, blur and shadows; caches changed text/background bands. Not a tree of native GTK controls. |
| Win32 | Custom Windows window | Opened and given synthetic input in CI and under Wine; behaviour with a person at it, IME and native controls are not yet established. |
| macOS | Partial platform implementation | Availability depends on the supported platform components. |
| Vulkan | GPU renderer with Linux SDL3 host | GPU pipelines for text, pictures, blending, scrolling, shadows, blur and bloom; requires hardware Vulkan by default. Current window output is SDR. |
| Test | No window or terminal | Deterministic input/frame inspection in tests. |

## Cell-based layout in graphical applications

A cell is a logical layout unit, not a restriction to monospace rendering. Graphical backends can draw proportional text, pixel images, fractional scrolling and sub-cell pointer input within the shared layout.

For desktop applications, a grid offers several practical advantages:

- **Consistent alignment:** controls, labels, tables and editors share a typographic rhythm without independently chosen pixel dimensions.
- **Predictable scaling:** changing cell metrics scales the layout with the font and display density; applications still need to handle limited space and reflow.
- **Compact, inspectable geometry:** integer cell rectangles simplify layout, clipping and structural frame comparisons in tests.
- **Useful fallbacks:** the same geometry can be represented as text when pixel rendering is unavailable, and cell changes can be transmitted incrementally.

These advantages are particularly relevant to dense, keyboard-oriented applications such as trackers, editors and financial dashboards. They are design benefits, not measured performance claims. Free-form drawing, arbitrary widget geometry and typography-driven layouts may be better served by a conventional pixel-based toolkit.

## Colour and graphics

Colours use linear Rec.2020 internally. Backends map colours to the display's capabilities, including HDR where supported. The Vulkan renderer supports GPU composition of text, images, blending, shadows, blur and bloom. Its SDL3 window host runs on Linux and presents SDR output. An offscreen host supports rendering tests without a window.

The Vulkan window normally draws and presents its frames on a thread of cellui's own, keeping GPU and display waits off the application thread. A program needs no change for it. Set `CELLUI_VULKAN_WORKER=0` to compare with the single-threaded path (`1` explicitly enables the worker). The worker is enabled early in development; scrolling and hardware validation remain open. NVIDIA's own driver is excluded unless the value is `force`, and windows without a suitable display connection cannot use the worker.

The terminal backend does the same: one thread of cellui's own encodes and writes the frames, and another reads what the terminal sends. A terminal that stops reading, or a large picture, then holds up neither the application nor its keys. `CELLUI_TERMINAL_WORKER=0` keeps everything on the application thread.

So does the Win32 window, and it has one more thread, which has the window and its messages. Windows holds that thread while the user moves or resizes the window or has its menu open; the application and its frames go on. `CELLUI_WIN32_WORKER=0` keeps the frames on the application thread.

## Dumb terminals

Set `TERM=dumb` and select the terminal backend to use the line-oriented command prompt. Applications expose their operations through named commands, allowing the same actions to be invoked without a full-screen interface. For example, synth supports `TERM=dumb synth song.xml --ui terminal`.

## Choosing a backend

Choose according to where users will interact: terminal for remote, low-bandwidth or text-first operation; GTK or Win32 for native window integration; Vulkan when you want independent GPU rendering and effects. Capability flags in `DisplayInfo` tell the application which features are actually present. Keep the same interactions available even when pictures or effects are absent.

See [terminals.md](terminals.md) for verified terminal behaviour and configuration.

## Fonts an application ships

`addApplicationFont(path, characters, placement)`, called before the `Application` is made, has cellui draw the named characters
with that font file, ahead of installed fonts: for symbols few systems have, or that should look the same everywhere. It
works where cellui draws the text: the window backends and the pictures it paints. A terminal draws its own cells with
the terminal's font, so the user has to have a font with those characters there. Text in pictures on Windows does not use
it yet.

`GlyphPlacement::CENTERED` centres each glyph on the middle of the capitals beside it, for symbol fonts that place their
glyphs for another use (a music font does on a staff). On Windows it does not reach proportional text runs.

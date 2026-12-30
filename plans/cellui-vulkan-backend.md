# The `vulkan` backend

Plan for step 7 of `plans/cellui-hdr.md` and what it needs from steps 6, 8 and 9.
That plan says what the backend is for (float framebuffer, lighting, HDR out)
and why Vulkan; this one says in what order to build it, and how the host is
chosen.

Status: not started. `cellui/vulkan/` has the capability query and a device
context that draws one FP16 target through SPIR-V and reads it back
(`cellui_vulkan_tests`, on a CPU device). No window, no swap chain, no
`cellui::Backend`.

## What "host" means

The backend itself is a renderer: it takes the composed frame (`CellBuffer`
plus `FrameInfo`) and produces an image. Everything else a window program
needs is the *host's* job:

- creating the window and its Vulkan surface or handing a finished image to
  something that has one (presenting);
- the event loop and the events (keys, pointer, wheel, resize, focus, close,
  drag and drop, the display changing), the clipboard, cursors;
- text input with an input method, and the candidate-window position;
- file dialogs, message boxes, a menu bar;
- the frame clock (vsync) that drives `requestFrame()`;
- what the display says about itself (scale, HDR on, SDR white level).

The passes, shaders, glyph atlas and tone mapping are identical whichever host
carries them. So the host is a seam, not a rewrite, and `--ui` does not name it
(`--ui vulkan` is the same switch either way).

Two candidates (details in `plans/cellui-hdr.md`):

| | GTK arm (Linux only) | SDL3 arm (Linux and Windows) |
|---|---|---|
| Presenting | Render offscreen, export the image as a dma-buf, wrap in `GdkDmabufTexture` (GTK 4.14+) | Our own Vulkan swap chain on an SDL window |
| HDR | Only if GTK and the compositor pass an FP16/PQ texture through as HDR: unknown, GTK's colour support is young | We pick the swap chain format and colour space ourselves; Wayland colour management in SDL and Mesa's WSI is recent, so versions matter |
| Keeps | Native menus, file dialogs, IME, native text fields, AT-SPI accessibility | Native file dialogs (SDL3's portal-based ones), IME events |
| Loses | Nothing GTK has; but effects do not reach GTK's own popups | Native menus (cellui draws the bar), the accessibility tree (ours to write), and an extra vendored dependency (SDL3; Ubuntu 24.04 has only SDL2) |
| Windows | None (GTK on Windows was rejected) | Same code as Linux |

**Decided: SDL3 first, GTK as a bounded experiment.** (Recommended and confirmed with the user.)

1. HDR is the reason this backend exists, and only the SDL3 arm gives us
   control of the swap chain's format and colour space. The GTK arm's HDR path
   depends on two projects' roadmaps.
2. SDL3 is one host for Linux and Windows. The GTK arm still leaves Windows
   needing SDL3 or raw Win32, so choosing GTK means maintaining two hosts.
3. What SDL3 gives up (native menus, accessibility) is already what the
   `window` backend keeps: `auto` can keep preferring `window` for people who
   want native chrome and no effects until the accessibility step catches up.
   That is an open question in the HDR plan and stays one; it is the user's
   call, not an implementation detail.
4. The GTK arm is cheap to *probe* once the offscreen renderer exists, because
   it needs only the exported image, so it is a half-day experiment after
   phase 3, not a parallel build.

The plan below keeps the host behind one interface so this stays reversible.

## The host interface

A small abstract class in `cellui/vulkan/` (`Host`), implemented by the SDL3
host and, later, a GTK one and a test one:

- `createSurfaceTarget(Context &)`: returns what the renderer draws into each
  frame: a swap chain image, or an exportable image from a ring.
- `present(image, fence)`; `outputFormats()` (what the surface can take and in
  which colour space: SDR sRGB8, HDR10, scRGB); `recreate(size, hdr)`.
- Events as `BackendEvent`s; the descriptor or handle the application's loop
  waits on (`Backend::inputFd()`/`wakeFd()`/`inputHandles()`); frame clock;
  clipboard; cursor shape; `setFullscreen()`; native selection (no-op: the
  host cannot select, cellui draws its own selection if the display needs it,
  see open questions).
- `displayInfo()`: scale, cell size from the font, `HdrInfo`.

`vulkan::Backend` implements `cellui::Backend` over a `Host` and the renderer.
The offscreen host (no window, reads back to the CPU) is the first host and
is what CI uses.

## Phases

Each phase ends with something that builds and a test or probe that runs on a
CPU device (lavapipe), apart from the ones that say they need hardware.
Phases 1 to 4 need no window at all.

### 0. Decisions and setup

- Host: SDL3, decided.
- Dependencies, done: volk (the loader at run time: nothing links `libvulkan`,
  and a machine with no driver reports "no loader") and VMA (the allocator),
  fetched at pinned commits by `CMakeLists.txt` as canvas is, not vendored in
  the tree, and built without our warning flags (`volk.c`, `src/vulkan/VmaImpl.cpp`).
  The warning flags are now C++ only. SDL3 follows in phase 6.
- Test machinery, done: `Context::create(allow_cpu)` is the way past the probe's
  hardware rule, and CI installs glslang and lavapipe (`mesa-vulkan-drivers`).
- Fix the floor of required features once the passes exist (the probe's
  `usable` today is Vulkan 1.3, dynamic rendering, a graphics queue, blendable
  FP16 targets and read-back).

### 1. Thin layer, grown to what the renderer needs

Done, in `src/vulkan/Device.{h,cpp}` (private to the library; `Context` is built
on it): `Device` (instance, device, allocator, queue, one-time submit, staged
`upload()`/`download()`), `Buffer` (device, upload and readback memory),
`Image` (view, tracked layout, `transition()`, dynamic rendering), `Sampler`,
`SamplerSets` (combined-image-sampler sets), `Pipeline` (from SPIR-V; none,
additive or premultiplied-over blend; push constants; vertex input),
`FrameRing` (frames in flight with a fence each and `keepAlive()` for staging
buffers) and `Timestamps` (GPU time between two points). Synchronisation2 is
required and barriers are deliberately broad (all stages, all memory): correct
first, narrowed by measurement. Every call that can fail says why; device loss
is an error, never a fallback.

Tested on lavapipe (`VulkanDeviceTests.cpp`: buffers, image upload and
download, a sampled texture through descriptors and a pipeline, the frame ring,
timestamps). With the validation layer installed the ctest runs under it,
synchronisation checks included, and any validation error fails it.

Not in this phase: a swap chain or a dma-buf export (the hosts' part), a
descriptor allocator that grows (a fixed pool per `SamplerSets`), and
multi-queue use.

### 2. Frame description and the passes, offscreen

Progress: passes 1 to 3 (cell backgrounds, monospace glyphs, pictures) and the shadows of pass 4 are built, `src/vulkan/Renderer.{h,cpp}`:
`Renderer::render()` draws a `CellBuffer` into an FP16 linear-Rec.2020 target
through instanced quads (a run of one colour is one quad; a see-through cell
has none), tested by reading the floats back, light above white included. The
Glyphs: each distinct (text, weight, slant, underline) is drawn once through
`canvasRasterizer()` (the window's own fonts, fallback and exact block and
braille shapes), white on black, and its red channel kept as coverage in an R8
atlas (`GlyphAtlas`, shelf-packed, grows to a limit, emptied and the frame
retried once when full); a second instanced pass tints it with the cell's
colour, so light above white works for text too. Cells in a proportional run
(`text_run`), zoom, and the glyph's gamma are not done yet (coverage is
blended in linear light, so text may look a little thinner than the window's).
Pictures: a placement's image becomes a texture found by its version
(8-bit pixels as sRGB textures, converted from Rec.709 to Rec.2020 in the
shader by the matrix `Color` itself gives; float pictures as FP16, times their
`hdr_scale`), and each run of cells with one `image` mark is one quad, so a
cell another plane covers shows none of the picture and a picture that ends
inside a cell leaves the rest of it. A stretched picture (`cols`/`rows`) is
sampled linearly over its cells. Textures not used in a frame are dropped and
their descriptor sets reused. Not done: `encoded` pictures (Sixel only), the
gain of `Image::gain`-style scope images, and uploading only changed regions.
Shadows: the composed frame is drawn once, then height by height (lowest
first, `FrameInfo::elevations`) each area's key shadow (offset 0.3 and 0.5
cell widths of its height, blurred by all of it) and ambient one are drawn as
blurred rectangles outside the area (an error-function box blur in the
fragment shader), and every area at that height or above is drawn again over
them under a scissor (only the rows that show in it), so a shadow falls only on what is lower. A shadow is black
over sRGB-encoded colours in the window, so its alpha is converted to darken
linear light the same way. A corner radius is a rounded-box distance in the
shadow and shape shaders; the corners it cuts away (the "ears") are filled with
what lay under them (`corner_bg`, else the display's colour) and the area's
shadow drawn over them again; the light top and dark bottom edge are a one pixel
border weighted by how much the outline faces up or down, so it thins to
nothing round a corner; `border_px` borders (times the display scale) go over
everything composed, with the `covers` of later planes drawn back over them.
Backdrops: each `FrameInfo::backdrops` layer is drawn over the stack so far
(blank cells transparent), then what is composed is blurred and dimmed inside the
layer's rectangle, and the frame's cells go over the last one. The blur is
separable and Gaussian (sigma from the blur rows as the window's is, taps spaced
sigma/4 apart and read with linear filtering, mirrored at the screen's edge), in
FP16 linear light through a scratch image, so light above white is spread, not
clipped; the dim is in the second pass, or one quad when there is no blur. A wide blur
first reduces the scene 2 to 16 times, so that the kernel's samples are next to each other, and enlarges the result.
A layer's scrolled plane (`ScrollContent`) is drawn shifted by its fraction of a
cell and cut to its rectangle (its pictures are not drawn yet). Its band goes over it
unshifted: a fill (normal: one premultiplied quad; any other mode: laid over a copy
of what is below, with the blend modes' formulas ported to the shader and run on
encoded sRGB, so light above white under a blend is clamped) and its border (straight
pieces as quads, round corners as arcs of the border ring). A blended plane is drawn
on its own and laid over a copy of what is below the same way, with its alpha; its
band is not drawn, as in the window. The band's `lift` is not used.
Bloom (`FrameParams::bloom`, on by default, looks from `kCpuBloom`) runs last, in
linear light, only when a cell colour or a float picture is past white, and only over the
places that light reaches (`LitRegions.h`; the rest of the frame is untouched, so the result
is that of blurring all of it): each pixel's excess is its hue times how far its strongest channel is over
white, in units of the glow range; that is blurred tight and wide (sigma is the radius
in cell heights over two, nothing beyond the screen edge; the wide one on a grid 2, 4 or
8 times coarser, `haloGridFactor()` as in the terminal's, and blurred from the tight one's
result so that fine detail is smoothed before it is reduced) and added back times the
two gains, so the glow spills past the source and is the source's colour. The
window's encoded-space glow is not reproduced; the terminal's model is.
The output stage for an SDR display (`Renderer::toSdr()`, into an 8-bit
`makeSdrTarget()`): a colour outside sRGB has its chroma reduced at its own
lightness and hue (the same OKLab search as the cell version), light past white is
compressed (the brightest channel to 1, drifting toward white), the value is sRGB
encoded and rounded to a level with the interleaved-gradient dither of the terminal's
stage B, a function of the pixel's place alone. The HDR encodes (PQ, scRGB) are phase 8.
Elevation passes work on the frame's own cells; the planes of lower layers are not handled yet. Where a
backdrop lies over an area, its border, edges and shadow are drawn into its layer first, and blurred with it.
Not done yet: a fractional scroll shift in the
scissor, the edge highlight in sRGB-encoded terms (it is a linear alpha, so a
little brighter than the window's), and drawing an area's own instances only
rather than every instance under a scissor.
`CELLUI_VULKAN_DUMP=dir ./cellui_vulkan_tests` writes every frame a test reads as
a PPM, for looking at.
The other passes follow in the order below.

The renderer consumes exactly what `Backend::present()` already gets: the
`CellBuffer`, `ImagePlacement`s, and `FrameInfo` (`backdrops`, `elevations`,
`text_runs`, `borders`). It never sees widgets. Passes, in order, into one FP16
target in linear Rec.2020 (`Color`'s own space, 1.0 = SDR white):

1. **Cell backgrounds**: one instanced quad per cell run, colours as the
   floats `Color` holds. Cell lift, zoom and the fractional shift of a scrolled
   plane (`ElevatedArea::shift_row`/`shift_col`) as per-instance data.
2. **Glyphs**: an atlas filled on demand; see "Text" below. A glyph lit past
   white just has a colour above 1 here, and the bloom pass does the rest.
3. **Pictures**: `ImagePlacement` and `drawSharedImageAt()` images as sRGB
   textures (8-bit, canvas), float images (`Image::hdr`, `hdr_scale`) sampled
   directly, with `hdr_pictures` set. Stretched pictures through the sampler.
4. **Elevation**: shadows (the two-light model the GTK window uses, as SDF or
   blurred rounded rectangles), border and corner radius from `ElevatedArea`,
   then the cells of each area drawn again over their shadows by height, as
   `see_through` and `scrim` ask.
5. **Backdrops**: each `BackdropLayer` is the stack so far, blurred
   (separable, on float textures, the same pass bloom uses) and dimmed inside
   its rectangle, then the layers above. Cache the stack when its print is
   unchanged for two frames, as the GTK window does.
6. **Bands and blend modes**: translucent strips at fractional rows, inside
   borders, `BlendMode` (`blendColors()` is the reference, ported to GLSL),
   `Plane::setBlend()`.
7. **Bloom**: threshold at 1.0, a downsample chain, a tight core and a wide
   halo added back, in linear light: the terminal's `kCpuBloom` model
   (`HdrBloom.h`), not the GTK window's encoded-space one, so a picture looks
   the same here and in a kitty terminal.
8. **Output stage**: the tone map (`Color::toSrgbFloat()`'s gamut mapping and
   neutral tone map, ported), sRGB encode, and the ordered dither of
   `ditherNoise()` for 8-bit outputs. HDR outputs: PQ or scRGB encode (phase 8).

Test for each pass: a small scene rendered on lavapipe, values read back and
checked in the gallery's golden style (floats with tolerance), plus invariants
that don't restate the code (a colour above 1 is above 1 after the
background pass; a backdrop keeps highlights a clipped blur would lose).
No style tests (colours, sizes); the repository forbids them.

### 3. Text

The largest unknown, so it gets its own phase and an early decision:

- Monospace cells and proportional `TextRun`s (`Plane::putText()`, weight,
  italic, zoom, emphasis ranges) must both work, because dialogs, tables and
  tooltips use proportional runs and `DisplayInfo::proportional_text` is how a
  widget knows.
- Proposal: shape and rasterise through what we already link (Pango/Cairo via
  canvas, as the GTK window's text goes through Pango), cache each glyph or
  run as a coverage mask in an atlas keyed by font, face, size and glyph, and
  composite coloured in the glyph pass. Not SDF at first. Colour fonts and
  fallback fonts (the 31/53-EDO accidentals) come from the same cache.
- `Backend::textWidth()` must agree with what the renderer lays out.
- Windows needs DirectWrite or canvas' GDI+/Direct2D backend; decide when
  phase 7 starts, not now.

Done (the decision): proportional and monospace `TextRun`s are drawn through
canvas into a second atlas (`RunAtlas`, RGBA8: red is the run's own text, green its
emphasised parts, so one shader colours both), one mask for each distinct run and box
of cells, then composited in the glyph pass over the cells that mark them. Alignment,
ellipsis (cut at a codepoint) and underline are done in the mask; emphasis pieces are
set one after the other (no kerning across a boundary). `Renderer::textWidth()`
measures with the same canvas font, in cells, for `Backend::textWidth()`. Known
differences from the window: weights are only normal and bold, the proportional size
is 0.72 of the cell height (the window matches the cell font's capital height) and
the baseline is the box's middle, runs have no fallback font for glyphs the family
lacks (cells do), and zoom is not drawn (the feature may be dropped).
Spike still to do: render the command palette and a table off the golden frames and
compare against the window by eye.

### 4. `vulkan::Backend` over the offscreen host

Implements `cellui::Backend`: `present()`/`presentTaking()` run the passes
for the frame; `requestFrame()`/`setFrameHandler()` with a timer-driven clock;
`display()` with `hdr` set, `hdr_pictures`, `smooth_scroll`, `cell_borders`,
`proportional_text`, `frosted_popups` all true; `textWidth()`; `redraw()`;
`linkStatus()` from a `FrameRateMeter` as the GTK window does.
`wantsFrameInfo()` true.

Done, in `src/vulkan/` (private to the library until phase 5 makes it choosable):
`Host.h` is what a host gives (metrics: rows, columns, cell size, scale, default
colours; the event loop, its descriptors and `poll()`; `show(renderer, scene)`),
`OffscreenHost` is the one with no window (input pushed by the caller, the scene
mapped to 8-bit sRGB and kept for reading), and `Backend` is `cellui::Backend` over a
device, the renderer and a host: `present()` draws into the FP16 scene and hands it to
the host, `requestFrame()` is a `FrameGate` run from the loop's frame hook,
`display()` says pictures, float pictures, smooth scroll, cell borders, proportional
text and frosted popups, `textWidth()` is the renderer's. The link is always FULL
(no `FrameRateMeter` until there is a window to measure). The tests run the gallery
page through it, as the window shows it (pictures, text runs, borders): finite floats,
real colour in it, the same bytes each time, and `CELLUI_VULKAN_DUMP` writes it as a
picture. There is no golden float comparison: text depends on the machine's fonts, so
a golden would fail on every other machine; the renderer's own tests carry the exact
values instead.

The gallery (`Gallery.h`) was to get a `vulkan` mode that renders its pages through
this backend on a CPU device and compares floats with a tolerance. This is the
main regression net for everything that follows; it runs in CI.

### 5. Choosing it

- `BackendKind::VULKAN`; `--ui vulkan`, `CELLUI_PLATFORM=vulkan`, in
  `parseBackendKind()`, `backendName()` and usage text (and synth's
  `printUsage()` when synth bumps the pin).
- `BackendEnvironment` gains what the probe needs (a hardware usable device,
  the host can present, a display). `auto` tries `vulkan`, then `window`, then
  terminal, as the HDR plan lays out; a CPU device fails the probe; a
  known-bad-driver list starts empty and is a data file.
- An explicit `--ui vulkan` that cannot start is an error. Tests: the probe's
  cases (no display, CPU device, bad driver), which step 5 of the HDR plan
  lists as waiting on this.
- Until the backend is good enough, `auto` does not pick it (a switch in
  `selectPlatform()`), so landing it is not a behaviour change.

Done: `BackendKind::VULKAN` (`--ui vulkan`, `CELLUI_PLATFORM=vulkan`), and
`auto` tries it first where built and a display is there. The probe does not
look for a device: opening does, on the one instance the start uses, and
falls through to the window. There is no known-bad-driver list until a report
needs one. An explicit `vulkan` is the only candidate.
`vulkan::openBackend()` (`cellui/vulkan/Open.h`) says why it cannot start: no
loader, no hardware device, or no window host in this build yet (until phase 6).
`cellui` links `cellui_vulkan` privately, a deliberate static-library cycle.
Still to do: the usage line in synth's `printUsage()` when synth bumps the pin.

### 6. SDL3 host, SDR output (needs a display; hardware for the full check)

- Window, surface, swap chain (8-bit sRGB), event translation to
  `BackendEvent`s (keys with press/repeat/release, text input and IME area,
  pointer with sub-cell positions, wheel, drag and drop, resize, focus, close,
  clipboard, cursors), the frame clock, fullscreen, HiDPI scale.
- The event loop: SDL's events behind a descriptor on Linux (an eventfd
  pushed from an event watch) and a handle on Windows, so `Application` and
  synth's own sources keep working; `wake()` from other threads.
- Native selection: the toolkit windows hand it to the toolkit; here cellui has
  to implement selecting by mouse itself, or the dialogs that want it
  (`wantsNativeSelection()`) fall back to copy buttons. Decide when reached.
- File dialogs and message boxes through SDL3's asynchronous ones, which the
  existing dialog code has to be shaped for (a callback, not a return value).
- Check on real hardware (Mesa on Wayland and X11, NVIDIA): resize without
  tearing, frames in flight, idle UI presents nothing.

Done so far (first slice, Linux): `SdlHost` (`src/vulkan/SdlHost.{h,cpp}`) over the
system's SDL3 (`libsdl3-dev`, never built from source here)
(`CELLUI_ENABLE_SDL`: AUTO uses it where found; off on Windows and macOS until
their phases). The window gives the device its surface (`Host::surface()`,
`Device::create(..., SurfaceProvider)`: the instance extensions SDL names, a queue
that draws and presents, `VK_KHR_swapchain`), `attach()` is told when the device
exists. `show()` maps the scene to 8-bit sRGB and blits it into a UNORM swap chain
image (FIFO), rebuilt on resize and when the surface is out of date; a minimised
window shows nothing. SDL's events become `BackendEvent`s as the GTK window's do:
keys with press, repeat and release (Caps Lock and the Shift symbol carried as
there), paste, the pointer in cells with the fraction, buttons 1 to 3, the wheel as
buttons 4 to 7, resize, focus, close, display scale and theme changes. The loop waits on the display
server's connection (X11 and Wayland, found through the window's properties), plus
a wakeup the host raises after a present, since events can be read behind the
descriptor's back. SDL's signal handlers are off so a signal does what the program
says. `--ui vulkan` opens it (`vulkan::openBackend()`); `cellui_gallery --vulkan`
shows the gallery page in it through the real loop. Window tests run under xvfb on
the CPU device (`CELLUI_VULKAN_ALLOW_CPU` lets `openBackend()` use one for tests).
Text input: it is on only while a frame asks for the cursor (`Host::setTextCursor()`), and
the input method's windows are put by the cursor cell. A key that types a character is
followed by its text: the same character is the key (press, repeat, release kept), none
at all is a dead key or a sequence in progress (nothing is reported, as the window
does), another is the result of a sequence, an input method's choice or a layout the
keycode does not match (reported as a press and release of the text), and text with no
key is an input method's commit. Not done: the preedit drawn in the field (an input
method shows its own), and keys of a non-Latin layout being keys rather than text.
Tested with injected events only; a real dead key and a real input method need a
desktop.
Frames in flight: `show()` keeps two slots, each with its own 8-bit picture, command
buffer, acquire semaphore and fence; the copy waits on the acquire and the present on
the copy (a semaphore for each swap chain image), so the CPU waits only when a slot comes
round again. The scene is encoded in the slot's own commands (`recordSdr()`, `recordHdr10()`), and
uploads go at the head of the scene's (`UploadBatch`), so a frame waits for the GPU once: for its
scene. That wait is the next step towards overlap.
Pointer shapes: the shape asked for over the pointer's cell (`FrameInfo::mouse_cursors`) is
shown with SDL's system cursors (the closed hand is SDL's move cursor, which has none),
updated on each frame and on motion. Fullscreen is `SDL_SetWindowFullscreen()`; the size
follows as a resize event. `Backend` has no call for setting the clipboard (the GTK window
sets it only for its native selection), so there is none here either.
Not done in this slice: native selection, file dialogs and message boxes,
drag and drop, tooltips' focus delay (`wantsFrameInfo` is on but nothing else), the
link status from the frame rate. Where the display's connection is neither X11's nor
Wayland's, a thread wakes the loop every 8 ms (it has run only when forced, on X11).
`CELLUI_ENABLE_SDL` is AUTO: the host is built where the system has SDL3. Ubuntu 24.04 has none; Linux CI runs on 26.04 and installs `libsdl3-dev`.

Follow-up fixes (after the first merge):

- The "3-byte rows" under xvfb were the screen-capture tool, not the presentation. `xwd -root` (and
  `xwd -id`) of a window that has a colour map of its own comes out with its rows read as 3-byte pixels, the
  content a quarter narrower and the channels rotated. The same happens with a plain `XPutImage` and no
  Vulkan, and a standalone swapchain clear on a default-colormap window is right. python-xlib's `GetImage` of the
  same SDL window gives the exact picture. SDL always gives its windows a colour map, so the test reads the
  window with `XGetImage` (`tests/VulkanPresentTests.cpp`) and never `xwd`.
- Startup: `attach()` makes the first swap chain, so a surface that cannot show frames fails `--ui vulkan` with the
  reason, before the program is up. A window with no pixels yet is a state, not a failure.
- `Host::show()` says SHOWN, SKIPPED, FAILED or LOST. A skipped frame (minimised; out of date three acquires in
  a row) is asked for again, a frame apart, five times at most, and each new frame or repaint has its own five.
  Failures reach the application as `FAILURE` events, once for each distinct message; five in a row, or LOST, are
  fatal (nothing more is drawn). The application prints it on stderr and quits with status 1; the gallery too.
- Recovery in `SdlHost::show()`: a submit that fails after the acquire takes the acquire's semaphore back with a
  wait-only submit on the slot's fence (or makes the fence again, signalled), drops the slot's 8-bit picture (its
  recorded layout never happened) and the swap chain; a present that fails drops the swap chain too. A swap chain
  is published only with its images and per-image semaphores, and `dirty` stays set until it is.
- The window shows the last scene again, without the application, on a resize, restore, expose or show
  (`Host::takeRepaint()`), so a pixel-size change within the same cells, or an application whose frame hook
  skips unchanged frames, still repaints.
- The caret (`CursorRequest`) is a bar at the cell's left edge over everything, drawn by the renderer from
  `FrameParams::caret`; text input and the input method's position are as before.
- The wheel rounds half away from zero and keeps the remainder, so a half step never comes out as the other
  direction's button.
- `probeBackendEnvironment()` no longer loads Vulkan for `auto` while the policy is off, nor for a named `vulkan`
  (it checks when it opens). `CELLUI_REQUIRE_VULKAN=1` (set by the Linux CI job) turns a Vulkan fixture that
  cannot start into a failure.
- Pending: real hardware (a GPU and a desktop session: the gallery, text entry, resize, idle), a Wayland
  session, and a real input method.

### 7. Windows host

The same SDL3 host with a Win32 message loop (`inputHandles()`), DirectWrite
or canvas text (phase 3), a build in CI that compiles and never runs, as the
Win32 window is today. Needs real hardware; no one can verify it here.

### 8. HDR output (needs a real HDR display)

- Linux: SDL3 and Mesa's colour management on Wayland HDR; if the versions
  or the compositor do not give an HDR swap chain, stay SDR on Linux, as the
  HDR plan says. X11 has no HDR.
- Windows: HDR10 (`A2B10G10R10` + `HDR10_ST2084`) first, scRGB if it bands;
  `IDXGIOutput6::GetDesc1` and the SDR white level for `HdrInfo`; rebuild the
  swap chain on a display change event between frames, or "restart to apply"
  in the first version.
- `DisplayInfo::hdr` updated and `BackendEvent::Type::DISPLAY` sent on change.

### 9. The GTK arm, as an experiment

Run it after phase 4, on the exported-image path only: allocate the target with
`VK_EXT_external_memory_dma_buf` and a modifier from
`gdk_display_get_dmabuf_formats()`, wrap in `GdkDmabufTexture`, and look at
what a Wayland HDR session does with an FP16 texture. If the answer is "passes
through as HDR", a `GtkHost` is worth writing, since it keeps native menus,
dialogs and AT-SPI. If not, drop it and record the result in the HDR plan.

### 10. Later

`Image::gain` for scopes, float canvas images, canvas float colours: steps 10
and 11 of the HDR plan, unchanged.

## The GTK window as the fallback

Once this backend works, `--ui window` (the GTK window) becomes the fallback
for machines `auto`'s probe turns `vulkan` away from: old GPUs, no Vulkan 1.3,
a CPU rasteriser. It then has to be cheap there, so features that cost too much
on such a machine are taken out of it rather than kept for parity, the text
glow (bloom of lit glyphs) first among them, and any other that a measurement
(`CELLUI_WINDOW_STATS`, `FrameStats`) shows to be slow. Which go is decided
from those measurements on old hardware, not guessed; `vulkan` keeps the
effects. This is a step after phase 5, and `plans/cellui-hdr.md` says the same
of `auto`'s order.

## Risks and open questions

- **Text** (phase 3) is where a Vulkan backend most often stalls: shaping,
  fallback fonts and proportional layout must match `textWidth()`.
- **No hardware here.** Everything verified on lavapipe shows values, not
  looks, frame pacing, HDR or driver quirks. Phases 6 to 8 are accepted only
  after someone runs them on real displays; say so in each PR instead of
  claiming them done.
- **Native chrome and accessibility** on the SDL3 path: whether `auto` should
  prefer `vulkan` over `window` for users who value them stays the open
  question in the HDR plan. Until accessibility is written, `auto` may well
  keep `window` first on Linux.
- **Native selection** on a host that does not provide it (above).
- **Two blur and bloom looks**: the toolkit windows' and the terminal's stay
  as they are, `vulkan`'s is its own (the HDR plan accepts this).
- **Driver reliability on Windows** (Intel in particular): the Direct3D 12
  contingency goes behind the thin layer of phase 1; keep that layer free of
  anything but Vulkan concepts the contingency could implement.
- **Build footprint**: SDL3, volk and VMA are vendored and optional
  (`CELLUI_ENABLE_VULKAN`, as now); a build without them must stay green and
  synth must not need them.

## Order of work, short

1 thin layer → 2 passes offscreen → 3 text → 4 backend and gallery → 5 `--ui
vulkan` (not picked by `auto` yet) → 6 SDL3 host SDR → 9 GTK experiment →
7 Windows → 8 HDR → `auto` starts preferring it.

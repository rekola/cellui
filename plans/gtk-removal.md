# Removing the GTK backend

**A report and a plan. Decided: the backend goes. Not started.** On Linux cellui then has the line prompt, the terminal, and one window: SDL3 with Vulkan. The reasons: GTK gives input and drawing to one thread, the one case where the rules of
[render-thread.md](render-thread.md) cannot hold, and cellui uses none of its widgets. It cannot be deleted yet, as it is what opens when Vulkan does not.

Read at cellui `61aeaec` with SDL 3.4.2; tried on Ubuntu 24.04 with Mesa 25.2.8, GNOME 46 and libdecor 0.2.2, on software rendering only.

## Summary

| Question | Answer |
|---|---|
| What opens when no GPU has Vulkan 1.3? | **The same renderer on Mesa's software Vulkan.** After that the terminal. No second renderer |
| What has to be added to the SDL window first? | A caret in text fields (without it neither input methods **nor dead keys** work), text being composed, capitals typed with Shift, selecting text in dialogs, releasing Caps Lock |
| What gets better at once? | Input methods, which the GTK window never had. And the Vulkan window opens on GNOME: where a program is linked with GTK 4 too, **it hangs there today** |
| What is lost? | A window on systems without SDL3 (Ubuntu 24.04), and the GPU on machines whose driver has OpenGL and no Vulkan 1.3 |
| When? | Fallback and additions while the proposal's steps 3 to 5 go on, the deletion as early as they allow. The render worker for Vulkan does not wait for it |

## 1. The fallback

| | Software Vulkan (Mesa's llvmpipe) | A plain path through SDL's 2D renderer |
|---|---|---|
| What it is | The renderer there is, on a device that is a processor | A second, smaller renderer: cells as textured triangles, pictures as textures |
| To build | About a hundred lines: which device is taken, the quality it starts at, what is said, tests. It runs in CI already, where every Vulkan test uses it | An estimate of 900 to 1300 lines and tests of its own: a host without Vulkan, an atlas separate from Vulkan's images (`GlyphAtlas` and `RunAtlas` put both in one class), cells, text runs, wide and zoomed glyphs, borders, bands, scrolled planes, pictures. For comparison, the Win32 window, which draws in this plain way, is 1429 lines |
| To maintain | Nothing beside the renderer | Each new thing that is drawn, twice, for ever, and a list of what differs |
| What it cannot draw | Nothing | Frosted glass and blurred backdrops, soft shadows, rounded and lit edges, blend modes, bloom, HDR, the soft edges of a plane between two pixels |
| Needs | `mesa-vulkan-drivers`, which on Ubuntu has the software driver and those of the GPUs in one package, and is recommended by the Vulkan loader's | Nothing but SDL |
| Speed, 100 × 32 cells (900 × 576) | 8.6 ms a frame, 11 ms with a frosted dialog | 8.1 ms |
| Speed, 213 × 56 cells (1917 × 1008) | 30 ms, 37 to 39 ms with a frosted dialog | 29 ms |
| A GPU with OpenGL and no Vulkan 1.3 | Not used | Could be used through OpenGL, which was not measured: the display used for the trial has none |

Four cores at 2.3 GHz, medians, a quarter of the rows and all pictures new in each frame; SDL's path is a sketch that draws all cells anew. For comparison the GTK window today, on the same machine and without a GPU: 25 to 29 ms for the large size, and 44 (OpenGL in software) to 65 ms (Cairo) with a frosted dialog.

**Proposed: software Vulkan, alone.** It costs next to nothing, draws everything, and is no slower than either the sketch or what a person without a GPU has today. The plain path would be faster only where OpenGL runs on a GPU without Vulkan 1.3, that is on old hardware and in some virtual machines. That is where
this choice costs something: today they have a GPU's speed through GTK, afterwards about 30 frames a second in a large window and more in a small one, and a busier processor.

**The choice at start-up**, in one walk over the devices, as now (5 to 10 ms):

1. A GPU with Vulkan 1.3 that can show in the window. As now.
2. A software device with Vulkan 1.3. The quality starts at the level without decorative effects, and the measured cost of frames raises or lowers it as on any device. `CELLUI_VULKAN_ALLOW_CPU` goes, or stays only for tests that insist on it.
3. No window: `auto` takes the terminal, or the line prompt.

`--ui` keeps its names. `window` is the window of the platform, by whichever of the first two works. `vulkan` insists on a GPU and fails without one, so it stays the way to find out why there is none. `auto` on Linux is then window, terminal, line.

**What the person is told.** One line on stderr, and the same in the description that a program can show (`Backend::description()`):

- *Software:* "The window is drawn by the processor: Intel HD Graphics 4400 has Vulkan 1.2, and 1.3 is needed." Or "no GPU with a Vulkan driver was found".
- *No window:* what was missing and what helps: "No window: no Vulkan driver is installed (package `mesa-vulkan-drivers`)." The names of packages are for the distributions we know.
- *`--ui vulkan`:* the reason alone. The hint that "`--ui window` does not need Vulkan" is wrong from then on and goes.

## 2. What the GTK window does that the SDL window does not

Composing was tried with real engines in a text field: Pinyin in IBus and in Fcitx 5 on X11 (Xvfb), Pinyin and Hangul in IBus on a real GNOME Shell without a screen. Keys were sent by the X server and by the shell.

| | GTK today | SDL today | Then |
|---|---|---|---|
| **Input methods** (X11 and Wayland) | **None.** It uses `GtkIMContextSimple`, which knows dead keys and Compose only: Pinyin gave "nihao" on X11 and on GNOME | **Work only where the focused widget has a caret**, and `TextInput` sets none, so the same "nihao". With a caret set by the trial program: 你好, with the list of choices beside the field, in IBus and Fcitx on X11 and in IBus on GNOME | **To be added**: the widgets that take text set their caret |
| Dead keys | Yes: "aéü" | **No, for the same reason**: "aeu". With a caret: "aéü" | **To be added**, with the caret |
| Text being composed, drawn in the field | No | No: SDL reports it (`SDL_EVENT_TEXT_EDITING`) and cellui ignores it. Pinyin shows it in its own list; with Hangul the syllable being typed was **invisible** until it was finished | **To be added**: an event with the text and its cursor, drawn underlined by the field |
| Capitals | Yes | **No: Shift with a letter types the small letter** in a text field, on X11 with SDL 3.4.2. `!` and the like are right | **To be mended**, now and by itself: `SdlHost::Impl::key()` gives the key's own character and not the one typed |
| **Decorations on GNOME** | Its own | Through libdecor, which looks right and like the desktop's. Without libdecor's plugin the window has **no title bar** | There already. The plugin's package becomes a recommended dependency |
| The same, in a program linked with GTK 4 | | **The window never opens.** libdecor's plugin loads GTK 3, which cannot live beside GTK 4, and waits for ever in `gtk_buildable_get_type()`. From SDL's source, a compositor that decorates windows itself does not come to this. Seen with libdecor 0.2.2; newer versions were not tried | Gone with GTK |
| **Clipboard** | Both ways, with characters beyond Latin | The same (tried on X11 with `xclip`) | There already |
| Paste of the primary selection (middle button) | No | No | Not planned. It may be added alone |
| Selecting text in a dialog with the mouse, and copying it (`setNativeSelection()`) | Yes, within the raised plane it began in | No | **To be added**, in the toolkit rather than in the backend: the scene knows the cells and planes |
| **Files dropped from outside** | No | No. SDL reports them; cellui has no event for them | Not a loss. To be added when a program wants it |
| **HDR** | 8 bits, with bloom drawn in | HDR10 on Wayland (preview), and the same bloom | There already, better. `HdrSplit` goes, `HdrBloom` stays |
| **Pointer shapes** | All, with a closed hand for dragging | All, with the four arrows for dragging, as SDL has no closed hand | Given up, or a cursor of our own |
| Caps Lock used as a key: the lock is released (X11) | Yes | No, though it says that the key is reported | **To be added**: the small X11 file moves to the SDL window. On Wayland neither can |
| Light or dark after the system's theme | Yes | Always dark, as the light look is not finished there | To be added when the light look is done |
| Size of cells at a fractional scale | Whole steps | Exact | There already |
| Frame clock, predicted time of showing | Yes | An estimate from the refresh rate | Given up. Presentation feedback of Vulkan can give it later |
| Statistics of painting (`CELLUI_WINDOW_STATS`) | Yes | The instruments of `LatencyStats` and `StageStats` | Given up |
| Keypad without Num Lock | Handled apart | SDL reports it | To be checked by a test when the tests move |
| Native file dialogs, menus, accessibility | None used | None | |

Not tried, for want of the systems: KDE, Fcitx on Wayland, NVIDIA's driver, dragging a window between screens of different scale, and anything on a real screen or GPU.

## 3. What leaves with it

- **Code**: `src/gtk/` (about 2900 lines), `include/cellui/gtk/`, `NativeFrameGate`, `HdrSplit`, the GTK branches of `Application.cpp`, `BackendChoice.*` and the gallery (`--gtk`). `BackendKind::WINDOW` stays and means the SDL window on Linux.
- **Build**: `CELLUI_ENABLE_GTK`, `CELLUI_HAS_GTK`, the search for `gtk4`; X11 is looked for by the SDL window. A program that still sets the option builds as before, as CMake ignores a variable nobody reads.
- **Dependencies**: `libgtk-4-dev`, and with it GLib, Pango and GSK. cellui then draws text on Linux with one system, canvas on Cairo and fontconfig.
- **Tests**: `GtkWindowTests.cpp` (42), `HdrSplitTests.cpp`, a part of `FrameGateTests.cpp`, `tools/tsan_gtk.supp`. Five of the 42 are of GLib's loop. Most of the others have a counterpart for Vulkan; each is looked up before it goes, and those of the selection, Caps Lock and a form in a window move over.
- **CI**: `libgtk-4-dev` in both Linux jobs. `xvfb` and `xdotool` stay for the SDL window. **The arm64 job runs Ubuntu 24.04, which has no SDL3**, and tests its window with GTK alone: it needs a newer image, or has the terminal only.
- **Documentation**: `.claude/rules/gtk.md` and passages in five other rule files, `README.md`, `CLAUDE.md`, `docs/backends.md`, `docs/adaptation.md`, and remarks in several plans.
- **Stays**: `tools/pacing/vte_host.py`, a terminal for tests, which uses GTK 3 by itself.

**A window on Ubuntu 24.04** is given up: SDL3 is packaged from 25.04 on and cellui does not build it. The terminal is what is left there.

## 4. The order

Each step leaves cellui and the programs that use it building and passing.

| # | Step | Needs |
|---|---|---|
| A | **Text in the SDL window**: capitals; the caret; text being composed. Capitals and the caret first, as they are wrong today | |
| B | **Software Vulkan as the second choice**, `--ui window` and `auto` as above, the messages. While GTK is still built, `auto` takes a GPU, then software Vulkan; GTK opens only if neither does | |
| C | **The rest of the table**: selection in dialogs, Caps Lock. The GTK tests worth keeping move to the SDL window | |
| D | **Programs stop asking for GTK**: each sets `CELLUI_ENABLE_GTK=OFF`, drops its own GTK code and packages, and says what its window needs | A, B, C |
| E | **cellui deletes it**: code, option, tests, CI, documentation. The arm64 job gets an image with SDL3 | D |

**Among the proposal's steps.** A to C touch the SDL window and the start of a program, and steps 3 to 5 the application's side, so they can go on side by side. B is better before 6, as both change how the Vulkan backend starts, but 6 does not wait for it. E is best **before step 4**, which cuts `presentFrame()` in two and would otherwise cut the GTK
backend too. If D takes longer, nothing waits: the GTK backend is a backend without a worker, runs on one thread, and gets no work beyond compiling. Step 6 needs none of A to E.

## What becomes simpler in the render thread's design

- **Rule 2 has no exception.** Win32 was the other backend planned with input and drawing on one thread. Alone, it is not worth an exception: its window gets a thread for messages, and drawing goes to a worker as everywhere.
- **`TextMeasure`** is a font, a cell size and the shaping half of what fills the atlas. No font map for each thread, no second text system on Linux that could measure differently, and no virtual function for each backend. The one piece of work is to split shaping from the atlas, so that text can be measured before
  there is a device.
- **One event loop on Linux**, on descriptors. Integrating GLib's main context goes, and so does the rule for programs that use GLib themselves.
- **One frame gate for windows**, `FrameGate`. A native clock with its ticks that run on for a while goes, so an idle worker simply sleeps.
- **The step for the last windows** is Win32's alone.

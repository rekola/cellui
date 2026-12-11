# canvas audit: independent contexts on different threads

Read at the pinned commit (`cc94a54`), for the first writer thread that draws with its own context (the level
meter). Question: what can independent contexts on different threads share? canvas has not been changed.
"Context" means a `ContextCairo`/`ContextQuartz2D`/`ContextGDIPlus` made by `cellui::nativeLinearContext()`
and used by one thread from creation to the `readPicture()`.

Verdicts: **safe**, **safe with a condition**, **needs a change**.

## Core (all backends)

| State | Where | Verdict |
|---|---|---|
| `Color::BLACK`, `WHITE`, `RED` | `Color.cpp`, non-const statics | Safe with a condition: set up before `main`, only read. Nothing writes them, but they are mutable, so nothing stops one from being written. Making them `const` would be a free guarantee. |
| `linearRec2020ToSrgb()` and the OKLab maths | `ColorSpace.cpp` | Safe: pure functions, no tables, no statics. (cellui's own `Color` tables are function-local `static const`, initialised once by the language's guarded initialisation.) |
| `Palette`, `Dither`, `Path2D`, `PerlinSurface` | `static const` data only | Safe. `PerlinSurface`'s `permutation[]` is a non-const static array that is only read. |
| `Context::null_region` | `Context.h`, `static inline` | Safe: used only inside `#if 0`. |
| Context, `GraphicsState` restore stack, hit regions, `Path2D`, `Style`, `ImageData` | per object | Safe: owned by the context. |
| `Font` | plain value, no registry | Safe. |
| stb_image (`Image::loadFromFile`/`loadFromMemory`) | `stbi__g_failure_reason`, `stbi__vertically_flip_on_load`: non-thread-local statics | Not used by any painter. Unsafe for concurrent decoding (the failure reason is written on any error): needs a change *if* a writer ever decodes images. |

## Cairo (Linux)

canvas uses Cairo's **toy text API** (`cairo_select_font_face`, `cairo_show_text`), not Pango. The notes' "Cairo's
and Pango's font maps" is therefore Cairo's own and FreeType's/fontconfig's underneath; Pango is only in the GTK window.

| State | Verdict |
|---|---|
| `cairo_t`/`cairo_surface_t` per `CairoSurface`; no globals in `ContextCairo.cpp` | Safe: Cairo's contract is that independent objects may be used from different threads. |
| `CairoSurface::isFloatSupported()` probe | Safe: a function-local static (thread-safe initialisation). |
| Cairo's font caches (toy face table, scaled-font map, FreeType unscaled-font map and its `FT_Library`), fontconfig's current configuration (`FcInit` on first use) | Safe with a condition: shared, but internal and mutex-guarded in Cairo 1.16+ and fontconfig 2.11+, which is what makes the toy API usable from threads. The condition is those versions (this machine: Cairo 1.18, fontconfig 2.15); it cannot be checked from canvas. ThreadSanitizer cannot see inside the uninstrumented system libraries, so `tests/CanvasThreadsTests.cpp` is the evidence: several threads draw text and lines and get the pictures one thread gets. |
| `FontFallback` in cellui's `CanvasRasterizer.cpp` (`FcInit`, a per-instance cache) | Safe: per instance, and not used by the painters. |
| Float surfaces: `headroom` per surface | Safe: per surface. |

## Quartz 2D (macOS) — read, not run

| State | Verdict |
|---|---|
| `Quartz2DCache` (font map `unordered_map`, lazily created colour spaces), shared by every context made with the same `shared_ptr` | Safe with a condition, and cellui already meets it: `nativeContext()`/`nativeLinearContext()` use a `thread_local` cache, so a context's cache is its thread's. The condition: a context and every surface made from it stay on the thread that made them (surfaces keep the cache). |
| The cache lives as long as its thread | Safe; a thread that is short-lived pays font creation each time (cost, not safety). |
| `CGContext`s, `CTFont`s | One per context/cache; CoreGraphics objects are used by one thread. |
| `isFloatSupported()` | Constant. |

## GDI+ (Windows) — read, not run

| State | Verdict |
|---|---|
| `ContextGDIPlus::is_initialized`, `m_gdiplusToken`: plain statics, unguarded `initialize()` | Safe with a condition, which cellui meets: `startNativeLibrary()` calls it under `std::call_once` before any context. A context made another way (canvas' own `GDIPlusContextFactory` constructor also calls `initialize()`) from two threads at once would race. Making `initialize()` itself a `call_once` is a one-line canvas change. |
| GDI+ objects (bitmap, graphics, pen, brush, font) per surface | GDI+ serialises its own flat API internally; separate objects on separate threads are supported. It may serialise the drawing, which is cost, not safety. |
| `GdiplusShutdown` | Never called; no race. |

## What this means for step 4

- Nothing needs to change in canvas for one writer thread per scope on Linux, nor on macOS and Windows provided
  `nativeLinearContext()` is the only way contexts are made, as now.
- Recommended small canvas changes (not made): `const` colour constants; `call_once` in `ContextGDIPlus::initialize()`.
- cellui's painters record `StageTimer(Stage::PICTURE_RENDER)`: atomics, so race-free, but it is a touch of the stage
  statistics from the writer thread. See the report.

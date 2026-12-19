# cellui

**One user interface, from character terminals to GPU-accelerated windows.**

cellui is a C++ UI toolkit built around a grid of character cells, with optional pixel images and graphical effects. An application describes its interface once. Backends adapt its presentation and input to the capabilities of the display, from text-only terminals to GTK, Win32 and Vulkan windows.

Unlike a conventional toolkit that assumes a desktop window and adds a terminal mode later, cellui treats displays as different ways of interacting with the same application. It also provides a transactional scene tree designed for safe updates from multiple threads and machinery for measuring slow display links.

## Why cellui?

**The interface belongs to the application, not the display.** The same widgets, layout and commands are shared by terminal and window backends. Terminals can use ANSI text, colours and, where supported, Kitty, iTerm2 or Sixel pictures. Window backends add sub-cell pointer precision, smooth scrolling, typography and visual effects. Unsupported capabilities are represented explicitly rather than assumed.

**Concurrency is part of the scene model.** Worker threads can submit ordered scene transactions and publish immutable content without directly mutating the compositor's tree. Node handles survive destruction safely, the compositor rejects invalid relationships such as cycles, and readers use immutable snapshots. This is stronger than asking every application to put the right lock around a mutable UI tree. The scene API is thread-safe; ordinary widget methods and signals still belong to the UI thread. See [Concurrent scene tree](docs/scene.md).

**Adapt to the connection, not just the screen.** A terminal backend measures its link; windows can measure delivered frame rates. cellui classifies available update capacity and exposes it to the application, so an application can reduce demanding effects or redraws as conditions deteriorate. **Classification and notifications are implemented; automatic, toolkit-wide quality reduction is not yet complete.** See [Adaptive displays](docs/adaptation.md).

**Keep the presentation testable.** A headless test backend accepts input and exposes the resulting frames, including cells, styles and images. Applications can test behaviour without opening a terminal or a window.

**Use richer rendering when available.** The Vulkan renderer uses GPU pipelines for glyphs, images, blending, shadows, blur and bloom, with high-precision internal colour processing. The current SDL Vulkan window presents an **SDR** image; this is not yet a native HDR display backend. GTK uses its own GPU-capable scene graph instead. See [Backends and rendering](docs/backends.md).

These are architectural capabilities, not a claim that cellui has been benchmarked faster than conventional toolkits. Not all backends offer the same effects or have the same maturity.

## Build and try it

```sh
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/cellui_gallery --live
```

The standalone build requires libunistring; the drawing dependency is fetched by CMake. GTK, Vulkan and SDL3 integrations depend on the platform and installed development packages. To inspect the gallery without a full-screen terminal, use `./build/cellui_gallery --plain`; use `--gtk` if GTK support was built.

### A small application

```cpp
#include <cellui/Application.h>
#include <cellui/Button.h>
#include <string>

int main(int argc, char **argv) {
  auto app = cellui::Application::open(argc, argv);
  if (!app) return 1;

  cellui::Button button(app->root(), "Clicked 0 times");
  button.attach(app->widgets());
  button.setFocusable(true);
  button.resize(1, 24);
  button.move(2, 2);

  int clicks = 0;
  cellui::Connection connection = button.clicked.connect([&] {
    button.setFace("Clicked " + std::to_string(++clicks) + " times");
  });

  app->commands().define("quit", "Quit", [&] { app->quit(); });
  app->keymap().bind("C-x C-c", "quit");
  return app->run();
}
```

This example uses the ordinary UI-thread widget API. Background rendering and scene transactions use a separate API described in the concurrency guide.

## Documentation

- [Getting started and common concepts](docs/getting-started.md)
- [Backends, terminal capabilities and Vulkan](docs/backends.md)
- [Concurrent scene tree and thread boundaries](docs/scene.md)
- [Adaptive displays and slow links](docs/adaptation.md)
- [Input, events and signals](docs/events.md)
- [Terminal compatibility and xterm setup](docs/terminals.md)

## Applications and examples

The included `cellui_gallery` is a compact way to inspect rendering, controls and styles. Real applications include [synth](https://github.com/rekola/synth), a music application, and [stocks](https://github.com/rekola/stocks), a portfolio application. They demonstrate more complicated interfaces, but are not prerequisites for understanding the toolkit.

## Scope and limitations

The cell grid makes different display types practical, but imposes cell-aligned layout. Backend-specific typography and effects may be unavailable in terminals, and terminal support depends on what the emulator reports. The Win32 backend has been built and exercised with synthetic input in CI, but not validated as a complete desktop experience. Vulkan requires a suitable device and (for its window host) SDL3 on Linux. See the backend guide for details.

MIT licensed. Headers are in `include/cellui/` under `namespace cellui`.
